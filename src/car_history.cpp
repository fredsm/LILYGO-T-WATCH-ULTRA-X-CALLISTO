#include "car_history.h"
#include "storage_manager.h"
#include "secure_storage.h"
#include "tool_policy.h"
#include "crash_history.h"
#include "fault_recovery.h"
#include "map_geometry.h"
#include "data_format.h"
#include "diagnostic_log.h"
#include <SD.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <mutex>
#include <new>
#include <string>
namespace car_history {
namespace {
using vault::Result;
constexpr unsigned rows_per_file=32, batch_size=24, max_batches=128, max_read_batches=8;
struct Month {Entry entries[rows_per_file];unsigned count=0;uint32_t next=1;};
struct Files {char names[batch_size][filename_capacity]{};unsigned count=0;bool more=false;};
std::atomic<uint32_t> rev{0},token{0};
std::atomic<Status> mutation{Status::Idle};
std::atomic<bool> more_clear{false};
std::mutex view_lock;
View published,staging;
Status state=Status::Idle;
bool pending=false;
uint32_t running_token=0,view_epoch=0,view_media=0;
unsigned staging_capacity=0,published_capacity=0;
bool enabled(){return tool_policy_enabled("tool:gps/car");}
void wipe(std::string& data){if(!data.empty())encryption::clear(&data[0],data.size());data.clear();}
void release(View& v,unsigned& capacity){if(v.entries){encryption::clear(v.entries,capacity*sizeof(Entry));std::free(v.entries);}v=View{};capacity=0;}
bool name_ok(const char* name){if(!name||strlen(name)>=25)return false;for(;*name;++name)if(unsigned(static_cast<unsigned char>(*name))<32||*name==127||*name==',')return false;return true;}
bool point_ok(const Entry& e){return std::isfinite(e.lat)&&std::isfinite(e.lon)&&fabs(e.lat)<=90&&fabs(e.lon)<=180&&std::isfinite(e.accuracy)&&e.accuracy>=-1&&e.time>=0&&unsigned(e.source)<=unsigned(Source::ExternalGps)&&name_ok(e.name);}
bool digit(char c){return c>='0'&&c<='9';}
bool filename(const char* s){
    if(!s||strlen(s)!=16||s[7]!='-'||strcmp(s+12,".csv"))return false;
    if(strncmp(s,"undated",7)){for(unsigned i=0;i<7;++i)if(i==4?s[i]!='-':!digit(s[i]))return false;
        unsigned month=(s[5]-'0')*10+s[6]-'0';if(month<1||month>12)return false;}
    for(unsigned i=8;i<12;++i)if(!digit(s[i]))return false;return true;
}
bool full_path(const char* name,char (&out)[96]){return filename(name)&&snprintf(out,sizeof(out),"%s/%s",maps::car_history_root,name)>0;}
int order(const char* a,const char* b){bool ua=!strncmp(a,"undated",7),ub=!strncmp(b,"undated",7);if(ua!=ub)return ua?-1:1;return strcmp(a,b);}
// Scan filenames only. Never open child files from inside the directory visitor.
// Keep the newest bounded batch below a cursor; recoverable backups are deduped.
bool files_before(const char* before,Files& out,bool (*keep_going)(void*)=nullptr,void* context=nullptr){
    out=Files{};StorageAccess access;if(!access)return false;
    if(!SD.exists(maps::car_history_root))return true;
    unsigned examined=0;bool limit=false;
    auto add=[&](const char* name,bool dir){
        if(++examined>32768||(keep_going&&(examined==1||!(examined%32))&&!keep_going(context))){limit=true;return false;}
        if(dir||!name)return true;char canonical[filename_capacity];size_t n=strlen(name);
        constexpr char suffix[]=".secure-old";
        if(n>=sizeof(suffix)&&!strcmp(name+n-sizeof(suffix)+1,suffix))n-=sizeof(suffix)-1;
        if(n>=sizeof(canonical))return true;memcpy(canonical,name,n);canonical[n]=0;
        if(!filename(canonical)||(before&&*before&&order(canonical,before)>=0))return true;
        unsigned i=0;while(i<out.count&&order(out.names[i],canonical)>0)++i;
        if(i<out.count&&!strcmp(out.names[i],canonical))return true;
        if(out.count==batch_size){out.more=true;if(i==batch_size)return true;}
        else ++out.count;
        for(unsigned j=out.count-1;j>i;--j)strcpy(out.names[j],out.names[j-1]);strcpy(out.names[i],canonical);return true;
    };
    return storage_visit_directory(maps::car_history_root,[](const char* n,bool d,void* ctx){return (*static_cast<decltype(add)*>(ctx))(n,d);},&add)&&!limit;
}
Result read_month(const char* name,Month& m){
    m.count=0;m.next=1;char path[96];if(!full_path(name,path))return Result::Invalid;
    std::string data;auto r=secure_storage::read_car_history(path,data);if(r!=Result::Ok)return r;
    if(data_format::identify(data.data(),data.size())!=data_format::Type::CarHistory){wipe(data);return Result::Invalid;}
    size_t pos=0;bool header=false;uint32_t last=0;
    while(pos<data.size()){
        size_t end=data.find('\n',pos);if(end==std::string::npos){r=Result::Invalid;break;}
        size_t len=end-pos;if(!len||len>=128||std::memchr(data.data()+pos,0,len)){r=Result::Invalid;break;}
        char line[128];memcpy(line,data.data()+pos,len);line[len]=0;pos=end+1;
        if(!header){uint32_t next=0;const char* fields=line+sizeof(data_format::car_header)-1;if(!data_format::uint_field(fields,next,0)||!next){r=Result::Invalid;break;}m.next=next;header=true;continue;}
        if(m.count==rows_per_file){r=Result::Limit;break;}
        Entry e;uint32_t id=0,source=0;uint64_t when=0;const char* fields=line;
        if(!data_format::uint_field(fields,id,',')||id<=last||id>=m.next||!digit(*fields)){r=Result::Invalid;break;}
        while(digit(*fields)){unsigned d=unsigned(*fields++-'0');if(when>(uint64_t(INT64_MAX)-d)/10){r=Result::Invalid;break;}when=when*10+d;}
        if(r!=Result::Ok||*fields++!=','){r=Result::Invalid;break;}
        int used=0;if(sscanf(fields,"%lf,%lf,%f,%n",&e.lat,&e.lon,&e.accuracy,&used)!=3||used<=0){r=Result::Invalid;break;}
        fields+=used;if(!data_format::uint_field(fields,source,',')||source>3||!name_ok(fields)){r=Result::Invalid;break;}
        e.id=id;e.time=static_cast<int64_t>(when);e.source=Source(source);strcpy(e.file,name);strcpy(e.name,fields);
        if(!point_ok(e)||!maps::sampling::make(e.map_point,e.lat,e.lon,e.time,0,maps::sampling::Kind::CarHistory)){r=Result::Invalid;break;}time_t local_when=static_cast<time_t>(e.time);struct tm date{};if(e.time>0&&localtime_r(&local_when,&date))strftime(e.date,sizeof(e.date),"%m/%d/%y",&date);last=id;m.entries[m.count++]=e;
    }
    wipe(data);if(!header&&r==Result::Ok)r=Result::Invalid;return r;
}
Result write_month(const char* name,const Month& m){
    char path[96],line[128];if(!full_path(name,path))return Result::Invalid;
    snprintf(line,sizeof(line),"%s%u\n",data_format::car_header,unsigned(m.next));std::string data(line);
    data.reserve(m.count*96+48);
    for(unsigned i=0;i<m.count;++i){const auto& e=m.entries[i];int n=snprintf(line,sizeof(line),"%u,%lld,%.7f,%.7f,%.2f,%u,%s\n",unsigned(e.id),static_cast<long long>(e.time),e.lat,e.lon,e.accuracy,unsigned(e.source),e.name);if(n<=0||size_t(n)>=sizeof(line)){wipe(data);return Result::Invalid;}data.append(line,n);}
    auto r=secure_storage::write_car_history(path,data.data(),data.size());wipe(data);return r;
}
Month* month_alloc(){auto* p=storage_allocate(sizeof(Month));return p?new(p) Month{}:nullptr;}
void month_free(Month* m){if(m){encryption::clear(m,sizeof(*m));std::free(m);}}
struct Mutation {enum Op:uint8_t {Add,Erase,Clear} op;Entry entry;uint32_t epoch,media;};
bool current(uint32_t epoch,uint32_t media){return enabled()&&epoch==vault::session_epoch()&&media==storage_stats().media_generation;}
bool change_work(const char*,const void* payload,size_t size){
    if(size!=sizeof(Mutation))return false;const auto& job=*static_cast<const Mutation*>(payload);
    crash_mark(CrashLane::Storage,"tool:gps/car","Car history","Update car history");
    StorageAccess access;if(!access||!current(job.epoch,job.media))return false;
    auto* m=month_alloc();if(!m)return false;bool ok=false;more_clear.store(false);
    if(job.op==Mutation::Add){
        if(!SD.exists(maps::car_history_root)&&!SD.mkdir(maps::car_history_root)){month_free(m);return false;}
        char month[8]="undated";time_t t=static_cast<time_t>(job.entry.time);struct tm utc{};if(t>0&&gmtime_r(&t,&utc))strftime(month,sizeof(month),"%Y-%m",&utc);
        // Find the highest existing shard for this month (not the first hole).
        // This keeps order consistent even after deletion.
        unsigned shard=0,examined=0;bool found=false,limited=false;auto scan=[&](const char* n,bool dir){if(++examined>32768||!current(job.epoch,job.media)){limited=true;return false;}if(!dir&&n&&strlen(n)>=16&&!strncmp(n,month,7)&&n[7]=='-'){char file[17];memcpy(file,n,16);file[16]=0;if(filename(file)&&(!strcmp(n+16,"")||!strcmp(n+16,".secure-old")||!strcmp(n+16,".secure-part"))){unsigned v=unsigned(atoi(file+8));if(!found||v>shard)shard=v;found=true;}}return true;};
        if(storage_visit_directory(maps::car_history_root,[](const char* n,bool d,void* c){return (*static_cast<decltype(scan)*>(c))(n,d);},&scan)&&!limited){
            char name[filename_capacity];snprintf(name,sizeof(name),"%s-%04u.csv",month,shard);
            auto r=read_month(name,*m);if(r==Result::Missing){char path[96];full_path(name,path);std::string part=std::string(path)+".secure-part";
                // Never promote or overwrite an unverified interrupted first write.
                if(SD.exists(part.c_str())){if(shard==9999){month_free(m);return false;}snprintf(name,sizeof(name),"%s-%04u.csv",month,++shard);r=read_month(name,*m);}
                if(r==Result::Missing){m->count=0;m->next=1;r=Result::Ok;}}

            if((r==Result::Invalid||r==Result::Limit||(r==Result::Ok&&m->count==rows_per_file))&&shard<9999){snprintf(name,sizeof(name),"%s-%04u.csv",month,++shard);r=read_month(name,*m);if(r==Result::Missing){m->count=0;m->next=1;r=Result::Ok;}}
            if(r==Result::Ok&&m->count<rows_per_file&&m->next!=UINT32_MAX&&current(job.epoch,job.media)){auto e=job.entry;e.id=m->next++;m->entries[m->count++]=e;ok=write_month(name,*m)==Result::Ok;}
        }
    }else if(job.op==Mutation::Erase){
        auto r=read_month(job.entry.file,*m);if(r==Result::Ok&&current(job.epoch,job.media))for(unsigned i=0;i<m->count;++i){
            auto& e=m->entries[i];if(e.id!=job.entry.id||e.time!=job.entry.time||e.lat!=job.entry.lat||e.lon!=job.entry.lon)continue;
            for(unsigned j=i+1;j<m->count;++j)m->entries[j-1]=m->entries[j];--m->count;ok=write_month(job.entry.file,*m)==Result::Ok;break;}
    }else{
        // Authenticate each committed file before deletion. Bound each job
        // to one directory batch; the UI may continue after completion.
        auto* mem=storage_allocate(sizeof(Files));auto* files=mem?new(mem) Files{}:nullptr;
        ok=files&&files_before(nullptr,*files);
        if(ok)for(unsigned i=0;i<files->count&&ok;++i){char path[96];if(!current(job.epoch,job.media)||!full_path(files->names[i],path)||read_month(files->names[i],*m)!=Result::Ok){ok=false;break;}
            std::string old=std::string(path)+".secure-old",part=std::string(path)+".secure-part";
            ok=current(job.epoch,job.media)&&!SD.exists(old.c_str())&&!SD.exists(part.c_str())&&SD.remove(path);}
        if(ok)more_clear.store(files->more);std::free(files);
    }
    month_free(m);return ok;
}
void change_complete(bool ok){mutation.store(ok?(more_clear.load()?Status::More:Status::Ready):Status::Failed);++rev;}
bool submit_change(Mutation::Op op,const Entry& e){
    if(mutation.load()==Status::Pending)return false;const auto sd=storage_stats();if(!sd.accepting||!enabled()){mutation.store(Status::Unavailable);return false;}
    auto* mem=storage_allocate(sizeof(Mutation));if(!mem){mutation.store(Status::Failed);return false;}
    auto* job=new(mem) Mutation{op,e,vault::session_epoch(),sd.media_generation};mutation.store(Status::Pending);
    if(!storage_submit_owned_completion(maps::car_history_root,job,sizeof(*job),change_work,sd.media_generation,change_complete,StoragePriority::Interactive)){mutation.store(Status::Unavailable);return false;}return true;
}
struct ReadJob {maps::Scope scope;uint32_t token,epoch,media;unsigned offset,limit;bool all,sample_for_map,temporary;};
struct HistorySampleAccess {
    bool read(const Entry& e,maps::sampling::Point& out)const{out=e.map_point;return out.valid();}
    void update(Entry& e,uint8_t flags,uint8_t importance)const{e.map_point.flags=flags;e.map_point.importance=importance;}
};
bool read_current(const ReadJob& j){return token.load()==j.token&&storage_stats().accepting&&current(j.epoch,j.media)&&(j.all||recovery_operation_allowed(RecoveryOperation::MapCarHistory));}
bool read_work(const char*,const void* payload,size_t size){
    if(size!=sizeof(ReadJob))return false;const auto& j=*static_cast<const ReadJob*>(payload);
    crash_mark(CrashLane::Storage,j.all?"tool:gps/car":"tool:gps/map",j.all?"Car history":"Map car history","Read car history");
    if(!read_current(j))return false;
    auto* m=month_alloc();auto* file_mem=storage_allocate(sizeof(Files));auto* files=file_mem?new(file_mem) Files{}:nullptr;View result;unsigned cap=j.limit;
    result.entries=static_cast<Entry*>(storage_allocate(cap*sizeof(Entry)));
    if(!m||!files||!result.entries){month_free(m);std::free(files);release(result,cap);return false;}
    if(j.sample_for_map)for(unsigned i=0;i<cap;++i)new(result.entries+i) Entry{};
    maps::sampling::Sampler<Entry,HistorySampleAccess> sampler(result.entries,j.sample_for_map?cap:0);
    auto* rules=(j.all||j.temporary)?nullptr:static_cast<maps::LayerRules*>(storage_allocate(sizeof(maps::LayerRules)));
    if(!j.all&&!j.temporary&&!rules){month_free(m);std::free(files);release(result,cap);return false;}
    if(rules){new(rules) maps::LayerRules{};maps::load_layer_rules(*rules);}
    bool root=j.all||maps::collection_selected(j.scope,maps::car_history_root);unsigned skip=j.offset;bool ok=true;
    auto read=[&](const char* name){if(!read_current(j)){ok=false;return;}if(rules){char path[96];if(!full_path(name,path)||!maps::layer_rule(*rules,path).enabled)return;}auto r=read_month(name,*m);if(r!=Result::Ok){if(r!=Result::Missing||j.temporary){result.partial=true;if(!j.all)CALLISTO_LOG(ToolId::Map,Warning,MapFileSkipped,0,uint8_t(r==Result::Invalid?maps::FileIssue::InvalidData:maps::FileIssue::Unavailable));}return;}
        ++result.files_loaded;for(unsigned i=m->count;i>0;--i){if(skip){--skip;continue;}
            if(j.sample_for_map){auto& e=m->entries[i-1];if(i==1||i==m->count)e.map_point.importance=255;if(!sampler.push(e)){ok=false;break;}}
            else {if(result.count==cap){result.more=true;break;}new(result.entries+result.count++) Entry(m->entries[i-1]);}}
    };
    if(root){char before[filename_capacity]{};for(unsigned batch=0;batch<max_read_batches&&ok&&!result.more;++batch){if(!read_current(j)||!files_before(before,*files)){ok=false;break;}for(unsigned i=0;i<files->count&&ok&&!result.more;++i)read(files->names[i]);if(!files->more||!files->count)break;strcpy(before,files->names[files->count-1]);if(batch+1==max_read_batches)result.partial=true;}}
    else { // Explicitly selected monthly files only; never inherit from mapsdata.
        const char* selected[maps::collection_limit]{};unsigned count=0;
        for(unsigned i=0;i<maps::collection_count(j.scope);++i){const char* path=maps::collection_path(j.scope,i);if(valid_path(path))selected[count++]=strrchr(path,'/')+1;}
        std::sort(selected,selected+count,[](const char* a,const char* b){return order(a,b)>0;});for(unsigned i=0;i<count&&ok&&!result.more;++i)read(selected[i]);
    }
    month_free(m);std::free(files);std::free(rules);
    if(j.sample_for_map){result.count=sampler.finish();result.more=sampler.seen()>result.count;}
    if(!ok||!read_current(j)){release(result,cap);return false;}
    std::lock_guard<std::mutex> guard(view_lock);if(token.load()!=j.token){release(result,cap);return false;}staging=result;staging_capacity=cap;return true;
}
void read_complete(bool ok){std::lock_guard<std::mutex> guard(view_lock);pending=false;if(running_token!=token.load()){release(staging,staging_capacity);return;}
    if(ok&&current(view_epoch,view_media)){published=staging;published_capacity=staging_capacity;staging=View{};staging_capacity=0;state=Status::Ready;}else{release(staging,staging_capacity);state=Status::Failed;}}
}
vault::Result inspect_file(const char* path){
    if(!valid_path(path))return Result::Invalid;auto* month=month_alloc();if(!month)return Result::Limit;auto r=read_month(strrchr(path,'/')+1,*month);month_free(month);return r;
}
bool valid_path(const char* path){if(!path)return false;size_t n=strlen(maps::car_history_root);return !strncmp(path,maps::car_history_root,n)&&path[n]=='/'&&filename(path+n+1);}
bool list_folders(unsigned page,maps::FolderPage& out,bool (*keep_going)(void*),void* context){out.count=0;out.more=false;if(!enabled()||page>=max_batches)return false;
    auto* mem=storage_allocate(sizeof(Files));auto* f=mem?new(mem) Files{}:nullptr;if(!f)return false;char cursor[filename_capacity]{};bool ok=true;
    for(unsigned p=0;p<=page;++p){ok=(!keep_going||keep_going(context))&&files_before(cursor,*f,keep_going,context);if(!ok||!f->count||p==page)break;if(!f->more){f->count=0;break;}strcpy(cursor,f->names[f->count-1]);}
    if(ok){out.count=f->count;out.more=f->more&&page+1<max_batches;for(unsigned i=0;i<f->count;++i){strcpy(out.names[i],f->names[i]);out.files[i]=true;}}std::free(f);return ok;}
bool record(double lat,double lon,Source source,float accuracy,const char* name){Entry e;e.lat=lat;e.lon=lon;e.source=source;e.accuracy=accuracy;auto now=time(nullptr);e.time=now>1577836800?now:0;if(name){if(!name_ok(name))return false;strcpy(e.name,name);}return point_ok(e)&&submit_change(Mutation::Add,e);}
bool erase(const Entry& e){return filename(e.file)&&e.id&&point_ok(e)&&submit_change(Mutation::Erase,e);}
bool clear_all(){return submit_change(Mutation::Clear,Entry{});}
Status mutation_status(){return mutation.load();}
uint32_t revision(){return rev.load();}
void cancel_view(){std::lock_guard<std::mutex> guard(view_lock);++token;release(published,published_capacity);release(staging,staging_capacity);state=Status::Idle;}
bool request_view(const maps::Scope* scope,unsigned offset,unsigned limit,bool sample_for_map,bool temporary_selection){
    if(!limit||limit>visible_limit||!enabled()||(scope&&!maps::valid_scope(*scope))||(sample_for_map&&(!scope||offset)))return false;
    if(temporary_selection){
        if(!sample_for_map||!scope||!maps::collection_count(*scope))return false;
        for(unsigned i=0;i<maps::collection_count(*scope);++i)if(!valid_path(maps::collection_path(*scope,i)))return false;
        // Each canonical shard has at most 32 entries. An explicit bounded
        // selection does not need the full 512-location root-view allocation.
        limit=std::min(limit,maps::collection_count(*scope)*rows_per_file);
    }
    const auto sd=storage_stats();if(!sd.accepting)return false;
    auto* mem=storage_allocate(sizeof(ReadJob));if(!mem)return false;auto* j=new(mem) ReadJob{};
    {std::lock_guard<std::mutex> guard(view_lock);if(pending){std::free(j);return false;}release(published,published_capacity);j->token=++token;running_token=j->token;view_epoch=j->epoch=vault::session_epoch();view_media=j->media=sd.media_generation;j->offset=offset;j->limit=limit;j->all=!scope;j->sample_for_map=sample_for_map;j->temporary=temporary_selection;if(scope)j->scope=*scope;pending=true;state=Status::Pending;}
    if(!storage_submit_owned_completion(maps::car_history_root,j,sizeof(*j),read_work,sd.media_generation,read_complete,StoragePriority::Background)){std::lock_guard<std::mutex> guard(view_lock);pending=false;state=Status::Unavailable;return false;}return true;
}
Status view_status(){std::lock_guard<std::mutex> guard(view_lock);if(state==Status::Ready&&(!storage_stats().accepting||!current(view_epoch,view_media))){release(published,published_capacity);state=Status::Unavailable;}return state;}
const View* view(){return view_status()==Status::Ready?&published:nullptr;}
void format_time(const Entry& e,char* out,size_t cap){if(!out||!cap)return;time_t when=static_cast<time_t>(e.time);struct tm t{};if(e.time>0&&localtime_r(&when,&t)&&strftime(out,cap,"%Y-%m-%d %H:%M",&t))return;snprintf(out,cap,"Undated");}
}
