#include "config_backup.h"
#include "panel_data.h"
#include "storage_manager.h"
#include "idwallet.h"
#include "vault_manager.h"
#include "wifi_creds.h"
#include "tool_policy.h"
#include "memory_manager.h"
#include "encryption_manager.h"
#include "task_policy.h"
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
// A session change invalidates queued work and results, including on lock.
enum class Op:uint8_t { Browse, Read, ReadBinary, UploadBegin, UploadChunk, UploadChunk64, UploadEnd, Delete, Mkdir,
    Cards, CardRead, CardSave, CardDelete, CardImport, VaultList, VaultAdd, VaultSecret, VaultDelete, VaultGrants, VaultGetGrants, WifiSave, WifiMigrate };
struct Job {Op op;uint32_t epoch,generation,vault_epoch;char body[8193];};
std::atomic<uint32_t> epoch{1};
std::atomic<bool> done{false};
bool pending=false;
uint32_t submitted_epoch=0,submitted_generation=0,submitted_vault_epoch=0;
bool submitted_vault=false;
uint32_t submitted_id=0,next_id=0,submitted_at=0;
constexpr uint32_t job_deadline_ms=120000;
PanelReply result;
struct Upload {uint32_t epoch=0,generation=0;std::string target;size_t bytes=0;};
Upload upload; // storage worker only
constexpr char staging[]="/Panel/.upload.tmp";
constexpr size_t chunk=3072, max_upload=16*1024*1024;
PanelReply response(int code,const char* text){PanelReply r;r.status=code;r.type="text/plain";r.body=text;return r;}
void wipe(std::string& s){if(!s.empty())encryption::clear(&s[0],s.size());std::string().swap(s);}
void erase_result(){wipe(result.body);result=PanelReply{};}
void quote(std::string& out,const std::string& s){out+='"';for(unsigned char c:s){if(c=='"'||c=='\\'){out+='\\';out+=char(c);}else if(c<32){char b[7];snprintf(b,sizeof(b),"\\u%04x",unsigned(c));out+=b;}else out+=char(c);}out+='"';}
void field(std::string& out,const char* name,const std::string& s){out+=',';quote(out,name);out+=':';quote(out,s);}
void num(std::string& out,const char* name,uint64_t v){out+=',';quote(out,name);out+=':';out+=std::to_string(v);}
void boolean(std::string& out,const char* name,bool v){out+=',';quote(out,name);out+=v?":true":":false";}
bool live(const Job& j){return j.epoch==epoch.load(std::memory_order_acquire)&&j.generation==storage_stats().media_generation;}
bool vault_op(Op op){return op>=Op::VaultList;}
bool vault_live(const Job& j){return live(j)&&vault::state()==vault::State::Unlocked&&vault::session_epoch()==j.vault_epoch;}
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
    if(s.empty()||s.size()>96||s.front()=='.'||s.back()=='.'||s.back()==' ')return false;
    for(unsigned char c:s)if(!((c>='A'&&c<='Z')||(c>='a'&&c<='z')||(c>='0'&&c<='9')||c=='_'||c=='-'||c=='.'||c==' '))return false;
    return true;
}
const char* roots[]={"/Panel","/Addons","/Backups","/Layouts","/Recordings","/Wardrive","/Pager","/PingSweeps"};
bool path_ok(const std::string& p,bool write,bool root_allowed=true){
    if(p.size()>240||p.empty()||p.front()!='/')return false;
    bool found=false;for(auto root:roots){size_t len=strlen(root);if(p==root||(p.size()>len&&p.compare(0,len,root)==0&&p[len]=='/')){
        if(!strcmp(root,"/Backups")&&p.size()>len&&!config_backup_name_valid(p.c_str()+len+1))return false;
        found=!write||!strcmp(root,"/Panel")||(!strcmp(root,"/Backups")&&p.size()>len+1&&config_backup_name_valid(p.c_str()+len+1))||(!strcmp(root,"/Addons")&&p.find('/',len+1)==p.npos&&p.size()>len+4&&p.compare(p.size()-4,4,".twp")==0);if(!root_allowed&&p.size()==len)return false;break;
    }}if(!found)return false;
    size_t pos=1;while(pos<p.size()){auto end=p.find('/',pos);if(end==p.npos)end=p.size();if(!segment(p.substr(pos,end-pos)))return false;pos=end+1;}return p.back()!='/';
}
bool directory(const std::string& p){
#ifdef TWATCH_SIMULATOR
    return sim_sd_dirs.count(p)>0;
#else
    auto f=SD.open(p.c_str(),FILE_READ);bool ok=f&&f.isDirectory();f.close();return ok;
#endif
}
std::string basename(const std::string& p){auto pos=p.rfind('/');return pos==p.npos?p:p.substr(pos+1);}
std::string hex(const uint8_t* p,size_t n){const char* chars="0123456789abcdef";std::string s;s.resize(n*2);for(size_t i=0;i<n;++i){s[i*2]=chars[p[i]>>4];s[i*2+1]=chars[p[i]&15];}return s;}
bool base64url(const std::string& text,uint8_t* out,size_t& len){
    len=0;uint32_t bits=0;unsigned count=0;if(text.size()%4==1||text.size()>chunk*4/3)return false;
    for(char c:text){int v=c>='A'&&c<='Z'?c-'A':c>='a'&&c<='z'?c-'a'+26:c>='0'&&c<='9'?c-'0'+52:c=='-'?62:c=='_'?63:-1;if(v<0)return false;
        bits=(bits<<6)|unsigned(v);count+=6;if(count>=8){count-=8;if(len>=chunk)return false;out[len++]=uint8_t(bits>>count);bits&=(1u<<count)-1;}}
    return bits==0;
}
PanelReply browse(const std::string& p,size_t page){
    PanelReply r;auto& s=r.body;s="{\"entries\":[";size_t skip=page*32,count=0;bool more=false;
    auto add=[&](const std::string& name,bool dir,uint64_t size){
        if(!segment(name))return true;
        if(skip){--skip;return true;}if(count>=32){more=true;return false;}
        if(count++)s+=',';s+="{\"name\":";quote(s,name);boolean(s,"directory",dir);num(s,"size",size);s+='}';return true;
    };
    if(p=="/"){for(auto root:roots)if(directory(root))add(root+1,true,0);}
    else if(!path_ok(p,false)||!directory(p))return response(403,"Folder not shared or unavailable");
    else{
#ifdef TWATCH_SIMULATOR
        auto prefix=p+"/";
        for(auto& d:sim_sd_dirs)if(d.compare(0,prefix.size(),prefix)==0&&d.find('/',prefix.size())==d.npos)if(!add(basename(d),true,0))break;
        if(!more)for(auto& f:sim_sd_files)if(f.first.compare(0,prefix.size(),prefix)==0&&f.first.find('/',prefix.size())==f.first.npos)if(!add(basename(f.first),false,f.second->size()))break;
#else
        auto dir=SD.open(p.c_str(),FILE_READ);
        for(auto f=dir.openNextFile();f;f=dir.openNextFile()){
            bool next=add(basename(f.name()),f.isDirectory(),f.size());f.close();if(!next)break;
        }dir.close();
#endif
    }
    s+=']';boolean(s,"more",more);s+='}';return r;
}
PanelReply transfer(const Job& j,const std::vector<std::string>& a){
    size_t n=0;
    if(j.op==Op::Browse&&a.size()==2&&number(a[1],10000,n))return browse(a[0],n);
    if(a.empty()||!path_ok(a[0],j.op!=Op::Read&&j.op!=Op::ReadBinary,false))return response(403,"Path not shared");
    const auto& path=a[0];
    if((j.op==Op::Read||j.op==Op::ReadBinary)&&a.size()==2&&number(a[1],UINT32_MAX,n)){
        auto f=SD.open(path.c_str(),FILE_READ);
        if(!f||directory(path)||n>f.size()||!f.seek(n))return response(404,"File unavailable");
        auto buf=static_cast<uint8_t*>(storage_allocate(chunk));if(!buf)return response(503,"Memory unavailable");
        size_t length=std::min(size_t(f.size()-n),chunk),actual=f.read(buf,length);f.close();
        PanelReply r;r.type="text/plain";if(actual==length){if(j.op==Op::ReadBinary){r.type="application/octet-stream";r.body.assign(reinterpret_cast<const char*>(buf),actual);}else r.body=hex(buf,actual);}else r=response(503,"Read failed");
        free(buf);return r;
    }
    if(j.op==Op::Mkdir&&a.size()==1&&path.compare(0,7,"/Panel/")==0)return response(!SD.exists(path.c_str())&&SD.mkdir(path.c_str())?200:409,"Create folder");
    if(j.op==Op::Delete&&a.size()==1){
        if(directory(path))return response(403,"Delete files only; remove folders on watch");
        return response(SD.remove(path.c_str())?200:409,"Delete file");
    }
    if(j.op==Op::UploadBegin&&a.size()==1){
        if(!directory("/Panel")&&!SD.mkdir("/Panel"))return response(503,"Create shared directory failed");
        if(path.compare(0,9,"/Backups/")==0&&!directory("/Backups")&&!SD.mkdir("/Backups"))return response(503,"Create backup directory failed");
        if(SD.exists(path.c_str())||!directory(path.substr(0,path.rfind('/'))))return response(409,"Destination exists or parent missing");
        SD.remove(staging);auto f=SD.open(staging,FILE_WRITE);bool ok=bool(f);f.close();
        if(!ok)return response(503,"Cannot stage file");upload.epoch=j.epoch;upload.generation=j.generation;upload.target=path;upload.bytes=0;return response(200,"Upload started");
    }
    if(upload.epoch!=j.epoch||upload.generation!=j.generation||upload.target!=path)return response(409,"No matching upload");
    if((j.op==Op::UploadChunk||j.op==Op::UploadChunk64)&&a.size()==3&&number(a[1],max_upload,n)&&n==upload.bytes){
        auto buf=static_cast<uint8_t*>(storage_allocate(chunk));if(!buf)return response(503,"Memory unavailable");
        size_t len=0;bool ok=true;
        if(j.op==Op::UploadChunk64)ok=base64url(a[2],buf,len);
        else if(a[2].size()%2||a[2].size()>chunk*2)ok=false;
        else{len=a[2].size()/2;for(size_t i=0;i<len;++i){int x=nibble(a[2][i*2]),y=nibble(a[2][i*2+1]);if(x<0||y<0){ok=false;break;}buf[i]=uint8_t(x*16+y);}}
        if(ok&&len&&n+len<=(path.compare(0,9,"/Backups/")==0?CONFIG_BACKUP_MAX:max_upload)&&live(j)){auto f=SD.open(staging,FILE_APPEND);ok=f&&f.size()==n&&f.write(buf,len)==len;f.flush();f.close();}
        else ok=false;
        encryption::clear(buf,chunk);free(buf);
        if(!ok)return response(409,"Chunk rejected");upload.bytes+=len;return response(200,"Chunk saved");
    }
    if(j.op==Op::UploadEnd&&a.size()==2&&number(a[1],max_upload,n)&&n==upload.bytes&&live(j)){
        bool ok=!SD.exists(path.c_str())&&SD.rename(staging,path.c_str());if(ok)upload=Upload{};
        return response(ok?200:409,"Publish upload");
    }
    return response(400,"Invalid file operation");
}
PanelReply cards(const Job& j,const std::vector<std::string>& a){
    if(j.op==Op::Cards&&a.size()==1){
        size_t page=0;if(!number(a[0],3,page))return response(400,"Invalid page");
        std::vector<idwallet::Entry> all;if(!idwallet::list(all))return response(503,"IDWallet unavailable");
        PanelReply r;auto& s=r.body;s="{\"entries\":[";size_t count=0;
        for(size_t i=page*24;i<all.size()&&i<(page+1)*24;++i){auto& e=all[i];if(count++)s+=',';s+="{\"id\":";quote(s,e.id);field(s,"name",e.sensitive?"Sensitive card":e.name);boolean(s,"sensitive",e.sensitive);boolean(s,"favorite",e.favorite);s+='}';}
        s+=']';boolean(s,"more",all.size()>(page+1)*24);s+='}';return r;
    }
    if(j.op==Op::CardImport&&a.size()==1&&a[0].compare(0,7,"/Panel/")==0&&path_ok(a[0],true,false)){
        auto cancelled=[](void* data){return !live(*static_cast<const Job*>(data));};
        auto imported=idwallet::import_catima(a[0].c_str(),cancelled,const_cast<Job*>(&j));
        if(!imported.ok)return response(409,"Import incomplete; check card list");
        PanelReply r;r.body="{\"added\":"+std::to_string(imported.added)+",\"skipped\":"+std::to_string(imported.skipped)+",\"images_skipped\":"+std::to_string(imported.images_skipped)+"}";return r;
    }
    idwallet::Entry entry;entry.id=a[0];
    if(j.op==Op::CardRead&&a.size()==1){idwallet::Card c;if(!idwallet::read(entry,c,false))return response(403,"Card unavailable or sensitive");
        PanelReply r;auto& s=r.body;s="{\"id\":";quote(s,c.entry.id);field(s,"name",c.entry.name);field(s,"category",c.category);field(s,"number",c.number);field(s,"barcode",c.barcode);field(s,"type",c.type);field(s,"note",c.note);field(s,"expiry",c.expiry);field(s,"encoding",c.encoding);num(s,"color",c.entry.color);boolean(s,"favorite",c.entry.favorite);s+='}';return r;
    }
    if(j.op==Op::CardDelete&&a.size()==1)return response(live(j)&&idwallet::remove(entry,false)?200:403,"Delete non-sensitive card");
    if(j.op==Op::CardSave&&a.size()==12){
        idwallet::Card c;c.entry.id=a[0];c.entry.name=a[1];c.category=a[2];c.number=a[3];c.barcode=a[4];c.type=a[5];c.note=a[6];c.expiry=a[7];c.encoding=a[8];size_t color=0;
        if(!number(a[9],0xffffff,color)||(a[10]!="0"&&a[10]!="1")||(a[11]!="0"&&a[11]!="1"))return response(400,"Invalid card");
        c.entry.color=color;c.entry.favorite=a[10]=="1";c.entry.sensitive=a[11]=="1";
        if(!live(j)||!idwallet::save(c,false))return response(403,"Card save failed or requires watch PIN");
        return response(200,c.entry.id.c_str());
    }
    return response(400,"Invalid IDWallet operation");
}
template<size_t N> bool copy(char (&out)[N],const std::string& s){if(s.size()>=N)return false;memcpy(out,s.c_str(),s.size()+1);return true;}
PanelReply vault_data(const Job& j,const std::vector<std::string>& a){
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
    if(j.op==Op::VaultGetGrants&&a.size()==1){
        vault::Grants g;auto rc=vault::get_grants(a[0].c_str(),g);if(rc!=vault::Result::Ok)return response(409,vault::text(rc));
        PanelReply r;r.body="[";bool first=true;for(auto& ref:g.refs)if(ref[0]){if(!first)r.body+=',';first=false;quote(r.body,ref);}r.body+=']';return r;
    }
    vault::Result rc=vault::Result::Invalid;
    if(j.op==Op::VaultDelete&&a.size()==1)rc=vault::remove(a[0].c_str());
    if(j.op==Op::VaultGrants&&a.size()>=1&&a.size()<=vault::max_grants+1){
        vault::Grants grants;for(size_t i=1;i<a.size();++i)if(!copy(grants.refs[i-1],a[i]))return response(400,"Invalid grant");
        rc=vault::set_grants(a[0].c_str(),grants);
    }
    if((j.op==Op::VaultAdd&&a.size()==6)||(j.op==Op::VaultSecret&&a.size()==2)){
        auto* record=static_cast<vault::Record*>(tw_memory::allocate(MemoryOwner::Panel,sizeof(vault::Record)));if(!record)return response(503,"Memory unavailable");
        new(record)vault::Record;
        if(j.op==Op::VaultAdd){size_t k=0;char id[vault::id_size]{};
            if(number(a[0],unsigned(vault::Kind::Key),k)&&k!=unsigned(vault::Kind::File)&&copy(record->title,a[1])&&copy(record->user,a[2])&&copy(record->secret,a[3])&&copy(record->detail,a[5])&&vault_live(j)){
                record->kind=vault::Kind(k);vault::Grants g;rc=vault::add(*record,g,id,a[4].empty()?nullptr:a[4].c_str());
            }
        }else{rc=vault::read_user(a[0].c_str(),*record);if(rc==vault::Result::Ok){if(record->kind==vault::Kind::File||!copy(record->secret,a[1]))rc=vault::Result::Invalid;else if(vault_live(j))rc=vault::update(a[0].c_str(),*record);else rc=vault::Result::Locked;}}
        encryption::clear(record,sizeof(*record));tw_memory::release(MemoryOwner::Panel,record,sizeof(*record));
    }
    return response(rc==vault::Result::Ok?200:409,vault::text(rc));
}
bool run(const char*,const void* data,size_t size){
    if(size!=sizeof(Job))return false;auto& j=*static_cast<const Job*>(data);if(!live(j))return false;
    Fields f;if(!fields(j.body,f.v)){result=response(400,"Invalid field encoding");return true;}
    if(vault_op(j.op))result=vault_data(j,f.v);
    else if(j.op>=Op::Cards)result=cards(j,f.v);
    else {StorageAccess access;result=access?transfer(j,f.v):response(503,"SD unavailable");}
    if(!live(j)||(vault_op(j.op)&&!vault_live(j))){erase_result();return false;}
    return true;
}
void completed(bool success){if(!success){erase_result();result=response(409,"Operation cancelled or storage unavailable");}done.store(true,std::memory_order_release);}
#ifndef TWATCH_SIMULATOR
void vault_worker(void* arg){
    tw_memory::stack_enter(MemoryOwner::Panel,8192);
    bool ok=run("/",arg,sizeof(Job));encryption::clear(arg,sizeof(Job));free(arg);
    tw_memory::stack_leave(MemoryOwner::Panel,8192);completed(ok);vTaskDelete(nullptr);
}
#endif
struct Route {const char* name;Op op;};
constexpr Route routes[]={{"browse",Op::Browse},{"read",Op::Read},{"read/binary",Op::ReadBinary},{"upload/begin",Op::UploadBegin},{"upload/chunk",Op::UploadChunk},{"upload/chunk64",Op::UploadChunk64},{"upload/end",Op::UploadEnd},{"delete",Op::Delete},{"mkdir",Op::Mkdir},{"cards",Op::Cards},{"card/read",Op::CardRead},{"card/save",Op::CardSave},{"card/delete",Op::CardDelete},{"card/import",Op::CardImport},{"vault/list",Op::VaultList},{"vault/add",Op::VaultAdd},{"vault/secret",Op::VaultSecret},{"vault/delete",Op::VaultDelete},{"vault/grants",Op::VaultGrants},{"vault/get-grants",Op::VaultGetGrants},{"wifi/save",Op::WifiSave},{"wifi/migrate",Op::WifiMigrate}};
}
void panel_data_tick(){
    if(!pending)return;
    // Never reuse the worker-owned result until it has completed. A timed-out
    // job is invalidated cooperatively and its result is discarded on completion.
    if(submitted_epoch==epoch.load()&&millis()-submitted_at>=job_deadline_ms)++epoch;
    if(done.load(std::memory_order_acquire)&&(submitted_epoch!=epoch.load()||submitted_generation!=storage_stats().media_generation||(submitted_vault&&submitted_vault_epoch!=vault::session_epoch()))){erase_result();pending=false;done.store(false);}
}
void panel_data_close(){++epoch;panel_data_tick();}
PanelReply panel_data_dispatch(bool post,const char* path,const std::string& body){
    panel_data_tick();
    const char* result_prefix="/api/data/result/";
    if(!post&&!strncmp(path,result_prefix,strlen(result_prefix))){
        size_t id=0;if(!number(path+strlen(result_prefix),UINT32_MAX,id)||!pending||id!=submitted_id||submitted_epoch!=epoch.load())return response(404,"Operation expired or unknown");
        if(!done.load(std::memory_order_acquire))return response(202,"Working");
        pending=false;done.store(false);PanelReply r=std::move(result);result=PanelReply{};return r;
    }
    if(post&&!strcmp(path,"/api/data/cancel")){
        size_t id=0;if(!number(body,UINT32_MAX,id)||!pending||id!=submitted_id||submitted_epoch!=epoch.load())return response(404,"Operation expired or unknown");
        ++epoch;panel_data_tick();return response(200,"Cancellation requested");
    }
    if(!post)return response(404,"Unknown data operation");
    if(pending)return response(409,"Previous operation pending; retrieve result");
    for(auto& route:routes)if(!strcmp(path+10,route.name)){
        const char* tool=vault_op(route.op)?"Vault":route.op>=Op::Cards?"IDWallet":"SD Manager";
        if(!tool_policy_enabled(tool))return response(403,"Tool disabled");
        if(vault_op(route.op)&&vault::state()!=vault::State::Unlocked)return response(403,"Unlock Vault on watch");
        auto* j=static_cast<Job*>(storage_allocate(sizeof(Job)));if(!j)return response(503,"Memory unavailable");
        j->op=route.op;j->epoch=submitted_epoch=epoch.load();j->generation=submitted_generation=storage_stats().media_generation;j->vault_epoch=submitted_vault_epoch=vault::session_epoch();submitted_vault=vault_op(route.op);
        memcpy(j->body,body.c_str(),body.size()+1);erase_result();done.store(false);pending=true;submitted_at=millis();if(++next_id==0)++next_id;submitted_id=next_id;
#ifndef TWATCH_SIMULATOR
        if(submitted_vault){
            if(heap_caps_get_free_size(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT)<20*1024||!tw_memory::optional_stack_ready(8192,false)||watch_tasks::start_background(vault_worker,"panel_vault",8192,j)!=pdPASS){
                encryption::clear(j,sizeof(Job));free(j);pending=false;return response(503,"Vault worker unavailable");
            }
            {PanelReply r;r.status=202;r.type="text/plain";r.body=std::to_string(submitted_id);return r;}
        }
#endif
        if(!storage_submit_sensitive_browser_owned(j,sizeof(Job),run,submitted_generation,completed)){pending=false;return response(503,"SD worker busy or unavailable");}
        {PanelReply r;r.status=202;r.type="text/plain";r.body=std::to_string(submitted_id);return r;}
    }
    return response(404,"Unknown data operation");
}
