#include "map_route_store.h"
#include "map_native_route.h"
#include "storage_manager.h"
#include <SD.h>
#include <cstring>
#include <cstdlib>
#include <cstdio>
#include <algorithm>
#include <new>
namespace maps {
namespace {
constexpr char route_root[]="/maps/routes";
struct RoutePaths {
    char main[80]{},temp[80]{},backup[80]{};
    explicit RoutePaths(const char* name){
        std::snprintf(main,sizeof(main),"%s/%s.route",route_root,name);
        std::snprintf(temp,sizeof(temp),"%s/%s.tmp",route_root,name);
        std::snprintf(backup,sizeof(backup),"%s/%s.bak",route_root,name);
    }
    bool exists()const{return SD.exists(main)||SD.exists(temp)||SD.exists(backup);}
};
constexpr unsigned graph_scan_limit=8;
void put(uint8_t* p,uint32_t v){for(unsigned i=0;i<4;++i)p[i]=uint8_t(v>>(i*8));}
uint32_t get(const uint8_t* p){return uint32_t(p[0])|uint32_t(p[1])<<8|uint32_t(p[2])<<16|uint32_t(p[3])<<24;}
int32_t signed_get(const uint8_t* p){uint32_t u=get(p);int32_t v;std::memcpy(&v,&u,4);return v;}
uint32_t hash(uint32_t h,const uint8_t* p,size_t n){while(n--)h=(h^*p++)*16777619u;return h;}
bool valid(const CalculatedRoute& r){
    if(r.count<2||r.count>routing_point_limit||!r.request_id||r.maneuver_count>routing_maneuver_limit)return false;
    RoutingRequest q;q.id=r.request_id;q.profile=r.profile;q.origin.point=r.points[0];q.destination.point=r.points[r.count-1];
    return valid_calculated_route(q,r);
}
bool remove_if(const char* p){return !SD.exists(p)||SD.remove(p);}
bool directory(const char* p){return SD.exists(p)||SD.mkdir(p);}
bool write_route(const char* path,const CalculatedRoute& r){
    if(!remove_if(path))return false;
    uint8_t h[40]{};std::memcpy(h,"RTE1",4);put(h+4,1);put(h+8,r.request_id);put(h+12,r.distance_m);put(h+16,r.duration_s);put(h+20,unsigned(r.engine));put(h+24,unsigned(r.profile));put(h+28,r.count);put(h+32,r.maneuver_count);
    uint32_t sum=hash(2166136261u,h,36);
    auto point_bytes=[](const RoutePoint& p,uint8_t* b){put(b,uint32_t(p.lat_e7));put(b+4,uint32_t(p.lon_e7));};
    auto maneuver_bytes=[](const Maneuver& m,uint8_t* b){std::memset(b,0,104);put(b,m.point_index);put(b+4,unsigned(m.type));std::memcpy(b+8,m.instruction,std::strlen(m.instruction));};
    uint8_t b[104];
    for(unsigned i=0;i<r.count;++i){point_bytes(r.points[i],b);sum=hash(sum,b,8);}
    for(unsigned i=0;i<r.maneuver_count;++i){maneuver_bytes(r.maneuvers[i],b);sum=hash(sum,b,104);}
    put(h+36,sum);auto f=SD.open(path,FILE_WRITE);if(!f)return false;
    bool ok=f.write(h,sizeof(h))==sizeof(h);
    for(unsigned i=0;ok&&i<r.count;++i){point_bytes(r.points[i],b);ok=f.write(b,8)==8;}
    for(unsigned i=0;ok&&i<r.maneuver_count;++i){maneuver_bytes(r.maneuvers[i],b);ok=f.write(b,104)==104;}
    f.flush();ok=ok&&f.size()==40+size_t(r.count)*8+size_t(r.maneuver_count)*104;f.close();return ok;
}
bool read_route(const char* path,CalculatedRoute& r){
    r.count=r.maneuver_count=r.request_id=r.distance_m=r.duration_s=0;auto f=SD.open(path,FILE_READ);if(!f)return false;
    uint8_t h[40]{},b[104];bool ok=f.read(h,sizeof(h))==sizeof(h)&&!std::memcmp(h,"RTE1",4)&&get(h+4)==1&&get(h+20)<=2&&get(h+24)<=3&&get(h+28)>=2&&get(h+28)<=routing_point_limit&&get(h+32)<=routing_maneuver_limit;
    unsigned n=get(h+28),m=get(h+32);ok=ok&&f.size()==40+uint64_t(n)*8+uint64_t(m)*104;
    uint32_t sum=hash(2166136261u,h,36);
    for(unsigned i=0;ok&&i<n;++i){ok=f.read(b,8)==8;if(ok){sum=hash(sum,b,8);r.points[i]={signed_get(b),signed_get(b+4),false};}}
    for(unsigned i=0;ok&&i<m;++i){ok=f.read(b,104)==104;if(ok){sum=hash(sum,b,104);ok=get(b)<n&&get(b+4)<=8&&std::memchr(b+8,0,96);if(ok){auto& x=r.maneuvers[i];x.point_index=uint16_t(get(b));x.type=ManeuverType(get(b+4));std::memcpy(x.instruction,b+8,96);}}}
    f.close();if(!ok||sum!=get(h+36))return false;
    r.request_id=get(h+8);r.distance_m=get(h+12);r.duration_s=get(h+16);r.engine=RouteEngine(get(h+20));r.profile=TravelProfile(get(h+24));r.count=n;r.maneuver_count=m;
    if(valid(r))return true;r.count=r.maneuver_count=r.request_id=r.distance_m=r.duration_s=0;return false;
}
bool save_route_at(const RoutePaths& p,const CalculatedRoute& r){
    if(!valid(r)||!directory("/maps")||!directory(route_root))return false;
    // Validate on disk with bounded scratch rather than allocating a third
    // full route alongside the active route and worker snapshot.
    auto verify=[](const char* path){
        auto f=SD.open(path,FILE_READ);if(!f)return false;
        uint8_t h[40]{},b[104];
        bool ok=f.read(h,sizeof(h))==sizeof(h)&&!std::memcmp(h,"RTE1",4)&&get(h+4)==1&&get(h+8)&&get(h+20)<=2&&get(h+24)<=3;
        unsigned n=get(h+28),m=get(h+32);
        ok=ok&&n>=2&&n<=routing_point_limit&&m<=routing_maneuver_limit&&f.size()==40+uint64_t(n)*8+uint64_t(m)*104;
        uint32_t sum=hash(2166136261u,h,36),previous=0;
        for(unsigned i=0;ok&&i<n;++i){
            ok=f.read(b,8)==8;if(ok){sum=hash(sum,b,8);auto lat=signed_get(b),lon=signed_get(b+4);ok=lat>=-900000000&&lat<=900000000&&lon>=-1800000000&&lon<=1800000000;}
        }
        for(unsigned i=0;ok&&i<m;++i){
            ok=f.read(b,104)==104;if(ok){
                sum=hash(sum,b,104);unsigned index=get(b);ok=index<n&&get(b+4)<=8&&(!i||index>=previous)&&std::memchr(b+8,0,96);
                if(ok)for(unsigned j=8;j<104&&b[j];++j)if(b[j]<32||b[j]==127){ok=false;break;}
                previous=index;
            }
        }
        f.close();return ok&&sum==get(h+36);
    };
    bool main_ok=verify(p.main),backup_ok=verify(p.backup);
    bool ok=true;
    if(!main_ok&&!backup_ok&&verify(p.temp)){
        ok=remove_if(p.main)&&SD.rename(p.temp,p.main);main_ok=ok;
    }
    if(ok)ok=write_route(p.temp,r)&&verify(p.temp);
    if(ok&&main_ok)ok=remove_if(p.backup)&&SD.rename(p.main,p.backup);
    else if(ok)ok=remove_if(p.main);
    if(ok)ok=SD.rename(p.temp,p.main);
    return ok;
}
RoutingStatus load_route_at(const RoutePaths& p,CalculatedRoute& r){
    if(read_route(p.main,r)||read_route(p.backup,r)||read_route(p.temp,r))return RoutingStatus::Ready;
    return p.exists()?RoutingStatus::Invalid:RoutingStatus::Unavailable;
}
bool delete_route_at(const RoutePaths& p){
    // Delete recoverable copies first so a successful delete cannot reappear.
    return remove_if(p.temp)&&remove_if(p.backup)&&remove_if(p.main);
}
}
bool valid_named_route(const char* name){
    if(!name)return false;
    unsigned n=0;
    for(;n<=named_route_name_max&&name[n];++n){
        char c=name[n];bool alnum=(c>='a'&&c<='z')||(c>='0'&&c<='9');
        if(!alnum&&(c!='-'||!n||name[n-1]=='-'))return false;
    }
    if(!n||n>named_route_name_max||name[n-1]=='-'||!std::strcmp(name,"last"))return false;
    // FAT device names, even with extensions, are reserved.
    if(!std::strcmp(name,"con")||!std::strcmp(name,"prn")||!std::strcmp(name,"aux")||!std::strcmp(name,"nul"))return false;
    if(n==4&&(!std::strncmp(name,"com",3)||!std::strncmp(name,"lpt",3))&&name[3]>='1'&&name[3]<='9')return false;
    return true;
}
RoutingStatus list_named_routes(NamedRouteList& out,RoutingCancel cancel,void* ctx){
    out.count=0;out.truncated=false;unsigned visited=0;
    auto add=[&](const char* name){
        const char* dot=std::strrchr(name,'.');if(!dot||dot==name||size_t(dot-name)>named_route_name_max)return;
        if(std::strcmp(dot,".route")&&std::strcmp(dot,".bak")&&std::strcmp(dot,".tmp"))return;
        char id[named_route_name_max+1]{};std::memcpy(id,name,size_t(dot-name));
        if(!valid_named_route(id))return;
        unsigned i=0;while(i<out.count&&std::strcmp(out.entries[i].name,id)<0)++i;
        if(i<out.count&&!std::strcmp(out.entries[i].name,id))return;
        if(out.count==named_route_limit){out.truncated=true;if(i==out.count)return;}else ++out.count;
        for(unsigned j=out.count-1;j>i;--j)out.entries[j]=out.entries[j-1];
        std::strcpy(out.entries[i].name,id);
    };
    if(cancel&&cancel(ctx))return RoutingStatus::Cancelled;
#ifdef TWATCH_SIMULATOR
    for(const auto& f:sim_sd_files){
        if(cancel&&cancel(ctx)){out.count=0;return RoutingStatus::Cancelled;}
        auto& path=f.first;constexpr size_t root_len=sizeof(route_root)-1;
        if(path.compare(0,root_len,route_root)||path.size()<=root_len||path[root_len]!='/')continue;
        auto* name=path.c_str()+root_len+1;if(std::strchr(name,'/'))continue;
        if(++visited>256){out.truncated=true;break;}add(name);
    }
#else
    if(!SD.exists(route_root))return RoutingStatus::Ready;
    auto dir=SD.open(route_root,FILE_READ);
    if(!dir||!dir.isDirectory())return RoutingStatus::Unavailable;
    for(auto f=dir.openNextFile();f;f=dir.openNextFile()){
        if(cancel&&cancel(ctx)){f.close();dir.close();out.count=0;return RoutingStatus::Cancelled;}
        if(++visited>256){f.close();out.truncated=true;break;}
        if(!f.isDirectory()){const char* name=f.name();const char* slash=std::strrchr(name,'/');add(slash?slash+1:name);}
        f.close();
    }dir.close();
#endif
    return RoutingStatus::Ready;
}
RoutingStatus save_named_route(const char* name,const CalculatedRoute& r,bool replace){
    if(!valid_named_route(name)||!valid(r))return RoutingStatus::Invalid;
    RoutePaths p(name);
    if(p.exists()&&!replace)return RoutingStatus::Denied;
    if(!p.exists()){
        auto* mem=storage_allocate(sizeof(NamedRouteList));if(!mem)return RoutingStatus::Limit;
        auto* list=new(mem) NamedRouteList{};auto st=list_named_routes(*list);
        bool full=list->truncated||list->count>=named_route_limit;std::free(list);
        if(st!=RoutingStatus::Ready)return st;if(full)return RoutingStatus::Limit;
    }
    return save_route_at(p,r)?RoutingStatus::Ready:RoutingStatus::Transport;
}
RoutingStatus load_named_route(const char* name,CalculatedRoute& r){
    r.count=r.maneuver_count=r.request_id=0;
    return valid_named_route(name)?load_route_at(RoutePaths(name),r):RoutingStatus::Invalid;
}
RoutingStatus delete_named_route(const char* name){
    if(!valid_named_route(name))return RoutingStatus::Invalid;
    RoutePaths p(name);if(!p.exists())return RoutingStatus::Unavailable;
    return delete_route_at(p)?RoutingStatus::Ready:RoutingStatus::Transport;
}
RoutingStatus rename_named_route(const char* from,const char* to){
    if(!valid_named_route(from)||!valid_named_route(to)||!std::strcmp(from,to))return RoutingStatus::Invalid;
    RoutePaths source(from),dest(to);if(dest.exists())return RoutingStatus::Denied;
    auto* r=allocate_calculated_route();if(!r)return RoutingStatus::Limit;
    auto st=load_route_at(source,*r);
    // Publish a verified destination before removing the source. A power
    // interruption may leave both names, never intentionally lose both.
    if(st==RoutingStatus::Ready){
        if(!save_route_at(dest,*r))st=RoutingStatus::Transport;
        else if(!delete_route_at(source))st=RoutingStatus::Transport;
    }
    std::free(r);return st;
}
bool save_last_route(const CalculatedRoute& r){return save_route_at(RoutePaths("last"),r);}
RoutingStatus load_last_route(CalculatedRoute& r){return load_route_at(RoutePaths("last"),r);}
bool delete_last_route(){return delete_route_at(RoutePaths("last"));}
RoutingStatus calculate_discovered_route(const RoutingRequest& q,CalculatedRoute& r,RoutingCancel cancel,void* ctx){
    r.count=r.maneuver_count=r.request_id=0;
    if(!valid_routing_request(q))return RoutingStatus::Invalid;
    // Keep lexicographically first bounded paths for deterministic selection.
    char paths[graph_scan_limit][192]{};unsigned count=0,visited=0;bool limited=false;
    auto add=[&](const char* p){
        if(!valid_routing_graph_path(p))return;
        unsigned i=0;while(i<count&&std::strcmp(paths[i],p)<0)++i;
        if(i<count&&!std::strcmp(paths[i],p))return;
        if(count==graph_scan_limit){limited=true;if(i==count)return;}else ++count;
        for(unsigned j=count-1;j>i;--j)std::strcpy(paths[j],paths[j-1]);
        std::strcpy(paths[i],p);
    };
#ifdef TWATCH_SIMULATOR
    for(const auto& file:sim_sd_files){if(cancel&&cancel(ctx))return RoutingStatus::Cancelled;if(++visited>256){limited=true;break;}add(file.first.c_str());}
#else
    auto dir=SD.open(routing_graph_root,FILE_READ);
    if(dir&&dir.isDirectory()){
        for(auto f=dir.openNextFile();f;f=dir.openNextFile()){
            if((cancel&&cancel(ctx))||++visited>256){f.close();limited=true;break;}
            char p[192];auto* name=f.name();auto* slash=std::strrchr(name,'/');int n=std::snprintf(p,sizeof(p),"%s/%s",routing_graph_root,slash?slash+1:name);
            bool regular=!f.isDirectory();f.close();if(regular&&n>0&&size_t(n)<sizeof(p))add(p);
        }dir.close();
    }
#endif
    if(cancel&&cancel(ctx))return RoutingStatus::Cancelled;
    RoutingStatus last=count?RoutingStatus::NoRoute:RoutingStatus::Unavailable;
    for(unsigned i=0;i<count;++i){
        auto s=calculate_native_route_file(paths[i],q,r,cancel,ctx);
        if(s==RoutingStatus::Ready||s==RoutingStatus::Cancelled)return s;
        if(s==RoutingStatus::Limit||s==RoutingStatus::Invalid)last=s;
    }
    return limited?RoutingStatus::Limit:last;
}
}
