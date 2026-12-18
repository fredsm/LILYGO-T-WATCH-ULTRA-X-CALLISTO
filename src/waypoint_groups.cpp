#include "waypoint_groups.h"
#include "secure_storage.h"
#include "storage_manager.h"
#include "memory_manager.h"
#include "tool_policy.h"
#include "map_scope.h"
#include <initializer_list>
#include <SD.h>
#include <atomic>
#include <cstring>
#include <cstdio>
#include <cmath>
#include <ctime>
#include <new>
#include <string>
namespace waypoints {
namespace {
std::atomic<uint32_t> rev{0};
char session[waypoint_group_name_capacity]{};bool session_repeat=false;uint32_t session_media=0,session_epoch=0;
constexpr char legacy[]="/gps_waypoints.csv";
void wipe(std::string& s){if(!s.empty())encryption::clear(&s[0],s.size());s.clear();}
bool enabled(){return tool_policy_enabled("tool:gps/waypoints");}
bool make_dir(){for(auto* p:{"/maps","/maps/mapsdata",waypoint_group_root})if(!SD.exists(p)&&!SD.mkdir(p))return false;return true;}
bool same(const char* a,const char* b){while(*a&&*b){auto lower=[](char c){return c>='A'&&c<='Z'?char(c+32):c;};if(lower(*a++)!=lower(*b++))return false;}return *a==*b;}
bool valid_point(const char* n,double lat,double lon){if(!n||!*n||strlen(n)>24||strpbrk(n,",\n\r")||!std::isfinite(lat)||!std::isfinite(lon)||fabs(lat)>90||fabs(lon)>180)return false;for(;*n;++n)if(static_cast<unsigned char>(*n)<32||static_cast<unsigned char>(*n)==127)return false;return true;}
void format(unsigned n,bool letters,char (&out)[25]){if(!letters){snprintf(out,sizeof(out),"%03u",n);return;}char tmp[24];unsigned i=0;while(n&&i<sizeof(tmp)){--n;tmp[i++]=char('A'+n%26);n/=26;}unsigned j=0;while(i)out[j++]=tmp[--i];out[j]=0;}
unsigned next(const Group& g,bool letters){unsigned n=letters?g.next_letter:g.next_number;for(unsigned attempt=0;attempt<=g.count;++attempt,++n){char name[25];format(n,letters,name);bool exists=false;for(unsigned i=0;i<g.count;++i)if(same(name,g.points[i].name)){exists=true;break;}if(!exists)return n;}return n;}
Result parse(std::string& data,Group& g){
    size_t pos=0;while(pos<data.size()){
        size_t end=data.find('\n',pos);if(end==std::string::npos)end=data.size();size_t len=end-pos;if(len&&data[pos+len-1]=='\r')--len;
        if(len>=100)return Result::Invalid;char line[100];memcpy(line,data.data()+pos,len);line[len]=0;pos=end+1;
        if(!len)continue;
        if(line[0]=='#'){unsigned mode=0,n=0,a=0;char extra;if(sscanf(line,"#WP2,%u,%u,%u%c",&mode,&n,&a,&extra)!=3||mode>1||!n||!a||n>1000000||a>1000000)return Result::Invalid;g.letters=mode;g.next_number=n;g.next_letter=a;continue;}
        GpsWaypoint p;char extra;if(sscanf(line,"%24[^,],%lf,%lf%c",p.name,&p.lat,&p.lon,&extra)!=3||!valid_point(p.name,p.lat,p.lon))return Result::Invalid;
        if(g.count==gps_waypoint_limit)return Result::Limit;g.points[g.count++]=p;
    }return Result::Ok;
}
Result save(const char* name,const Group& g){
    char file[128];if(!path(name,file,sizeof(file)))return Result::Invalid;
    {StorageAccess access;if(!access||!make_dir())return Result::Io;}
    std::string data;data.reserve(g.count*51+40);char line[100];snprintf(line,sizeof(line),"#WP2,%u,%u,%u\n",unsigned(g.letters),g.next_number,g.next_letter);data=line;
    for(unsigned i=0;i<g.count;++i){const auto& p=g.points[i];int n=snprintf(line,sizeof(line),"%s,%.7f,%.7f\n",p.name,p.lat,p.lon);if(n<0||size_t(n)>=sizeof(line)){wipe(data);return Result::Invalid;}data.append(line,n);}
    auto rc=secure_storage::write_waypoint_group(file,data.data(),data.size());
    if(rc==Result::Ok){++rev;if(same(name,"Default")){bool old=false;{StorageAccess access;if(access)old=SD.exists(legacy);}if(old){std::string verify;auto read=secure_storage::read_waypoint_group(file,verify);if(read==Result::Ok&&verify==data){StorageAccess access;if(access)SD.remove(legacy);}wipe(verify);}}}wipe(data);
    return rc;
}
}
Group* allocate(){auto* p=tw_memory::allocate(MemoryOwner::Maps,sizeof(Group));return p?new(p) Group{}:nullptr;}
void release(Group* g){if(g){encryption::clear(g,sizeof(*g));tw_memory::release(MemoryOwner::Maps,g,sizeof(*g));}}
Page* allocate_page(){auto* p=tw_memory::allocate(MemoryOwner::Maps,sizeof(Page));return p?new(p) Page{}:nullptr;}
void release_page(Page* p){if(p){encryption::clear(p,sizeof(*p));tw_memory::release(MemoryOwner::Maps,p,sizeof(*p));}}
bool valid_name(const char* n){if(!n||!*n||strlen(n)>=waypoint_group_name_capacity||*n=='.')return false;size_t l=strlen(n);if(n[l-1]==' '||n[l-1]=='.')return false;for(;*n;++n)if(static_cast<unsigned char>(*n)<32||static_cast<unsigned char>(*n)==127||strchr("/\\:*?\"<>|",*n))return false;return true;}
bool path(const char* group,char* out,size_t capacity){if(!valid_name(group))return false;int n=snprintf(out,capacity,"%s/%s.csv",waypoint_group_root,group);return n>0&&size_t(n)<capacity;}
bool from_path(const char* file,char* out,size_t capacity){size_t p=strlen(waypoint_group_root);if(!file||strncmp(file,waypoint_group_root,p)||file[p]!='/')return false;auto* n=file+p+1;size_t l=strlen(n);if(l<5||l-4>=capacity||strcmp(n+l-4,".csv"))return false;memcpy(out,n,l-4);out[l-4]=0;return valid_name(out);}
Result list(unsigned page,Page& out,bool include_virtual_default){
    out.count=0;out.more=false;memset(out.names,0,sizeof(out.names));if(!enabled())return Result::Denied;StorageAccess access;if(!access)return Result::Io;if(page>2049)return Result::Limit;
    unsigned skip=page*12;auto append=[&](const char* n){if(skip){--skip;return;}if(out.count==12){out.more=true;return;}strcpy(out.names[out.count++],n);};
    // Default is a virtual empty/legacy group until its first successful save.
    if(include_virtual_default||SD.exists("/maps/mapsdata/Waypoints/Default.csv")||SD.exists("/maps/mapsdata/Waypoints/Default.csv.secure-old")||SD.exists(legacy))append("Default");
    auto add=[&](const char* file){char name[waypoint_group_name_capacity];
        if(from_path(file,name,sizeof(name))){if(!same(name,"Default"))append(name);return;}
        constexpr char suffix[]=".secure-old";size_t n=strlen(file);if(n<=sizeof(suffix)-1||strcmp(file+n-sizeof(suffix)+1,suffix))return;
        char canonical[128];n-=sizeof(suffix)-1;if(n>=sizeof(canonical))return;memcpy(canonical,file,n);canonical[n]=0;
        if(!SD.exists(canonical)&&from_path(canonical,name,sizeof(name))&&!same(name,"Default"))append(name);
    };
    auto visit=[&](const char* name,bool directory){if(!directory&&name){char full[128];int n=snprintf(full,sizeof(full),"%s/%s",waypoint_group_root,name);if(n>0&&size_t(n)<sizeof(full))add(full);}return !out.more;};
    if(!storage_visit_directory(waypoint_group_root,[](const char* name,bool directory,void* ctx){return (*static_cast<decltype(visit)*>(ctx))(name,directory);},&visit)&&SD.exists(waypoint_group_root))return Result::Io;
    return Result::Ok;
}
Result read(const char* name,Group& g){
    encryption::clear(&g,sizeof(g));g.next_number=g.next_letter=1;char file[128];if(!path(name,file,sizeof(file)))return Result::Invalid;
    std::string data;auto rc=secure_storage::read_waypoint_group(file,data);
    if(rc==Result::Missing&&same(name,"Default")){bool old=false;{StorageAccess access;if(!access)return Result::Io;old=SD.exists(legacy);}if(old)rc=secure_storage::read(secure_storage::Dataset::Waypoints,data);else return Result::Ok;}
    if(rc==Result::Ok)rc=parse(data,g);wipe(data);if(rc!=Result::Ok){encryption::clear(&g,sizeof(g));g.next_number=g.next_letter=1;}return rc;
}
Result create(const char* name){
    if(!enabled()||!valid_name(name))return Result::Invalid;char file[128];path(name,file,sizeof(file));bool migrate=false;
    {StorageAccess access;if(!access)return Result::Io;if(SD.exists(file)||same(name,"Default"))return Result::Exists;char def[128];path("Default",def,sizeof(def));migrate=SD.exists(legacy)&&!SD.exists(def);}
    auto* g=allocate();if(!g)return Result::Limit;
    // Migrate the legacy dataset before writing any new group: a newly sealed
    // policy must not leave an older plaintext Default inaccessible.
    if(migrate){auto rc=read("Default",*g);if(rc==Result::Ok)rc=save("Default",*g);if(rc!=Result::Ok){release(g);return rc;}encryption::clear(g,sizeof(*g));new(g) Group{};}
    auto rc=save(name,*g);release(g);return rc;
}
void suggest(const Group& g,bool letters,char (&out)[25]){format(next(g,letters),letters,out);}
Result add(const char* group,const char* name,double lat,double lon,bool letters){if(!valid_point(name,lat,lon))return Result::Invalid;auto* g=allocate();if(!g)return Result::Limit;auto rc=read(group,*g);if(rc==Result::Ok){if(g->count>=gps_waypoint_limit)rc=Result::Limit;else{for(unsigned i=0;i<g->count;++i)if(same(g->points[i].name,name)){rc=Result::Exists;break;}if(rc==Result::Ok){char generated[25];suggest(*g,letters,generated);if(same(name,generated)){auto n=next(*g,letters)+1;if(letters)g->next_letter=n;else g->next_number=n;}g->letters=letters;auto& p=g->points[g->count++];strcpy(p.name,name);p.lat=lat;p.lon=lon;rc=save(group,*g);}}}release(g);return rc;}
Result remove(const char* group,unsigned i){auto* g=allocate();if(!g)return Result::Limit;auto rc=read(group,*g);if(rc==Result::Ok){if(i>=g->count)rc=Result::Invalid;else{for(unsigned j=i+1;j<g->count;++j)g->points[j-1]=g->points[j];--g->count;rc=save(group,*g);}}release(g);return rc;}
static bool replace_selected(const char* old_path,const char* new_path){
    maps::Scope scope;if(!maps::load_scope(scope)||!maps::collection_selected(scope,old_path))return true;
    auto* rules=static_cast<maps::LayerRules*>(tw_memory::allocate(MemoryOwner::Maps,sizeof(maps::LayerRules)));if(!rules)return false;new(rules) maps::LayerRules{};maps::load_map_settings(scope,*rules);
    bool ok=maps::set_collection(scope,old_path,false)&&(!new_path||maps::set_collection(scope,new_path,true))&&maps::save_map_settings(scope,*rules);
    tw_memory::release(MemoryOwner::Maps,rules,sizeof(*rules));return ok;
}
Result rename_group(const char* group,const char* replacement){char a[128],b[128];if(!path(group,a,sizeof(a))||!path(replacement,b,sizeof(b))||same(group,"Default")||same(replacement,"Default"))return Result::Invalid;auto* g=allocate();if(!g)return Result::Limit;auto rc=read(group,*g);release(g);if(rc!=Result::Ok)return rc;StorageAccess access;if(!access)return Result::Io;if(SD.exists(b))return Result::Exists;if(!SD.rename(a,b))return Result::Io;if(!replace_selected(a,b)){SD.rename(b,a);return Result::Io;}if(same(active(),group))strcpy(session,replacement);++rev;return Result::Ok;}
Result delete_group(const char* group){char file[128];if(!path(group,file,sizeof(file))||same(group,"Default"))return Result::Invalid;auto* g=allocate();if(!g)return Result::Limit;auto rc=read(group,*g);release(g);if(rc!=Result::Ok)return rc;StorageAccess access;if(!access||!replace_selected(file,nullptr)||!SD.remove(file))return Result::Io;if(same(active(),group))end();++rev;return Result::Ok;}
void suggest_group(double lat,double lon,char (&out)[waypoint_group_name_capacity],const char* area){char date[24]="Undated";auto now=time(nullptr);struct tm t{};if(now>1577836800&&localtime_r(&now,&t))strftime(date,sizeof(date),"%Y%m%d-%H%M%S",&t);if(area&&valid_name(area))snprintf(out,sizeof(out),"%.35s-%s",area,date);else snprintf(out,sizeof(out),"%.3f_%.3f-%s",lat,lon,date);}
uint32_t revision(){return rev.load();}
const char* active(){if(session[0]&&(session_media!=storage_stats().media_generation||session_epoch!=vault::session_epoch()||!enabled()))end();return session;}
bool repeat(){return *active()&&session_repeat;}
void begin(const char* group,bool repeat){if(!valid_name(group)||!enabled())return;char copy[waypoint_group_name_capacity];strcpy(copy,group);if(*active()&&!same(session,copy))select_saved(session);strcpy(session,copy);session_repeat=repeat;session_media=storage_stats().media_generation;session_epoch=vault::session_epoch();++rev;}
void end(){if(*session){encryption::clear(session,sizeof(session));session_repeat=false;++rev;}}
bool select_saved(const char* group){
    char file[128];if(!path(group,file,sizeof(file)))return false;
    maps::Scope scope;auto* rules=static_cast<maps::LayerRules*>(tw_memory::allocate(MemoryOwner::Maps,sizeof(maps::LayerRules)));if(!rules)return false;new(rules) maps::LayerRules{};
    if(!maps::load_map_settings(scope,*rules)){maps::clear_collections(scope);maps::set_collection(scope,maps::map_data_root,true);maps::set_collection(scope,maps::legacy_map_root,true);}
    const bool ok=maps::collection_selected(scope,waypoint_group_root)||maps::collection_selected(scope,file)||(maps::set_collection(scope,file,true)&&maps::save_map_settings(scope,*rules));
    tw_memory::release(MemoryOwner::Maps,rules,sizeof(*rules));if(ok)++rev;return ok;
}
}
