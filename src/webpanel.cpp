#include "webpanel.h"
#include "panel_session.h"
#include "panel_pairing.h"
#include "diagnostic_log.h"
#include "panel_api.h"
#include "panel_data.h"
#include "panel_page.h"
#include "radio_manager.h"
#include "wifi_manager.h"
#include "bluetooth_manager.h"
#include "ble_smart_link_manager.h"
#include "wifi_beacon_manager.h"
#include "scan_radio.h"
#include "tool_policy.h"
#include "pin_lock_screen.h"
#include "power_manager.h"
#include "network_access.h"
#include "encryption_manager.h"
#include "memory_manager.h"
#include "vault_manager.h"
#include "vault_requirements.h"
#include <Arduino.h>
#include <WiFi.h>
#include <Preferences.h>
#include <esp_wifi.h>
#include <esp_https_server.h>
#include <esp_idf_version.h>
#include <esp_system.h>
#include <lwip/sockets.h>
#include <mbedtls/pk.h>
#include <mbedtls/x509_crt.h>
#include <mbedtls/sha256.h>
#include <atomic>
#include <cstring>
#include <strings.h>
#include <new>

namespace {
PanelAccess session_access=PanelAccess::Manage;
constexpr size_t max_body=8192,max_reply=16384;
struct Session {
    char ssid[24]{},password[25]{},token[7]{},bearer[33]{},fingerprint[65]{},address[40]{},username[65]{};
    uint8_t salt[16]{},password_hash[32]{};
    bool authenticated=false;
    uint8_t cert[1024]{},key[256]{};
    size_t cert_len=0,key_len=0;
    uint32_t ip=0,mask=0;
    PanelSessionClock timer;
    bool pause_handled=false;
};
Session* session=nullptr;
// Keep the critical section limited to the fixed-size in-memory ticket.
PanelPairing pairing;
portMUX_TYPE pair_mux=portMUX_INITIALIZER_UNLOCKED;
struct PairGuard {
    PairGuard(){portENTER_CRITICAL(&pair_mux);}
    ~PairGuard(){portEXIT_CRITICAL(&pair_mux);}
};
httpd_handle_t server=nullptr;
std::atomic<bool> active{false},request_stop{false};
PanelMode mode=PanelMode::AccessPoint;
bool ap_lease=false;
const char* state="Stopped";
enum Mail:uint8_t {Idle,Pending,Running,Done};
std::atomic<Mail> mail{Idle};
PanelAfterReply after_reply=PanelAfterReply::None; // UI owner only
struct Request { bool post=false;char path[64]{};std::string body;void* binary=nullptr;PanelReply reply; };
Request* request=nullptr;
unsigned failures=0;uint32_t blocked_until=0;
uint32_t ip_number(IPAddress ip){return (uint32_t(ip[0])<<24)|(uint32_t(ip[1])<<16)|(uint32_t(ip[2])<<8)|ip[3];}
void hex(char* out,const uint8_t* data,size_t n){const char* chars="0123456789abcdef";for(size_t i=0;i<n;++i){out[2*i]=chars[data[i]>>4];out[2*i+1]=chars[data[i]&15];}out[2*n]=0;}
int random_bytes(void*,unsigned char* out,size_t n){esp_fill_random(out,n);return 0;}
// A per-device AP credential survives normal restarts and firmware updates.
// Never advertise an ephemeral password if persistent storage is unavailable.
bool load_ap_password(){
    Preferences prefs;
    if(!prefs.begin("panel-ap",false))return false;
    constexpr char alphabet[]="ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789";
    constexpr size_t length=10;
    bool ok=false;
    if(prefs.isKey("password")){
        char saved[length+1]{};
        const size_t n=prefs.getString("password",saved,sizeof(saved));
        // Preferences::getString includes the terminating NUL in its count.
        ok=n==sizeof(saved)&&saved[length]=='\0';
        for(size_t i=0;ok&&i<length;++i)ok=saved[i]&&strchr(alphabet,saved[i])!=nullptr;
        if(ok)memcpy(session->password,saved,sizeof(saved));
        encryption::clear(saved,sizeof(saved));
    }else{
        // Rejection sampling avoids modulo bias (248 is divisible by 62).
        for(size_t i=0;i<length;++i){
            uint8_t value;
            do{esp_fill_random(&value,1);}while(value>=248);
            session->password[i]=alphabet[value%62];
        }
        session->password[length]=0;
        ok=prefs.putString("password",session->password)==length;
        if(ok){
            char saved[length+1]{};
            ok=prefs.getString("password",saved,sizeof(saved))==sizeof(saved)&&
                memcmp(saved,session->password,length+1)==0;
            encryption::clear(saved,sizeof(saved));
        }
    }
    prefs.end();
    if(!ok)encryption::clear(session->password,sizeof(session->password));
    return ok;
}
IPAddress panel_ap_ip(){return IPAddress(192,168,4,142);}
bool make_identity(IPAddress ip){
    uint8_t bytes[16]{};esp_fill_random(bytes,sizeof(bytes));hex(session->bearer,bytes,sizeof(bytes));
    uint32_t code;do{code=esp_random();}while(code>=4294000000u);snprintf(session->token,sizeof(session->token),"%06u",unsigned(code%1000000u));
    encryption::clear(bytes,sizeof(bytes));
    snprintf(session->ssid,sizeof(session->ssid),"TWatch-Panel-%04x",unsigned(ESP.getEfuseMac()&0xffff));
    mbedtls_pk_context pk;mbedtls_pk_init(&pk);
    mbedtls_x509write_cert crt;mbedtls_x509write_crt_init(&crt);
    mbedtls_mpi serial;mbedtls_mpi_init(&serial);
    bool ok=false;uint8_t serial_bytes[16];esp_fill_random(serial_bytes,sizeof(serial_bytes));serial_bytes[0]&=0x7f;serial_bytes[0]|=1;
    do {
        if(mbedtls_pk_setup(&pk,mbedtls_pk_info_from_type(MBEDTLS_PK_ECKEY))||
           mbedtls_ecp_gen_key(MBEDTLS_ECP_DP_SECP256R1,mbedtls_pk_ec(pk),random_bytes,nullptr)||
           mbedtls_mpi_read_binary(&serial,serial_bytes,sizeof(serial_bytes)))break;
        mbedtls_x509write_crt_set_version(&crt,MBEDTLS_X509_CRT_VERSION_3);
        mbedtls_x509write_crt_set_md_alg(&crt,MBEDTLS_MD_SHA256);
        mbedtls_x509write_crt_set_subject_key(&crt,&pk);mbedtls_x509write_crt_set_issuer_key(&crt,&pk);
        // IP subjectAltName DER: SEQUENCE { [7] IPv4 }.
        const unsigned char san[]={0x30,0x06,0x87,0x04,ip[0],ip[1],ip[2],ip[3]};
        char cn[48];snprintf(cn,sizeof(cn),"CN=%u.%u.%u.%u",ip[0],ip[1],ip[2],ip[3]);
        if(mbedtls_x509write_crt_set_serial(&crt,&serial)||mbedtls_x509write_crt_set_subject_name(&crt,cn)||
           mbedtls_x509write_crt_set_issuer_name(&crt,cn)||
           mbedtls_x509write_crt_set_validity(&crt,"20200101000000","20491231235959")||
           mbedtls_x509write_crt_set_basic_constraints(&crt,0,-1)||
           mbedtls_x509write_crt_set_key_usage(&crt,MBEDTLS_X509_KU_DIGITAL_SIGNATURE)||
           mbedtls_x509write_crt_set_extension(&crt,"\x55\x1d\x11",3,0,san,sizeof(san)))break;
        int n=mbedtls_x509write_crt_der(&crt,session->cert,sizeof(session->cert),random_bytes,nullptr);if(n<=0)break;
        memmove(session->cert,session->cert+sizeof(session->cert)-n,n);session->cert_len=n;
        uint8_t digest[32];if(mbedtls_sha256_ret(session->cert,n,digest,0))break;hex(session->fingerprint,digest,sizeof(digest));
        n=mbedtls_pk_write_key_der(&pk,session->key,sizeof(session->key));if(n<=0)break;
        memmove(session->key,session->key+sizeof(session->key)-n,n);session->key_len=n;ok=true;
    }while(false);
    mbedtls_mpi_free(&serial);mbedtls_x509write_crt_free(&crt);mbedtls_pk_free(&pk);return ok;
}
void headers(httpd_req_t* r){
    httpd_resp_set_hdr(r,"Cache-Control","no-store");
    httpd_resp_set_hdr(r,"X-Content-Type-Options","nosniff");
    httpd_resp_set_hdr(r,"X-Frame-Options","DENY");
    httpd_resp_set_hdr(r,"Referrer-Policy","no-referrer");
    httpd_resp_set_hdr(r,"Content-Security-Policy","default-src 'none'; img-src data:; script-src 'unsafe-inline'; style-src 'unsafe-inline'; connect-src 'self'; frame-ancestors 'none'; base-uri 'none'; form-action 'none'");
}
const char* status_line(int status){switch(status){case 200:return "200 OK";case 202:return "202 Accepted";case 204:return "204 No Content";case 400:return "400 Bad Request";case 401:return "401 Unauthorized";case 403:return "403 Forbidden";case 404:return "404 Not Found";case 409:return "409 Conflict";case 413:return "413 Payload Too Large";case 423:return "423 Locked";case 429:return "429 Too Many Requests";default:return "503 Service Unavailable";}}
// Nginx can explicitly request a non-persistent upstream connection.
// Read the header before httpd_resp_send purges request headers. Returning
// ESP_FAIL after sending the complete response closes this session immediately
// (ESP-IDF URI handler contract); normal direct clients retain TLS keep-alive.
bool connection_close(httpd_req_t* r){
    char header[64]{};
    if(httpd_req_get_hdr_value_str(r,"Connection",header,sizeof(header))!=ESP_OK)return false;
    const char* p=header;
    while(*p){
        while(*p==' '||*p=='\t'||*p==',')++p;
        const char* end=p;while(*end&&*end!=',')++end;
        const char* tail=end;while(tail>p&&(tail[-1]==' '||tail[-1]=='\t'))--tail;
        if(tail-p==5&&!strncasecmp(p,"close",5))return true;
        p=end;
    }
    return false;
}
esp_err_t send(httpd_req_t* r,int code,const char* type,const char* data,size_t size){
    const bool close=connection_close(r);
    headers(r);httpd_resp_set_status(r,status_line(code));httpd_resp_set_type(r,type);
    if(close)httpd_resp_set_hdr(r,"Connection","close");
    const auto ret=httpd_resp_send(r,data,size);
    return close&&ret==ESP_OK?ESP_FAIL:ret;
}
esp_err_t error(httpd_req_t* r,int code,const char* message){return send(r,code,"text/plain",message,strlen(message));}
bool local_peer(httpd_req_t* r){
    sockaddr_storage addr{};socklen_t len=sizeof(addr);if(getpeername(httpd_req_to_sockfd(r),reinterpret_cast<sockaddr*>(&addr),&len))return false;
    uint32_t remote=0;
    if(addr.ss_family==AF_INET)remote=ntohl(reinterpret_cast<sockaddr_in*>(&addr)->sin_addr.s_addr);
    else if(addr.ss_family==AF_INET6){const auto* p=reinterpret_cast<sockaddr_in6*>(&addr)->sin6_addr.s6_addr;for(unsigned i=0;i<10;++i)if(p[i])return false;if(p[10]!=255||p[11]!=255)return false;remote=(uint32_t(p[12])<<24)|(uint32_t(p[13])<<16)|(uint32_t(p[14])<<8)|p[15];}
    else return false;
    // Actual attached subnet only, even when global Internet Access is On.
    return session->mask&&remote&&((remote&session->mask)==(session->ip&session->mask));
}
bool alive(){return active.load(std::memory_order_acquire)&&!request_stop.load();}
bool digest_password(const uint8_t* salt,const char* password,uint8_t* out){
    mbedtls_sha256_context ctx;mbedtls_sha256_init(&ctx);
    bool ok=!mbedtls_sha256_starts_ret(&ctx,0)&&!mbedtls_sha256_update_ret(&ctx,salt,16)&&
       !mbedtls_sha256_update_ret(&ctx,reinterpret_cast<const uint8_t*>(password),strlen(password))&&!mbedtls_sha256_finish_ret(&ctx,out);
    mbedtls_sha256_free(&ctx);return ok;
}
bool load_credentials(){
    auto* record=static_cast<vault::Record*>(tw_memory::allocate(MemoryOwner::Panel,sizeof(vault::Record)));
    if(!record)return false;
    new(record)vault::Record;
    bool ok=vault::get(ToolId::Panel,vault_requirements::panel_reference,*record)==vault::Result::Ok&&vault_requirements::panel(*record);
    if(ok){strcpy(session->username,record->user);esp_fill_random(session->salt,sizeof(session->salt));ok=digest_password(session->salt,record->secret,session->password_hash);}
    encryption::clear(record,sizeof(*record));tw_memory::release(MemoryOwner::Panel,record,sizeof(*record));return ok;
}
bool rate_blocked(){return blocked_until&&int32_t(millis()-blocked_until)<0;}
void failed_auth(){if(++failures>=5){blocked_until=millis()+30000;failures=0;}}
esp_err_t login(httpd_req_t* r){
    if(!alive()||!local_peer(r))return error(r,403,"Local Panel only");
    if(rate_blocked())return error(r,429,"Wait 30 seconds before retrying");
    const bool pair=!strcmp(r->uri,"/api/pair");
    if(pair&&r->content_len!=64)return error(r,400,"Invalid QR ticket");
    char body[590]{};
    if(!r->content_len||r->content_len>=sizeof(body))return error(r,400,"Invalid login");
    size_t offset=0;const auto start=millis();
    while(offset<r->content_len){int n=millis()-start>6000?-1:httpd_req_recv(r,body+offset,r->content_len-offset);
        if(n<=0){encryption::clear(body,sizeof(body));return ESP_FAIL;}offset+=size_t(n);}
    bool ok=false;uint8_t hash[32]{};
    if(pair){
        const uint32_t now=millis();
        if(alive()&&!pin_lock_active()&&session->timer.idle(now)&&session->timer.remaining(now)){
            PairGuard guard;
            ok=pairing.consume(body,offset,now);
        }
    }else if(strlen(body)==offset){
        char* password=strchr(body,'\n');char* code=password?strchr(password+1,'\n'):nullptr;
        if(password&&code){*password++=0;*code++=0;
            if(strlen(body)<=64&&strlen(password)<=512&&strlen(code)==6&&digest_password(session->salt,password,hash)){
                uint8_t diff=0;for(size_t i=0;i<32;++i)diff|=hash[i]^session->password_hash[i];
                for(size_t i=0;i<6;++i)diff|=uint8_t(code[i]^session->token[i]);
                ok=!diff&&!strcmp(body,session->username);
            }
        }
    }
    encryption::clear(hash,sizeof(hash));encryption::clear(body,sizeof(body));
    if(!ok){failed_auth();return error(r,401,pair?"QR expired or already used. Request a new code on the watch.":"Invalid username, password or pairing code");}
    if(pin_lock_active())return error(r,403,"Unlock watch to sign in");
    if(!session->timer.activity(millis()))return error(r,423,"Resume Panel on the watch");
    if(!alive())return error(r,403,"Panel stopped");
    if(!pair)webpanel_pair_revoke();
    failures=0;session->authenticated=true;
    return send(r,200,"text/plain",session->bearer,32);
}
bool authorized(httpd_req_t* r){
    if(!alive()||!local_peer(r)||!session->authenticated||rate_blocked())return false;
    char token[33]{};bool present=httpd_req_get_hdr_value_str(r,"X-Panel-Token",token,sizeof(token))==ESP_OK;
    uint8_t diff=0;for(size_t i=0;i<32;++i)diff|=uint8_t(token[i]^session->bearer[i]);encryption::clear(token,sizeof(token));
    if(!present||diff){failed_auth();return false;}
    failures=0;return session->timer.remaining(millis())!=0;
}
esp_err_t root(httpd_req_t* r){if(!alive()||!local_peer(r))return error(r,403,"Local Panel only");return send(r,200,"text/html; charset=utf-8",PANEL_PAGE,sizeof(PANEL_PAGE)-1);}
esp_err_t api(httpd_req_t* r){
    if(!authorized(r))return error(r,401,"Invalid session or temporarily blocked");
    // A passive browser check must never refresh the idle deadline.
    if(r->method==HTTP_GET&&!strcmp(r->uri,"/api/session/check")){
        char buf[112];
        snprintf(buf,sizeof(buf),"{\"session_ms\":%lu,\"idle_ms\":%lu}",
            (unsigned long)webpanel_session_remaining_ms(),(unsigned long)webpanel_idle_remaining_ms());
        return send(r,200,"application/json",buf,strlen(buf));
    }
    if(!webpanel_record_activity())return error(r,423,"Resume Panel on the watch");
    if(tw_memory::largest_internal()<4096||heap_caps_get_free_size(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT)<12*1024)return error(r,503,"Panel paused: low internal memory");
    const bool bulk=r->method==HTTP_POST&&!strcmp(r->uri,"/api/data/upload/binary");
    if(r->content_len>(bulk?panel_request_max:max_body)||strlen(r->uri)>=sizeof(request->path)||strchr(r->uri,'?'))return error(r,413,"Request too large");
    if(mail.load()!=Idle)return error(r,503,"Panel busy");
    if(r->method==HTTP_GET&&!strcmp(r->uri,"/api/data/upload/status")){auto reply=panel_binary_status();return send(r,reply.status,reply.type,reply.body.data(),reply.body.size());}
    if(bulk){
        char* payload=nullptr;auto* buffer=panel_binary_allocate(r->content_len,&payload);
        if(!buffer)return error(r,503,"PSRAM upload buffer unavailable");
        const uint32_t started=millis();
        size_t off=0;
        while(off<r->content_len&&alive()&&uint32_t(millis()-started)<12000){
            const int n=httpd_req_recv(r,payload+off,r->content_len-off);
            if(n==HTTPD_SOCK_ERR_TIMEOUT)continue;
            if(n<=0)break;
            off+=size_t(n);
        }
        panel_binary_receive(millis()-started,off==r->content_len,
            heap_caps_get_free_size(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT),tw_memory::largest_internal());
        if(off!=r->content_len||!webpanel_session_remaining_ms()){panel_binary_discard(buffer);return ESP_FAIL;}
        if(!alive()){panel_binary_discard(buffer);return ESP_FAIL;}
        auto reply=panel_binary_submit(buffer);return send(r,reply.status,reply.type,reply.body.data(),reply.body.size());
    }
    if(!request->body.empty())encryption::clear(&request->body[0],request->body.size());
    request->post=r->method==HTTP_POST;strcpy(request->path,r->uri);char* receive=nullptr;
    if(bulk){request->binary=panel_binary_allocate(r->content_len,&receive);if(!request->binary)return error(r,503,"PSRAM upload buffer unavailable");}
    else{request->body.resize(r->content_len);if(r->content_len)receive=&request->body[0];}
    const uint32_t recv_start=millis();
    for(size_t offset=0;offset<r->content_len;){int n=millis()-recv_start>6000?-1:httpd_req_recv(r,receive+offset,r->content_len-offset);if(n<=0){if(!request->body.empty())encryption::clear(&request->body[0],request->body.size());panel_binary_discard(request->binary);request->binary=nullptr;std::string().swap(request->body);return ESP_FAIL;}offset+=size_t(n);}
    if(request->post&&!strcmp(r->uri,"/api/stop")&&request->body.empty()){
        auto ret=error(r,200,"Panel stopping");request_stop.store(true);return ret;
    }
    if(!alive())return ESP_FAIL;
    mail.store(Pending,std::memory_order_release);
    const uint32_t start=millis();
    while(mail.load(std::memory_order_acquire)!=Done){
        if(!alive())return ESP_FAIL;
        if(millis()-start>3000){Mail expected=Pending;if(mail.compare_exchange_strong(expected,Idle)){if(!request->body.empty())encryption::clear(&request->body[0],request->body.size());panel_binary_discard(request->binary);request->binary=nullptr;std::string().swap(request->body);return error(r,503,"UI busy, request not executed");}}
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    auto& result=request->reply;
    esp_err_t ret;
    if(result.frame){
        const auto& f=*result.frame;
        char info[64];snprintf(info,sizeof(info),"%u %u %u %u %u %s",f.id,f.width,f.height,f.stride,f.capture_ms,f.packed?"rle565":"raw");
        httpd_resp_set_hdr(r,"X-Panel-Frame",info);
        ret=send(r,result.status,result.type,reinterpret_cast<const char*>(f.pixels),f.bytes);
    }else ret=result.body.size()<=max_reply?send(r,result.status,result.type,result.body.c_str(),result.body.size()):error(r,503,"Response exceeds limit");
    // Close admission after sending, before publishing Idle to the UI.
    if(result.after_reply!=PanelAfterReply::None)request_stop.store(true,std::memory_order_release);
    if(!request->body.empty())encryption::clear(&request->body[0],request->body.size());
    if(!result.body.empty())encryption::clear(&result.body[0],result.body.size());
    panel_binary_discard(request->binary);request->binary=nullptr;std::string().swap(request->body);result=PanelReply{};mail.store(Idle,std::memory_order_release);return ret;
}
void release_ap(){
    if(!ap_lease)return;
    RadioTransition guard;if(!guard)return;
    if(radio_mode(RadioKind::Wifi)!=RadioMode::Off)WiFi.softAPdisconnect(true);
    radio_session_end(RadioSession::Panel);ap_lease=false;
    if(radio_mode(RadioKind::Wifi)==RadioMode::On)wifi_manager_set_powered(true);
}
void teardown(){
    const bool was_active=active.exchange(false,std::memory_order_acq_rel);
    panel_data_close();panel_api_close();
    if(server){httpd_ssl_stop(server);server=nullptr;}
    if(request){panel_binary_discard(request->binary);request->binary=nullptr;if(!request->body.empty())encryption::clear(&request->body[0],request->body.size());if(!request->reply.body.empty())encryption::clear(&request->reply.body[0],request->reply.body.size());}
    if(request){request->~Request();tw_memory::release(MemoryOwner::Panel,request,sizeof(Request));request=nullptr;}mail.store(Idle);after_reply=PanelAfterReply::None;
    if(session){session->~Session();encryption::clear(session,sizeof(Session));tw_memory::release(MemoryOwner::Panel,session,sizeof(Session));session=nullptr;}
    release_ap();request_stop.store(false);
    if(was_active)power_panel_changed();
}
bool fail(const char* reason){teardown();state=reason;return false;}
}
bool webpanel_start_mode(PanelMode selected,PanelAccess permission,uint32_t max_minutes,uint32_t idle_minutes){
    if(active.load())return false;
    if(pin_lock_active()||!pin_settings_configured()||power_shutting_down()||!tool_policy_enabled("Panel")||!radio_mode_allows(RadioKind::Wifi)){state="Unlock / configure PIN and allow WiFi";return false;}
    if(radio_job_busy()||radio_session_active()!=RadioSession::None||wifi_beacon_active()||scan_radio_running()){state="WiFi busy";return false;}
    if((max_minutes!=30&&max_minutes!=60)||(idle_minutes!=5&&idle_minutes!=15))return false;
    session_access=permission;
    mode=selected;
    IPAddress ip;
    if(mode==PanelMode::Lan){if(!wifi_manager_connected()||WiFi.getMode()!=WIFI_STA){state="Connect WiFi first";return false;}ip=WiFi.localIP();}
    else {if(wifi_manager_connected()|| (WiFi.getMode()!=WIFI_OFF&&WiFi.getMode()!=WIFI_STA)){state="Disconnect WiFi first";return false;}ip=panel_ap_ip();}
    if(bluetooth_manager_powered()&&(!smart_link_manager_wifi_yieldable()||
        !smart_link_manager_yield()||bluetooth_manager_powered())){state="WiFi busy";return false;}
    auto* memory=tw_memory::allocate(MemoryOwner::Panel,sizeof(Session));if(!memory){state="Not enough PSRAM";return false;}
    session=new(memory)Session;
    auto* request_memory=tw_memory::allocate(MemoryOwner::Panel,sizeof(Request));
    if(!request_memory)return fail("Not enough PSRAM for Panel request");
    request=new(request_memory)Request;
    if(!load_credentials())return fail("Vault: add panel-auth-login credential, grant Panel");
    if(mode==PanelMode::AccessPoint){
        RadioTransition guard;if(!guard||!radio_session_begin(RadioSession::Panel))return fail("WiFi busy / Bluetooth active");
        ap_lease=true;
        if(!WiFi.mode(WIFI_AP))return fail("AP start failed");
        // Explicit AP gateway and DHCP subnet; AP is isolated from STA.
        ip=panel_ap_ip();
        if(!load_ap_password())return fail("AP password storage failed");
        if(!WiFi.softAPConfig(ip,ip,IPAddress(255,255,255,0)))return fail("AP config failed");
    }
    if(!make_identity(ip))return fail("TLS identity generation failed");
    if(mode==PanelMode::AccessPoint){
        if(!WiFi.softAP(session->ssid,session->password,1,0,1))return fail("AP start failed");
        if(WiFi.softAPIP()!=ip)return fail("AP address mismatch");
    }
    session->ip=ip_number(ip);session->mask=mode==PanelMode::AccessPoint?0xffffff00:ip_number(WiFi.subnetMask());
    if(!session->ip||!session->mask)return fail("No local IP");
    snprintf(session->address,sizeof(session->address),"https://%u.%u.%u.%u",ip[0],ip[1],ip[2],ip[3]);
    if(tw_memory::largest_internal()<20*1024||heap_caps_get_free_size(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT)<56*1024)return fail("Insufficient SRAM for TLS");
    httpd_ssl_config_t cfg=HTTPD_SSL_CONFIG_DEFAULT();
#if ESP_IDF_VERSION_MAJOR >= 5
    cfg.servercert=session->cert;cfg.servercert_len=session->cert_len;
#else
    cfg.cacert_pem=session->cert;cfg.cacert_len=session->cert_len;
#endif
    cfg.prvtkey_pem=session->key;cfg.prvtkey_len=session->key_len;
    // Keep the single TLS socket SRAM budget. Allow a new client to reclaim
    // an idle keep-alive socket (e.g. browser preconnect or reverse proxy pool).
    cfg.httpd.max_open_sockets=1;cfg.httpd.lru_purge_enable=true;cfg.httpd.backlog_conn=2;cfg.httpd.task_priority=1;
    cfg.httpd.recv_wait_timeout=2;cfg.httpd.send_wait_timeout=2;cfg.httpd.uri_match_fn=httpd_uri_match_wildcard;
    if(httpd_ssl_start(&server,&cfg)!=ESP_OK)return fail("HTTPS start failed");
    httpd_uri_t h{};h.uri="/";h.method=HTTP_GET;h.handler=root;
    if(httpd_register_uri_handler(server,&h)!=ESP_OK)return fail("HTTPS route failed");
    h.uri="/api/login";h.method=HTTP_POST;h.handler=login;
    if(httpd_register_uri_handler(server,&h)!=ESP_OK)return fail("HTTPS login route failed");
    h.uri="/api/pair";h.method=HTTP_POST;h.handler=login;
    if(httpd_register_uri_handler(server,&h)!=ESP_OK)return fail("HTTPS QR route failed");
    h.uri="/api/*";h.method=HTTP_GET;h.handler=api;
    if(httpd_register_uri_handler(server,&h)!=ESP_OK)return fail("HTTPS route failed");
    h.method=HTTP_POST;if(httpd_register_uri_handler(server,&h)!=ESP_OK)return fail("HTTPS route failed");
    session->timer.start(millis(),max_minutes,idle_minutes);failures=0;blocked_until=0;request_stop.store(false);active.store(true,std::memory_order_release);
    power_panel_changed();
    state="Ready";return true;
}
void webpanel_pair_revoke(){PairGuard guard;pairing.revoke();}
uint32_t webpanel_pair_remaining_ms(){
    const uint32_t now=millis();
    if(!alive()||pin_lock_active()||!session->timer.idle(now)||!session->timer.remaining(now)){
        webpanel_pair_revoke();return 0;
    }
    PairGuard guard;
    return pairing.remaining(now);
}
bool webpanel_pair_issue(PanelPairUrl& url){
    webpanel_pair_revoke();
    if(!alive()||pin_lock_active()||power_screen_off()||power_shutting_down()||
       !webpanel_session_remaining_ms()||webpanel_is_paused())return false;
    int n=snprintf(url,sizeof(url),"%s/#pair=",webpanel_address());
    if(n<=0||size_t(n)+64>=sizeof(url))return false;
    uint8_t random[32];
    esp_fill_random(random,sizeof(random));
    hex(url+n,random,sizeof(random));
    encryption::clear(random,sizeof(random));
    const uint32_t now=millis();
    PairGuard guard;
    pairing.issue(url+n,now);
    return true;
}
void webpanel_stop(){
    webpanel_pair_revoke();
    // An API operation may indirectly stop Panel. Its reply still belongs to
    // webpanel_tick until dispatch returns; never free the active mailbox here.
    const auto mailbox=mail.load(std::memory_order_acquire);
    if(mailbox==Running||mailbox==Done){request_stop.store(true);return;}
    teardown();state="Stopped";
}
bool webpanel_is_running(){return active.load();}
PanelMode webpanel_mode(){return mode;}
PanelAccess webpanel_access(){return session_access;}
uint32_t webpanel_session_remaining_ms(){return webpanel_is_running()?session->timer.remaining(millis()):0;}
uint32_t webpanel_idle_remaining_ms(){return webpanel_is_running()?session->timer.idle(millis()):0;}
bool webpanel_record_activity(){return alive()&&session->timer.activity(millis());}
bool webpanel_is_paused(){return webpanel_is_running()&&!webpanel_idle_remaining_ms();}
bool webpanel_resume(){
    if(!alive()||pin_lock_active()||power_screen_off()||power_shutting_down()||!session->timer.resume(millis()))return false;
    session->pause_handled=false;CALLISTO_LOG(ToolId::Panel,Info,PanelResumed);state="Ready";return true;
}
bool webpanel_extend_session(bool local){
    return alive()&&(!local||(!pin_lock_active()&&!power_screen_off()))&&session->timer.extend(millis(),local);
}
const char* webpanel_ssid(){return session?session->ssid:"";}
const char* webpanel_password(){return session?session->password:"";}
const char* webpanel_token(){return session?session->token:"";}
const char* webpanel_address(){return session?session->address:"";}
const char* webpanel_fingerprint(){return session?session->fingerprint:"";}
const char* webpanel_status(){return state;}
void webpanel_tick(){
    // Pending mailbox requests still run immediately; idle maintenance need
    // not poll hundreds of times per second on the UI task.
    static uint32_t last_tick=0;
    const uint32_t tick_now=millis();
    if(mail.load(std::memory_order_acquire)!=Pending&&uint32_t(tick_now-last_tick)<20)return;
    last_tick=tick_now;
    panel_data_tick();panel_api_tick();
    if(!active.load()){if(ap_lease)release_ap();return;}
    if(after_reply!=PanelAfterReply::None){
        // The server owns the reply until it publishes Idle after send().
        // No new request can enter because request_stop is already set.
        if(mail.load(std::memory_order_acquire)!=Idle)return;
        auto action=after_reply;after_reply=PanelAfterReply::None;
        webpanel_stop();panel_api_complete_action(action);return;
    }
    const uint32_t now=millis();
    if(pin_lock_active()||power_screen_off()||power_shutting_down())webpanel_pair_revoke();
    if(panel_data_busy())session->timer.activity(now);
    // Report why the listening socket disappeared rather than just "Stopped".
    const char* reason=nullptr;
    if(request_stop.load())reason="Stopped by request";
    else if(!tool_policy_enabled("Panel"))reason="Stopped: Panel disabled";
    else if(!radio_mode_allows(RadioKind::Wifi))reason="Stopped: WiFi disabled";
    else if(!session->timer.remaining(now))reason="Stopped: session expired";
    else if(mode==PanelMode::Lan&&(!wifi_manager_connected()||WiFi.getMode()!=WIFI_STA||ip_number(WiFi.localIP())!=session->ip))reason="Stopped: WiFi/IP changed";
    else if(mode==PanelMode::AccessPoint&&WiFi.getMode()!=WIFI_AP)reason="Stopped: AP disconnected";
    if(reason){webpanel_stop();state=reason;return;}
    if(webpanel_is_paused()&&!session->pause_handled){
        webpanel_pair_revoke();session->pause_handled=true;state="Paused: idle";CALLISTO_LOG(ToolId::Panel,Info,PanelIdle);panel_api_pause();
    }
    Mail expected=Pending;if(mail.compare_exchange_strong(expected,Running)){
        if(tw_memory::largest_internal()<4096||heap_caps_get_free_size(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT)<12*1024){
            request->reply.status=503;request->reply.type="text/plain";request->reply.body="Panel paused: low internal memory";
        }else if(request->binary){auto* buffer=request->binary;request->binary=nullptr;request->reply=panel_binary_submit(buffer);}
        else request->reply=panel_api_dispatch(request->post,request->path,request->body);
        after_reply=request->reply.after_reply;
        mail.store(Done,std::memory_order_release);
    }
}
