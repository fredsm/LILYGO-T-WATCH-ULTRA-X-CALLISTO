#include "screen_owner.h"
#include <initializer_list>
#include "gps_navigation_screen.h"
#include "gps_manager.h"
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

namespace {
constexpr unsigned MAX_POINTS=12;
struct Point {char name[25];double lat,lon;};
Point points[MAX_POINTS];unsigned count=0,selected=0;
lv_obj_t *screen,*way,*track,*menu,*name,*keyboard,*status,*track_status,*track_button,*track_label;
bool track_mode=false,recording=false;uint32_t last_sample=0,session_start=0;unsigned samples=0;
const char* track_path="/gps_tracks.csv";
bool points_ready=false;uint32_t points_epoch=0;
vault::Result point_result=vault::Result::Missing;
void load(){
    count=0;selected=0;points_ready=false;points_epoch=vault::session_epoch();std::string data;
    point_result=secure_storage::read(secure_storage::Dataset::Waypoints,data);
    if(point_result==vault::Result::Missing){points_ready=true;return;}
    if(point_result!=vault::Result::Ok)return;
    char line[100];unsigned n=0;bool overflow=false;
    for(char c:data){
        if(count>=MAX_POINTS)break;if(c=='\r')continue;
        if(c!='\n'){if(n<sizeof(line)-1)line[n++]=c;else overflow=true;continue;}
        if(!overflow&&n){line[n]=0;Point p={};if(sscanf(line,"%24[^,],%lf,%lf",p.name,&p.lat,&p.lon)==3&&isfinite(p.lat)&&isfinite(p.lon)&&fabs(p.lat)<=90&&fabs(p.lon)<=180)points[count++]=p;}
        n=0;overflow=false;
    }
    if(!data.empty())encryption::clear(&data[0],data.size());points_ready=true;
}
bool save(){
    if(!points_ready)return false;
    std::string data;char line[100];
    for(unsigned i=0;i<count;i++){int n=snprintf(line,sizeof(line),"%s,%.7f,%.7f\n",points[i].name,points[i].lat,points[i].lon);if(n<0||size_t(n)>=sizeof(line))return false;data.append(line,n);}
    point_result=secure_storage::write(secure_storage::Dataset::Waypoints,data.data(),data.size());
    if(!data.empty())encryption::clear(&data[0],data.size());
    return point_result==vault::Result::Ok;
}
void options(){
    char buf[MAX_POINTS*26+1]={};size_t n=0;
    for(unsigned i=0;i<count;i++){int w=snprintf(buf+n,sizeof(buf)-n,"%s%s",i?"\n":"",points[i].name);if(w<0||size_t(w)>=sizeof(buf)-n)break;n+=w;}
    lv_dropdown_set_options(menu,count?buf:"No waypoints");
    if(selected>=count)selected=0;lv_dropdown_set_selected(menu,selected);
}
void update(){
    if(!gps_navigation_screen_is_active() && !recording)return;
    if(track_mode){
        if(recording && !power_save_enabled() && !gps_navigation_screen_is_active()){
            gps_track_stop();return;
        }
        if(recording&&!gps_manager_has_owner(GpsClient::Track)){recording=false;lv_label_set_text(track_label,"START");lv_label_set_text(track_status,"GPS turned off");}
        if(!recording)return;
        auto now=millis();if(now-last_sample<5000)return;last_sample=now;
        if(!gps_manager_has_fix()){lv_label_set_text(track_status,"Recording - waiting for GPS");return;}
        const auto f=gps_manager_fix();char line[115];int n=snprintf(line,sizeof(line),"%lu,%lu,%.7f,%.7f\n",(unsigned long)session_start,(unsigned long)(now-session_start),f.lat,f.lon);
        if(n<=0||size_t(n)>=sizeof(line)||!storage_submit_write(track_path,line,n,StorageMode::Append)){
            gps_navigation_screen_stop();lv_label_set_text(track_status,"Stopped - SD queue unavailable");return;
        }
        ++samples;lv_label_set_text_fmt(track_status,"%u points queued to SD",samples);return;
    }
    if(points_epoch!=vault::session_epoch()){encryption::clear(points,sizeof(points));count=0;load();options();}
    if(!points_ready){lv_label_set_text(status,vault::text(point_result));return;}
    if(!count){lv_label_set_text(status,gps_manager_has_fix()?"Fix ready - enter a name":"Acquiring GPS fix");return;}
    selected=lv_dropdown_get_selected(menu);if(selected>=count)return;
    if(!gps_manager_has_fix()){lv_label_set_text(status,"Waiting for current fix");return;}
    const auto f=gps_manager_fix();const auto& p=points[selected];
    char buf[80];snprintf(buf,sizeof(buf),"%.0f m | bearing %.0f deg",geo_distance_m(f.lat,f.lon,p.lat,p.lon),geo_bearing_deg(f.lat,f.lon,p.lat,p.lon));lv_label_set_text(status,buf);
}
void add(){
    if(!points_ready){lv_label_set_text(status,vault::text(point_result));return;}
    const char* text=lv_textarea_get_text(name);if(!*text||strlen(text)>24||strpbrk(text,",\n\r")){lv_label_set_text(status,"Use a name without commas");return;}
    if(count>=MAX_POINTS||!gps_manager_has_fix()){lv_label_set_text(status,"Need a fix and free slot");return;}
    Point p={};strncpy(p.name,text,sizeof(p.name)-1);const auto f=gps_manager_fix();p.lat=f.lat;p.lon=f.lon;
    points[count++]=p;if(!save()){--count;lv_label_set_text(status,vault::text(point_result));return;}
    selected=count-1;options();watch_keyboard_hide(keyboard);update();
}
void remove_point(){
    if(!count)return;selected=lv_dropdown_get_selected(menu);if(selected>=count)return;
    // Explicit delete affects only the selected local waypoint.
    Point old=points[selected];unsigned ix=selected;
    for(unsigned i=ix+1;i<count;i++)points[i-1]=points[i];--count;
    if(!save()){for(unsigned i=count;i>ix;i--)points[i]=points[i-1];points[ix]=old;++count;lv_label_set_text(status,vault::text(point_result));return;}
    options();update();
}
void track_toggle(){
    if(!tool_policy_enabled("tool:gps/track"))return;
    if(recording){gps_navigation_screen_stop();lv_label_set_text(track_status,"Stopped - CSV in SD Manager");return;}
    if(!storage_stats().accepting||!gps_manager_acquire(GpsClient::Track)){lv_label_set_text(track_status,"GPS or SD unavailable");return;}
    session_start=millis();last_sample=session_start-5000;samples=0;
    // Append a new session marker rather than overwriting previous routes.
    char header[80];int n=snprintf(header,sizeof(header),"# session uptime_ms=%lu\n",(unsigned long)session_start);
    if(!storage_submit_write(track_path,header,n,StorageMode::Append)){gps_manager_release(GpsClient::Track);lv_label_set_text(track_status,"SD unavailable");return;}
    recording=true;lv_label_set_text(track_label,"STOP");lv_label_set_text(track_status,"Waiting for GPS");update();
}
lv_obj_t* button(lv_obj_t* p,const char* title,int x,int y,lv_event_cb_t cb){
    auto* b=lv_button_create(p);lv_obj_set_size(b,174,45);lv_obj_align(b,LV_ALIGN_TOP_MID,x,y);auto* l=lv_label_create(b);lv_label_set_text(l,title);lv_obj_center(l);lv_obj_add_event_cb(b,cb,LV_EVENT_CLICKED,nullptr);return l;
}
lv_obj_t* text_label(lv_obj_t* p,const char* t,int y){auto* l=lv_label_create(p);lv_obj_set_width(l,360);lv_label_set_long_mode(l,LV_LABEL_LONG_WRAP);lv_obj_set_style_text_align(l,LV_TEXT_ALIGN_CENTER,0);lv_obj_set_style_text_color(l,lv_color_white(),0);lv_label_set_text(l,t);lv_obj_align(l,LV_ALIGN_TOP_MID,0,y);return l;}
void show(bool t){
    if(!tool_policy_enabled(t?"tool:gps/track":"tool:gps/waypoints"))return;
    if(!screen)gps_navigation_screen_create();
    if(!t || !recording)gps_navigation_screen_stop();
    track_mode=t;
    if(t){lv_obj_add_flag(way,LV_OBJ_FLAG_HIDDEN);lv_obj_clear_flag(track,LV_OBJ_FLAG_HIDDEN);}
    else{gps_manager_acquire(GpsClient::Waypoints);load();options();lv_obj_add_flag(track,LV_OBJ_FLAG_HIDDEN);lv_obj_clear_flag(way,LV_OBJ_FLAG_HIDDEN);}
    screen_owner_set(screen,track_mode?"tool:gps/track":"tool:gps/waypoints",track_mode?"Track Logger":"Waypoints");lv_scr_load(screen);update();
}
}
void gps_navigation_screen_create(){
    if(screen)return;screen=owned_screen_create("GPS","gps navigation");lv_obj_set_style_bg_color(screen,lv_color_black(),0);
    way=lv_obj_create(screen);track=lv_obj_create(screen);
    for(auto* p:{way,track}){lv_obj_set_size(p,410,502);lv_obj_center(p);lv_obj_set_style_bg_color(p,lv_color_black(),0);lv_obj_set_style_border_width(p,0,0);lv_obj_clear_flag(p,LV_OBJ_FLAG_SCROLLABLE);}
    text_label(way,"WAYPOINTS",22);
    menu=lv_dropdown_create(way);lv_obj_set_size(menu,350,42);lv_obj_align(menu,LV_ALIGN_TOP_MID,0,65);
    status=text_label(way,"GPS",120);
    name=lv_textarea_create(way);lv_textarea_set_one_line(name,true);lv_textarea_set_max_length(name,24);lv_textarea_set_placeholder_text(name,"Waypoint name");lv_obj_set_size(name,350,42);lv_obj_align(name,LV_ALIGN_TOP_MID,0,165);
    button(way,"Save current",-92,220,[](lv_event_t*){add();});button(way,"Show map",92,220,[](lv_event_t*){if(count){unsigned i=lv_dropdown_get_selected(menu);if(i<count){maps::MapLaunchRequest q;q.intent=maps::MapIntent::Navigate;q.caller=maps::MapCaller::Waypoints;if(maps::route_point(points[i].lat,points[i].lon,q.location))maps::maps_open(q);}}});
    button(way,"Delete",0,272,[](lv_event_t*){remove_point();});
    keyboard=watch_keyboard_create(screen);lv_obj_add_event_cb(name,[](lv_event_t*){watch_keyboard_show(keyboard,name);},LV_EVENT_FOCUSED,nullptr);
    lv_obj_add_event_cb(keyboard,[](lv_event_t*){watch_keyboard_hide(keyboard);},LV_EVENT_READY,nullptr);
    lv_obj_add_event_cb(keyboard,[](lv_event_t*){watch_keyboard_hide(keyboard);},LV_EVENT_CANCEL,nullptr);
    text_label(track,"TRACK LOGGER",40);
    text_label(track,"Records every 5 seconds to SD.\nPower Saving Mode keeps logging\nwhile locked. Tap STOP to finish.",88);
    track_status=text_label(track,"Idle",185);track_label=button(track,"START",0,250,[](lv_event_t*){track_toggle();});track_button=lv_obj_get_parent(track_label);
    text_label(track,"/gps_tracks.csv\nSession, elapsed ms, latitude, longitude",320);
    lv_obj_add_event_cb(screen,[](lv_event_t*){
        // Auto-lock and motion wake replace the foreground screen. Keep an explicit recording
        // alive without reopening protected UI or starting another session.
        if(!(recording && power_save_enabled() && (pin_lock_active() || power_screen_off()) && !power_shutting_down()))
            gps_navigation_screen_stop();
        watch_keyboard_hide(keyboard);
    },LV_EVENT_SCREEN_UNLOAD_START,nullptr);
    lv_obj_add_event_cb(screen,[](lv_event_t* e){if(lv_indev_get_gesture_dir(lv_event_get_indev(e))==LV_DIR_TOP)gps_tools_return();},LV_EVENT_GESTURE,nullptr);
    lv_timer_create([](lv_timer_t*){update();},1000,nullptr);
}
void gps_waypoints_show(){show(false);}
void gps_track_show(){show(true);}
bool gps_navigation_screen_is_active(){return screen&&lv_screen_active()==screen;}
void gps_navigation_screen_stop(){encryption::clear(points,sizeof(points));count=0;points_ready=false;if(menu)lv_dropdown_set_options(menu,"No waypoints");recording=false;gps_manager_release(GpsClient::Track);gps_manager_release(GpsClient::Waypoints);if(track_label)lv_label_set_text(track_label,"START");}

void gps_track_stop(){if(recording){recording=false;gps_manager_release(GpsClient::Track);lv_label_set_text(track_label,"START");lv_label_set_text(track_status,"Stopped - screen off / GPS off");}}
