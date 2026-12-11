#include "panel_maps.h"
#include "map_service_data.h"
#include "storage_manager.h"
#include "webpanel.h"
#include "power_manager.h"
#include "pin_lock_screen.h"
#include "tool_policy.h"
#include "vault_manager.h"
#include <Arduino.h>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <new>
namespace {
using namespace maps;
uint32_t ticket=0,epoch=0,started=0,generation=0;
bool personal=false,approval=false,approved=false;
PanelReply response(int code,const char* msg){PanelReply r;r.status=code;r.body="{\"message\":\"";r.body+=msg;r.body+="\"}";return r;}
bool allowed(){return webpanel_is_running()&&webpanel_access()==PanelAccess::Manage&&!pin_lock_active()&&!power_screen_locked()&&!power_screen_off()&&!power_shutting_down()&&tool_policy_enabled("tool:gps/map");}
void cancel(){if(ticket)maps_query_cancel(ticket);ticket=0;personal=false;}
bool valid_epoch(){return epoch==vault::session_epoch()&&generation==storage_stats().media_generation&&uint32_t(millis()-started)<120000;}
bool parse_uint(const std::string& s,uint32_t& n){n=0;if(s.empty()||s.size()>10)return false;for(char c:s){if(c<'0'||c>'9'||n>(UINT32_MAX-unsigned(c-'0'))/10)return false;n=n*10+unsigned(c-'0');}return true;}
bool coordinates(const std::string& s,RoutePoint& p){double a,b;char extra;return s.size()<80&&std::sscanf(s.c_str(),"%lf,%lf%c",&a,&b,&extra)==2&&route_point(a,b,p);}
void quote(std::string& s,const char* p){s+='"';for(;*p;++p){unsigned char c=*p;if(c=='"'||c=='\\'){s+='\\';s+=char(c);}else if(c<32){char b[7];std::snprintf(b,sizeof(b),"\\u%04x",unsigned(c));s+=b;}else s+=char(c);}s+='"';}
void location(std::string& s,const GeographicLocation& l){s+="{\"id\":"+std::to_string(l.id)+",\"lat_e7\":"+std::to_string(l.point.lat_e7)+",\"lon_e7\":"+std::to_string(l.point.lon_e7)+",\"source\":"+std::to_string(unsigned(l.source))+",\"name\":";quote(s,l.name);s+='}';}
PanelReply begin(const MapQueryRequest& q,bool sensitive){
    if(ticket||approval||pin_challenge_is_active())return response(409,"Maps request busy");
    if(sensitive&&(!approved||!valid_epoch()||!tool_policy_enabled("tool:gps/savedplaces")))return response(403,"Approve personal Maps access on watch first");
    approved=false;epoch=vault::session_epoch();generation=storage_stats().media_generation;started=millis();personal=sensitive;
    auto st=maps_query_start(q,ticket);
    if(st!=MapQueryStatus::Working){cancel();return response(st==MapQueryStatus::Invalid?400:st==MapQueryStatus::Denied?403:409,"Maps query unavailable or busy");}
    PanelReply r;r.status=202;r.body="{\"ticket\":"+std::to_string(ticket)+"}";return r;
}
}
void panel_maps_close(){cancel();approved=false;bool pending=approval;approval=false;if(pending&&pin_challenge_is_active())pin_challenge_back();}
void panel_maps_tick(){if((ticket||approval||approved)&&(!allowed()||!valid_epoch()||((personal||approval||approved)&&!tool_policy_enabled("tool:gps/savedplaces")))){panel_maps_close();return;}if(approval&&!pin_challenge_is_active())approval=false;}
PanelReply panel_maps_dispatch(bool post,const char* path,const std::string& body){
    panel_maps_tick();if(!allowed())return response(403,"Maps unavailable");
    if(!post&&!strcmp(path,"/api/maps/status")&&body.empty()){
        PanelReply r;r.body="{\"available\":true,\"busy\":";r.body+=ticket?"true":"false";r.body+=",\"approval\":";quote(r.body,approval?"pending":approved?"granted":"none");r.body+='}';return r;
    }
    if(!post)return response(404,"Unknown Maps operation");
    if(!strcmp(path,"/api/maps/authorize")&&body.empty()){
        if(ticket||approval||pin_challenge_is_active()||!pin_settings_configured()||!tool_policy_enabled("tool:gps/savedplaces"))return response(409,"Approval unavailable");
        approved=false;approval=true;epoch=vault::session_epoch();generation=storage_stats().media_generation;started=millis();
        if(!pin_challenge_show("Panel: personal Maps data",[](bool ok){approved=approval&&ok&&allowed()&&valid_epoch();approval=false;})){approval=false;return response(409,"Approval unavailable");}
        return response(202,"Approve on watch");
    }
    if(!strcmp(path,"/api/maps/cancel")){uint32_t t;if(!parse_uint(body,t)||!ticket||t!=ticket)return response(404,"Unknown ticket");cancel();return response(200,"Cancelled");}
    if(!strcmp(path,"/api/maps/result")){
        uint32_t t;if(!parse_uint(body,t)||!ticket||t!=ticket)return response(404,"Unknown ticket");
        auto* p=storage_allocate(sizeof(MapQueryResult));if(!p)return response(503,"Memory unavailable");auto* out=new(p) MapQueryResult{};
        auto st=maps_query_poll(ticket,*out);PanelReply r;
        if(st==MapQueryStatus::Working)r=response(202,"Working");
        else{
            ticket=0;personal=false;
            if(st==MapQueryStatus::Ready||st==MapQueryStatus::Partial){
                auto& s=r.body;bool partial=st==MapQueryStatus::Partial||out->truncated;
                if(out->kind==MapQueryKind::SavedPlace){s="{\"place\":";location(s,out->place);}
                else if(out->kind==MapQueryKind::Coverage){s="{\"coverage_known\":";s+=out->coverage_known?"true":"false";s+=",\"covered\":";s+=out->covered?"true":"false";}
                else{bool search=out->kind==MapQueryKind::Search;unsigned count=search?out->search.count:out->source_count,emitted=0;
                    s=search?"{\"hits\":[":"{\"sources\":[";
                    for(unsigned i=0;i<count;++i){size_t mark=s.size();if(i)s+=',';
                        if(search)location(s,out->search.hits[i].location);
                        else{auto& x=out->sources[i];s+="{\"path\":";quote(s,x.path);s+=",\"min_zoom\":"+std::to_string(x.min_zoom)+",\"max_zoom\":"+std::to_string(x.max_zoom)+"}";}
                        if(s.size()>3500){s.resize(mark);partial=true;break;}++emitted;
                    }
                    s+="],\"count\":"+std::to_string(emitted)+",\"total\":"+std::to_string(search?count:out->total_sources);
                }
                s+=",\"partial\":";s+=partial?"true}":"false}";
            }else r=response(st==MapQueryStatus::NotFound?404:st==MapQueryStatus::Denied?403:409,"Maps query failed or cancelled");
        }
        maps_query_release(*out);std::free(out);return r;
    }
    if(!strcmp(path,"/api/maps/open")||!strcmp(path,"/api/maps/show")||!strcmp(path,"/api/maps/navigate")){
        if(pin_challenge_is_active()||approval||ticket)return response(409,"Maps or approval busy");
        MapNavigationRequest q;q.launch.caller=MapCaller::GpsTools;
        bool open=!strcmp(path,"/api/maps/open"),show=!strcmp(path,"/api/maps/show");
        if(open){if(!body.empty())return response(400,"Unexpected body");q.launch.intent=MapIntent::Open;}
        else if(show){q.launch.intent=MapIntent::ShowLocation;if(!coordinates(body,q.launch.location))return response(400,"Invalid coordinates");}
        else{
            auto split=body.find('\n');if(split==body.npos||!coordinates(body.substr(0,split),q.launch.location))return response(400,"Invalid destination");
            auto options=body.substr(split+1);if(options.size()!=3||options[1]!=','||options[0]<'0'||options[0]>'3'||(options[2]!='0'&&options[2]!='1'))return response(400,"Invalid profile or mode");
            q.launch.intent=MapIntent::Navigate;q.profile=TravelProfile(options[0]-'0');q.mode=options[2]=='1'?MapNavigationMode::CalculateOffline:MapNavigationMode::Direct;
        }
        approved=false;
        auto st=q.launch.intent==MapIntent::Navigate?maps_navigate(q):maps_open(q.launch);
        return response(st==MapServiceStatus::Ready?200:st==MapServiceStatus::Denied?403:409,map_service_status_name(st));
    }
    MapQueryRequest q;
    if(!strcmp(path,"/api/maps/search")||!strcmp(path,"/api/maps/personal-search")){
        if(body.empty()||body.size()>=sizeof(q.search.query)||body.find_first_of("\r\n")!=body.npos)return response(400,"Invalid search");
        bool sensitive=!strcmp(path,"/api/maps/personal-search");q.search.filter=sensitive?SearchFilter::Personal:SearchFilter::MapData;std::memcpy(q.search.query,body.data(),body.size());return begin(q,sensitive);
    }
    if(!strcmp(path,"/api/maps/place")){q.kind=MapQueryKind::SavedPlace;if(!parse_uint(body,q.saved_id)||!q.saved_id)return response(400,"Invalid place ID");return begin(q,true);}
    if(!strcmp(path,"/api/maps/sources")&&body.empty()){q.kind=MapQueryKind::Sources;return begin(q,false);}
    if(!strcmp(path,"/api/maps/coverage")){q.kind=MapQueryKind::Coverage;auto split=body.find('\n');uint32_t z;if(split==body.npos||!coordinates(body.substr(0,split),q.point)||!parse_uint(body.substr(split+1),z)||z>22)return response(400,"Invalid coverage request");q.zoom=z;return begin(q,false);}
    return response(404,"Unknown Maps operation");
}
