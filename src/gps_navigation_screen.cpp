#include "screen_owner.h"
#include <initializer_list>
#include "gps_navigation_screen.h"
#include "gps_manager.h"
#include "track_logger.h"
#include "power_manager.h"
#include "pin_lock_screen.h"
#include "gps_screen.h"
#include "map_screen.h"
#include "map_service.h"
#include "car_finder.h"
#include "keyboard_manager.h"
#include "storage_manager.h"
#include "secure_storage.h"
#include "tool_policy.h"
#include <LilyGoLib.h>
#include <SD.h>
#include <string.h>
#include <math.h>
#include <stdio.h>
#include <string>

namespace {
using Point=GpsWaypoint;
waypoints::Group* current=nullptr;unsigned count=0,selected=0;
char group[waypoint_group_name_capacity]="Default";unsigned page=0,group_page_count=0;bool group_page_more=false;
lv_obj_t *screen,*way,*track,*menu,*name,*keyboard,*status,*track_status,*track_label,*group_menu,*group_count,*group_modal=nullptr,*group_field=nullptr,*mode_label;
bool track_mode=false;unsigned interval=5;
lv_obj_t *pause_label,*interval_label;
bool points_ready=false,letters=false;uint32_t points_epoch=0,points_media=0,points_revision=0;
vault::Result point_result=vault::Result::Missing,group_listing_result=vault::Result::Missing;
void auto_name(){if(!current||!points_ready)return;char next[25];waypoints::suggest(*current,letters,next);lv_textarea_set_text(name,next);lv_label_set_text(mode_label,letters?"ABC":"123");}
void load(){
    selected=0;points_ready=false;points_epoch=vault::session_epoch();points_media=storage_stats().media_generation;points_revision=waypoints::revision();
    waypoints::release(current);current=group_page_count?waypoints::allocate():nullptr;count=0;
    point_result=current?waypoints::read(group,*current):group_page_count?vault::Result::Limit:group_listing_result;points_ready=point_result==vault::Result::Ok&&current;
    if(points_ready){count=current->count;letters=current->letters;}
}
void options(){
    std::string buf;for(unsigned i=0;i<count;++i){if(i)buf+='\n';buf+=current->points[i].name;}
    lv_dropdown_set_options(menu,count?buf.c_str():"No waypoints");if(!buf.empty())encryption::clear(&buf[0],buf.size());
    if(selected>=count)selected=0;lv_dropdown_set_selected(menu,selected);lv_label_set_text_fmt(group_count,"%u / %u",count,gps_waypoint_limit);
    if(points_ready)auto_name();else lv_textarea_set_text(name,"");
}
void group_options(){
    group_page_count=0;group_page_more=false;group_listing_result=vault::Result::Limit;
    auto* group_page=waypoints::allocate_page();
    std::string buf;unsigned choice=0;bool found=false;
    if(group_page){
        group_listing_result=waypoints::list(page,*group_page);
        if(group_listing_result==vault::Result::Ok){
            group_page_count=group_page->count;group_page_more=group_page->more;
            if(!group_page_count)group_listing_result=vault::Result::Missing;
            for(unsigned i=0;i<group_page->count;++i){if(i)buf+='\n';buf+=group_page->names[i];if(!strcmp(group,group_page->names[i])){choice=i;found=true;}}
            if(!found&&group_page->count){strcpy(group,group_page->names[0]);choice=0;}
        }
        waypoints::release_page(group_page);
    }
    // LVGL owns a copy of the bounded options. No static second name table.
    lv_dropdown_set_options(group_menu,buf.empty()?"Unavailable":buf.c_str());lv_dropdown_set_selected(group_menu,choice);
    if(!buf.empty())encryption::clear(&buf[0],buf.size());
}
void update(){
    if(!gps_navigation_screen_is_active())return;
    if(track_mode){
        auto t=track_logger_status();
        lv_label_set_text(track_label,t.recording?"STOP":t.busy?"Saving":"START");
        lv_label_set_text(pause_label,t.paused?"Resume":"Pause");
        lv_label_set_text_fmt(interval_label,"Interval: %u s",interval);
        lv_label_set_text_fmt(track_status,"%s\n%u points | %lu min\n%.2f km | %.1f km/h",t.message,t.points,(unsigned long)(t.elapsed_ms/60000),t.distance_m/1000.,t.speed_kmph);
        return;
    }
    if(points_epoch!=vault::session_epoch()||points_media!=storage_stats().media_generation||points_revision!=waypoints::revision()){load();options();}
    if(!points_ready){lv_label_set_text(status,vault::text(point_result));return;}
    if(!count){lv_label_set_text(status,gps_manager_has_fix()?"Fix ready - enter a name":"Acquiring GPS fix");return;}
    selected=lv_dropdown_get_selected(menu);if(selected>=count)return;
    if(!gps_manager_has_fix()){lv_label_set_text(status,"Waiting for current fix");return;}
    const auto f=gps_manager_fix();const auto& p=current->points[selected];
    char buf[80];snprintf(buf,sizeof(buf),"%.0f m | bearing %.0f deg%s",geo_distance_m(f.lat,f.lon,p.lat,p.lon),geo_bearing_deg(f.lat,f.lon,p.lat,p.lon),f.external?" | External":"");lv_label_set_text(status,buf);
}
void add(){
    if(!points_ready||!gps_manager_has_fix()){lv_label_set_text(status,"Need GPS fix and group access");return;}
    const auto f=gps_manager_fix();auto rc=waypoints::add(group,lv_textarea_get_text(name),f.lat,f.lon,letters);
    if(rc!=vault::Result::Ok){lv_label_set_text(status,vault::text(rc));return;}
    waypoints::begin(group,true);load();selected=count?count-1:0;options();watch_keyboard_hide(keyboard);update();
}
void remove_point(){if(!count)return;auto rc=waypoints::remove(group,lv_dropdown_get_selected(menu));if(rc!=vault::Result::Ok){lv_label_set_text(status,vault::text(rc));return;}load();options();update();}
void track_toggle(){
    if(track_logger_status().recording)track_logger_stop();
    else gps_track_start();
    update();
}
lv_obj_t* button(lv_obj_t* p,const char* title,int x,int y,lv_event_cb_t cb){
    auto* b=lv_button_create(p);lv_obj_set_size(b,174,45);lv_obj_align(b,LV_ALIGN_TOP_MID,x,y);auto* l=lv_label_create(b);lv_label_set_text(l,title);lv_obj_center(l);lv_obj_add_event_cb(b,cb,LV_EVENT_CLICKED,nullptr);return l;
}
lv_obj_t* text_label(lv_obj_t* p,const char* t,int y){auto* l=lv_label_create(p);lv_obj_set_width(l,360);lv_label_set_long_mode(l,LV_LABEL_LONG_WRAP);lv_obj_set_style_text_align(l,LV_TEXT_ALIGN_CENTER,0);lv_obj_set_style_text_color(l,lv_color_white(),0);lv_label_set_text(l,t);lv_obj_align(l,LV_ALIGN_TOP_MID,0,y);return l;}
void close_group_modal(){if(group_modal){watch_keyboard_hide(keyboard);lv_obj_delete(group_modal);group_modal=nullptr;group_field=nullptr;}}
bool rename_mode=false;
void edit_group(bool rename){
    rename_mode=rename;
    close_group_modal();group_modal=lv_obj_create(way);lv_obj_set_size(group_modal,356,250);lv_obj_align(group_modal,LV_ALIGN_TOP_MID,0,50);
    text_label(group_modal,rename?"RENAME GROUP":"NEW GROUP",4);
    group_field=lv_textarea_create(group_modal);lv_obj_set_size(group_field,300,42);lv_obj_align(group_field,LV_ALIGN_TOP_MID,0,35);lv_textarea_set_one_line(group_field,true);lv_textarea_set_max_length(group_field,63);
    lv_textarea_set_text(group_field,rename?group:"");lv_obj_add_event_cb(group_field,[](lv_event_t*){watch_keyboard_show(keyboard,group_field);},LV_EVENT_FOCUSED,nullptr);
    button(group_modal,"Auto Name",0,83,[](lv_event_t*){auto f=gps_manager_fix();char generated[waypoint_group_name_capacity];waypoints::suggest_group(f.lat,f.lon,generated);lv_textarea_set_text(group_field,generated);});
    auto* save=button(group_modal,"Save",0,132,[](lv_event_t* e){const bool rename=rename_mode;char candidate[waypoint_group_name_capacity];snprintf(candidate,sizeof(candidate),"%s",lv_textarea_get_text(group_field));auto rc=rename?waypoints::rename_group(group,candidate):waypoints::create(candidate);if(rc!=vault::Result::Ok){lv_textarea_set_placeholder_text(group_field,vault::text(rc));lv_textarea_set_text(group_field,"");return;}strcpy(group,candidate);close_group_modal();page=0;for(unsigned i=0;i<1024;++i){waypoints::Page p;if(waypoints::list(i,p)!=vault::Result::Ok)break;bool found=false;for(unsigned j=0;j<p.count;++j)if(!strcmp(group,p.names[j]))found=true;if(found){page=i;break;}if(!p.more)break;}group_options();load();options();});
    // The callback needs the mode without capturing a temporary object.
    (void)save;
    button(group_modal,"Cancel",0,182,[](lv_event_t*){close_group_modal();});
}
void show(bool t){
    if(!tool_policy_enabled(t?"tool:gps/track":"tool:gps/waypoints"))return;
    if(!screen)gps_navigation_screen_create();
    gps_navigation_screen_stop();
    track_mode=t;
    if(t){lv_obj_add_flag(way,LV_OBJ_FLAG_HIDDEN);lv_obj_clear_flag(track,LV_OBJ_FLAG_HIDDEN);}
    else{gps_manager_acquire(GpsClient::Waypoints);group_options();load();options();lv_obj_add_flag(track,LV_OBJ_FLAG_HIDDEN);lv_obj_clear_flag(way,LV_OBJ_FLAG_HIDDEN);}
    screen_owner_set(screen,track_mode?"tool:gps/track":"tool:gps/waypoints",track_mode?"Track Logger":"Waypoints");lv_scr_load(screen);update();
}
}
vault::Result gps_waypoints_read(GpsWaypoint (&out)[gps_waypoint_limit],unsigned& n){auto* g=waypoints::allocate();n=0;if(!g)return vault::Result::Limit;auto rc=waypoints::read("Default",*g);if(rc==vault::Result::Ok){n=g->count;memcpy(out,g->points,n*sizeof(GpsWaypoint));}waypoints::release(g);return rc;}
vault::Result gps_waypoints_save_at(const char* label,double lat,double lon){return waypoints::add("Default",label,lat,lon,false);}
uint32_t gps_waypoints_revision(){return waypoints::revision();}
void gps_navigation_screen_create(){
    if(screen)return;screen=owned_screen_create("GPS","gps navigation");lv_obj_set_style_bg_color(screen,lv_color_black(),0);
    way=lv_obj_create(screen);track=lv_obj_create(screen);
    for(auto* p:{way,track}){lv_obj_set_size(p,410,502);lv_obj_center(p);lv_obj_set_style_bg_color(p,lv_color_black(),0);lv_obj_set_style_border_width(p,0,0);lv_obj_clear_flag(p,LV_OBJ_FLAG_SCROLLABLE);}
    text_label(way,"WAYPOINTS",10);
    group_menu=lv_dropdown_create(way);lv_obj_set_size(group_menu,265,42);lv_obj_align(group_menu,LV_ALIGN_TOP_MID,-34,42);
    auto* next_group=button(way," > ",142,42,[](lv_event_t*){page=group_page_more?page+1:0;group_options();load();options();});lv_obj_set_width(lv_obj_get_parent(next_group),60);
    lv_obj_add_event_cb(group_menu,[](lv_event_t*){auto i=lv_dropdown_get_selected(group_menu);if(i<group_page_count){char selected_group[waypoint_group_name_capacity]{};lv_dropdown_get_selected_str(group_menu,selected_group,sizeof(selected_group));if(waypoints::valid_name(selected_group)){strcpy(group,selected_group);load();options();}}},LV_EVENT_VALUE_CHANGED,nullptr);
    menu=lv_dropdown_create(way);lv_obj_set_size(menu,350,42);lv_obj_align(menu,LV_ALIGN_TOP_MID,0,94);
    group_count=text_label(way,"0 / 128",139);status=text_label(way,"GPS",165);
    name=lv_textarea_create(way);lv_textarea_set_one_line(name,true);lv_textarea_set_max_length(name,24);lv_textarea_set_placeholder_text(name,"Waypoint name");lv_obj_set_size(name,200,42);lv_obj_align(name,LV_ALIGN_TOP_MID,-75,205);
    mode_label=button(way,"123",64,205,[](lv_event_t*){letters=!letters;auto_name();});lv_obj_set_width(lv_obj_get_parent(mode_label),66);auto* automatic=button(way,"Auto",140,205,[](lv_event_t*){auto_name();});lv_obj_set_width(lv_obj_get_parent(automatic),72);
    button(way,"Save current",-92,254,[](lv_event_t*){add();});button(way,"Show map",92,254,[](lv_event_t*){if(count){unsigned i=lv_dropdown_get_selected(menu);if(i<count){maps::MapLaunchRequest q;q.intent=maps::MapIntent::Navigate;q.caller=maps::MapCaller::Waypoints;if(maps::route_point(current->points[i].lat,current->points[i].lon,q.location))maps::maps_open(q);}}});
    button(way,"Delete point",-92,304,[](lv_event_t*){remove_point();});button(way,"New group",92,304,[](lv_event_t*){edit_group(false);});
    button(way,"Rename group",-92,354,[](lv_event_t*){edit_group(true);});button(way,"Delete group",92,354,[](lv_event_t*){close_group_modal();group_modal=lv_obj_create(way);lv_obj_set_size(group_modal,356,195);lv_obj_center(group_modal);text_label(group_modal,"Delete this entire group?",8);button(group_modal,"Confirm delete",0,50,[](lv_event_t*){auto rc=waypoints::delete_group(group);close_group_modal();if(rc!=vault::Result::Ok){lv_label_set_text(status,vault::text(rc));return;}strcpy(group,"Default");page=0;group_options();load();options();});button(group_modal,"Cancel",0,105,[](lv_event_t*){close_group_modal();});});
    button(way,"End live waypoints",0,410,[](lv_event_t*){if(*waypoints::active()){bool ok=waypoints::select_saved(waypoints::active());waypoints::end();lv_label_set_text(status,ok?"Group saved":"Group saved; select in Maps");}});
    keyboard=watch_keyboard_create(screen);lv_obj_add_event_cb(name,[](lv_event_t*){watch_keyboard_show(keyboard,name);},LV_EVENT_FOCUSED,nullptr);
    lv_obj_add_event_cb(keyboard,[](lv_event_t*){watch_keyboard_hide(keyboard);},LV_EVENT_READY,nullptr);
    lv_obj_add_event_cb(keyboard,[](lv_event_t*){watch_keyboard_hide(keyboard);},LV_EVENT_CANCEL,nullptr);
    text_label(track,"TRACK LOGGER",22);
    track_status=text_label(track,"Idle",70);
    track_label=button(track,"START",-92,170,[](lv_event_t*){track_toggle();});
    pause_label=button(track,"Pause",92,170,[](lv_event_t*){track_logger_pause();update();});
    interval_label=button(track,"Interval: 5 s",-92,225,[](lv_event_t*){
        if(!track_logger_running()){interval=interval==1?5:interval==5?15:interval==15?30:1;update();}
    });
    button(track,"Recover",92,225,[](lv_event_t*){track_logger_recover();update();});
    button(track,"Open Maps",0,280,[](lv_event_t*){maps::MapLaunchRequest q;q.caller=maps::MapCaller::TrackLogger;maps::maps_open(q);});
    text_label(track,"GPX: mapsdata/Tracks\nSelect tracks in Map Collections",340);
    lv_obj_add_event_cb(screen,[](lv_event_t*){
        gps_navigation_screen_stop();
        watch_keyboard_hide(keyboard);
    },LV_EVENT_SCREEN_UNLOAD_START,nullptr);
    lv_obj_add_event_cb(screen,[](lv_event_t* e){if(lv_indev_get_gesture_dir(lv_event_get_indev(e))==LV_DIR_TOP)gps_tools_return();},LV_EVENT_GESTURE,nullptr);
    lv_timer_create([](lv_timer_t*){update();},1000,nullptr);
}
void gps_waypoints_show(){show(false);}
void gps_track_show(){show(true);}
bool gps_navigation_screen_is_active(){return screen&&lv_screen_active()==screen;}
void gps_navigation_screen_stop(){close_group_modal();waypoints::release(current);current=nullptr;count=0;points_ready=false;group_page_count=0;group_page_more=false;group_listing_result=vault::Result::Missing;if(group_menu)lv_dropdown_set_options(group_menu,"Unavailable");if(menu)lv_dropdown_set_options(menu,"No waypoints");if(name)lv_textarea_set_text(name,"");gps_manager_release(GpsClient::Waypoints);}
void gps_track_start(){track_logger_start(interval);}
void gps_track_stop(){track_logger_stop();}
