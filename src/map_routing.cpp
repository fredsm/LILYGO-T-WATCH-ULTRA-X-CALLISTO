#include "map_routing.h"
#include "storage_manager.h"
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <cmath>
#include <new>
#include <initializer_list>
namespace maps {
namespace {
bool point_ok(const RoutePoint& p){return p.lat_e7>=-900000000&&p.lat_e7<=900000000&&p.lon_e7>=-1800000000&&p.lon_e7<=1800000000;}
bool instruction_ok(const char* s,size_t n){auto* end=static_cast<const char*>(std::memchr(s,0,n));if(!end)return false;for(;s<end;++s)if(static_cast<unsigned char>(*s)<32||*s==127)return false;return true;}
struct Json{
    const char* p;const char* end;
    void ws(){while(p<end&&(*p==' '||*p=='\t'||*p=='\r'||*p=='\n'))++p;}
    bool take(char c){ws();if(p==end||*p!=c)return false;++p;return true;}
    bool str(char* out,size_t cap){if(!take('"'))return false;size_t n=0;while(p<end){unsigned char c=*p++;if(c=='"'){if(out)out[n]=0;return true;}if(c=='\\'){if(p==end)return false;c=*p++;if(c=='u'){for(unsigned i=0;i<4;++i){if(p==end||!((*p>='0'&&*p<='9')||(*p>='a'&&*p<='f')||(*p>='A'&&*p<='F')))return false;++p;}c='?';}else if(c!='\\'&&c!='"'&&c!='/')return false;}if(c<32||c==127)return false;if(out){if(n+1>=cap)return false;out[n++]=c;}}return false;}
    bool num(double& out){ws();const char* start=p;if(p<end&&*p=='-')++p;if(p==end||*p<'0'||*p>'9')return false;if(*p=='0')++p;else while(p<end&&*p>='0'&&*p<='9')++p;if(p<end&&*p=='.'){++p;const char* a=p;while(p<end&&*p>='0'&&*p<='9')++p;if(a==p)return false;}if(p<end&&(*p=='e'||*p=='E')){++p;if(p<end&&(*p=='+'||*p=='-'))++p;const char* a=p;while(p<end&&*p>='0'&&*p<='9')++p;if(a==p)return false;}size_t n=p-start;if(n>=48)return false;char b[48];std::memcpy(b,start,n);b[n]=0;char* stop;out=std::strtod(b,&stop);return *stop==0&&std::isfinite(out);}
    bool uint(uint32_t& v){double d;if(!num(d)||d<0||d>UINT32_MAX||std::floor(d)!=d)return false;v=uint32_t(d);return true;}
    bool skip(unsigned depth=0){if(depth>=12)return false;ws();if(p==end)return false;if(*p=='"')return str(nullptr,0);if(*p=='{'||*p=='['){bool object=*p++=='{';char close=object?'}':']';if(take(close))return true;do{if(object&&(!str(nullptr,0)||!take(':')))return false;if(!skip(depth+1))return false;if(take(close))return true;}while(take(','));return false;}for(const char* s:{"true","false","null"}){size_t n=std::strlen(s);if(size_t(end-p)>=n&&!std::memcmp(p,s,n)){p+=n;return true;}}double d;return num(d);}
};
bool geometry(Json& j,CalculatedRoute& r,unsigned max){if(!j.take('{'))return false;unsigned seen=0;do{char key[32];if(!j.str(key,sizeof(key))||!j.take(':'))return false;if(!std::strcmp(key,"type")){char t[24];if(seen&1||!j.str(t,sizeof(t))||std::strcmp(t,"LineString"))return false;seen|=1;}else if(!std::strcmp(key,"coordinates")){if(seen&2||!j.take('['))return false;seen|=2;do{double lon,lat;if(r.count>=max||!j.take('[')||!j.num(lon)||!j.take(',')||!j.num(lat)||!j.take(']')||!route_point(lat,lon,r.points[r.count]))return false;++r.count;if(j.take(']'))break;if(!j.take(','))return false;}while(true);}else if(!j.skip())return false;if(j.take('}'))return seen==3;}while(j.take(','));return false;}
bool maneuvers(Json& j,CalculatedRoute& r){if(!j.take('['))return false;if(j.take(']'))return true;do{if(r.maneuver_count>=routing_maneuver_limit||!j.take('{'))return false;Maneuver m;unsigned seen=0;do{char key[32];if(!j.str(key,sizeof(key))||!j.take(':'))return false;if(!std::strcmp(key,"point_index")){uint32_t n;if(seen&1||!j.uint(n)||n>=routing_point_limit)return false;m.point_index=n;seen|=1;}else if(!std::strcmp(key,"instruction")){if(seen&2||!j.str(m.instruction,sizeof(m.instruction)))return false;seen|=2;}else if(!std::strcmp(key,"type")){char t[32];if(seen&4||!j.str(t,sizeof(t)))return false;const char* names[]={"start","continue","turn_left","turn_right","slight_left","slight_right","uturn","roundabout","arrive"};m.type=ManeuverType::Continue;for(unsigned i=0;i<9;++i)if(!std::strcmp(t,names[i]))m.type=ManeuverType(i);seen|=4;}else if(!j.skip())return false;if(j.take('}'))break;if(!j.take(','))return false;}while(true);if(!(seen&1))return false;r.maneuvers[r.maneuver_count++]=m;if(j.take(']'))return true;}while(j.take(','));return false;}
}
bool valid_routing_request(const RoutingRequest& r){if(!r.id||unsigned(r.profile)>3||r.via_count>routing_via_limit||r.max_points<2||r.max_points>routing_point_limit||!point_ok(r.origin.point)||!point_ok(r.destination.point))return false;for(unsigned i=0;i<r.via_count;++i)if(!point_ok(r.via[i].point))return false;return true;}
bool valid_calculated_route(const RoutingRequest& q,const CalculatedRoute& r){
    if(!valid_routing_request(q)||r.request_id!=q.id||r.profile!=q.profile||unsigned(r.engine)>2||r.count<2||r.count>q.max_points||r.maneuver_count>routing_maneuver_limit)return false;
    for(unsigned i=0;i<r.count;++i)if(!point_ok(r.points[i])||(i&&r.points[i].starts_segment))return false;
    // Endpoints may snap to a nearby routable trail, but never silently substitute a remote destination.
    if(route_distance(route_coordinate(q.origin.point),route_coordinate(r.points[0]))>1000||route_distance(route_coordinate(q.destination.point),route_coordinate(r.points[r.count-1]))>1000)return false;
    for(unsigned i=0;i<r.maneuver_count;++i){auto& m=r.maneuvers[i];if(m.point_index>=r.count||unsigned(m.type)>8||(i&&m.point_index<r.maneuvers[i-1].point_index)||!instruction_ok(m.instruction,sizeof(m.instruction)))return false;}return true;
}
CalculatedRoute* allocate_calculated_route(){auto* p=storage_allocate(sizeof(CalculatedRoute));return p?new(p) CalculatedRoute{}:nullptr;}
const char* travel_profile_name(TravelProfile p){const char* names[]={"hiking","walking","cycling","driving"};return unsigned(p)<4?names[unsigned(p)]:"unknown";}
const char* routing_status_name(RoutingStatus s){const char* names[]={"Idle","Calculating","Ready","No route","Invalid route","Unavailable","Cancelled","Timeout","Limit exceeded","Transport error","Access denied"};return unsigned(s)<11?names[unsigned(s)]:"Unknown";}
bool encode_routing_request(const RoutingRequest& r,char* out,size_t cap){
    if(!out||!cap||!valid_routing_request(r))return false;size_t used=0;
    auto add=[&](const char* fmt,auto... args){int n=std::snprintf(out+used,cap-used,fmt,args...);if(n<0||size_t(n)>=cap-used)return false;used+=n;return true;};
    auto point=[&](const RoutePoint& p){return add("{\"lat\":%.7f,\"lon\":%.7f}",p.lat_e7/1e7,p.lon_e7/1e7);};
    if(!add("{\"version\":1,\"request_id\":%lu,\"profile\":\"%s\",\"origin\":",(unsigned long)r.id,travel_profile_name(r.profile))||!point(r.origin.point)||!add(",\"destination\":")||!point(r.destination.point)||!add(",\"via\":["))return false;
    for(unsigned i=0;i<r.via_count;++i)if((i&&!add(","))||!point(r.via[i].point))return false;
    return add("],\"options\":{\"avoid_highways\":%s,\"prefer_trails\":%s,\"max_points\":%u}}",r.avoid_highways?"true":"false",r.prefer_trails?"true":"false",r.max_points);
}
RoutingStatus decode_routing_response(const RoutingRequest& q,const char* data,size_t size,CalculatedRoute& r){
    r.count=r.maneuver_count=0;r.request_id=0;r.distance_m=r.duration_s=0;r.profile=q.profile;r.engine=RouteEngine::Delegated;
    if(!valid_routing_request(q)||!data||!size||size>routing_response_limit)return RoutingStatus::Invalid;
    Json j{data,data+size};unsigned seen=0;char status[24]{};bool ok=j.take('{');
    while(ok){char key[32];if(!j.str(key,sizeof(key))||!j.take(':')){ok=false;break;}
        unsigned bit=0;bool good=false;
        if(!std::strcmp(key,"version")){uint32_t v;bit=1;good=j.uint(v)&&v==1;}
        else if(!std::strcmp(key,"request_id")){bit=2;good=j.uint(r.request_id);}
        else if(!std::strcmp(key,"status")){bit=4;good=j.str(status,sizeof(status));}
        else if(!std::strcmp(key,"distance_m")){bit=8;good=j.uint(r.distance_m);}
        else if(!std::strcmp(key,"duration_s")){bit=16;good=j.uint(r.duration_s);}
        else if(!std::strcmp(key,"geometry")){bit=32;good=geometry(j,r,q.max_points);}
        else if(!std::strcmp(key,"maneuvers")){bit=64;good=maneuvers(j,r);}
        else good=j.skip();
        if(!good||(bit&&(seen&bit))){ok=false;break;}seen|=bit;if(j.take('}'))break;if(!j.take(',')){ok=false;break;}
    }
    j.ws();if(ok&&j.p==j.end&&(seen&7)==7&&r.request_id==q.id&&!std::strcmp(status,"no_route")){r.count=r.maneuver_count=0;return RoutingStatus::NoRoute;}
    if(!ok||j.p!=j.end||(seen&63)!=63||std::strcmp(status,"ok")||!valid_calculated_route(q,r)){r.count=r.maneuver_count=0;return RoutingStatus::Invalid;}return RoutingStatus::Ready;
}
}
