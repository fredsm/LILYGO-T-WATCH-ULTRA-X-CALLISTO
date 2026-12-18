#include "map_search.h"
#include "storage_manager.h"
#include "secure_storage.h"
#include "waypoint_groups.h"
#include "tool_policy.h"
#include <SD.h>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <cmath>
namespace maps {
namespace {
unsigned char lower(unsigned char c){return c>='A'&&c<='Z'?c+32:c;}
bool match(const char* t,const char* q,bool exact=false){if(!*q)return !exact||!*t;for(auto p=t;*p;++p){auto a=p,b=q;while(*a&&*b&&lower(*a)==lower(*b)){++a;++b;}if(!*b&&(!exact||(!*a&&p==t)))return true;if(exact)break;}return false;}
bool personal(LocationSource s){return s==LocationSource::Saved||s==LocationSource::Waypoint||s==LocationSource::Car||s==LocationSource::History;}
bool permits(SearchFilter f,LocationSource s){return f==SearchFilter::All||(f==SearchFilter::Personal&&personal(s))||(f==SearchFilter::MapData&&s==LocationSource::Map)||(f==SearchFilter::Imported&&s==LocationSource::Imported);}
void distance(const SearchRequest& r,SearchHit& h){if(r.has_nearby){auto d=route_distance(route_coordinate(r.nearby),route_coordinate(h.location.point));if(std::isfinite(d)&&d>=0&&d<UINT32_MAX)h.distance_m=uint32_t(d);}}
void saved(const SearchRequest& r,SearchResults& out){
    if(!tool_policy_enabled("tool:gps/savedplaces"))return;auto* db=allocate_saved_places();if(!db){out.places_unavailable=true;return;}
    auto st=load_saved_places(*db);if(st==PlacesStatus::Ready||st==PlacesStatus::Recovered||st==PlacesStatus::Empty){
        auto* ids=static_cast<uint32_t*>(storage_allocate(saved_place_limit*sizeof(uint32_t)));
        if(ids){unsigned n=search_saved_places(*db,r.query,ids,saved_place_limit);for(unsigned i=0;i<n;++i){auto* p=find_saved_place(*db,ids[i]);if(!p)continue;SearchHit h;h.location=saved_location(*p);std::snprintf(h.address,sizeof(h.address),"%s",p->address);std::snprintf(h.category,sizeof(h.category),"%s",p->category);
            h.score=uint16_t(200+(match(p->name,r.query,true)?100:match(p->name,r.query)?70:match(p->address,r.query)?50:match(p->category,r.query)||match(p->tags,r.query)?30:10)+(p->favorite?5:0));distance(r,h);merge_search_hit(out.hits,search_result_limit,out.count,h);}std::free(ids);}
        else out.places_unavailable=true;
    }else out.places_unavailable=true;std::free(db);
}
void search_waypoints(const SearchRequest& r,SearchResults& out,SearchCancel cancel,void* ctx){
    if(!tool_policy_enabled("tool:gps/waypoints"))return;
    auto* group=waypoints::allocate();if(!group){out.waypoints_unavailable=true;return;}
    for(unsigned page=0;page<=1024;++page){waypoints::Page list;if(waypoints::list(page,list)!=vault::Result::Ok){out.waypoints_unavailable=true;break;}
        for(unsigned i=0;i<list.count;++i){if(cancel&&cancel(ctx)){out.report.cancelled=true;break;}auto rc=waypoints::read(list.names[i],*group);if(rc!=vault::Result::Ok){out.waypoints_unavailable=true;continue;}
            for(unsigned j=0;j<group->count;++j){const auto& p=group->points[j];GeographicLocation l;l.source=LocationSource::Waypoint;std::snprintf(l.name,sizeof(l.name),"%s",p.name);if(route_point(p.lat,p.lon,l.point))search_add_location(r,out,l,list.names[i],list.names[i]);}
        }if(out.report.cancelled||!list.more)break;
    }waypoints::release(group);
}
void indexes(const SearchRequest& r,SearchResults& out,SearchCancel cancel,void* ctx){
    if(!r.query[0])return;
    unsigned visited=0;auto one=[&](const char* path){if(!valid_search_index_path(path))return;if(visited>=16){out.report.limited=true;return;}if(cancel&&cancel(ctx)){out.report.cancelled=true;return;}++visited;search_index_file(path,r.query,r.has_nearby?&r.nearby:nullptr,out.hits,search_result_limit,out.count,out.report,cancel,ctx);};
#ifdef TWATCH_SIMULATOR
    for(const auto& file:sim_sd_files){if(out.report.cancelled||out.report.limited)break;one(file.first.c_str());}
#else
    auto dir=SD.open(search_index_root,FILE_READ);if(!dir||!dir.isDirectory())return;
    for(auto f=dir.openNextFile();f;f=dir.openNextFile()){
        char path[scope_path_capacity];bool file=!f.isDirectory();auto* name=f.name();auto* slash=std::strrchr(name,'/');int n=std::snprintf(path,sizeof(path),"%s/%s",search_index_root,slash?slash+1:name);f.close();
        if(file&&n>0&&size_t(n)<sizeof(path))one(path);if(out.report.cancelled||out.report.limited)break;
    }dir.close();
#endif
}
}
const char* search_source_name(LocationSource s){switch(s){case LocationSource::Saved:return "Saved place";case LocationSource::Waypoint:return "GPS waypoint";case LocationSource::History:return "GPS history";case LocationSource::Car:return "Parked car";case LocationSource::Map:return "Offline map";case LocationSource::Imported:return "Imported point";case LocationSource::Online:return "Online";default:return "Coordinates";}}
bool search_coordinate(const char* text,GeographicLocation& l){double lat,lon;char extra;if(!text||std::sscanf(text,"%lf , %lf %c",&lat,&lon,&extra)!=2||!route_point(lat,lon,l.point))return false;l.source=LocationSource::Coordinate;l.id=0;std::snprintf(l.name,sizeof(l.name),"%.7f, %.7f",lat,lon);return true;}
bool search_add_location(const SearchRequest& r,SearchResults& out,const GeographicLocation& l,const char* address,const char* category,bool favorite){
    if(l.source!=LocationSource::Coordinate&&!permits(r.filter,l.source))return false;
    if(l.point.lat_e7<-900000000||l.point.lat_e7>900000000||l.point.lon_e7<-1800000000||l.point.lon_e7>1800000000)return false;
    unsigned score=!r.query[0]?10:match(l.name,r.query,true)?100:match(l.name,r.query)?70:match(address,r.query)?50:match(category,r.query)?30:0;
    if(l.source==LocationSource::Coordinate)score=400;if(!score)return false;
    SearchHit h;h.location=l;h.score=score+(personal(l.source)?150:0)+(favorite?5:0);std::snprintf(h.address,sizeof(h.address),"%s",address);std::snprintf(h.category,sizeof(h.category),"%s",category);distance(r,h);merge_search_hit(out.hits,search_result_limit,out.count,h);return true;
}
void search_sd_sources(const SearchRequest& r,SearchResults& out,SearchCancel cancel,void* context){
    StorageAccess access;if(!access){out.sd_unavailable=true;return;}
    auto stop=[&](){if(cancel&&cancel(context)){out.report.cancelled=true;return true;}return false;};
    if(stop())return;
    if(r.filter==SearchFilter::All||r.filter==SearchFilter::Personal){saved(r,out);if(stop())return;search_waypoints(r,out,cancel,context);}
    if(stop())return;if(r.filter==SearchFilter::All||r.filter==SearchFilter::MapData)indexes(r,out,cancel,context);
}
}
