#include "map_routing.h"
#include "map_json.h"
#include "storage_manager.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cmath>
namespace maps {
namespace {
bool point_near(const RoutePoint& a,const RoutePoint& b,double m){return route_distance(route_coordinate(a),route_coordinate(b))<=m;}
ManeuverType valhalla_type(uint32_t t){
    switch(t){
        case 1:case 2:case 3:return ManeuverType::Start;
        case 4:case 5:case 6:return ManeuverType::Arrive;
        case 9:case 18:case 23:case 37:return ManeuverType::SlightRight;
        case 10:case 11:case 20:return ManeuverType::Right;
        case 12:case 13:return ManeuverType::UTurn;
        case 14:case 15:case 21:return ManeuverType::Left;
        case 16:case 19:case 24:case 38:return ManeuverType::SlightLeft;
        case 26:case 27:return ManeuverType::Roundabout;
        default:return ManeuverType::Continue;
    }
}
// A JSON string slice is decoded into a bounded free-compatible PSRAM buffer.
// Valhalla encodes precision-six lat/lon deltas using the standard polyline alphabet.
bool delta(const char*& p,const char* end,int64_t& value){
    uint64_t v=0;for(unsigned shift=0;shift<=30;shift+=5){if(p==end)return false;unsigned char c=*p++;if(c<63||c>126)return false;unsigned b=c-63;v|=uint64_t(b&31)<<shift;if(!(b&32)){if(v>UINT32_MAX)return false;value=int64_t(v>>1)^-int64_t(v&1);return true;}}return false;
}
bool shape(Json j,CalculatedRoute& r,unsigned cap,unsigned& base,unsigned& n){
    constexpr size_t bytes=routing_point_limit*14+1;
    auto* text=static_cast<char*>(storage_allocate(bytes));if(!text)return false;
    bool ok=j.str(text,bytes);const char* p=text,*end=ok?text+std::strlen(text):text;int64_t lat=0,lon=0;n=0;base=r.count?r.count-1:0;
    while(ok&&p<end){int64_t a,b;if(!delta(p,end,a)||!delta(p,end,b)){ok=false;break;}lat+=a;lon+=b;RoutePoint point;
        if(lat<-90000000||lat>90000000||lon<-180000000||lon>180000000||!route_point(lat/1e6,lon/1e6,point)){ok=false;break;}
        if(!n&&r.count){if(!point_near(r.points[r.count-1],point,5)){ok=false;break;}}
        else {if(r.count>=cap){ok=false;break;}r.points[r.count++]=point;}++n;
    }
    std::free(text);return ok&&n>=2;
}
bool maneuver_list(Json j,CalculatedRoute& r,unsigned base,unsigned n,bool final_leg){
    if(!j.take('['))return false;if(j.take(']'))return true;
    do{if(!j.take('{'))return false;uint32_t begin=0,end=0,type=0;Maneuver m;unsigned seen=0;
        do{char key[64];if(!j.str(key,sizeof(key))||!j.take(':'))return false;unsigned bit=0;bool ok=false;
            if(!std::strcmp(key,"begin_shape_index")){bit=1;ok=j.uint(begin);}
            else if(!std::strcmp(key,"end_shape_index")){bit=2;ok=j.uint(end);}
            else if(!std::strcmp(key,"type")){bit=4;ok=j.uint(type);}
            else if(!std::strcmp(key,"instruction")){bit=8;ok=j.str(m.instruction,sizeof(m.instruction),true);}
            else ok=j.skip();if(!ok||(bit&&(seen&bit)))return false;seen|=bit;if(j.take('}'))break;if(!j.take(','))return false;
        }while(true);
        if((seen&7)!=7||begin>end||end>=n||base+begin>=r.count)return false;
        m.point_index=uint16_t(base+begin);m.type=valhalla_type(type);
        if(!final_leg&&m.type==ManeuverType::Arrive)m.type=ManeuverType::Continue;
        if(base&&m.type==ManeuverType::Start)m.type=ManeuverType::Continue;
        if(r.maneuver_count>=routing_maneuver_limit||(r.maneuver_count&&m.point_index<r.maneuvers[r.maneuver_count-1].point_index))return false;
        r.maneuvers[r.maneuver_count++]=m;if(j.take(']'))return true;
    }while(j.take(','));return false;
}
bool leg(Json& j,const RoutingRequest& q,CalculatedRoute& r,unsigned i){
    if(!j.take('{'))return false;Json s{nullptr,nullptr},m{nullptr,nullptr};unsigned seen=0;
    do{char key[64];if(!j.str(key,sizeof(key))||!j.take(':'))return false;unsigned bit=0;
        if(!std::strcmp(key,"shape")){s=j;bit=1;}else if(!std::strcmp(key,"maneuvers")){m=j;bit=2;}
        if((bit&&(seen&bit))||!j.skip())return false;seen|=bit;if(j.take('}'))break;if(!j.take(','))return false;
    }while(true);
    unsigned base=0,n=0;if(!(seen&1)||!shape(s,r,q.max_points,base,n))return false;
    auto& from=i?q.via[i-1].point:q.origin.point;auto& to=i<q.via_count?q.via[i].point:q.destination.point;
    if(!point_near(from,r.points[base],1000)||!point_near(to,r.points[r.count-1],1000))return false;
    return !(seen&2)||maneuver_list(m,r,base,n,i==q.via_count);
}
bool summary(Json& j,double& length,double& time){
    if(!j.take('{'))return false;unsigned seen=0;do{char key[64];if(!j.str(key,sizeof(key))||!j.take(':'))return false;unsigned bit=0;bool ok;
        if(!std::strcmp(key,"length")){bit=1;ok=j.num(length)&&length>=0;}
        else if(!std::strcmp(key,"time")){bit=2;ok=j.num(time)&&time>=0;}
        else ok=j.skip();if(!ok||(bit&&(seen&bit)))return false;seen|=bit;if(j.take('}'))return seen==3;
    }while(j.take(','));return false;
}
bool trip(Json& j,const RoutingRequest& q,CalculatedRoute& r){
    if(!j.take('{'))return false;unsigned seen=0;double length=0,time=0;char units[24]{};uint32_t status=1;
    do{char key[64];if(!j.str(key,sizeof(key))||!j.take(':'))return false;unsigned bit=0;bool ok=false;
        if(!std::strcmp(key,"status")){bit=1;ok=j.uint(status);}
        else if(!std::strcmp(key,"units")){bit=2;ok=j.str(units,sizeof(units));}
        else if(!std::strcmp(key,"summary")){bit=4;ok=summary(j,length,time);}
        else if(!std::strcmp(key,"legs")){bit=8;if(seen&bit||!j.take('['))return false;unsigned n=0;do{if(n>q.via_count||!leg(j,q,r,n++))return false;if(j.take(']')){ok=n==q.via_count+1;break;}}while(j.take(','));}
        else ok=j.skip();if(!ok||(bit&&(seen&bit)))return false;seen|=bit;if(j.take('}'))break;if(!j.take(','))return false;
    }while(true);
    if(seen!=15||status||time>UINT32_MAX)return false;double scale=!std::strcmp(units,"kilometers")?1000:!std::strcmp(units,"miles")?1609.344:0;
    if(!scale||length*scale>UINT32_MAX)return false;r.distance_m=uint32_t(std::round(length*scale));r.duration_s=uint32_t(std::round(time));return true;
}
}
bool encode_valhalla_request(const RoutingRequest& r,char* out,size_t cap){
    if(!out||!cap||!valid_routing_request(r))return false;size_t used=0;
    auto add=[&](const char* fmt,auto... args){int n=std::snprintf(out+used,cap-used,fmt,args...);if(n<0||size_t(n)>=cap-used)return false;used+=n;return true;};
    auto point=[&](const RoutePoint& p){return add("{\"lat\":%.7f,\"lon\":%.7f,\"type\":\"break\"}",p.lat_e7/1e7,p.lon_e7/1e7);};
    const char* costing=r.profile==TravelProfile::Driving?"auto":r.profile==TravelProfile::Cycling?"bicycle":"pedestrian";
    if(!add("{\"locations\":[")||!point(r.origin.point))return false;
    for(unsigned i=0;i<r.via_count;++i)if(!add(",")||!point(r.via[i].point))return false;
    if(!add(",")||!point(r.destination.point)||!add("],\"costing\":\"%s\",\"units\":\"kilometers\",\"format\":\"json\"",costing))return false;
    if(r.profile==TravelProfile::Driving&&r.avoid_highways&&!add(",\"costing_options\":{\"auto\":{\"use_highways\":0}}"))return false;
    if((r.profile==TravelProfile::Hiking||r.profile==TravelProfile::Walking)&&r.prefer_trails&&!add(",\"costing_options\":{\"pedestrian\":{\"use_tracks\":1}}"))return false;
    if(r.profile==TravelProfile::Cycling&&r.prefer_trails&&!add(",\"costing_options\":{\"bicycle\":{\"use_roads\":0}}"))return false;
    return add("}");
}
RoutingStatus decode_valhalla_response(const RoutingRequest& q,const char* data,size_t size,CalculatedRoute& r){
    r.count=r.maneuver_count=0;r.request_id=q.id;r.distance_m=r.duration_s=0;r.profile=q.profile;r.engine=RouteEngine::Delegated;
    if(!valid_routing_request(q)||!data||!size||size>routing_response_limit)return RoutingStatus::Invalid;
    Json j{data,data+size};bool parsed=false;uint32_t error=0;bool seen_error=false,ok=j.take('{');
    while(ok){char key[64];if(!j.str(key,sizeof(key))||!j.take(':')){ok=false;break;}
        if(!std::strcmp(key,"trip")){if(parsed||!trip(j,q,r)){ok=false;break;}parsed=true;}
        else if(!std::strcmp(key,"error_code")){if(seen_error||!j.uint(error)){ok=false;break;}seen_error=true;}
        else if(!j.skip()){ok=false;break;}if(j.take('}'))break;if(!j.take(',')){ok=false;break;}
    }
    j.ws();if(ok&&j.p==j.end&&parsed&&!seen_error&&valid_calculated_route(q,r))return RoutingStatus::Ready;
    r.count=r.maneuver_count=0;
    if(ok&&j.p==j.end&&!parsed&&seen_error&&(error==442||error==443))return RoutingStatus::NoRoute;
    return RoutingStatus::Invalid;
}
}
