#include "map_route_store.h"
#include "map_native_route.h"
#include "storage_manager.h"
#include <SD.h>
#include <cstring>
#include <cstdlib>
#include <cstdio>
#include <algorithm>
namespace maps {
namespace {
constexpr char tmp[]="/maps/routes/last.tmp",bak[]="/maps/routes/last.bak";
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
    r.count=r.maneuver_count=r.request_id=0;auto f=SD.open(path,FILE_READ);if(!f)return false;
    uint8_t h[40]{},b[104];bool ok=f.read(h,sizeof(h))==sizeof(h)&&!std::memcmp(h,"RTE1",4)&&get(h+4)==1&&get(h+20)<=2&&get(h+24)<=3&&get(h+28)>=2&&get(h+28)<=routing_point_limit&&get(h+32)<=routing_maneuver_limit;
    unsigned n=get(h+28),m=get(h+32);ok=ok&&f.size()==40+uint64_t(n)*8+uint64_t(m)*104;
    uint32_t sum=hash(2166136261u,h,36);
    for(unsigned i=0;ok&&i<n;++i){ok=f.read(b,8)==8;if(ok){sum=hash(sum,b,8);r.points[i]={signed_get(b),signed_get(b+4),false};}}
    for(unsigned i=0;ok&&i<m;++i){ok=f.read(b,104)==104;if(ok){sum=hash(sum,b,104);ok=get(b)<n&&get(b+4)<=8&&std::memchr(b+8,0,96);if(ok){auto& x=r.maneuvers[i];x.point_index=uint16_t(get(b));x.type=ManeuverType(get(b+4));std::memcpy(x.instruction,b+8,96);}}}
    f.close();if(!ok||sum!=get(h+36))return false;
    r.request_id=get(h+8);r.distance_m=get(h+12);r.duration_s=get(h+16);r.engine=RouteEngine(get(h+20));r.profile=TravelProfile(get(h+24));r.count=n;r.maneuver_count=m;
    if(valid(r))return true;r.count=r.maneuver_count=r.request_id=0;return false;
}
}
bool save_last_route(const CalculatedRoute& r){
    if(!valid(r)||!directory("/maps")||!directory("/maps/routes"))return false;
    auto* check=allocate_calculated_route();if(!check)return false;
    bool main_ok=read_route(saved_route_path,*check),backup_ok=read_route(bak,*check);
    bool ok=true;
    // Preserve the sole recoverable copy before reusing the staging name.
    if(!main_ok&&!backup_ok&&read_route(tmp,*check)){
        ok=remove_if(saved_route_path)&&SD.rename(tmp,saved_route_path);main_ok=ok;
    }
    if(ok)ok=write_route(tmp,r)&&read_route(tmp,*check);
    if(ok&&main_ok)ok=remove_if(bak)&&SD.rename(saved_route_path,bak);
    else if(ok)ok=remove_if(saved_route_path);
    if(ok)ok=SD.rename(tmp,saved_route_path);
    std::free(check);return ok;
}
RoutingStatus load_last_route(CalculatedRoute& r){
    if(read_route(saved_route_path,r)||read_route(bak,r)||read_route(tmp,r))return RoutingStatus::Ready;
    return SD.exists(saved_route_path)||SD.exists(bak)||SD.exists(tmp)?RoutingStatus::Invalid:RoutingStatus::Unavailable;
}
bool delete_last_route(){bool a=remove_if(tmp),b=remove_if(bak),c=remove_if(saved_route_path);return a&&b&&c;}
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
