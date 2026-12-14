#include "assist_manager.h"
#include "task_policy.h"
#include "memory_manager.h"
#include "tool_policy.h"
#include "radio_manager.h"
#include "mic_rec.h"
#include "storage_manager.h"
#include <Arduino.h>
#include <WiFi.h>
#include <HTTPClient.h>
#include "network_access.h"
#include <SD.h>
#include <esp_heap_caps.h>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <new>

namespace {
constexpr uint32_t REC_CAP_MS=8000;
struct Config {char host[16]{};unsigned port=0;char ssid[40]{},pass[68]{};};
struct AssistData {
    Config config{};
    char upload_path[48]{},transcript[256]{},reply[600]{};
};
// The last result remains available to the caller until the next request,
// but the whole data block is allocated only on first use, in PSRAM.
AssistData* data=nullptr;
AssistState state=AssistState::Idle;
uint32_t token=0,serial=0,s_voice_session=0,s_upl_start=0;
char status[96]{};
const char* admission_error="";
uint8_t* s_wav=nullptr;size_t s_wav_len=0;
std::atomic<bool> s_upl_done{true},s_cancel{false};
bool s_success=false;
void set_status(const char* msg){strlcpy(status,msg,sizeof(status));}
bool cancelled(){return s_cancel||radio_manager_stats().suspended||!radio_mode_allows(RadioKind::Wifi);}
void fail(const char* msg){data->transcript[0]=0;strlcpy(data->reply,msg,sizeof(data->reply));s_success=false;}
static bool load_wav(const char* path);
bool live(){return state==AssistState::Recording||state==AssistState::Saving||state==AssistState::Uploading||state==AssistState::Cancelling;}
bool read_line(File& f,char* out,size_t cap){
    while(f.available()){
        String line=f.readStringUntil('\n');line.trim();
        if(!line.length()||line[0]=='#')continue;
        if(line.length()>=cap)return false;
        line.toCharArray(out,cap);return true;
    }
    return false;
}
// Explicit RFC1918 address only. No DNS, default hotspot, public internet,
// implicit remote address, or redirect. The local server protocol is unchanged.
bool load_config(){
    data->config={};StorageAccess sd;
    if(!sd){admission_error="SD unavailable";return false;}
    File server=SD.open("/assist.txt",FILE_READ);
    char endpoint[40]{};
    if(!server||server.size()>256||!read_line(server,endpoint,sizeof(endpoint))){admission_error="Set /assist.txt (LAN IP:port)";return false;}
    server.close();
    unsigned a,b,c,d,port;char extra;
    if(sscanf(endpoint,"%u.%u.%u.%u:%u%c",&a,&b,&c,&d,&port,&extra)!=5||
       a>255||b>255||c>255||d>255||port==0||port>65535||
       !(a==10||(a==172&&b>=16&&b<=31)||(a==192&&b==168))){
        admission_error="Use private IPv4:port in /assist.txt";return false;
    }
    snprintf(data->config.host,sizeof(data->config.host),"%u.%u.%u.%u",a,b,c,d);data->config.port=port;
    File network=SD.open("/wifi2.txt",FILE_READ);
    if(!network||network.size()>512||!read_line(network,data->config.ssid,sizeof(data->config.ssid))){
        admission_error="Set /wifi2.txt (SSID and password)";return false;
    }
    while(network.available()){
        String line=network.readStringUntil('\n');line.trim();
        if(!line.length()||line[0]=='#')continue;
        if(line.length()>=sizeof(data->config.pass)){admission_error="WiFi password too long";return false;}
        line.toCharArray(data->config.pass,sizeof(data->config.pass));break;
    }
    network.close();return true;
}
static void run_upload()
{
    if(cancelled()){fail("Upload cancelled");return;}
    if(!load_wav(data->upload_path)){fail("Audio read error");return;}
    const char* ssid=data->config.ssid;const char* pass=data->config.pass;
    if(cancelled()){fail("Upload cancelled");return;}
    if(!WiFi.mode(WIFI_STA)){fail("WiFi unavailable");return;}
    if(WiFi.status()!=WL_CONNECTED || !(WiFi.SSID()==String(ssid))){
        WiFi.disconnect();
        WiFi.begin(ssid,pass[0]?pass:nullptr);
    }
    for(int i=0;i<250 && WiFi.status()!=WL_CONNECTED && !cancelled();++i){
        if(i==100)WiFi.begin(ssid,pass[0]?pass:nullptr);
        vTaskDelay(pdMS_TO_TICKS(100));
    }
    if(cancelled()){fail("Upload cancelled");return;}
    if(WiFi.status()!=WL_CONNECTED){fail("WiFi not connected. Try again.");return;}
    // Associato != pronto: dopo il cold-start il DHCP puo' non aver ancora dato
    // l'IP. Se si fa la POST con localIP == 0.0.0.0 l'HTTP torna -1 e NON mette
    // nulla sul filo (nessun source address). Aspetta un lease valido (~12s).
    for (int i = 0; i < 120 && WiFi.localIP()[0] == 0 && !cancelled(); i++) {
        vTaskDelay(pdMS_TO_TICKS(100));
    }
    if(cancelled()){fail("Upload cancelled");return;}
    if(WiFi.localIP()[0]==0){fail("No IP address (DHCP). Try again.");return;}
    // Il power-save del WiFi (modem-sleep, attivo di default) fa cadere i primi
    // pacchetti dopo una riconnessione: il SYN del POST parte ma non viene mai
    // trasmesso e l'HTTP torna -1 dopo il connectTimeout. Va DISATTIVATO.
#ifdef TWATCH_HARDWARE_PM
    // Arduino retains this preference across WIFI_OFF and later STA starts.
    struct RestoreModemSleep {
        wifi_ps_type_t previous=WiFi.getSleep();
        ~RestoreModemSleep(){WiFi.setSleep(previous);}
    } restore_modem_sleep;
#endif
    WiFi.setSleep(false);
    vTaskDelay(pdMS_TO_TICKS(800));    // margine per l'ARP del gateway


    const char* host=data->config.host;
    if(!network_access_host("Assist",host,"HTTP")){fail("HTTP requires a local numeric IP");return;}

    // Sonda TCP grezza verso il servizio: apre e chiude una connessione a vuoto.
    // Sveglia il link e conferma la raggiungibilita' prima del POST da 180KB.
    for (int p = 1; p <= 5 && !cancelled(); p++) {
        WiFiClient probe;
        probe.setTimeout(4);
        bool up = probe.connect(host, data->config.port, 4000);
        Serial.printf("[VOICE] sonda %d connect(%s:%d)=%d\n", p, host, data->config.port, up);
        probe.stop();
        if (up) break;
        vTaskDelay(pdMS_TO_TICKS(700));
    }

    if(cancelled()){fail("Upload cancelled");return;}
    char url[96];
    snprintf(url, sizeof(url), "http://%s:%d/api/voice?format=text", host, data->config.port);
    Serial.printf("[VOICE] POST -> %s  (wav %u byte)\n", url, (unsigned)s_wav_len);
    data->transcript[0] = '\0'; data->reply[0] = '\0';

    bool ok = false;
    for (int attempt = 1; attempt <= 1 && !ok && !cancelled(); attempt++) {
        if(!network_access_host("Assist",host,"HTTP")){fail("HTTP requires a local numeric IP");return;}
        WiFiClient cli;
        HTTPClient http;
        http.setConnectTimeout(8000);
        http.setTimeout(60000); // Arduino HTTPClient timeout is uint16_t
        http.setReuse(false);
#ifndef TWATCH_SIMULATOR
        http.setFollowRedirects(HTTPC_DISABLE_FOLLOW_REDIRECTS);
#endif
        if (!http.begin(cli, url)) {
            Serial.printf("[VOICE] tent.%d http.begin FALLITO\n", attempt);
            snprintf(data->reply, sizeof(data->reply),
                     "Cannot reach server %s (attempt %d)", host, attempt);
            vTaskDelay(pdMS_TO_TICKS(1200));
            continue;
        }
        http.addHeader("Content-Type", "application/octet-stream");
        int code = http.POST(s_wav, s_wav_len);
        Serial.printf("[VOICE] tent.%d http.POST -> code=%d\n", attempt, code);
        if (code == 200) {
            if(http.getSize()<0||http.getSize()>4096){fail("Response length unavailable or too large");http.end();return;}
            String body = http.getString();
            int sep = body.indexOf("\n---\n");
            if (sep >= 0) {
                strlcpy(data->transcript, body.substring(0, sep).c_str(), sizeof(data->transcript));
                strlcpy(data->reply, body.substring(sep + 5).c_str(), sizeof(data->reply));
            } else {
                strlcpy(data->reply, body.c_str(), sizeof(data->reply));
            }
            ok = true;s_success=true;
        } else {
            snprintf(data->reply, sizeof(data->reply),
                     "HTTP error %d (attempt %d/1) server %s local %s",
                     code, attempt, host, WiFi.localIP().toString().c_str());
            vTaskDelay(pdMS_TO_TICKS(1200));
        }
        http.end();
    }

    if(cancelled())fail("Upload cancelled");
}
static void upload_task(void*){
    tw_memory::stack_enter(MemoryOwner::Voice,16384);
    // Own both connection setup and HTTP, never LVGL. A stop request is
    // cooperative; no newer upload can overwrite these buffers until done.
    if(!radio_job_begin(RadioJob::Voice))fail("Radio busy - try again");
    else{
        if(WiFi.getMode()!=WIFI_OFF)fail("WiFi changed - try again");
        else{run_upload();WiFi.disconnect(true,false);WiFi.mode(WIFI_OFF);}
        radio_job_end(RadioJob::Voice);
    }
    tw_memory::release(MemoryOwner::Voice,s_wav,s_wav_len);s_wav=nullptr;s_wav_len=0;
    s_upl_done=true;
    tw_memory::stack_leave(MemoryOwner::Voice,16384);vTaskDelete(nullptr);
}

static bool load_wav(const char* path){
    StorageAccess sd_access;
    if(!sd_access || cancelled())return false;
    File f=SD.open(path,FILE_READ);
    if(!f)return false;
    size_t sz=f.size();
    if(sz<45 || sz>2*1024*1024){f.close();return false;}
    auto* buf=static_cast<uint8_t*>(tw_memory::allocate(MemoryOwner::Voice,sz));
    if(!buf){f.close();return false;}
    size_t pos=0;
    while(pos<sz && !cancelled() && storage_stats().media){
        size_t count=sz-pos>4096?4096:sz-pos;
        size_t n=f.read(buf+pos,count);
        if(n!=count)break;
        pos+=n;vTaskDelay(1);
    }
    f.close();
    if(pos!=sz){tw_memory::release(MemoryOwner::Voice,buf,sz);return false;}
    s_wav=buf;s_wav_len=sz;return true;
}


}
uint32_t assist_start(){
    admission_error="";
    if(!tool_policy_enabled("Assist")){admission_error="Assist disabled";return 0;}
    if(!radio_mode_allows(RadioKind::Wifi)){admission_error="WiFi mode Off";return 0;}
    if(live()||!s_upl_done||mic_rec_is_recording()){admission_error="Audio busy - try again";return 0;}
    if(WiFi.getMode()!=WIFI_OFF || radio_job_busy()||radio_session_active()!=RadioSession::None||radio_manager_stats().suspended){admission_error="Turn WiFi off before speaking";return 0;}
    if(!data){auto* p=tw_memory::allocate(MemoryOwner::Voice,sizeof(AssistData));if(!p){admission_error="Not enough PSRAM";return 0;}data=new(p) AssistData{};}
    if(!load_config()){memset(data->config.pass,0,sizeof(data->config.pass));return 0;}
    if(!mic_rec_start_voice()){admission_error=mic_rec_status_text();memset(data->config.pass,0,sizeof(data->config.pass));return 0;}
    if(++serial==0)++serial;token=serial;
    s_voice_session=mic_rec_session();s_cancel=false;s_success=false;
    data->transcript[0]=data->reply[0]=0;
    state=AssistState::Recording;set_status("Recording");return token;
}
const char* assist_start_error(){return admission_error;}
bool assist_busy(){return live();}
bool assist_finish(uint32_t t){
    if(!t||t!=token||state!=AssistState::Recording)return false;
    if(mic_rec_session()==s_voice_session)mic_rec_stop();
    state=AssistState::Saving;set_status("Saving...");return true;
}
bool assist_cancel(uint32_t t){
    if(!t||t!=token||!live())return false;
    s_cancel=true;
    if((state==AssistState::Recording||state==AssistState::Saving)&&mic_rec_session()==s_voice_session)mic_rec_stop();
    state=AssistState::Cancelling;set_status("Cancelling...");return true;
}
void assist_cancel_all(){assist_cancel(token);}
bool assist_result(uint32_t t,AssistResult& out){
    if(!t||t!=token)return false;
    out={};out.state=state;
    strlcpy(out.status,status,sizeof(out.status));
    if(state==AssistState::Recording){out.elapsed_ms=mic_rec_elapsed_ms();out.level=mic_rec_level();}
    if(state==AssistState::Complete||state==AssistState::Failed){
        strlcpy(out.transcript,data->transcript,sizeof(out.transcript));
        strlcpy(out.response,data->reply,sizeof(out.response));
    }
    return true;
}
void assist_manager_tick(){
    if(state==AssistState::Recording){
        if(mic_rec_session()!=s_voice_session||!mic_rec_is_recording()||mic_rec_elapsed_ms()>=REC_CAP_MS)assist_finish(token);
    }
    if(state==AssistState::Saving&&(mic_rec_session()!=s_voice_session||!mic_rec_is_recording())){
        if(mic_rec_session()!=s_voice_session||!mic_rec_saved()||!mic_rec_copy_path(data->upload_path,sizeof(data->upload_path))){
            fail(mic_rec_session()!=s_voice_session?"Recording changed":mic_rec_status_text());
            state=AssistState::Failed;set_status("Recording failed");memset(data->config.pass,0,sizeof(data->config.pass));return;
        }
        s_upl_done=false;s_upl_start=millis();state=AssistState::Uploading;set_status("Waiting for assistant response...");
        if(watch_tasks::start_background(upload_task,"voice_up",16384,nullptr)!=pdPASS){
            fail("Upload task allocation failed");s_upl_done=true;
        }
    }
    if(state==AssistState::Uploading){
        if(s_upl_done){
            state=s_success?AssistState::Complete:AssistState::Failed;
            set_status(s_success?"Ready":"Request failed");memset(data->config.pass,0,sizeof(data->config.pass));
        }else if(millis()-s_upl_start>100000){assist_cancel(token);set_status("Timeout - waiting for cleanup...");}
    }
    if(state==AssistState::Cancelling&&s_upl_done&&(!mic_rec_is_recording()||mic_rec_session()!=s_voice_session)){
        memset(data->config.pass,0,sizeof(data->config.pass));data->transcript[0]=data->reply[0]=0;
        state=AssistState::Cancelled;set_status("Cancelled");
    }
}
