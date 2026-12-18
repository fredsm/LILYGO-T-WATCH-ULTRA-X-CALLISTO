#include "screen_owner.h"
#include "map_search_screen.h"
#include "map_dropdown_style.h"
#include "map_search.h"
#include "map_remote_search.h"
#include "map_screen.h"
#include "map_saved_places_screen.h"
#include "map_overlay_loader.h"
#include "gps_history.h"
#include "gps_manager.h"
#include "car_finder.h"
#include "vault_manager.h"
#include "tool_policy.h"
#include "storage_manager.h"
#include "keyboard_manager.h"
#include "edge_navigation.h"
#include <lvgl.h>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
namespace {
using namespace maps;
lv_obj_t *screen=nullptr,*field=nullptr,*keyboard=nullptr;
SearchResults* results=nullptr;
GpxWaypoint* imported=nullptr;unsigned imported_count=0;
SearchRequest request{};
bool busy=false,editing=false,ready=false,remote_running=false;
RemoteSearchStatus remote_status=RemoteSearchStatus::Idle;
unsigned page=0;
uint32_t generation=0,vault_epoch=0;
std::atomic<bool> done{false},cancelled{false};
const char* message="";
void render();
void stop(){cancelled.store(true);if(remote_running)remote_search_cancel();}
void release(){if(results){encryption::clear(results,sizeof(*results));std::free(results);results=nullptr;}ready=false;}
bool cancel(void*){return cancelled.load()||generation!=storage_stats().media_generation||vault_epoch!=vault::session_epoch();}
bool work(const char*,const void* p,size_t n){if(n!=sizeof(SearchRequest)||!results)return false;search_sd_sources(*static_cast<const SearchRequest*>(p),*results,cancel,nullptr);return true;}
void complete(bool ok){if(!ok)cancelled.store(true);done.store(true,std::memory_order_release);}
void snapshot(){
    GeographicLocation l;if(search_coordinate(request.query,l))search_add_location(request,*results,l);
    if(tool_policy_enabled("tool:gps/status")){const auto& h=gps_history_data();for(unsigned i=0;i<h.count&&i<10;++i){auto& p=h.records[i];if(!gps_history_record_valid(p))continue;l=GeographicLocation{};l.source=LocationSource::History;l.id=i+1;std::snprintf(l.name,sizeof(l.name),"GPS history %u",i+1);if(route_point(p.lat,p.lon,l.point))search_add_location(request,*results,l,"","GPS history");}}
    if(tool_policy_enabled("tool:gps/car")){double lat,lon;if(car_finder_get(&lat,&lon)){l=GeographicLocation{};l.source=LocationSource::Car;std::strcpy(l.name,"Parked car");if(route_point(lat,lon,l.point))search_add_location(request,*results,l,"","Car Finder");}}
    if(imported){for(unsigned i=0;i<imported_count;++i){auto& w=imported[i];l=GeographicLocation{};l.source=LocationSource::Imported;l.point=w.point;std::snprintf(l.name,sizeof(l.name),"%s",w.name[0]?w.name:"Imported point");search_add_location(request,*results,l,"","Imported waypoint");}}
}
void finish_local(){
    busy=false;ready=true;
    RemoteSearchConfig c;load_remote_search_config(c);
    if(remote_search_wanted(c,request,*results)){
        if(remote_search_start(c,request)){busy=true;remote_running=true;ready=false;}
        else remote_status=RemoteSearchStatus::Unavailable;
    }else if(request.filter==SearchFilter::Online&&c.mode==Connectivity::Offline)remote_status=RemoteSearchStatus::Denied;
}
void submit(){
    if(busy)return;release();auto* mem=storage_allocate(sizeof(SearchResults));if(!mem){message="Not enough memory.";render();return;}results=new(mem) SearchResults{};
    auto fix=gps_manager_fix();request.has_nearby=gps_manager_has_fix()&&route_point(fix.lat,fix.lon,request.nearby);
    generation=storage_stats().media_generation;vault_epoch=vault::session_epoch();cancelled.store(false);done.store(false);page=0;message="";remote_status=RemoteSearchStatus::Idle;remote_running=false;
    snapshot();
    if(request.filter==SearchFilter::Online){finish_local();render();return;}
    if(!storage_stats().accepting){results->sd_unavailable=true;finish_local();render();return;}
    auto* job=storage_allocate(1024);if(!job){message="Not enough memory.";finish_local();render();return;}new(job) SearchRequest(request);busy=true;
    if(!storage_submit_owned_completion(search_index_root,job,sizeof(SearchRequest),work,generation,complete)){busy=false;results->sd_unavailable=true;finish_local();}render();
}
void label(const char* t){auto* l=lv_label_create(screen);lv_obj_set_width(l,340);lv_label_set_long_mode(l,LV_LABEL_LONG_WRAP);lv_label_set_text(l,t);}
void button(const char* t,lv_event_cb_t cb,uintptr_t v=0){auto* b=lv_button_create(screen);lv_obj_set_width(b,340);auto* l=lv_label_create(b);lv_obj_set_width(l,320);lv_label_set_long_mode(l,LV_LABEL_LONG_WRAP);lv_label_set_text(l,t);lv_obj_add_event_cb(b,cb,LV_EVENT_CLICKED,reinterpret_cast<void*>(v));}
void render(){
    if(!screen||lv_screen_active()!=screen)return;lv_obj_clean(screen);field=keyboard=nullptr;label("MAPS SEARCH");if(*message)label(message);
    if(busy){label(remote_running?"Searching online provider...":"Searching offline data...");button("Cancel",[](lv_event_t*){stop();});return;}
    if(editing){field=lv_textarea_create(screen);lv_obj_set_width(field,340);lv_textarea_set_one_line(field,true);lv_textarea_set_max_length(field,127);lv_textarea_set_placeholder_text(field,"Name, address, lat,lon");lv_textarea_set_text(field,request.query);keyboard=watch_keyboard_create(screen,KeyboardProfile::Standard);
        lv_obj_add_event_cb(keyboard,[](lv_event_t*){std::snprintf(request.query,sizeof(request.query),"%s",lv_textarea_get_text(field));editing=false;submit();},LV_EVENT_READY,nullptr);
        lv_obj_add_event_cb(keyboard,[](lv_event_t*){editing=false;render();},LV_EVENT_CANCEL,nullptr);watch_keyboard_show(keyboard,field);return;}
    char text[200];std::snprintf(text,sizeof(text),"Search: %s",request.query);button(text,[](lv_event_t*){editing=true;render();});
    auto* sources=lv_dropdown_create(screen);lv_obj_set_width(sources,340);
    lv_dropdown_set_options(sources,"All sources\nPersonal\nMap data\nImported\nOnline only");
    lv_dropdown_set_selected(sources,unsigned(request.filter));
    map_style_dropdown(sources);
    lv_obj_add_event_cb(sources,[](lv_event_t* e){
        auto selected=lv_dropdown_get_selected(static_cast<lv_obj_t*>(lv_event_get_target(e)));
        if(selected<=unsigned(SearchFilter::Online)&&selected!=unsigned(request.filter)){request.filter=SearchFilter(selected);submit();}
    },LV_EVENT_VALUE_CHANGED,nullptr);
    button("Saved Places manager",[](lv_event_t*){saved_places_show_from_search();map_screen_secondary_rebind();});
    if(ready&&results){auto& r=*results;std::snprintf(text,sizeof(text),"%u results | %u map files",r.count,r.report.files);label(text);
        if(remote_status!=RemoteSearchStatus::Idle)label(remote_search_status_name(remote_status));
        if(r.sd_unavailable||r.places_unavailable||r.waypoints_unavailable)label("Some personal/SD sources unavailable.");
        if(r.report.invalid)label("Some search indexes are invalid.");
        if(r.report.limited)label("Search limited. Try a more specific name or address.");
        if(!r.report.files&&!r.report.invalid&&!r.report.limited&&!r.sd_unavailable&&request.query[0]&&(request.filter==SearchFilter::All||request.filter==SearchFilter::MapData))label("No GSI2 search index installed. Map tiles alone are not searchable.");
        if(!r.count)label("No matching locations.");
        for(unsigned i=page*6;i<r.count&&i<(page+1)*6;++i){auto& h=r.hits[i];std::snprintf(text,sizeof(text),"%s\n%s%s%s",h.location.name,search_source_name(h.location.source),h.address[0]?" | ":"",h.address);button(text,[](lv_event_t* e){unsigned i=unsigned(reinterpret_cast<uintptr_t>(lv_event_get_user_data(e)));if(!results||i>=results->count||cancel(nullptr))return;auto c=route_coordinate(results->hits[i].location.point);map_screen_focus(c.lat,c.lon);},i);}
        if(page)button("Previous page",[](lv_event_t*){--page;render();});if((page+1)*6<r.count)button("Next page",[](lv_event_t*){++page;render();});
    }button("Back",[](lv_event_t*){map_search_back();});
}
void poll(lv_timer_t*){
    if(busy&&remote_running){
        if(cancel(nullptr))remote_search_cancel();
        RemoteSearchResult* online=nullptr;RemoteSearchStatus status;
        if(remote_search_poll(status,online)){
            remote_running=false;busy=false;
            if(cancel(nullptr)||lv_screen_active()!=screen){release();message="Search cancelled or access changed.";}
            else{remote_status=status;ready=true;if(online)for(unsigned i=0;i<online->count;++i)merge_search_hit(results->hits,search_result_limit,results->count,online->hits[i]);}
            if(online){encryption::clear(online,sizeof(*online));std::free(online);}
            if(lv_screen_active()==screen)render();
        }
    }else if(busy&&done.load(std::memory_order_acquire)){
        busy=false;if(cancel(nullptr)||lv_screen_active()!=screen){release();message="Search cancelled or access changed.";}else finish_local();
        if(lv_screen_active()==screen)render();
    }
    if(screen&&lv_screen_active()==screen&&!busy&&ready&&cancel(nullptr)){release();message="Storage or Vault access changed. Search again.";render();}
}
}
void map_search_show(){
    if(busy||!tool_policy_enabled("tool:gps/map"))return;
    if(!screen){screen=owned_screen_create("tool:gps/map","map search");lv_obj_set_style_bg_color(screen,lv_color_black(),0);lv_obj_set_style_pad_top(screen,32,0);lv_obj_set_style_pad_bottom(screen,60,0);lv_obj_set_flex_flow(screen,LV_FLEX_FLOW_COLUMN);lv_obj_set_flex_align(screen,LV_FLEX_ALIGN_START,LV_FLEX_ALIGN_CENTER,LV_FLEX_ALIGN_CENTER);
        lv_obj_add_event_cb(screen,[](lv_event_t*){stop();if(!busy)release();std::free(imported);imported=nullptr;imported_count=0;},LV_EVENT_SCREEN_UNLOAD_START,nullptr);
        lv_obj_add_event_cb(screen,[](lv_event_t* e){auto* in=lv_event_get_indev(e);if(in&&lv_indev_get_gesture_dir(in)==LV_DIR_TOP){edge_navigation_consume_gesture(e);map_search_back();}},LV_EVENT_GESTURE,nullptr);lv_timer_create(poll,100,nullptr);}
    std::free(imported);imported=nullptr;imported_count=0;auto* scene=overlay_scene();if(scene&&scene->waypoint_count){imported=static_cast<GpxWaypoint*>(storage_allocate(sizeof(GpxWaypoint)*overlay_waypoint_budget));if(imported){imported_count=scene->waypoint_count;std::memcpy(imported,scene->waypoints,imported_count*sizeof(GpxWaypoint));}}
    request=SearchRequest{};editing=true;ready=false;message="";lv_scr_load(screen);render();
}
bool map_search_resume(){
    if(!screen||busy||!tool_policy_enabled("tool:gps/map"))return false;
    editing=false;ready=false;message="";lv_scr_load(screen);render();return true;
}
bool map_search_back(){if(!screen||lv_screen_active()!=screen)return false;if(busy){stop();return true;}if(editing){editing=false;render();return true;}map_screen_manager_return(false);return true;}

void map_search_show_personal(){map_search_show();if(screen&&lv_screen_active()==screen&&!busy){request.filter=SearchFilter::Personal;render();}}

void map_search_stop(){stop();if(!busy)release();}
bool map_search_running(){return busy;}
