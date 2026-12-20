#include "map_scope.h"
#include "config_backup.h"
#include "panel_data.h"
#include "diagnostic_log.h"
#include "storage_manager.h"
#include "record_mirror.h"
#include "idwallet.h"
#include "vault_manager.h"
#include "nfc_profiles.h"
#include "secure_storage.h"
#include "wifi_creds.h"
#include "tool_policy.h"
#include "memory_manager.h"
#include "encryption_manager.h"
#include "task_policy.h"
#include "pin_lock_screen.h"
#include "power_manager.h"
#include "webpanel.h"
void clock_screen_show();
#include <Arduino.h>
#include <SD.h>
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <new>
#include <cstring>
#include <vector>

namespace {
// The worker owns response until completion; UI owns it after acquire.
// A session change invalidates queued work and results, with lock revoking only protected work.
enum class Op:uint8_t { Browse, Read, ReadBinary, UploadBegin, UploadChunk, UploadChunk64, UploadBinary, UploadEnd, UploadAbort, UploadPause, UploadResume, UploadRecover, UploadDiscard, UploadProbe, UploadHistory, UploadRecoveryStatus, UploadRecoveryClear, Delete, Mkdir, CreateFile, Move, Copy, DeleteTree, Stat,
    Cards, CardRead, CardSave, CardDelete, CardImport, VaultList, VaultRead, VaultAdd, VaultSecret, VaultUpdate, VaultDelete, VaultGrants, VaultGetGrants, WifiSave, WifiMigrate,
    NfcGroups, NfcList, NfcRead, NfcSave, NfcDelete, NfcExport, NfcImport, NfcImportBytes };
struct Job {Op op;uint32_t epoch,generation,vault_epoch,approved_at,queued_ms,grant_revision;bool approved;size_t body_size;char body[1];};
std::atomic<uint32_t> epoch{1};
std::atomic<bool> done{false};
bool pending=false;
uint32_t submitted_epoch=0,submitted_generation=0,submitted_vault_epoch=0;
uint32_t submitted_grant_revision=0;
bool submitted_vault=false,submitted_protected=false,submitted_nfc=false;
// Only one result job at a time. Polling alone cannot renew its deadline.
std::atomic<uint32_t> verified_bytes{0};
uint32_t last_verified=0;
uint32_t submitted_id=0,next_id=0,submitted_at=0;
constexpr uint32_t job_deadline_ms=120000;
PanelReply result;
enum class Approval:uint8_t { None, Pending, Granted, Denied };
Approval approval=Approval::None;
std::string approval_kind,approval_target;
uint32_t approval_at=0,approval_epoch=0,approval_generation=0,approval_vault_epoch=0;
uint32_t approval_grant_revision=0;
constexpr uint32_t approval_lifetime=120000;
struct Upload {uint32_t epoch=0,generation=0;std::string target;size_t bytes=0;bool overwrite=false,paused=false;size_t total=0;std::string fingerprint;};
Upload upload; // storage worker only
size_t upload_checkpoint=0;
struct TransferStats {
    std::atomic<uint32_t> id{0},receive{0},queue{0},write{0},sync{0},checkpoint{0};
    std::atomic<uint32_t> verify{0},frames{0},interruptions{0},free_min{UINT32_MAX},largest_min{UINT32_MAX};
    void start(){
        receive.store(0);queue.store(0);write.store(0);sync.store(0);checkpoint.store(0);
        verify.store(0);frames.store(0);interruptions.store(0);free_min.store(UINT32_MAX);largest_min.store(UINT32_MAX);
        id.fetch_add(1);
    }
} transfer_stats;

std::atomic<bool> upload_cleanup_requested{false};
std::atomic<uint32_t> upload_reservation{0},upload_activity{0},upload_session{0};
std::atomic<uint32_t> upload_written{0},upload_received{0},upload_started{0};
std::atomic<uint32_t> upload_completed_count{0},upload_failed_count{0},upload_cancelled_count{0},upload_last_size{0},upload_last_ms{0};
void release_upload_reservation(){auto g=upload_reservation.exchange(0);if(g)storage_upload_release(g-1);}
void touch_upload(){upload_activity.store(millis());}
constexpr char staging[]="/Panel/.upload.tmp";
constexpr size_t chunk=3072, upload_chunk=4608, binary_chunk=8192, max_upload=UINT32_MAX;
constexpr size_t max_copy=16*1024*1024;
PanelReply response(int code,const char* text){PanelReply r;r.status=code;r.type="text/plain";r.body=text;return r;}
void wipe(std::string& s){if(!s.empty())encryption::clear(&s[0],s.size());std::string().swap(s);}
void erase_result(){wipe(result.body);result=PanelReply{};}
void quote(std::string& out,const std::string& s){out+='"';for(unsigned char c:s){if(c=='"'||c=='\\'){out+='\\';out+=char(c);}else if(c<32){char b[7];snprintf(b,sizeof(b),"\\u%04x",unsigned(c));out+=b;}else out+=char(c);}out+='"';}
void field(std::string& out,const char* name,const std::string& s){out+=',';quote(out,name);out+=':';quote(out,s);}
void num(std::string& out,const char* name,uint64_t v){out+=',';quote(out,name);out+=':';out+=std::to_string(v);}
void json_boolean(std::string& out,const char* name,bool v){out+=',';quote(out,name);out+=v?":true":":false";}
bool live(const Job& j){return j.epoch==epoch.load(std::memory_order_acquire)&&j.generation==storage_stats().media_generation;}
bool nfc_op(Op op){return op>=Op::NfcGroups;}
bool vault_op(Op op){return op>=Op::VaultList&&!nfc_op(op);}
bool vault_live(const Job& j){return live(j)&&vault::state()==vault::State::Unlocked&&vault::session_epoch()==j.vault_epoch;}
bool nfc_live(const Job& j){return vault_live(j)&&j.approved&&j.grant_revision==vault::grant_revision()&&millis()-j.approved_at<approval_lifetime&&tool_policy_enabled("tool:nfc/saved");}
// UI-owner gate; the worker uses only epoch/state and the Vault preflight.
bool nfc_ui_allowed(){return webpanel_is_running()&&!webpanel_is_paused()&&webpanel_access()==PanelAccess::Manage&&
    !pin_lock_active()&&!power_screen_locked()&&!power_screen_off()&&!power_shutting_down()&&
    vault::state()==vault::State::Unlocked&&tool_policy_enabled("tool:nfc/saved");}
int nibble(char c){return c>='0'&&c<='9'?c-'0':c>='a'&&c<='f'?c-'a'+10:c>='A'&&c<='F'?c-'A'+10:-1;}
bool number(const std::string& s,size_t max,size_t& n){n=0;if(s.empty())return false;for(char c:s){if(c<'0'||c>'9'||size_t(c-'0')>max||n>(max-size_t(c-'0'))/10)return false;n=n*10+size_t(c-'0');}return true;}
// Each field is URI-encoded independently. Newline separates fields.
bool fields(const char* input,std::vector<std::string>& out){
    out.emplace_back();
    for(const char* p=input;*p;++p){
        if(*p=='\n'){if(out.size()>=16)return false;out.emplace_back();continue;}
        char c=*p;if(c=='%'){if(!p[1]||!p[2])return false;int a=nibble(p[1]),b=nibble(p[2]);if(a<0||b<0)return false;c=char(a*16+b);p+=2;}
        if(!c)return false;out.back()+=c;
    }return true;
}
struct Fields {std::vector<std::string> v;~Fields(){for(auto& s:v)wipe(s);}};
bool segment(const std::string& s){
    if(s.empty()||s.size()>96||s.front()=='.'||s.front()==' '||s.back()=='.'||s.back()==' ')return false;
    for(unsigned char c:s)if(c<32||c>=127||strchr("<>:\"/\\|?*~",c))return false;
    return true;
}
std::string lower_ascii(std::string p){for(auto& c:p)if(c>='A'&&c<='Z')c=char(c+'a'-'A');return p;}
bool under(const std::string& p,const char* root){size_t n=strlen(root);return p==root||(p.size()>n&&p.compare(0,n,root)==0&&p[n]=='/');}
// Never bypass the per-tool security boundaries by raw SD access. FAT is
// case-insensitive; ambiguous aliases and traversal components are rejected.
bool protected_path(const std::string& p,bool write){
    auto l=lower_ascii(p);
    for(auto root:{"/vault","/vaultbackups","/idwallet","/addondata","/settings","/screenshots","/pwn","/eviltwin","/nfc","/maps/mapsdata/car_location_history"})
        if(under(l,root))return true;
    for(auto root:{"/wifi.txt","/wifi2.txt","/assist.txt","/nfc_before.txt","/nfc_after.txt","/meshtastic/channels.txt"})
        if(l==root||(l.size()>strlen(root)&&l.compare(0,strlen(root),root)==0&&l[strlen(root)]=='.'))return true;
    if(write&&(l=="/meshtastic"||l=="/backups"||l=="/addons"||l=="/panel"))return true;
    return false;
}
bool sensitive_file(const std::string& p){return p=="/Settings/settings.txt";}
bool path_ok(const std::string& p,bool write,bool root_allowed=true){
    if(p.size()>240||p.empty()||p.front()!='/')return false;
    if(p=="/")return root_allowed&&!write;
    if(protected_path(p,write)||p.back()=='/')return false;
    size_t pos=1;
    while(pos<p.size()){auto end=p.find('/',pos);if(end==p.npos)end=p.size();if(!segment(p.substr(pos,end-pos)))return false;pos=end+1;}
    auto l=lower_ascii(p);
    if(under(l,"/backups")&&l!="/backups"&&!config_backup_name_valid(p.c_str()+9))return false;
    return true;
}
std::string joined(const std::string& p,const std::string& name){return p=="/"?p+name:p+"/"+name;}
std::string parent(const std::string& p){auto i=p.rfind('/');return i==0?"/":p.substr(0,i);}
bool exclusive_op(Op op){return op==Op::Delete||op==Op::DeleteTree||op==Op::Move||op==Op::Copy||op==Op::UploadEnd||op==Op::UploadBegin||op==Op::UploadAbort||op==Op::UploadPause||op==Op::UploadResume||op==Op::UploadRecover||op==Op::UploadDiscard||op==Op::UploadProbe||op==Op::UploadRecoveryClear;}
bool approved_file_op(Op op){return op==Op::Stat||op==Op::Read||op==Op::ReadBinary||op==Op::UploadBegin||
    op==Op::UploadChunk||op==Op::UploadChunk64||op==Op::UploadEnd||op==Op::UploadAbort;}
bool approved_file(const Job& j,const std::string& path){
    return j.approved&&sensitive_file(path)&&approved_file_op(j.op)&&millis()-j.approved_at<approval_lifetime;
}
bool directory(const std::string& p){
#ifdef TWATCH_SIMULATOR
    return p=="/"||sim_sd_dirs.count(p)>0;
#else
    auto f=SD.open(p.c_str(),FILE_READ);bool ok=f&&f.isDirectory();f.close();return ok;
#endif
}
std::string basename(const std::string& p){auto pos=p.rfind('/');return pos==p.npos?p:p.substr(pos+1);}
std::string hex(const uint8_t* p,size_t n){const char* chars="0123456789abcdef";std::string s;s.resize(n*2);for(size_t i=0;i<n;++i){s[i*2]=chars[p[i]>>4];s[i*2+1]=chars[p[i]&15];}return s;}
bool base64url(const std::string& text,uint8_t* out,size_t& len){
    len=0;uint32_t bits=0;unsigned count=0;if(text.size()%4==1||text.size()>upload_chunk*4/3)return false;
    for(char c:text){int v=c>='A'&&c<='Z'?c-'A':c>='a'&&c<='z'?c-'a'+26:c>='0'&&c<='9'?c-'0'+52:c=='-'?62:c=='_'?63:-1;if(v<0)return false;
        bits=(bits<<6)|unsigned(v);count+=6;if(count>=8){count-=8;if(len>=upload_chunk)return false;out[len++]=uint8_t(bits>>count);bits&=(1u<<count)-1;}}
    return bits==0;
}
__attribute__((noinline)) PanelReply browse(const std::string& p,size_t page){
    PanelReply r;auto& s=r.body;s="{\"entries\":[";size_t skip=page*32,count=0;bool more=false;
    auto add=[&](const std::string& name,bool dir,uint64_t size){
        if(!segment(name))return true;
        auto full=joined(p,name);bool blocked=!path_ok(full,false);
        if(skip){--skip;return true;}if(count>=32){more=true;return false;}
        if(count++)s+=',';s+="{\"name\":";quote(s,name);json_boolean(s,"directory",dir);json_boolean(s,"protected",blocked);json_boolean(s,"writable",path_ok(full,true,false));num(s,"size",blocked?0:size);s+='}';return true;
    };
    if(p=="/Backups"&&!SD.exists(p.c_str())){s+="]";json_boolean(s,"more",false);s+='}';return r;}
    if(!path_ok(p,false)||!directory(p))return response(403,"Folder not shared or unavailable");
    else{
#ifdef TWATCH_SIMULATOR
        auto prefix=p=="/"?p:p+"/";
        for(auto& d:sim_sd_dirs)if(d.compare(0,prefix.size(),prefix)==0&&d.find('/',prefix.size())==d.npos)if(!add(basename(d),true,0))break;
        if(!more)for(auto& f:sim_sd_files)if(f.first.compare(0,prefix.size(),prefix)==0&&f.first.find('/',prefix.size())==f.first.npos)if(!add(basename(f.first),false,f.second->size()))break;
#else
        auto dir=SD.open(p.c_str(),FILE_READ);
        for(auto f=dir.openNextFile();f;f=dir.openNextFile()){
            bool next=add(basename(f.name()),f.isDirectory(),f.size());f.close();if(!next)break;
        }dir.close();
#endif
    }
    s+=']';json_boolean(s,"more",more);s+='}';return r;
}
bool move_entry(const std::string& from,const std::string& to){
    if(!SD.exists(from.c_str())||SD.exists(to.c_str())||!directory(parent(to))||under(lower_ascii(to),lower_ascii(from).c_str()))return false;
#ifdef TWATCH_SIMULATOR
    if(directory(from)){
        std::vector<std::string> dirs,files;auto prefix=from+"/";
        for(auto& d:sim_sd_dirs)if(d==from||d.compare(0,prefix.size(),prefix)==0)dirs.push_back(d);
        for(auto& f:sim_sd_files)if(f.first.compare(0,prefix.size(),prefix)==0)files.push_back(f.first);
        for(auto& d:dirs){sim_sd_dirs.erase(d);sim_sd_dirs.insert(to+d.substr(from.size()));}
        for(auto& f:files){auto data=sim_sd_files[f];sim_sd_files.erase(f);sim_sd_files[to+f.substr(from.size())]=data;}
        return true;
    }
#endif
    return SD.rename(from.c_str(),to.c_str());
}
// Bounded tree walk: validate every path before deleting or moving a tree.
// Refuse trees with private paths, hidden/ambiguous names or excessive depth.
bool tree_walk(const Job& j,const std::string& path,bool erase,unsigned depth,unsigned& seen){
    if(depth>8||++seen>2048||!live(j)||!path_ok(path,true,false))return false;
    if(!directory(path))return SD.exists(path.c_str())&&(!erase||SD.remove(path.c_str()));
#ifdef TWATCH_SIMULATOR
    std::vector<std::string> children;auto prefix=path+"/";
    for(auto& d:sim_sd_dirs)if(d.compare(0,prefix.size(),prefix)==0&&d.find('/',prefix.size())==d.npos)children.push_back(d);
    for(auto& f:sim_sd_files)if(f.first.compare(0,prefix.size(),prefix)==0&&f.first.find('/',prefix.size())==f.first.npos)children.push_back(f.first);
    for(auto& child:children)if(!tree_walk(j,child,erase,depth+1,seen))return false;
#else
    auto folder=SD.open(path.c_str(),FILE_READ);if(!folder)return false;
    for(auto f=folder.openNextFile();f;f=folder.openNextFile()){
        auto child=joined(path,basename(f.name()));f.close();
        if(!tree_walk(j,child,erase,depth+1,seen)){folder.close();return false;}
    }folder.close();
#endif
    return !erase||(live(j)&&!storage_remove_empty_folder(path.c_str()));
}
bool copy_bytes(const Job& j,const std::string& from,const std::string& dest,size_t& budget,uint8_t* buf){
    auto source=SD.open(from.c_str(),FILE_READ);if(!source||source.size()>budget||SD.exists(dest.c_str()))return false;
    auto out=SD.open(dest.c_str(),FILE_WRITE);if(!out){source.close();return false;}
    bool ok=true;size_t remaining=source.size();budget-=remaining;
    while(ok&&remaining&&live(j)){
        size_t n=std::min(remaining,binary_chunk);ok=source.read(buf,n)==n&&out.write(buf,n)==n;remaining-=n;
#ifndef TWATCH_SIMULATOR
        vTaskDelay(1);
#endif
    }
    out.flush();out.close();source.close();
    return ok&&!remaining&&live(j);
}
bool copy_tree(const Job& j,const std::string& from,const std::string& dest,unsigned depth,unsigned& seen,size_t& budget,uint8_t* buf){
    if(depth>8||++seen>2048||!live(j)||!path_ok(from,true,false)||dest.size()>240)return false;
    if(!directory(from))return copy_bytes(j,from,dest,budget,buf);
    if(SD.exists(dest.c_str())||!SD.mkdir(dest.c_str()))return false;
#ifdef TWATCH_SIMULATOR
    std::vector<std::string> children;auto prefix=from+"/";
    for(auto& d:sim_sd_dirs)if(d.compare(0,prefix.size(),prefix)==0&&d.find('/',prefix.size())==d.npos)children.push_back(d);
    for(auto& f:sim_sd_files)if(f.first.compare(0,prefix.size(),prefix)==0&&f.first.find('/',prefix.size())==f.first.npos)children.push_back(f.first);
    for(auto& child:children)if(!copy_tree(j,child,joined(dest,basename(child)),depth+1,seen,budget,buf))return false;
#else
    auto folder=SD.open(from.c_str(),FILE_READ);if(!folder)return false;
    for(auto f=folder.openNextFile();f;f=folder.openNextFile()){
        auto name=basename(f.name());f.close();
        if(!copy_tree(j,joined(from,name),joined(dest,name),depth+1,seen,budget,buf)){folder.close();return false;}
    }folder.close();
#endif
    return true;
}
PanelReply copy_entry(const Job& j,const std::string& from,const std::string& dest){
    if(!directory(parent(dest))||SD.exists(dest.c_str()))return response(409,"Copy destination exists or invalid");
    const auto tmp=dest+".panelcopy";
    if(!path_ok(tmp,true,false)||SD.exists(tmp.c_str())||under(lower_ascii(tmp),lower_ascii(from).c_str()))return response(409,"Recovery file exists or destination is inside source");
    unsigned seen=0;if(!tree_walk(j,from,false,0,seen))return response(409,"Source contains protected/unsupported entries or exceeds limits");
    seen=0;size_t budget=max_copy;
    auto* buf=static_cast<uint8_t*>(tw_memory::allocate(MemoryOwner::Panel,binary_chunk));
    if(!buf)return response(503,"Not enough PSRAM for copy");
    bool ok=copy_tree(j,from,tmp,0,seen,budget,buf)&&live(j)&&move_entry(tmp,dest);
    // Reuse one buffer for the entire tree; erase data before returning it.
    volatile uint8_t* wipe=buf;for(size_t i=0;i<binary_chunk;++i)wipe[i]=0;
    tw_memory::release(MemoryOwner::Panel,buf,binary_chunk);
    if(!ok){
        // A cancelled job may not touch the card again. Keep any partial
        // staging tree visible for explicit recovery/deletion rather than
        // deleting a path that could have been replaced after media change.
        seen=0;if(live(j)&&SD.exists(tmp.c_str()))tree_walk(j,tmp,true,0,seen);
        return response(409,"Copy failed (16 MiB/tree limit); .panelcopy may remain");
    }
    return response(200,"Copy completed");
}
bool settings_file_valid(File& f,size_t size){
    if(!size||size>4096)return false;
    char line[96]{};size_t used=0;unsigned seen=0;
    constexpr const char* keys[]={"brightness","analog_face","format_12h","show_ampm","show_secs","matrix","show_day","show_date","vibrate",
        "dim_timeout_idx","screenoff_idle_secs","autolock_idle_secs","dim_brightness","motion_wake","screenshot"};
    auto validate=[&](){
        if(used&&line[used-1]=='\r')--used;
        line[used]=0;if(!used)return true;
        char* eq=strchr(line,'=');if(!eq)return false;*eq++=0;
        unsigned k=0;while(k<sizeof(keys)/sizeof(*keys)&&strcmp(line,keys[k]))++k;
        if(k>=sizeof(keys)/sizeof(*keys)||(seen&(1u<<k)))return false;
        size_t n=0;if(!number(eq,3600,n))return false;
        if(k==0||k==12){if(n<1||n>255)return false;}
        else if(k==9){if(n>4)return false;}
        else if(k==10){if(n!=0&&n!=60&&n!=300)return false;}
        else if(k==11){if(n!=0&&n!=300&&n!=3600)return false;}
        else if(n>1)return false;
        seen|=1u<<k;return true;
    };
    for(size_t i=0;i<size;++i){uint8_t b;if(f.read(&b,1)!=1||b==0)return false;
        if(b=='\n'){if(!validate())return false;used=0;}else{if(used>=sizeof(line)-1)return false;line[used++]=char(b);}}
    return (!used||validate())&&seen!=0;
}
__attribute__((noinline)) // Recovery metadata is private and never published as a destination file.
// Exact-size recovery deliberately rejects a torn or uncheckpointed tail.
constexpr char recovery_path[]="/Panel/.upload.meta";
constexpr char recovery_next[]="/Panel/.upload.next";
constexpr char recovery_prev[]="/Panel/.upload.prev";
void clear_recovery(){SD.remove(recovery_path);SD.remove(recovery_next);SD.remove(recovery_prev);}
bool recovery_exists(){return SD.exists(recovery_path)||SD.exists(recovery_prev)||SD.exists(recovery_next);}
bool recoverable(const std::string& path){return path_ok(path,true,false)&&!sensitive_file(path)&&!under(lower_ascii(path),"/backups");}
// A bounded private history. No destination names, secrets, or source fingerprints.
constexpr char transfer_history[]="/Panel/.upload.history";
void record_transfer(const char* outcome,size_t bytes,uint32_t duration){
    if(!directory("/Panel"))return;
    auto old=SD.open(transfer_history,FILE_READ);size_t length=old?old.size():0;old.close();
    // Rotate at 4 KiB; retain one previous segment.
    if(length>=4096){SD.remove("/Panel/.upload.history.prev");if(!SD.rename(transfer_history,"/Panel/.upload.history.prev"))return;}
    auto f=SD.open(transfer_history,FILE_APPEND);if(!f)return;
    std::string line=std::string(outcome)+" "+std::to_string(bytes)+" "+std::to_string(duration)+"\n";
    f.write(reinterpret_cast<const uint8_t*>(line.data()),line.size());f.close();
}
PanelReply read_transfer_history(){
    PanelReply r;r.body="Outcome | bytes | elapsed ms\n";
    for(const char* name:{"/Panel/.upload.history.prev",transfer_history}){
        auto f=SD.open(name,FILE_READ);if(f&&f.size()<=4352){while(f.available()){int ch=f.read();if(ch<0)break;r.body+=char(ch);}}f.close();
    }
    return r;
}
uint32_t crc_update(uint32_t crc,const uint8_t* data,size_t len){
    static constexpr uint32_t table[16]={0,0x1db71064u,0x3b6e20c8u,0x26d930acu,0x76dc4190u,0x6b6b51f4u,0x4db26158u,0x5005713cu,0xedb88320u,0xf00f9344u,0xd6d6a3e8u,0xcb61b38cu,0x9b64c2b0u,0x86d3d2d4u,0xa00ae278u,0xbdbdf21cu};
    for(size_t i=0;i<len;++i){crc^=data[i];crc=(crc>>4)^table[crc&15];crc=(crc>>4)^table[crc&15];}return crc;
}
bool staged_crc(const Job& j,size_t expected,uint32_t& checksum){
    auto f=SD.open(staging,FILE_READ);if(!f||f.size()!=expected){f.close();return false;}
    constexpr size_t verify_block=16384;
    auto* buf=static_cast<uint8_t*>(storage_allocate(verify_block));if(!buf){f.close();return false;}
    uint32_t crc=0xffffffffu;size_t remaining=expected;bool ok=true;
    while(remaining){size_t n=std::min(verify_block,remaining);if(!live(j)||f.read(buf,n)!=n){ok=false;break;}crc=crc_update(crc,buf,n);remaining-=n;
        verified_bytes.store(expected-remaining);
        touch_upload();
#ifndef TWATCH_SIMULATOR
        vTaskDelay(1);
#endif
    }
    free(buf);f.close();checksum=~crc;return ok;
}
bool save_upload_checkpoint(){
    if(!recoverable(upload.target)||upload.fingerprint.empty())return false;
    SD.remove(recovery_next);auto f=SD.open(recovery_next,FILE_WRITE);if(!f)return false;
    std::string record=upload.target+"\n"+std::to_string(upload.bytes)+"\n"+std::to_string(upload.total)+"\n"+upload.fingerprint+"\n"+(upload.overwrite?"1":"0");
    bool ok=f.write(reinterpret_cast<const uint8_t*>(record.data()),record.size())==record.size();f.flush();f.close();if(!ok)return false;
    if(SD.exists(recovery_path)){SD.remove(recovery_prev);if(!SD.rename(recovery_path,recovery_prev))return false;}
    if(!SD.rename(recovery_next,recovery_path))return false;SD.remove(recovery_prev);return true;
}
bool read_upload_checkpoint(const char* source,Upload& u){
    auto f=SD.open(source,FILE_READ);if(!f||f.size()>1024){f.close();return false;}
    std::string record;while(f.available()){int ch=f.read();if(ch<0)break;record+=char(ch);}f.close();
    std::vector<std::string> v;size_t start=0;for(size_t i=0;i<=record.size();++i)if(i==record.size()||record[i]=='\n'){v.push_back(record.substr(start,i-start));start=i+1;}
    if(v.size()!=5||!recoverable(v[0])||!number(v[1],max_upload,u.bytes)||!number(v[2],max_upload,u.total)||u.bytes>u.total||v[3].size()!=64||v[3].find_first_not_of("0123456789abcdef")!=std::string::npos||(v[4]!="0"&&v[4]!="1"))return false;
    u.target=v[0];u.fingerprint=v[3];u.overwrite=v[4]=="1";u.paused=true;return true;
}
bool load_upload_checkpoint(Upload& u){return read_upload_checkpoint(recovery_path,u)||read_upload_checkpoint(recovery_prev,u)||read_upload_checkpoint(recovery_next,u);}
PanelReply transfer(const Job& j,const std::vector<std::string>& a){
    size_t n=0;
    if(j.op==Op::UploadHistory)return read_transfer_history();
    if(j.op==Op::UploadRecoveryStatus&&a.size()==1&&a[0]=="/"){
        Upload saved;bool exists=recovery_exists(),valid=exists&&load_upload_checkpoint(saved);
        auto f=SD.open(staging,FILE_READ);
#ifdef TWATCH_SIMULATOR
        // Mock SD.open returns file handles only. Directories live in a separate set.
        const bool staged=bool(f)&&!directory(staging);
#else
        const bool staged=bool(f)&&!f.isDirectory();
#endif
        const size_t actual=staged?f.size():0;
        f.close();
        PanelReply r;r.body="{\"exists\":";r.body+=exists?"true":"false";
        json_boolean(r.body,"valid",valid);json_boolean(r.body,"active",upload_reservation.load()!=0);
        json_boolean(r.body,"resumable",valid&&staged&&actual>=saved.bytes&&actual<=saved.total);
        num(r.body,"generation",j.generation);
        if(valid){field(r.body,"target",saved.target);num(r.body,"bytes",actual);num(r.body,"total",saved.total);}
        r.body+='}';return r;
    }
    if(j.op==Op::UploadRecoveryClear&&a.size()==3&&a[0]=="/"){
        size_t gen=0;if(!number(a[1],UINT32_MAX,gen)||gen!=j.generation)return response(409,"SD changed; refresh recovery status");
        if(upload_reservation.load()||!upload.target.empty()&&!upload.paused)return response(409,"Upload active");
        Upload saved;bool valid=load_upload_checkpoint(saved);
        if(!recovery_exists())return response(404,"No recovery checkpoint");
        if(valid?a[2]!=("DISCARD "+saved.target):a[2]!="DISCARD INVALID CHECKPOINT")return response(409,"Recovery changed; refresh status");
        if(!live(j))return response(409,"SD changed");
        if(SD.exists(staging)&&!SD.remove(staging))return response(503,"Cannot remove staged upload");
        clear_recovery();if(recovery_exists())return response(503,"Cannot remove recovery metadata");
        upload=Upload{};return response(200,"Recovery discarded");
    }
    if(a.empty()||(!approved_file(j,a[0])&&!path_ok(a[0],j.op!=Op::Read&&j.op!=Op::ReadBinary,false)))return response(403,"Path not shared");
    const auto& path=a[0];
    if(j.op==Op::Stat&&a.size()==1){auto f=SD.open(path.c_str(),FILE_READ);if(!f||directory(path))return response(404,"File unavailable");PanelReply r;r.body=std::to_string(f.size());f.close();return r;}
    if((j.op==Op::Read||j.op==Op::ReadBinary)&&a.size()==2&&number(a[1],UINT32_MAX,n)){
        auto f=SD.open(path.c_str(),FILE_READ);
        if(!f||directory(path)||n>f.size()||!f.seek(n)){f.close();return response(404,"File unavailable");}
        const bool binary=j.op==Op::ReadBinary;
        const size_t cap=binary?binary_chunk:chunk;
        const size_t length=std::min(size_t(f.size()-n),cap);
#ifndef TWATCH_SIMULATOR
        if(length&&tw_memory::largest_internal()<panel_read_memory_needed(length,binary)){f.close();return response(503,"Low internal memory; stop other tools");}
#endif
        if(j.op==Op::ReadBinary){
            // Read straight into the response: no second PSRAM staging
            // allocation or full-block copy. Preserve the bounded reply size.
            PanelReply r;r.type="application/octet-stream";r.body.resize(length);
            size_t actual=length?f.read(reinterpret_cast<uint8_t*>(&r.body[0]),length):0;f.close();
            if(actual!=length||!live(j)){wipe(r.body);return response(503,"Read failed or access changed");}
            return r;
        }
        if(!length){f.close();return live(j)?response(200,""):response(503,"Read failed");}
        auto buf=static_cast<uint8_t*>(storage_allocate(length));if(!buf){f.close();return response(503,"Memory unavailable");}
        size_t actual=f.read(buf,length);f.close();
        PanelReply r;r.type="text/plain";if(actual==length&&live(j)){r.body=hex(buf,actual);}else r=response(503,"Read failed");
        encryption::clear(buf,length);free(buf);return r;
    }
    if(j.op==Op::Mkdir&&a.size()==1)return response(!under(lower_ascii(path),"/backups")&&directory(parent(path))&&!SD.exists(path.c_str())&&SD.mkdir(path.c_str())?200:409,"Create folder");
    if(j.op==Op::CreateFile&&a.size()==1){
        if(under(lower_ascii(path),"/backups")||!directory(parent(path))||SD.exists(path.c_str()))return response(409,"Destination exists or parent missing");
        auto f=SD.open(path.c_str(),FILE_APPEND);bool ok=bool(f);f.close();return response(ok?200:503,"Create empty file");
    }
    if(j.op==Op::Delete&&a.size()==1){
        if(!live(j))return response(409,"SD changed");
        if(directory(path)){
            const char* reason=storage_remove_empty_folder(path.c_str());
            return reason?response(409,reason):response(200,"Empty folder deleted");
        }
        return SD.remove(path.c_str())?response(200,"File deleted"):response(409,"File unavailable or in use");
    }
    if(j.op==Op::DeleteTree&&a.size()==2&&a[1]=="ERASE"){
        unsigned seen=0;if(!tree_walk(j,path,false,0,seen))return response(409,"Tree contains protected/unsupported entries or exceeds limits");
        seen=0;return response(tree_walk(j,path,true,0,seen)?200:409,"Delete tree; may be incomplete if interrupted");
    }
    if((j.op==Op::Move||j.op==Op::Copy)&&a.size()==2&&path_ok(a[1],true,false)){
        if(j.op==Op::Copy){if(under(lower_ascii(a[1]),"/backups"))return response(403,"Use versioned backup upload");return copy_entry(j,path,a[1]);}
        unsigned seen=0;if(!tree_walk(j,path,false,0,seen))return response(409,"Source contains protected/unsupported entries or exceeds limits");
        return response(move_entry(path,a[1])?200:409,"Rename or move");
    }
    if(j.op==Op::UploadDiscard&&a.size()==1&&recoverable(path)){
        if(upload_reservation.load())return response(409,"Upload active");Upload saved;if(!load_upload_checkpoint(saved)||saved.target!=path)return response(404,"No matching recovery checkpoint");
        if(SD.exists(staging)&&!SD.remove(staging))return response(503,"Cannot remove staged upload");clear_recovery();if(recovery_exists())return response(503,"Cannot remove recovery metadata");upload=Upload{};return response(200,"Recovery discarded");
    }
    if(j.op==Op::UploadProbe&&a.size()==3&&recoverable(path)){
        Upload saved;size_t total=0;if(!number(a[1],max_upload,total)||!load_upload_checkpoint(saved)||saved.target!=path||saved.total!=total||saved.fingerprint!=a[2])return response(404,"No matching recovery checkpoint");
        if(upload_reservation.load())return response(409,"Upload active");auto f=SD.open(staging,FILE_READ);bool ok=f&&f.size()>=saved.bytes&&f.size()<=saved.total;size_t actual=f?f.size():0;f.close();if(!ok)return response(409,"Recovery size mismatch");PanelReply r;r.body=std::to_string(actual);return r;
    }
    if(j.op==Op::UploadRecover&&a.size()==5&&recoverable(path)){
        Upload saved;size_t total=0;if(!number(a[1],max_upload,total)||!load_upload_checkpoint(saved)||saved.target!=path||saved.total!=total||saved.fingerprint!=a[2])return response(404,"No matching recovery checkpoint");
        if(upload_reservation.load())return response(409,"Upload active");auto f=SD.open(staging,FILE_READ);bool ok=f&&f.size()>=saved.bytes&&f.size()<=saved.total;size_t actual=f?f.size():0;f.close();if(!ok)return response(409,"Recovery size mismatch");
        // Do not trust a tail beyond the committed checkpoint. Restart from zero if truncation is unavailable.
        size_t claimed=0,crc=0;uint32_t actual_crc=0;if(!number(a[3],max_upload,claimed)||claimed!=actual||!number(a[4],UINT32_MAX,crc)||!staged_crc(j,actual,actual_crc)||actual_crc!=crc)return response(409,"Recovery prefix verification failed");saved.bytes=actual;
        if(!storage_upload_reserve(j.generation))return response(503,"SD reservation unavailable");upload=saved;upload.paused=false;upload.epoch=j.epoch;upload.generation=j.generation;upload_session.store(j.epoch);upload_written.store(upload.bytes);upload_received.store(upload.bytes);upload_started.store(millis());transfer_stats.start();CALLISTO_LOG(ToolId::Panel,Info,PanelRecovered);touch_upload();upload_reservation.store(j.generation+1);PanelReply r;r.body=std::to_string(upload.bytes);return r;
    }
    if(j.op==Op::UploadBegin&&(a.size()==1||(a.size()==2&&a[1]=="overwrite")||a.size()==4)){
        const bool extended=a.size()==4;const bool overwrite=extended?a[1]=="overwrite":a.size()==2;size_t total=0;
        if(extended&&(!recoverable(path)||(a[1]!="overwrite"&&a[1]!="new")||!number(a[2],max_upload,total)||a[3].size()!=64||a[3].find_first_not_of("0123456789abcdef")!=std::string::npos))return response(400,"Invalid recovery identity");
        if(recovery_exists())return response(409,"Recovery checkpoint exists");
        if(sensitive_file(path)&&(a.size()!=2||!SD.exists(path.c_str())))return response(403,"Protected file must already exist");
        if(!directory("/Panel")&&!SD.mkdir("/Panel"))return response(503,"Create shared directory failed");
        if(path.compare(0,9,"/Backups/")==0&&!directory("/Backups")&&!SD.mkdir("/Backups"))return response(503,"Create backup directory failed");
        if((SD.exists(path.c_str())&&(!overwrite||directory(path)))||!directory(parent(path)))return response(409,"Destination exists or parent missing");
        if(!upload.target.empty())return response(409,"Existing upload must be resumed or cancelled");
        upload_checkpoint=0;transfer_stats.start();SD.remove(staging);auto f=SD.open(staging,FILE_WRITE);bool ok=bool(f);f.close();
        if(!ok)return response(503,"Cannot stage file");if(!storage_upload_reserve(j.generation))return response(503,"SD reservation unavailable");upload_session.store(j.epoch);touch_upload();upload_reservation.store(j.generation+1);upload.epoch=j.epoch;upload.generation=j.generation;upload.target=path;upload.bytes=0;upload_written.store(0);upload_received.store(0);upload_started.store(millis());upload.overwrite=overwrite;upload.total=total;upload.fingerprint=extended?a[3]:"";if(extended&&!save_upload_checkpoint()){upload=Upload{};release_upload_reservation();SD.remove(staging);clear_recovery();return response(503,"Cannot save recovery checkpoint");}return response(200,"Upload started");
    }
    if(j.op==Op::UploadAbort&&a.size()==1){
        if(upload.generation!=j.generation||upload.target!=path)return response(409,"No matching upload");
        bool ok=!SD.exists(staging)||SD.remove(staging);if(ok){upload_cancelled_count.fetch_add(1);record_transfer("cancelled",upload.bytes,millis()-upload_started.load());clear_recovery();upload=Upload{};release_upload_reservation();}
        return response(ok?200:409,"Upload staging removed");
    }
    if(upload.epoch!=j.epoch||upload.generation!=j.generation||upload.target!=path)return response(409,"No matching upload");
    if(j.op==Op::UploadPause&&a.size()==1&&!upload.paused&&!sensitive_file(path)&&!under(lower_ascii(path),"/backups")){
        auto f=SD.open(staging,FILE_READ);bool ok=f&&f.size()==upload.bytes;f.close();if(!ok)return response(409,"Pause checkpoint mismatch");
        if(!upload.fingerprint.empty()&&!save_upload_checkpoint())return response(503,"Checkpoint write failed");upload.paused=true;upload_checkpoint=0;release_upload_reservation();PanelReply r;r.body=std::to_string(upload.bytes);return r;
    }
    if(j.op==Op::UploadResume&&a.size()==2&&upload.paused&&number(a[1],max_upload,n)&&n==upload.bytes){
        auto f=SD.open(staging,FILE_READ);bool ok=f&&f.size()==n;f.close();if(!ok||!storage_upload_reserve(j.generation))return response(409,"Resume checkpoint unavailable");
        upload.paused=false;upload_session.store(j.epoch);touch_upload();upload_reservation.store(j.generation+1);PanelReply r;r.body=std::to_string(n);return r;
    }
    if(upload.paused)return response(409,"Upload paused");
    if((j.op==Op::UploadChunk||j.op==Op::UploadChunk64)&&a.size()==3&&number(a[1],max_upload,n)&&n==upload.bytes){
        auto buf=static_cast<uint8_t*>(storage_allocate(upload_chunk));if(!buf)return response(503,"Memory unavailable");
        size_t len=0;bool ok=true;
        if(j.op==Op::UploadChunk64)ok=base64url(a[2],buf,len);
        else if(a[2].size()%2||a[2].size()>chunk*2)ok=false;
        else{len=a[2].size()/2;for(size_t i=0;i<len;++i){int x=nibble(a[2][i*2]),y=nibble(a[2][i*2+1]);if(x<0||y<0){ok=false;break;}buf[i]=uint8_t(x*16+y);}}
        size_t limit=sensitive_file(path)?4096:under(lower_ascii(path),"/backups")?CONFIG_BACKUP_MAX:max_upload;
        if(ok&&len&&n<=limit&&len<=limit-n&&live(j)){auto f=SD.open(staging,FILE_APPEND);ok=f&&f.size()==n&&f.write(buf,len)==len;f.flush();f.close();}
        else ok=false;
        encryption::clear(buf,upload_chunk);free(buf);
        if(!ok)return response(409,"Chunk rejected");upload.bytes+=len;upload_written.store(upload.bytes);upload_received.store(upload.bytes);touch_upload();return response(200,"Chunk saved");
    }
    if(j.op==Op::UploadEnd&&(a.size()==2||a.size()==3)&&number(a[1],max_upload,n)&&n==upload.bytes&&live(j)){
        if(!upload.fingerprint.empty()&&n!=upload.total)return response(409,"Expected upload size mismatch");
        auto staged=SD.open(staging,FILE_READ);bool complete=staged&&staged.size()==n;
        if(complete&&sensitive_file(path))complete=settings_file_valid(staged,n);staged.close();
        if(!complete||!live(j))return response(409,"Staged file size changed");
        if(!upload.fingerprint.empty()){
            const uint32_t started=millis();
            size_t crc=0;uint32_t actual=0;
            if(a.size()!=3||!number(a[2],UINT32_MAX,crc)||!staged_crc(j,n,actual)||actual!=crc)return response(409,"Full staged file checksum mismatch");
            transfer_stats.verify.store(millis()-started);
        }
        if(!live(j))return response(409,"Upload session or media changed");
        auto backup=sensitive_file(path)?std::string("/Settings/settings.restore.bak"):path+".panelbak";
        bool had=SD.exists(path.c_str());
        if(had&&(!upload.overwrite||(!approved_file(j,path)&&!path_ok(backup,true,false))||directory(path)||SD.exists(backup.c_str())||under(lower_ascii(path),"/backups")))return response(409,"Overwrite not permitted or recovery file already exists");
        if(had&&!SD.rename(path.c_str(),backup.c_str()))return response(409,"Cannot preserve original");
        bool ok=SD.rename(staging,path.c_str());
        if(!ok&&had&&!SD.rename(backup.c_str(),path.c_str()))return response(409,"Publish failed; original retained as .panelbak");
        if(ok){upload_last_size.store(n);upload_last_ms.store(millis()-upload_started.load());upload_completed_count.fetch_add(1);record_transfer("completed",n,millis()-upload_started.load());clear_recovery();upload=Upload{};release_upload_reservation();if(had&&!SD.remove(backup.c_str()))return response(200,"Uploaded; original retained as .panelbak");}
        return response(ok?200:409,"Publish upload");
    }
    return response(400,"Invalid file operation");
}
__attribute__((noinline)) PanelReply cards(const Job& j,const std::vector<std::string>& a){
    if(j.op==Op::Cards&&a.size()==1){
        size_t page=0;if(!number(a[0],3,page))return response(400,"Invalid page");
        std::vector<idwallet::Entry> all;if(!idwallet::list(all))return response(503,"IDWallet unavailable");
        PanelReply r;auto& s=r.body;s="{\"entries\":[";size_t count=0;
        for(size_t i=page*24;i<all.size()&&i<(page+1)*24;++i){auto& e=all[i];if(count++)s+=',';s+="{\"id\":";quote(s,e.id);field(s,"name",e.sensitive?"Sensitive card":e.name);json_boolean(s,"sensitive",e.sensitive);json_boolean(s,"favorite",e.favorite);s+='}';}
        s+=']';json_boolean(s,"more",all.size()>(page+1)*24);s+='}';return r;
    }
    if(j.op==Op::CardImport&&a.size()==1&&a[0].compare(0,7,"/Panel/")==0&&path_ok(a[0],true,false)){
        auto cancelled=[](void* data){return !live(*static_cast<const Job*>(data));};
        auto imported=idwallet::import_catima(a[0].c_str(),cancelled,const_cast<Job*>(&j));
        if(!imported.ok)return response(409,"Import incomplete; check card list");
        PanelReply r;r.body="{\"added\":"+std::to_string(imported.added)+",\"skipped\":"+std::to_string(imported.skipped)+",\"images_skipped\":"+std::to_string(imported.images_skipped)+"}";return r;
    }
    idwallet::Entry entry;entry.id=a[0];
    if(j.op==Op::CardRead&&a.size()==1){idwallet::Card c;if(!idwallet::read(entry,c,j.approved&&millis()-j.approved_at<approval_lifetime))return response(403,"Card unavailable or sensitive");
        PanelReply r;auto& s=r.body;s="{\"id\":";quote(s,c.entry.id);field(s,"name",c.entry.name);field(s,"category",c.category);field(s,"number",c.number);field(s,"barcode",c.barcode);field(s,"type",c.type);field(s,"note",c.note);field(s,"expiry",c.expiry);field(s,"encoding",c.encoding);num(s,"color",c.entry.color);json_boolean(s,"favorite",c.entry.favorite);json_boolean(s,"sensitive",c.entry.sensitive);s+='}';return r;
    }
    if(j.op==Op::CardDelete&&a.size()==1)return response(live(j)&&idwallet::remove(entry,false)?200:403,"Delete non-sensitive card");
    if(j.op==Op::CardSave&&a.size()==12){
        idwallet::Card c;c.entry.id=a[0];c.entry.name=a[1];c.category=a[2];c.number=a[3];c.barcode=a[4];c.type=a[5];c.note=a[6];c.expiry=a[7];c.encoding=a[8];size_t color=0;
        if(!number(a[9],0xffffff,color)||(a[10]!="0"&&a[10]!="1")||(a[11]!="0"&&a[11]!="1"))return response(400,"Invalid card");
        c.entry.color=color;c.entry.favorite=a[10]=="1";c.entry.sensitive=a[11]=="1";
        if(!live(j)||!idwallet::save(c,j.approved&&millis()-j.approved_at<approval_lifetime))return response(403,"Card save failed or requires watch PIN");
        return response(200,c.entry.id.c_str());
    }
    return response(400,"Invalid IDWallet operation");
}
template<size_t N> bool copy(char (&out)[N],const std::string& s){if(s.size()>=N)return false;memcpy(out,s.c_str(),s.size()+1);return true;}
__attribute__((noinline)) PanelReply nfc_data(const Job& j,const std::vector<std::string>& a){
    if(!nfc_live(j)||!secure_storage::nfc_panel_access())return response(403,"NFC requires watch approval, unlocked Vault and Panel key grant if protected");
    namespace lib=nfc_library;
    auto valid=[](const std::string& s){return lib::valid_name(s.c_str());};
    if(j.op==Op::NfcGroups||j.op==Op::NfcList){
        lib::Page page;size_t n=0;bool ok=false;
        if(j.op==Op::NfcGroups&&a.size()==1&&number(a[0],1024,n))ok=lib::groups(n,page);
        else if(j.op==Op::NfcList&&a.size()==3&&valid(a[0])&&number(a[1],1024,n)&&a[2].size()<=24)ok=lib::list(a[0].c_str(),n,a[2].c_str(),page);
        else return response(400,"Invalid NFC page");
        if(!ok)return response(409,"Library unavailable");
        PanelReply r;r.body="{\"names\":[";for(unsigned i=0;i<page.count;++i){if(i)r.body+=',';quote(r.body,page.names[i]);}r.body+=']';json_boolean(r.body,"more",page.more);r.body+='}';return r;
    }
    struct Draft {NfcProfile p;~Draft(){encryption::clear(&p,sizeof(p));}} draft;
    auto& p=draft.p;
    auto profile_reply=[&](){PanelReply r;r.body="{\"name\":";quote(r.body,p.name);field(r.body,"kind",p.kind==NfcPayloadKind::Text?"text":"uri");field(r.body,"content",p.payload);r.body+='}';return r;};
    if(j.op==Op::NfcImport){
        if(a.size()!=3||!valid(a[0])||(a[1]!="ndef"&&a[1]!="nfc")||(a[2]!="0"&&a[2]!="1"))return response(400,"Invalid import");
        bool ok=a[1]=="nfc"?lib::import_native(a[0].c_str(),p,a[2]=="1"):lib::import_ndef(a[0].c_str(),p,a[2]=="1");
        return ok?profile_reply():response(409,"Import unavailable or unsupported");
    }
    if(j.op==Op::NfcImportBytes){
        if(a.size()!=3||!valid(a[0])||(a[1]!="ndef"&&a[1]!="nfc")||a[2].empty()||a[2].size()>1024||a[2].size()%2)return response(400,"Invalid import bytes");
        uint8_t bytes[512]{};bool valid_hex=true;size_t n=a[2].size()/2;
        for(size_t i=0;i<n;++i){int hi=nibble(a[2][2*i]),lo=nibble(a[2][2*i+1]);if(hi<0||lo<0){valid_hex=false;break;}bytes[i]=uint8_t(hi*16+lo);}
        bool ok=valid_hex&&lib::decode_import(a[0].c_str(),bytes,n,a[1]=="nfc",p);encryption::clear(bytes,sizeof(bytes));
        return ok?profile_reply():response(400,"Invalid or unsupported NFC file");
    }
    if(a.size()<2||!valid(a[0])||!valid(a[1]))return response(400,"Invalid group or name");
    if(j.op==Op::NfcSave){
        if(a.size()!=5||(a[2]!="text"&&a[2]!="uri")||(a[4]!="0"&&a[4]!="1")||!copy(p.name,a[1])||!copy(p.payload,a[3]))return response(400,"Invalid NFC profile");
        p.kind=a[2]=="text"?NfcPayloadKind::Text:NfcPayloadKind::Uri;
        if(!nfc_profile_valid(p))return response(400,"Unsupported NFC profile");
        return response(nfc_live(j)&&lib::save(a[0].c_str(),p,a[4]=="1")?200:409,"Profile save result");
    }
    if(j.op==Op::NfcDelete&&a.size()==2)return response(nfc_live(j)&&lib::remove(a[0].c_str(),a[1].c_str())?200:409,"Profile delete result");
    if(j.op==Op::NfcRead&&a.size()==2)return lib::load(a[0].c_str(),a[1].c_str(),p)?profile_reply():response(409,"Profile unavailable");
    if(j.op==Op::NfcExport&&a.size()==3&&(a[2]=="ndef"||a[2]=="nfc")){
        bool ok=lib::load(a[0].c_str(),a[1].c_str(),p)&&nfc_live(j)&&(a[2]=="ndef"?lib::export_ndef(p):lib::export_native(p));
        return response(ok?200:409,"Export to watch SD result");
    }
    return response(400,"Invalid NFC operation");
}
__attribute__((noinline)) PanelReply vault_data(const Job& j,const std::vector<std::string>& a){
    if(!vault_live(j))return response(403,"Unlock Vault on watch");
    if(j.op==Op::WifiMigrate){if(!tool_policy_enabled("WiFi")||a.size()!=1||!a[0].empty())return response(400,"Invalid migration");return response(wifi_creds_migrate_to_vault()?200:409,"WiFi credential migration");}
    if(j.op==Op::WifiSave){if(!tool_policy_enabled("WiFi"))return response(403,"WiFi tool disabled");
        if(a.size()!=2||a[0].empty()||a[0].size()>32||a[1].size()>63)return response(400,"Invalid WiFi credential");
        auto rc=vault::wifi_save(a[0].c_str(),a[1].c_str());return response(rc==vault::Result::Ok?200:409,vault::text(rc));
    }
    if(j.op==Op::VaultList){
        size_t page=0;if(a.size()!=1||!number(a[0],2,page))return response(400,"Invalid Vault page");
        size_t bytes=sizeof(vault::Entry)*vault::max_records;
        auto* entries=static_cast<vault::Entry*>(tw_memory::allocate(MemoryOwner::Panel,bytes));if(!entries)return response(503,"Memory unavailable");
        size_t count=0;auto rc=vault::list(entries,vault::max_records,count);PanelReply r;
        if(rc==vault::Result::Ok&&vault_live(j)){r.body="[";for(size_t i=page*8;i<count&&i<(page+1)*8;++i){auto& e=entries[i];if(i>page*8)r.body+=',';r.body+="{\"id\":";quote(r.body,e.id);field(r.body,"title",e.title);field(r.body,"kind",vault::kind_text(e.kind));field(r.body,"reference",e.reference);r.body+='}';}r.body+=']';}
        else r=response(403,vault::text(rc));
        encryption::clear(entries,bytes);tw_memory::release(MemoryOwner::Panel,entries,bytes);return r;
    }
    if(j.op==Op::VaultRead&&a.size()==1){
        if(!j.approved||millis()-j.approved_at>=approval_lifetime)return response(403,"Physical PIN approval required");
        auto* record=static_cast<vault::Record*>(tw_memory::allocate(MemoryOwner::Panel,sizeof(vault::Record)));if(!record)return response(503,"Memory unavailable");
        new(record)vault::Record;auto rc=vault::read_user(a[0].c_str(),*record);
        PanelReply r;
        if(rc==vault::Result::Ok&&vault_live(j)&&record->kind!=vault::Kind::File&&record->kind!=vault::Kind::Key){
            r.body="{\"title\":";quote(r.body,record->title);field(r.body,"user",record->user);field(r.body,"secret",record->secret);field(r.body,"detail",record->detail);r.body+='}';
        }else r=response(403,"Record unavailable or protected key/file");
        encryption::clear(record,sizeof(*record));tw_memory::release(MemoryOwner::Panel,record,sizeof(*record));return r;
    }
    if(j.op==Op::VaultGetGrants&&a.size()==1){
        vault::Grants g;auto rc=vault::get_grants(a[0].c_str(),g);if(rc!=vault::Result::Ok)return response(409,vault::text(rc));
        PanelReply r;r.body="[";bool first=true;for(auto& ref:g.refs)if(ref[0]){if(!first)r.body+=',';first=false;quote(r.body,ref);}r.body+=']';return r;
    }
    if((j.op==Op::VaultSecret||j.op==Op::VaultUpdate||j.op==Op::VaultDelete||j.op==Op::VaultGrants)&&(!j.approved||millis()-j.approved_at>=approval_lifetime))return response(403,"Physical PIN approval required");
    vault::Result rc=vault::Result::Invalid;
    if(j.op==Op::VaultDelete&&a.size()==1)rc=vault::remove(a[0].c_str());
    if(j.op==Op::VaultGrants&&a.size()>=1&&a.size()<=vault::max_grants+1){
        vault::Grants grants;for(size_t i=1;i<a.size();++i)if(!copy(grants.refs[i-1],a[i]))return response(400,"Invalid grant");
        rc=vault::set_grants(a[0].c_str(),grants);
    }
    if((j.op==Op::VaultAdd&&a.size()==6)||(j.op==Op::VaultSecret&&a.size()==2)||(j.op==Op::VaultUpdate&&a.size()==5)){
        auto* record=static_cast<vault::Record*>(tw_memory::allocate(MemoryOwner::Panel,sizeof(vault::Record)));if(!record)return response(503,"Memory unavailable");
        new(record)vault::Record;
        if(j.op==Op::VaultAdd){size_t k=0;char id[vault::id_size]{};
            if(number(a[0],unsigned(vault::Kind::Key),k)&&k!=unsigned(vault::Kind::File)&&copy(record->title,a[1])&&copy(record->user,a[2])&&copy(record->secret,a[3])&&copy(record->detail,a[5])&&vault_live(j)){
                record->kind=vault::Kind(k);vault::Grants g;rc=vault::add(*record,g,id,a[4].empty()?nullptr:a[4].c_str());
            }
        }else{rc=vault::read_user(a[0].c_str(),*record);if(rc==vault::Result::Ok){if(record->kind==vault::Kind::File||record->kind==vault::Kind::Key)rc=vault::Result::Invalid;else if(j.op==Op::VaultUpdate&&(!copy(record->title,a[1])||!copy(record->user,a[2])||!copy(record->secret,a[3])||!copy(record->detail,a[4])))rc=vault::Result::Invalid;else if(j.op==Op::VaultSecret&&!copy(record->secret,a[1]))rc=vault::Result::Invalid;else if(vault_live(j))rc=vault::update(a[0].c_str(),*record);else rc=vault::Result::Locked;}}
        encryption::clear(record,sizeof(*record));tw_memory::release(MemoryOwner::Panel,record,sizeof(*record));
    }
    return response(rc==vault::Result::Ok?200:409,vault::text(rc));
}
std::atomic<unsigned> binary_inflight{0};
// Only immutable, non-sensitive reason strings cross from the SD worker to HTTPS.
std::atomic<const char*> binary_error{nullptr};
std::atomic<bool> binary_failed{false},binary_allowed{false};
uint32_t upload_crc32(const uint8_t* data,size_t len){
    return ~crc_update(0xffffffffu,data,len);
}
bool binary_write(const Job& j,PanelReply& reply){
        auto reject=[&](int status,const char* reason){
            CALLISTO_LOG(ToolId::Panel,Error,PanelWriteFailed);
            binary_error.store(reason);
            reply=response(status,reason);
            return true;
        };
        // Binary frame: URI-encoded destination, decimal offset, then raw bytes.
        const char* end=j.body+j.body_size;const char* first=static_cast<const char*>(memchr(j.body,'\n',j.body_size));
        const char* second=first?static_cast<const char*>(memchr(first+1,'\n',end-first-1)):nullptr;
        Fields header;size_t offset=0;
        if(!second||second-j.body>768||memchr(j.body,0,second-j.body)) return reject(400,"Invalid binary header");
        std::string prefix(j.body,second-j.body);auto sep=prefix.find('|',first-j.body+1);if(sep!=std::string::npos){
            prefix[sep]='\n';
            const auto identity=prefix.find('|',sep+1);
            if(identity!=std::string::npos){
                size_t id=0;
                if(!number(prefix.substr(identity+1),UINT32_MAX,id)||id!=transfer_stats.id.load())return reject(409,"Upload identity changed");
                prefix.resize(identity);
            }
        }
        if(!fields(prefix.c_str(),header.v)||(header.v.size()!=2&&header.v.size()!=3)||!number(header.v[1],max_upload,offset)||!path_ok(header.v[0],true,false)||under(lower_ascii(header.v[0]),"/backups")) return reject(403,"Invalid binary destination");
        size_t len=end-second-1;
        size_t expected_crc=0;if(header.v.size()==3&&(!number(header.v[2],UINT32_MAX,expected_crc)||upload_crc32(reinterpret_cast<const uint8_t*>(second+1),len)!=expected_crc)) return reject(409,"Binary checksum mismatch");
        if(!upload.fingerprint.empty()&&header.v.size()!=3) return reject(400,"Binary checksum required");
        if(upload.epoch!=j.epoch||upload.generation!=j.generation||upload.target!=header.v[0]||offset!=upload.bytes||!len||len>panel_frame_max||len>max_upload-offset||(!upload.fingerprint.empty()&&(offset>upload.total||len>upload.total-offset))) return reject(409,"Binary upload offset or session mismatch");
        StorageAccess access;if(!access) return reject(503,"SD unavailable");
        // Never use stat on an open buffered append handle as the next frame's offset.
        // Close and verify the staged size before advancing the confirmed byte count.
        const uint32_t write_start=millis();
        auto f=SD.open(staging,FILE_APPEND);
        if(!f)return reject(503,"Cannot open staged upload");
        if(f.size()!=offset){f.close();return reject(409,"Staged size differs from frame offset");}
        size_t written=0;
        while(written<len){
            if(!live(j)||!binary_allowed.load()){f.close();return reject(409,"Upload session or media changed");}
            const size_t batch=(len-written>16384)?16384:len-written;
            const auto n=f.write(reinterpret_cast<const uint8_t*>(second+1)+written,batch);
            if(n!=batch){f.close();return reject(503,"Short SD write");}
            written+=n;
        }
        const uint32_t sync_start=millis(),write_ms=sync_start-write_start;
        transfer_stats.write.fetch_add(write_ms);
        CALLISTO_LOG(ToolId::Panel,Debug,PanelWrite,write_ms);
        f.flush();
        f.close();
        if(!live(j)||!binary_allowed.load())return reject(409,"Upload session or media changed");
        auto check=SD.open(staging,FILE_READ);
        if(!check)return reject(503,"Cannot reopen staged upload");
        const size_t committed=check.size();
        check.close();
        if(committed!=offset+len)return reject(503,"Staged size mismatch after close");
        const uint32_t sync_ms=millis()-sync_start;
        transfer_stats.sync.fetch_add(sync_ms);
        CALLISTO_LOG(ToolId::Panel,Debug,PanelSync,sync_ms);
        transfer_stats.frames.fetch_add(1);
        upload.bytes+=len;
        upload_written.store(upload.bytes);
        upload_checkpoint+=len;
        if(upload_checkpoint>=512*1024){
            upload_checkpoint=0;
            const uint32_t checkpoint_start=millis();
            if(!upload.fingerprint.empty()&&!save_upload_checkpoint())return reject(503,"Checkpoint write failed");
            const uint32_t checkpoint_ms=millis()-checkpoint_start;
            transfer_stats.checkpoint.fetch_add(checkpoint_ms);
            CALLISTO_LOG(ToolId::Panel,Debug,PanelCheckpoint,checkpoint_ms);
        }
        touch_upload();
        reply=response(200,"Binary chunk saved");
        return live(j);
}
bool binary_worker(const char*,const void* data,size_t size){
    if(binary_failed.load()||!binary_allowed.load()||size<sizeof(Job))return false;
    const auto& j=*static_cast<const Job*>(data);
    if(!live(j)||j.body_size>=size-sizeof(Job)+1)return false;
    const uint32_t wait=millis()-j.queued_ms;
    transfer_stats.queue.fetch_add(wait);
    CALLISTO_LOG(ToolId::Panel,Debug,PanelQueue,wait);
    PanelReply reply;return binary_write(j,reply)&&reply.status==200;
}
void binary_completed(bool ok){if(!ok){if(!binary_failed.exchange(true))upload_failed_count.fetch_add(1);upload_cleanup_requested.store(true);}binary_inflight.fetch_sub(1);}
bool run(const char*,const void* data,size_t size){
    if(size<sizeof(Job))return false;auto& j=*static_cast<const Job*>(data);if(j.body_size>=size-sizeof(Job)+1||j.body[j.body_size]!=0)return false;if(!live(j))return false;
    if(j.op==Op::UploadBinary)return binary_write(j,result);
    Fields f;if(!fields(j.body,f.v)){result=response(400,"Invalid field encoding");return true;}
    if(j.op==Op::Browse){
        size_t page=0;
        if(f.v.size()!=2||!number(f.v[1],10000,page))result=response(400,"Invalid browse page");
        else {StorageAccess access;result=access?browse(f.v[0],page):response(503,"SD unavailable");}
    }
    else if(nfc_op(j.op))result=nfc_data(j,f.v);
    else if(vault_op(j.op))result=vault_data(j,f.v);
    else if(j.op>=Op::Cards)result=cards(j,f.v);
    else if(exclusive_op(j.op))result=transfer(j,f.v);
    else {StorageAccess access;result=access?transfer(j,f.v):response(503,"SD unavailable");}
    if(result.status==200&&!f.v.empty()&&(j.op==Op::UploadEnd||j.op==Op::Delete||
       j.op==Op::DeleteTree||j.op==Op::Move||j.op==Op::Copy||j.op==Op::CreateFile||j.op==Op::Mkdir)){
        maps::notify_map_change(f.v[0].c_str());
        if((j.op==Op::Move||j.op==Op::Copy)&&f.v.size()>1)maps::notify_map_change(f.v[1].c_str());
    }
    if(!live(j)||(vault_op(j.op)&&!vault_live(j))||(nfc_op(j.op)&&(!nfc_live(j)||(result.status<400&&!secure_storage::nfc_panel_access())))){erase_result();return false;}
    return true;
}
void completed(bool success){if(!success){erase_result();result=response(409,"Operation cancelled or storage unavailable");}done.store(true,std::memory_order_release);}
#ifndef TWATCH_SIMULATOR
void vault_worker(void* arg){
    tw_memory::stack_enter(MemoryOwner::Panel,8192);
    const size_t needed=sizeof(Job)+static_cast<Job*>(arg)->body_size;const size_t bytes=needed<1024?1024:needed;bool ok=run("/",arg,bytes);encryption::clear(arg,bytes);free(arg);
    tw_memory::stack_leave(MemoryOwner::Panel,8192);completed(ok);vTaskDelete(nullptr);
}
#endif
struct Route {const char* name;Op op;};
constexpr Route routes[]={{"browse",Op::Browse},{"read",Op::Read},{"read/binary",Op::ReadBinary},{"upload/begin",Op::UploadBegin},{"upload/chunk",Op::UploadChunk},{"upload/chunk64",Op::UploadChunk64},{"upload/binary",Op::UploadBinary},{"upload/end",Op::UploadEnd},{"upload/abort",Op::UploadAbort},{"upload/pause",Op::UploadPause},{"upload/resume",Op::UploadResume},{"upload/recover",Op::UploadRecover},{"upload/discard",Op::UploadDiscard},{"upload/probe",Op::UploadProbe},{"upload/history",Op::UploadHistory},{"upload/recovery-status",Op::UploadRecoveryStatus},{"upload/recovery-clear",Op::UploadRecoveryClear},{"delete",Op::Delete},{"mkdir",Op::Mkdir},{"create",Op::CreateFile},{"move",Op::Move},{"copy",Op::Copy},{"delete/tree",Op::DeleteTree},{"stat",Op::Stat},{"cards",Op::Cards},{"card/read",Op::CardRead},{"card/save",Op::CardSave},{"card/delete",Op::CardDelete},{"card/import",Op::CardImport},{"vault/list",Op::VaultList},{"vault/read",Op::VaultRead},{"vault/add",Op::VaultAdd},{"vault/secret",Op::VaultSecret},{"vault/update",Op::VaultUpdate},{"vault/delete",Op::VaultDelete},{"vault/grants",Op::VaultGrants},{"vault/get-grants",Op::VaultGetGrants},{"wifi/save",Op::WifiSave},{"wifi/migrate",Op::WifiMigrate},{"nfc/groups",Op::NfcGroups},{"nfc/list",Op::NfcList},{"nfc/read",Op::NfcRead},{"nfc/save",Op::NfcSave},{"nfc/delete",Op::NfcDelete},{"nfc/export",Op::NfcExport},{"nfc/import",Op::NfcImport},{"nfc/import-bytes",Op::NfcImportBytes}};
}
static bool upload_timed_out(){
    // Read the worker timestamp before sampling the clock on this task.
    if(binary_inflight.load())return false;
    const auto last=upload_activity.load();
    return uint32_t(millis()-last)>120000;
}
void panel_upload_worker_cleanup(){
    const bool handover=storage_usb_handover_pending()&&upload_reservation.load();
    if(binary_inflight.load())return; // drain accepted blocks before closing staging
    const bool stale=upload_reservation.load()&&(upload_session.load()!=epoch.load()||upload.generation!=storage_stats().media_generation||upload_timed_out());
    if(!upload_cleanup_requested.exchange(false)&&!stale&&!handover)return;
    if(handover){binary_error.store("USB handover");binary_failed.store(true);}
    upload_checkpoint=0;
    if(!upload.target.empty()&&storage_upload_cleanup_acquire(upload.generation)){record_transfer("interrupted",upload.bytes,millis()-upload_started.load());if(upload.fingerprint.empty())SD.remove(staging);else {auto f=SD.open(staging,FILE_READ);bool exact=f&&f.size()==upload.bytes;f.close();if(exact)save_upload_checkpoint();}storage_local_release();}
    upload=Upload{};release_upload_reservation();
}
bool panel_data_busy(){
    // A paused upload or an uncollected result is idle.
    return binary_inflight.load()||(pending&&!done.load()&&submitted_epoch==epoch.load());
}
void panel_data_tick(){
    if(pin_lock_active()){
        if(approval!=Approval::None){approval=Approval::None;wipe(approval_target);wipe(approval_kind);}
        if(pending&&submitted_protected&&submitted_epoch==epoch.load())++epoch;
    }
    binary_allowed.store(!webpanel_is_paused()&&!power_shutting_down()&&webpanel_is_running()&&webpanel_access()!=PanelAccess::ViewOnly&&tool_policy_enabled("SD Manager"));
    if(upload_reservation.load()&&(upload_session.load()!=epoch.load()||upload_timed_out()||!webpanel_is_running()))upload_cleanup_requested.store(true);
    if(approval==Approval::Pending&&!pin_challenge_is_active())approval=Approval::Denied;
    if((approval==Approval::Pending||approval==Approval::Granted)&&
       (millis()-approval_at>=approval_lifetime||approval_epoch!=epoch.load()||approval_generation!=storage_stats().media_generation||
        (approval_kind=="vault"&&(vault::state()!=vault::State::Unlocked||vault::session_epoch()!=approval_vault_epoch))||
        (approval_kind=="nfc"&&(!nfc_ui_allowed()||vault::session_epoch()!=approval_vault_epoch||vault::grant_revision()!=approval_grant_revision)))){
        bool cancel=approval==Approval::Pending;approval=Approval::Denied;if(cancel&&pin_challenge_is_active())pin_challenge_back();
    }
    if(!pending)return;
    if(submitted_nfc&&submitted_epoch==epoch.load()&&(!nfc_ui_allowed()||approval!=Approval::Granted||approval_kind!="nfc"||submitted_vault_epoch!=vault::session_epoch()||submitted_grant_revision!=vault::grant_revision()||millis()-approval_at>=approval_lifetime))++epoch;
    // Never reuse the worker-owned result until it has completed. A timed-out
    // job is invalidated cooperatively and its result is discarded on completion.
    const auto progress=verified_bytes.load();
    if(progress>last_verified){last_verified=progress;submitted_at=millis();}
    if(submitted_epoch==epoch.load()&&millis()-submitted_at>=job_deadline_ms)++epoch;
    if(done.load(std::memory_order_acquire)&&(submitted_epoch!=epoch.load()||submitted_generation!=storage_stats().media_generation||(submitted_vault&&submitted_vault_epoch!=vault::session_epoch()))){erase_result();pending=false;done.store(false);}
}
void panel_data_close(){binary_allowed.store(false);++epoch;upload_cleanup_requested.store(true);panel_data_tick();approval=Approval::None;wipe(approval_target);wipe(approval_kind);}
void panel_data_pause(){
    // Preserve a deliberately paused transfer (no storage lease) so that
    // Resume upload still works after local session resume.
    if(pending||upload_reservation.load()){panel_data_close();return;}
    binary_allowed.store(false);
    approval=Approval::None;wipe(approval_target);wipe(approval_kind);
}
// The HTTPS receiver owns this allocation until submission transfers it to the SD worker.
void* panel_binary_allocate(size_t length,char** payload){
    if(!payload||!length||length>panel_request_max)return nullptr;
    auto* j=static_cast<Job*>(storage_allocate(sizeof(Job)+length));
    if(!j)return nullptr;
    j->body_size=length;j->body[length]=0;*payload=j->body;return j;
}
void panel_binary_discard(void* buffer){
    if(!buffer)return;auto* j=static_cast<Job*>(buffer);
    encryption::clear(j,sizeof(Job)+j->body_size);free(j);
}
PanelReply panel_binary_submit(void* buffer){
    auto* j=static_cast<Job*>(buffer);
    if(!j)return response(400,"Missing binary payload");
    const auto reservation=upload_reservation.load();
    if(storage_usb_handover_pending()||!binary_allowed.load()||binary_failed.load()||!reservation||upload_session.load()!=epoch.load()||!webpanel_record_activity()){
        panel_binary_discard(j);return response(409,"Upload unavailable or failed");
    }
    if(binary_inflight.load()>=2){panel_binary_discard(j);return response(503,"Upload queue full");}
    j->approved=false;j->approved_at=0;j->op=Op::UploadBinary;
    j->epoch=epoch.load();j->generation=reservation-1;j->vault_epoch=0;
    const size_t bytes=sizeof(Job)+j->body_size;
    const char* first=static_cast<const char*>(memchr(j->body,'\n',j->body_size));
    const char* second=first?static_cast<const char*>(memchr(first+1,'\n',j->body+j->body_size-first-1)):nullptr;
    if(!second||second-j->body>768||j->body+j->body_size-second-1>panel_frame_max||second+1==j->body+j->body_size){panel_binary_discard(j);return response(400,"Invalid binary frame");}
    const uint32_t payload_bytes=j->body+j->body_size-second-1;
    // Reject late duplicate POSTs before submitting a write or poisoning the queue.
    const char* sep=static_cast<const char*>(memchr(first+1,'|',second-first-1));
    size_t offset=0;
    if(!number(std::string(first+1,sep?sep:second),max_upload,offset)||offset!=upload_received.load()){
        panel_binary_discard(j);return response(409,"Frame offset already queued or out of order");
    }
    if(sep){
        const char* id=static_cast<const char*>(memchr(sep+1,'|',second-sep-1));
        size_t value=0;
        if(id&&(!number(std::string(id+1,second),UINT32_MAX,value)||value!=transfer_stats.id.load())){
            panel_binary_discard(j);return response(409,"Upload identity changed");
        }
    }
    j->queued_ms=millis();
    binary_inflight.fetch_add(1);
    if(!storage_submit_upload_owned(j,bytes,binary_worker,j->generation,binary_completed)){
        binary_inflight.fetch_sub(1);return response(503,"SD upload queue unavailable");
    }
    upload_received.fetch_add(payload_bytes);
    // Return queue feedback with the POST so the client can keep sending
    // when the previous write has already completed.
    return panel_binary_status(true);
}
void panel_binary_receive(uint32_t elapsed,bool ok,uint32_t free_bytes,uint32_t largest){
    transfer_stats.receive.fetch_add(elapsed);
    if(free_bytes<transfer_stats.free_min.load())transfer_stats.free_min.store(free_bytes);
    if(largest<transfer_stats.largest_min.load())transfer_stats.largest_min.store(largest);
    if(ok){CALLISTO_LOG(ToolId::Panel,Debug,PanelReceive,elapsed);}
    else{transfer_stats.interruptions.fetch_add(1);CALLISTO_LOG(ToolId::Panel,Warning,PanelReceiveFailed,elapsed);}
}
PanelReply panel_binary_status(bool compact){
    
    PanelReply r;r.type="application/json";r.body="{\"state\":";quote(r.body,binary_inflight.load()?"pending":binary_failed.load()?"failed":"ready");num(r.body,"received",upload_received.load());num(r.body,"written",upload_written.load());num(r.body,"inflight",binary_inflight.load());num(r.body,"elapsed_ms",uint32_t(millis()-upload_started.load()));json_boolean(r.body,"active",upload_reservation.load()!=0);num(r.body,"upload_id",transfer_stats.id.load());
    if(compact&&!binary_failed.load()){r.body+='}';return r;}
    // Leave room for both in-flight jobs and other PSRAM consumers.
    size_t frame=panel_frame_max;
#ifndef TWATCH_SIMULATOR
    const auto caps=MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT;
    if(heap_caps_get_largest_free_block(caps)<panel_request_max+sizeof(Job)||
       heap_caps_get_free_size(caps)<3*panel_request_max)frame=64u*1024u;
#endif
    num(r.body,"frame_bytes",frame);
    num(r.body,"completed",upload_completed_count.load());num(r.body,"failed",upload_failed_count.load());num(r.body,"cancelled",upload_cancelled_count.load());num(r.body,"last_size",upload_last_size.load());num(r.body,"last_ms",upload_last_ms.load());
    num(r.body,"frames",transfer_stats.frames.load());
    num(r.body,"receive_ms",transfer_stats.receive.load());num(r.body,"queue_ms",transfer_stats.queue.load());
    num(r.body,"write_ms",transfer_stats.write.load());num(r.body,"sync_ms",transfer_stats.sync.load());
    num(r.body,"verify_ms",transfer_stats.verify.load());
    num(r.body,"checkpoint_ms",transfer_stats.checkpoint.load());num(r.body,"interruptions",transfer_stats.interruptions.load());
    num(r.body,"free_min",transfer_stats.free_min.load());num(r.body,"largest_min",transfer_stats.largest_min.load());
    if(binary_failed.load()){
        const auto error=binary_error.load();
        field(r.body,"error",error?error:"Upload cancelled or media changed");
    }
    r.body+='}';return r;
}
PanelReply panel_data_dispatch(bool post,const char* path,const std::string& body){
    panel_data_tick();
    if(binary_inflight.load())return response(409,"Binary upload draining");
    if(post&&(!strcmp(path,"/api/data/upload/begin")||!strcmp(path,"/api/data/upload/recover"))){
        binary_error.store(nullptr);
        binary_failed.store(false);
    }
    if(pin_lock_active()&&!strcmp(path,"/api/data/authorize"))return response(403,"Unlock watch for approval");
    if(!post&&!strcmp(path,"/api/data/approval")){
        return response(200,approval==Approval::Pending?"pending":approval==Approval::Granted?"granted":"denied");
    }
    if(post&&!strcmp(path,"/api/data/authorize")){
        if(pending||approval==Approval::Pending||pin_challenge_is_active()||!pin_settings_configured())return response(409,"Approval unavailable");
        Fields f;if(!fields(body.c_str(),f.v)||f.v.size()!=2)return response(400,"Invalid approval");
        const auto& kind=f.v[0];const auto& target=f.v[1];
        if(kind=="file"){if(!sensitive_file(target)||!tool_policy_enabled("SD Manager"))return response(403,"Protected path cannot be shared");}
        else if(kind=="vault"){
            if(!tool_policy_enabled("Vault")||vault::state()!=vault::State::Unlocked||target.empty()||target.size()>=vault::id_size||
               target.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-")!=std::string::npos)return response(403,"Unlock Vault on watch first");
        }else if(kind=="nfc"){
            if(target!="profiles"||!nfc_ui_allowed())return response(403,"Unlock watch and Vault for NFC profiles");
        }else if(kind=="card"){
            if(!tool_policy_enabled("IDWallet")||target.size()!=8||target.find_first_not_of("0123456789abcdef")!=std::string::npos)return response(403,"Invalid card approval");
        }else return response(400,"Unknown approval");
        approval=Approval::Pending;approval_kind=kind;approval_target=target;approval_at=millis();
        approval_epoch=epoch.load();approval_generation=storage_stats().media_generation;approval_vault_epoch=vault::session_epoch();approval_grant_revision=vault::grant_revision();
        char title[80];if(kind=="file")snprintf(title,sizeof(title),"Panel: edit settings.txt");else if(kind=="nfc")snprintf(title,sizeof(title),"Panel: NFC profiles (read/edit)");else snprintf(title,sizeof(title),kind=="card"?"Panel: card %.8s":"Panel: Vault %.32s",target.c_str());
        if(!pin_challenge_show(title,[](bool ok){
            bool valid=approval==Approval::Pending&&ok&&webpanel_is_running()&&!pin_lock_active()&&!power_screen_off()&&
                approval_epoch==epoch.load()&&approval_generation==storage_stats().media_generation&&
                (approval_kind!="vault"||(vault::state()==vault::State::Unlocked&&vault::session_epoch()==approval_vault_epoch))&&
                (approval_kind!="nfc"||(nfc_ui_allowed()&&vault::session_epoch()==approval_vault_epoch&&vault::grant_revision()==approval_grant_revision));
            approval=valid?Approval::Granted:Approval::Denied;approval_at=millis();
            if(!pin_lock_active()&&!power_screen_off())clock_screen_show();
        })){approval=Approval::Denied;return response(409,"Watch PIN unavailable");}
        return response(202,"Confirm on watch");
    }
    if(post&&!strcmp(path,"/api/data/nfc/revoke")){
        if(!body.empty())return response(400,"Invalid revoke");
        if(approval_kind=="nfc"){bool cancel=approval==Approval::Pending;approval=Approval::None;wipe(approval_kind);wipe(approval_target);if(cancel&&pin_challenge_is_active())pin_challenge_back();}
        if(pending&&submitted_nfc&&submitted_epoch==epoch.load())++epoch;
        panel_data_tick();return response(200,"NFC access ended");
    }
    const char* result_prefix="/api/data/result/";
    if(!post&&!strncmp(path,result_prefix,strlen(result_prefix))){
        size_t id=0;if(!number(path+strlen(result_prefix),UINT32_MAX,id)||!pending||id!=submitted_id||submitted_epoch!=epoch.load())return response(404,"Operation expired or unknown");
        if(!done.load(std::memory_order_acquire)){
            auto r=response(202,"Working");
            const auto count=verified_bytes.load();
            if(count)r.body="Verified "+std::to_string(count);
            return r;
        }
        pending=false;done.store(false);PanelReply r=std::move(result);result=PanelReply{};return r;
    }
    if(post&&!strcmp(path,"/api/data/cancel")){
        size_t id=0;if(!number(body,UINT32_MAX,id)||!pending||id!=submitted_id||submitted_epoch!=epoch.load())return response(404,"Operation expired or unknown");
        ++epoch;panel_data_tick();return response(200,"Cancellation requested");
    }
    if(!post)return response(404,"Unknown data operation");
    if(pending)return response(409,"Previous operation pending; retrieve result");
    if(body.size()>(!strcmp(path,"/api/data/upload/binary")?panel_request_max:8192u))return response(400,"Operation too large");
#ifndef TWATCH_SIMULATOR
    // Directory enumeration constructs strings and FAT file handles while the
    // HTTPS peer is live. Do not attempt it with an exhausted internal heap.
    if(!strcmp(path,"/api/data/browse")&&(tw_memory::largest_internal()<8192||
       heap_caps_get_free_size(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT)<20*1024))
        return response(503,"Not enough memory to browse SD; stop other tools and retry");
#endif
    for(auto& route:routes)if(!strcmp(path+10,route.name)){
        if(pin_lock_active()&&route.op>=Op::Cards)return response(403,"Unlock watch for protected data");
        const bool is_nfc=nfc_op(route.op);
        if(is_nfc&&(!nfc_ui_allowed()||body.size()>2048))return response(403,"NFC access unavailable");
        const char* tool=is_nfc?"tool:nfc/saved":vault_op(route.op)?"Vault":route.op>=Op::Cards?"IDWallet":"SD Manager";
        if(!tool_policy_enabled(tool))return response(403,"Tool disabled");
        if(vault_op(route.op)&&vault::state()!=vault::State::Unlocked)return response(403,"Unlock Vault on watch");
        bool approved=is_nfc&&approval==Approval::Granted&&approval_kind=="nfc"&&approval_target=="profiles"&&approval_vault_epoch==vault::session_epoch()&&approval_grant_revision==vault::grant_revision()&&millis()-approval_at<approval_lifetime;
        if(is_nfc&&!approved)return response(403,"Physical watch PIN approval required");
        const bool vault_pin=route.op==Op::VaultRead||route.op==Op::VaultSecret||route.op==Op::VaultUpdate||route.op==Op::VaultDelete||route.op==Op::VaultGrants;
        const bool card_pin=route.op==Op::CardRead||route.op==Op::CardSave;
        if(vault_pin||card_pin||approved_file_op(route.op)){
            Fields f;const auto first=body.substr(0,body.find('\n'));if(!fields(first.c_str(),f.v)||f.v.empty())return response(400,"Invalid operation");
            if(vault_pin||card_pin||sensitive_file(f.v[0])){
                approved=approval==Approval::Granted&&approval_target==f.v[0]&&approval_kind==(vault_pin?"vault":card_pin?"card":"file");
                if(!approved&&!card_pin)return response(403,"Physical watch PIN approval required");
            }
        }
        const size_t job_bytes=sizeof(Job)+body.size()<1024?1024:sizeof(Job)+body.size();
        auto* j=static_cast<Job*>(storage_allocate(job_bytes));if(!j)return response(503,"Memory unavailable");
        j->approved=approved;j->approved_at=approval_at;j->op=route.op;j->epoch=submitted_epoch=epoch.load();j->generation=submitted_generation=storage_stats().media_generation;j->vault_epoch=submitted_vault_epoch=vault::session_epoch();submitted_nfc=is_nfc;submitted_vault=vault_op(route.op)||is_nfc;
        j->grant_revision=submitted_grant_revision=approval_grant_revision;
        submitted_protected=approved||route.op>=Op::Cards;
        if(approved&&(vault_pin||card_pin||route.op==Op::UploadEnd))approval=Approval::None;
        j->body_size=body.size();memcpy(j->body,body.c_str(),body.size()+1);erase_result();done.store(false);pending=true;verified_bytes.store(0);last_verified=0;submitted_at=millis();if(++next_id==0)++next_id;submitted_id=next_id;
#ifndef TWATCH_SIMULATOR
        if(vault_op(route.op)||(route.op>=Op::Cards&&route.op<Op::CardImport)){
            if(heap_caps_get_free_size(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT)<20*1024||!tw_memory::optional_stack_ready(8192,false)||watch_tasks::start_background(vault_worker,"panel_vault",8192,j)!=pdPASS){
                encryption::clear(j,job_bytes);free(j);pending=false;return response(503,"Record worker unavailable");
            }
            {PanelReply r;r.status=202;r.type="text/plain";r.body=std::to_string(submitted_id);return r;}
        }
#else
        if(!storage_stats().accepting&&(vault_op(route.op)||(route.op>=Op::Cards&&route.op<Op::CardImport))){
            bool ok=run("/",j,job_bytes);encryption::clear(j,job_bytes);free(j);completed(ok);
            PanelReply r;r.status=202;r.type="text/plain";r.body=std::to_string(submitted_id);return r;
        }
#endif
        if(exclusive_op(route.op))storage_release_image_cache();
        const bool upload_control=route.op==Op::UploadEnd||route.op==Op::UploadAbort||route.op==Op::UploadPause;
        bool submitted=upload_control?storage_submit_upload_control_owned(j,job_bytes,run,submitted_generation,completed):exclusive_op(route.op)?storage_submit_sensitive_maintenance_owned(j,job_bytes,run,submitted_generation,completed):storage_submit_sensitive_browser_owned(j,job_bytes,run,submitted_generation,completed);
        if(!submitted){pending=false;return response(503,"SD worker busy or unavailable");}
        {PanelReply r;r.status=202;r.type="text/plain";r.body=std::to_string(submitted_id);return r;}
    }
    return response(404,"Unknown data operation");
}

