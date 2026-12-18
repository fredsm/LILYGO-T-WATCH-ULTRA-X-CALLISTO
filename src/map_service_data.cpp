#include "map_service_data.h"
#include "map_route_store.h"
#include "storage_manager.h"
#include "tool_policy.h"
#include "power_manager.h"
#include "vault_manager.h"
#include "gps_manager.h"
#include <Arduino.h>
#include <atomic>
#include <cstring>
#include <cstdlib>
#include <new>
#include <cmath>
namespace maps {
namespace {
MapQueryResult* result=nullptr;
uint32_t serial=0,generation=0,epoch=0,started=0;
bool personal_query=false;
std::atomic<bool> done{false},cancelled{false};
bool coordinate(const RoutePoint& p){return !p.starts_segment&&p.lat_e7>=-900000000&&p.lat_e7<=900000000&&p.lon_e7>=-1800000000&&p.lon_e7<=1800000000;}
bool allowed(){return tool_policy_enabled("tool:gps/map")&&!power_screen_locked()&&!power_screen_off()&&!power_shutting_down();}
bool stop(void*){return cancelled.load()||generation!=storage_stats().media_generation||epoch!=vault::session_epoch();}
void discard(){if(result){maps_query_release(*result);std::free(result);result=nullptr;}}
void complete(bool ok){if(!ok)cancelled.store(true);done.store(true,std::memory_order_release);}
bool work(const char*,const void* data,size_t size){
    if(size!=sizeof(MapQueryRequest)||stop(nullptr)||!result)return false;
    auto& q=*static_cast<const MapQueryRequest*>(data);auto& r=*result;
    r.status=MapQueryStatus::Ready;
    if(q.kind==MapQueryKind::Search){
        GeographicLocation l;if(search_coordinate(q.search.query,l))search_add_location(q.search,r.search,l);
        search_sd_sources(q.search,r.search,stop,nullptr);
        if(r.search.sd_unavailable||r.search.places_unavailable||r.search.waypoints_unavailable||r.search.report.invalid||r.search.report.limited)r.status=MapQueryStatus::Partial;
        return true;
    }
    StorageAccess access;if(!access){r.status=MapQueryStatus::Unavailable;return true;}
    if(q.kind==MapQueryKind::SavedPlace){
        auto* db=allocate_saved_places();if(!db){r.status=MapQueryStatus::Unavailable;return true;}
        auto st=load_saved_places(*db);
        if(st==PlacesStatus::Ready||st==PlacesStatus::Recovered||st==PlacesStatus::Empty){
            auto* p=find_saved_place(*db,q.saved_id);if(p)r.place=saved_location(*p);else r.status=MapQueryStatus::NotFound;
        }else r.status=MapQueryStatus::Unavailable;
        encryption::clear(db,sizeof(*db));std::free(db);return true;
    }
    if(q.kind==MapQueryKind::OfflineRoute){
        r.route=allocate_calculated_route();if(!r.route){r.status=MapQueryStatus::Unavailable;return true;}
        r.routing_status=calculate_discovered_route(q.routing,*r.route,stop,nullptr);
        if(r.routing_status!=RoutingStatus::Ready){std::free(r.route);r.route=nullptr;r.status=r.routing_status==RoutingStatus::NoRoute?MapQueryStatus::NotFound:MapQueryStatus::Unavailable;}
        return true;
    }
    // Read only the existing library index. No refresh, tile fetch, or cache write.
    auto* mem=storage_allocate(sizeof(LibraryIndex));if(!mem){r.status=MapQueryStatus::Unavailable;return true;}
    auto* index=new(mem) LibraryIndex{};
    if(!read_library_index(*index)){std::free(index);r.status=MapQueryStatus::Unavailable;return true;}
    auto c=route_coordinate(q.point);bool unknown=false;
    for(unsigned i=0;i<index->count&&!stop(nullptr);++i){
        auto& entry=index->entries[i];if(entry.status!=LibraryStatus::Compatible||entry.kind!=LayerKind::Archive)continue;
        auto& p=entry.pack;++r.total_sources;
        if(q.kind==MapQueryKind::Sources&&r.source_count<service_source_limit){
            auto& s=r.sources[r.source_count++];std::memcpy(s.path,p.path,sizeof(s.path));s.path[sizeof(s.path)-1]=0;s.min_zoom=p.min_zoom;s.max_zoom=p.max_zoom;s.tile_type=p.tile_type;s.bounded=p.bounded;
        }
        if(q.kind==MapQueryKind::Coverage&&q.zoom>=p.min_zoom&&q.zoom<=p.max_zoom){
            if(!p.bounded){unknown=true;continue;}
            bool lon=p.west<=p.east?(c.lon>=p.west&&c.lon<=p.east):(c.lon>=p.west||c.lon<=p.east);
            if(lon&&c.lat>=p.south&&c.lat<=p.north)r.covered=true;
        }
    }
    r.truncated=index->truncated||(q.kind==MapQueryKind::Sources&&r.total_sources>r.source_count);
    r.coverage_known=r.covered||(!unknown&&!index->truncated);
    if(r.truncated||(q.kind==MapQueryKind::Coverage&&!r.coverage_known))r.status=MapQueryStatus::Partial;
    std::free(index);return true;
}
}
bool valid_map_query(const MapQueryRequest& q){
    if(unsigned(q.kind)>unsigned(MapQueryKind::OfflineRoute))return false;
    switch(q.kind){
    case MapQueryKind::Search:return std::memchr(q.search.query,0,sizeof(q.search.query))&&unsigned(q.search.filter)<=unsigned(SearchFilter::Imported)&&(!q.search.has_nearby||coordinate(q.search.nearby));
    case MapQueryKind::SavedPlace:return q.saved_id!=0;
    case MapQueryKind::Coverage:return coordinate(q.point)&&q.zoom<=max_zoom;
    case MapQueryKind::OfflineRoute:return valid_routing_request(q.routing);
    default:return true;
    }
}
bool maps_location(MapLocationSnapshot& out){
    out=MapLocationSnapshot{};if(!allowed()||!tool_policy_enabled("tool:gps/status"))return false;
    auto f=gps_manager_internal_fix();uint32_t now=millis();
    if(gps_manager_powered()&&f.fresh(now,5000)&&f.satellites>=4&&route_point(f.lat,f.lon,out.point)){out.live=true;out.age_ms=now-f.fix_ms;return true;}
    f=gps_snapshot_last_known();if(!f.valid||!route_point(f.lat,f.lon,out.point))return false;
    out.age_ms=now-f.fix_ms;return true;
}
bool maps_measure(const RoutePoint& a,const RoutePoint& b,double& d,double& bearing){
    d=bearing=0;if(!coordinate(a)||!coordinate(b))return false;
    auto x=route_coordinate(a),y=route_coordinate(b);d=route_distance(x,y);
    constexpr double rad=map_geometry::pi/180.0;
    double dl=(y.lon-x.lon)*rad,lat1=x.lat*rad,lat2=y.lat*rad;
    bearing=std::fmod(std::atan2(std::sin(dl)*std::cos(lat2),std::cos(lat1)*std::sin(lat2)-std::sin(lat1)*std::cos(lat2)*std::cos(dl))/rad+360.0,360.0);
    return std::isfinite(d)&&std::isfinite(bearing);
}
void maps_query_release(MapQueryResult& r){
    if(r.route){encryption::clear(r.route,sizeof(*r.route));std::free(r.route);r.route=nullptr;}
    encryption::clear(&r,sizeof(r));
}
void maps_query_tick(){
    if(!result)return;
    if(!allowed()||stop(nullptr)||uint32_t(millis()-started)>=120000||
       (personal_query&&!tool_policy_enabled("tool:gps/savedplaces")))cancelled.store(true);
    if(cancelled.load()&&done.load(std::memory_order_acquire))discard();
}
MapQueryStatus maps_query_start(const MapQueryRequest& q,uint32_t& ticket){
    maps_query_tick();ticket=0;if(!valid_map_query(q))return MapQueryStatus::Invalid;
    if(!allowed()||(q.kind==MapQueryKind::SavedPlace&&!tool_policy_enabled("tool:gps/savedplaces")))return MapQueryStatus::Denied;
    if(result&&done.load(std::memory_order_acquire)&&(stop(nullptr)||uint32_t(millis()-started)>120000))discard();
    if(result)return MapQueryStatus::Busy;
    auto stats=storage_stats();if(!stats.accepting)return MapQueryStatus::Unavailable;
    auto* mem=storage_allocate(sizeof(MapQueryResult));if(!mem)return MapQueryStatus::Unavailable;
    result=new(mem) MapQueryResult{};result->kind=q.kind;
    auto* payload=storage_allocate(sizeof(MapQueryRequest)<1024?1024:sizeof(MapQueryRequest));
    if(!payload){discard();return MapQueryStatus::Unavailable;}
    new(payload) MapQueryRequest(q);
    personal_query=q.kind==MapQueryKind::SavedPlace||(q.kind==MapQueryKind::Search&&(q.search.filter==SearchFilter::Personal||q.search.filter==SearchFilter::All));
    generation=stats.media_generation;epoch=vault::session_epoch();started=millis();cancelled.store(false);done.store(false);
    if(!storage_submit_owned_completion("/maps",payload,sizeof(MapQueryRequest),work,generation,complete)){discard();return MapQueryStatus::Unavailable;}
    if(!++serial)++serial;ticket=serial;return MapQueryStatus::Working;
}
MapQueryStatus maps_query_poll(uint32_t ticket,MapQueryResult& out){
    if(!result||!ticket||ticket!=serial)return MapQueryStatus::Invalid;
    if(!allowed()||(personal_query&&!tool_policy_enabled("tool:gps/savedplaces"))||uint32_t(millis()-started)>120000)cancelled.store(true);
    if(!done.load(std::memory_order_acquire))return MapQueryStatus::Working;
    if(stop(nullptr)){discard();return MapQueryStatus::Cancelled;}
    out=*result;result->route=nullptr;auto s=out.status;discard();return s;
}
void maps_query_cancel(uint32_t ticket){if(result&&ticket&&ticket==serial){cancelled.store(true);if(done.load(std::memory_order_acquire))discard();}}
}
