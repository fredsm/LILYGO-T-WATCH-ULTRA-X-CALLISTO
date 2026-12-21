#include "screen_owner.h"
#include <initializer_list>
#include "gps_navigation_screen.h"
#include "gps_manager.h"
#include "track_logger.h"
#include "track_export.h"
#include "track_format.h"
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
#include "panel_screen_share.h"
#include "ui_scroll_busy.h"
#include "alarm.h"
#include "timer_screen.h"
#include <LilyGoLib.h>
#include <SD.h>
#include <string.h>
#include <math.h>
#include <stdio.h>
#include <string>
#include <atomic>
#include <cstdlib>
#include <new>

namespace {
using Point=GpsWaypoint;
waypoints::Group* current=nullptr;unsigned count=0,selected=0;
char group[waypoint_group_name_capacity]="Default";unsigned page=0,group_page_count=0;bool group_page_more=false;
lv_obj_t *screen,*way,*track,*menu,*name,*keyboard,*status,*track_status,*track_label,*group_menu,*group_count,*group_modal=nullptr,*group_field=nullptr,*mode_label,*live_label,*live_state;
bool track_mode=false;unsigned interval=5;
lv_obj_t *pause_label,*interval_label;
enum class TrackPrimaryAction : uint8_t { None, Start, Stop, Recover, RetryCheck };
TrackPrimaryAction track_primary_action=TrackPrimaryAction::None;
TrackRecoveryCheck recovery_check=TrackRecoveryCheck::Unknown,recovery_worker_result=TrackRecoveryCheck::Unknown;
std::atomic<bool> recovery_done{false};
bool recovery_pending=false,recovery_discard=false;
uint32_t recovery_media=0;
void invalidate_recovery_check(){recovery_check=TrackRecoveryCheck::Unknown;if(recovery_pending)recovery_discard=true;}
bool recovery_check_work(const char*,const void*,size_t n){
    if(n!=1)return false;
    recovery_worker_result=track_logger_probe_recovery();
    return recovery_worker_result!=TrackRecoveryCheck::Unavailable;
}
void recovery_check_complete(bool ok){if(!ok)recovery_worker_result=TrackRecoveryCheck::Unavailable;recovery_done.store(true,std::memory_order_release);}
void finish_recovery_check(){
    if(recovery_pending&&recovery_done.load(std::memory_order_acquire)){
        if(!recovery_discard)recovery_check=recovery_worker_result;
        recovery_pending=recovery_discard=false;
    }
}
TrackRecoveryCheck check_track_recovery(const TrackStatus& t,const StorageStats& sd){
    if(recovery_media!=sd.media_generation||!sd.accepting||t.recording||t.busy||t.recovery_required){invalidate_recovery_check();recovery_media=sd.media_generation;}
    finish_recovery_check();
    if(t.recovery_required)return TrackRecoveryCheck::Required;
    if(!sd.accepting)return TrackRecoveryCheck::Unavailable;
    if(t.recording||t.busy)return TrackRecoveryCheck::Unknown;
    // Only query on entry, after recording, media change, or explicit retry.
    // No worker or SD polling is added while the screen is hidden/locked.
    if(recovery_check==TrackRecoveryCheck::Unknown&&!recovery_pending&&!power_screen_off()&&!power_screen_locked()&&!pin_lock_active()&&!power_shutting_down()&&tool_policy_enabled("tool:gps/track")){
        auto* token=storage_allocate(1);
        if(!token)recovery_check=TrackRecoveryCheck::Unavailable;
        else{
            *static_cast<uint8_t*>(token)=0;recovery_worker_result=TrackRecoveryCheck::Unavailable;
            recovery_pending=true;recovery_done.store(false,std::memory_order_relaxed);
            if(!storage_submit_owned_completion(maps::track_data_root,token,1,recovery_check_work,recovery_media,recovery_check_complete,StoragePriority::Background)){
                recovery_pending=false;recovery_check=TrackRecoveryCheck::Unavailable;
            }else finish_recovery_check(); // simulator may complete inline
        }
    }
    return recovery_check;
}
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
// History is a temporary, bounded selection. The page worker owns its
// result until the release/acquire completion handshake; UI never reads SD
// directory listings synchronously here.
lv_obj_t *history_panel=nullptr,*history_body=nullptr,*history_summary=nullptr,*history_prev=nullptr,*history_next=nullptr,*history_export=nullptr;
maps::Scope* history_pick=nullptr;
maps::FolderPage* history_page_data=nullptr;
maps::FolderPage* history_staging=nullptr;
std::atomic<uint32_t> history_token{1};std::atomic<bool> history_done{false};
bool history_pending=false,history_ok=false;unsigned history_page=0;uint32_t history_media=0,history_epoch=0,history_submitted=0;
const char* history_message="";
bool export_pending=false;std::atomic<bool> export_done{false};uint32_t export_submitted=0;
track_export::Result export_result=track_export::Result::Unavailable;
struct ExportJob{uint32_t token,media,epoch;char path[maps::scope_path_capacity];};
struct HistoryJob{uint32_t token,media,epoch;unsigned page;bool track;};
void history_render();void history_request();
void history_free_page(maps::FolderPage*& p){if(p){encryption::clear(p,sizeof(*p));std::free(p);p=nullptr;}}
void history_close(){history_token.fetch_add(1);if(history_panel){lv_obj_delete(history_panel);history_panel=history_body=history_summary=history_prev=history_next=history_export=nullptr;}history_free_page(history_page_data);if(history_pick){encryption::clear(history_pick,sizeof(*history_pick));std::free(history_pick);history_pick=nullptr;}}
bool history_current(const HistoryJob& j){auto sd=storage_stats();return j.token==history_token.load()&&sd.accepting&&sd.media_generation==j.media&&vault::session_epoch()==j.epoch&&tool_policy_enabled(j.track?"tool:gps/track":"tool:gps/waypoints");}
bool history_work(const char*,const void* data,size_t n){
    if(n!=sizeof(HistoryJob))return false;const auto& j=*static_cast<const HistoryJob*>(data);if(!history_current(j))return false;
    auto* mem=storage_allocate(sizeof(maps::FolderPage));if(!mem)return false;history_staging=new(mem) maps::FolderPage{};
    StorageAccess access;if(!access)return false;
    if(!j.track){auto* groups=waypoints::allocate_page();if(!groups)return false;bool ok=waypoints::list(j.page,*groups,false)==vault::Result::Ok;
        if(ok){history_staging->more=groups->more;for(unsigned i=0;i<groups->count;++i){snprintf(history_staging->names[i],80,"%s.csv",groups->names[i]);history_staging->files[i]=true;}history_staging->count=groups->count;}waypoints::release_page(groups);return ok&&history_current(j);}
    constexpr unsigned page_size=12;unsigned skip=j.page*page_size,examined=0;
    auto visit=[&](const char* name,bool dir){if(!history_current(j)||++examined>32768)return false;if(dir||!name||name[0]=='.')return true;
        // Keep existing GPX recordings alongside native tracks; validate contents on load.
        size_t len=strlen(name);if(len<=4||len>=80||(strcmp(name+len-4,".gpx")&&!track_format::native_name(name)))return true;
        if(skip){--skip;return true;}auto& p=*history_staging;if(p.count==page_size){p.more=true;return false;}
        strcpy(p.names[p.count],name);p.files[p.count++]=true;return true;};
    bool ok=storage_visit_directory(maps::track_data_root,[](const char* n,bool d,void* ctx){return (*static_cast<decltype(visit)*>(ctx))(n,d);},&visit);
    return ok&&history_current(j);
}
void history_complete(bool ok){history_ok=ok;history_done.store(true,std::memory_order_release);}
bool export_current(void* ctx){
    const auto& j=*static_cast<const ExportJob*>(ctx);auto sd=storage_stats();
    return j.token==history_token.load()&&sd.accepting&&sd.media_generation==j.media&&vault::session_epoch()==j.epoch&&tool_policy_enabled("tool:gps/track");
}
bool export_work(const char*,const void* data,size_t n){
    if(n!=sizeof(ExportJob))return false;
    auto* j=const_cast<ExportJob*>(static_cast<const ExportJob*>(data));
    export_result=export_current(j)?track_export::gpx(j->path,export_current,j):track_export::Result::Cancelled;
    return export_result==track_export::Result::Saved;
}
void export_complete(bool ok){
    if(!ok&&export_result==track_export::Result::Saved)export_result=track_export::Result::Unavailable;
    export_done.store(true,std::memory_order_release);
}
const char* export_selection(){
    if(!history_pick||maps::collection_count(*history_pick)!=1)return nullptr;
    const char* path=maps::collection_path(*history_pick,0);
    return track_format::native_name(path)?path:nullptr;
}
void export_start(){
    const char* path=export_selection();if(!history_panel||!track_mode||export_pending||!path)return;
    auto* mem=storage_allocate(sizeof(ExportJob));if(!mem){history_message="Not enough memory.";history_render();return;}
    auto* j=new(mem) ExportJob{history_token.load(),history_media,history_epoch,{}};
    snprintf(j->path,sizeof(j->path),"%s",path);export_submitted=j->token;
    export_pending=true;export_result=track_export::Result::Unavailable;export_done.store(false,std::memory_order_relaxed);
    if(!storage_submit_owned_completion(maps::track_data_root,j,sizeof(*j),export_work,history_media,export_complete,StoragePriority::Background)){
        export_pending=false;history_message="SD unavailable. Try again.";
    }else history_message="Exporting GPX...";
    history_render();
}
void history_poll(){
    if(history_panel&&(power_screen_off()||power_screen_locked()||history_media!=storage_stats().media_generation||history_epoch!=vault::session_epoch()||!tool_policy_enabled(track_mode?"tool:gps/track":"tool:gps/waypoints")))history_close();
    if(export_pending&&export_done.load(std::memory_order_acquire)){
        export_pending=false;
        if(history_panel&&track_mode&&export_submitted==history_token.load()){
            switch(export_result){
            case track_export::Result::Saved:history_message="GPX saved in /GPS/TrackExports";break;
            case track_export::Result::Exists:history_message="GPX already exported.";break;
            case track_export::Result::Invalid:history_message="Invalid or incomplete track.";break;
            case track_export::Result::Cancelled:history_message="Export cancelled.";break;
            default:history_message="Export failed. Try again.";break;
            }
        }
        if(history_panel)history_render();
    }
    if(!history_pending||!history_done.load(std::memory_order_acquire))return;history_pending=false;
    if(history_panel&&history_submitted==history_token.load()){history_free_page(history_page_data);if(history_ok){history_page_data=history_staging;history_staging=nullptr;history_message="";}else history_message="History unavailable. Refresh to retry.";history_render();}
    history_free_page(history_staging);if(history_panel&&history_submitted!=history_token.load())history_request();
}
void history_request(){
    if(!history_panel)return;if(history_pending){history_message="Waiting for storage...";history_render();return;}history_free_page(history_page_data);lv_obj_scroll_to_y(history_body,0,LV_ANIM_OFF);
    auto* mem=storage_allocate(sizeof(HistoryJob));if(!mem){history_message="Not enough memory.";history_render();return;}
    auto* j=new(mem) HistoryJob{history_token.load(),history_media,history_epoch,history_page,track_mode};history_submitted=j->token;history_pending=true;history_done.store(false,std::memory_order_relaxed);history_message="Loading history...";
    if(!storage_submit_owned_completion(track_mode?maps::track_data_root:waypoint_group_root,j,sizeof(*j),history_work,history_media,history_complete,StoragePriority::Background)){history_pending=false;history_message="SD unavailable. Refresh to retry.";}
    history_render();
}
void update(){
    if(!gps_navigation_screen_is_active())return;
    if(track_mode){
        const auto t=track_logger_status();const auto sd=storage_stats();
        const auto recovery=check_track_recovery(t,sd);
        const char* title="START";const char* message=t.message;
        TrackPrimaryAction action=TrackPrimaryAction::None;
        uint32_t color=0x22694E;
        if(t.recording){title="STOP";action=TrackPrimaryAction::Stop;color=0xA33737;}
        else if(t.busy){title=!strcmp(t.message,"Recovering...")?"Recovering...":"Saving...";color=0x404C5A;}
        else if(recovery==TrackRecoveryCheck::Required){title="Recover";color=0x80501B;if(sd.accepting)action=TrackPrimaryAction::Recover;message=!sd.accepting?"SD unavailable - recovery pending":t.recovery_required?t.message:"Unfinished track found";}
        else if(!sd.accepting){message="SD unavailable";}
        else if(recovery==TrackRecoveryCheck::Clear)action=TrackPrimaryAction::Start;
        else if(recovery==TrackRecoveryCheck::Unavailable){title="Retry SD check";action=TrackPrimaryAction::RetryCheck;color=0x245B89;message="Unable to check SD";}
        else{title="Checking SD...";message="Checking for unfinished tracks";color=0x404C5A;}
        auto* primary=lv_obj_get_parent(track_label);
        // If the recorder finishes while the finger is still down on Stop,
        // cancel that contact before reusing the same target for Start.
        if(action!=track_primary_action&&lv_obj_has_state(primary,LV_STATE_PRESSED)){
            for(auto* input=lv_indev_get_next(nullptr);input;input=lv_indev_get_next(input))
                if(lv_indev_get_type(input)==LV_INDEV_TYPE_POINTER&&lv_indev_get_state(input)==LV_INDEV_STATE_PRESSED)lv_indev_wait_release(input);
        }
        if(action!=track_primary_action||strcmp(lv_label_get_text(track_label),title)){
            lv_label_set_text(track_label,title);lv_obj_set_style_bg_color(primary,lv_color_hex(color),0);
        }
        track_primary_action=action;lv_obj_set_state(primary,LV_STATE_DISABLED,action==TrackPrimaryAction::None);
        auto* pause=lv_obj_get_parent(pause_label);auto* cadence=lv_obj_get_parent(interval_label);
        lv_obj_set_state(pause,LV_STATE_DISABLED,!t.recording);
        lv_obj_set_flag(pause,LV_OBJ_FLAG_HIDDEN,!t.recording);
        if(strcmp(lv_label_get_text(pause_label),t.paused?"Resume":"Pause"))lv_label_set_text(pause_label,t.paused?"Resume":"Pause");
        const bool show_interval=!t.recording&&!t.busy&&recovery!=TrackRecoveryCheck::Required;
        lv_obj_set_flag(cadence,LV_OBJ_FLAG_HIDDEN,!show_interval);lv_obj_set_state(cadence,LV_STATE_DISABLED,!show_interval);
        char cadence_text[28];snprintf(cadence_text,sizeof(cadence_text),"Interval: %u s",interval);
        if(strcmp(lv_label_get_text(interval_label),cadence_text))lv_label_set_text(interval_label,cadence_text);
        lv_label_set_text_fmt(track_status,"%s\n%u pts | %u pending | %lu min\n%.2f km | %.1f km/h | %u s",message,t.points,t.unsaved_points,(unsigned long)(t.elapsed_ms/60000),t.distance_m/1000.,t.speed_kmph,t.recording||t.busy?t.interval:interval);
        return;
    }
    const char* active=waypoints::active();const char* action=*active?"End live waypoints":"Start live waypoints";
    if(strcmp(lv_label_get_text(live_label),action))lv_label_set_text(live_label,action);
    char live[85];snprintf(live,sizeof(live),*active?"Live: %s":"Live: Off",active);
    if(strcmp(lv_label_get_text(live_state),live)){lv_label_set_text(live_state,live);lv_obj_set_style_text_color(live_state,lv_color_hex(*active?0x69E6BC:0xB5DCE8),0);}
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
    if(!gps_navigation_screen_is_active()||!track_mode||power_screen_off()||power_screen_locked()||pin_lock_active()||!tool_policy_enabled("tool:gps/track"))return;
    const auto t=track_logger_status();const auto sd=storage_stats();const auto action=track_primary_action;
    // Never reinterpret a stale Stop/Recover tap as Start after an automatic
    // state change. Direct events must obey the same guards as touch.
    if(action==TrackPrimaryAction::Stop&&t.recording)track_logger_stop();
    else if(!t.recording&&!t.busy&&sd.accepting){
        const auto check=check_track_recovery(t,sd);
        if(action==TrackPrimaryAction::Start&&check==TrackRecoveryCheck::Clear)gps_track_start();
        else if(action==TrackPrimaryAction::Recover&&check==TrackRecoveryCheck::Required)track_logger_recover();
        else if(action==TrackPrimaryAction::RetryCheck&&check==TrackRecoveryCheck::Unavailable)invalidate_recovery_check();
    }
    update();
}
lv_obj_t* button(lv_obj_t* p,const char* title,int x,int y,lv_event_cb_t cb){
    auto* b=lv_button_create(p);lv_obj_set_size(b,174,45);lv_obj_align(b,LV_ALIGN_TOP_MID,x,y);auto* l=lv_label_create(b);lv_label_set_text(l,title);lv_obj_center(l);lv_obj_add_event_cb(b,cb,LV_EVENT_CLICKED,nullptr);return l;
}
lv_obj_t* track_button(const char* title,int x,int y,int width,int height,uint32_t color,lv_event_cb_t cb){
    auto* label=button(track,title,x,y,cb);auto* b=lv_obj_get_parent(label);
    lv_obj_set_size(b,width,height);lv_obj_set_style_radius(b,14,0);lv_obj_set_style_shadow_width(b,0,0);
    lv_obj_set_style_bg_color(b,lv_color_hex(color),0);lv_obj_set_style_bg_color(b,lv_color_hex(0x353F49),LV_STATE_DISABLED);
    lv_obj_set_style_text_color(label,lv_color_white(),0);lv_obj_set_style_text_font(label,&lv_font_montserrat_22,0);
    return label;
}
lv_obj_t* text_label(lv_obj_t* p,const char* t,int y){auto* l=lv_label_create(p);lv_obj_set_width(l,360);lv_label_set_long_mode(l,LV_LABEL_LONG_WRAP);lv_obj_set_style_text_align(l,LV_TEXT_ALIGN_CENTER,0);lv_obj_set_style_text_color(l,lv_color_white(),0);lv_label_set_text(l,t);lv_obj_align(l,LV_ALIGN_TOP_MID,0,y);return l;}
void history_render(){
    if(!history_panel)return;const int scroll=lv_obj_get_scroll_y(history_body);lv_obj_clean(history_body);
    char summary[88];snprintf(summary,sizeof(summary),"%u / %u selected  |  Page %u",history_pick?maps::collection_count(*history_pick):0u,maps::collection_limit,history_page+1);lv_label_set_text(history_summary,summary);
    lv_obj_set_state(history_prev,LV_STATE_DISABLED,history_pending||history_page==0);lv_obj_set_state(history_next,LV_STATE_DISABLED,history_pending||!history_page_data||!history_page_data->more);
    if(history_export)lv_obj_set_state(history_export,LV_STATE_DISABLED,export_pending||!export_selection());
    auto message=[&](const char* t){auto* l=lv_label_create(history_body);lv_obj_set_width(l,310);lv_label_set_long_mode(l,LV_LABEL_LONG_WRAP);lv_label_set_text(l,t);};
    if(*history_message)message(history_message);if(!history_page_data)return;if(!history_page_data->count){message("No saved records on this page.");return;}
    for(unsigned i=0;i<history_page_data->count;++i){char path[maps::scope_path_capacity];snprintf(path,sizeof(path),"%s/%s",track_mode?maps::track_data_root:waypoint_group_root,history_page_data->names[i]);
        bool checked=history_pick&&maps::collection_selected(*history_pick,path);auto* b=lv_button_create(history_body);lv_obj_set_size(b,322,48);lv_obj_set_style_radius(b,10,0);lv_obj_set_style_shadow_width(b,0,0);lv_obj_set_style_bg_color(b,lv_color_hex(checked?0x163B40:0x172B39),0);
        auto* l=lv_label_create(b);char caption[88];snprintf(caption,sizeof(caption),"%s",history_page_data->names[i]);if(!track_mode&&strlen(caption)>4)caption[strlen(caption)-4]=0;lv_label_set_text(l,caption);lv_obj_set_width(l,270);lv_label_set_long_mode(l,LV_LABEL_LONG_DOT);lv_obj_align(l,LV_ALIGN_LEFT_MID,0,0);
        auto* mark=lv_label_create(b);lv_label_set_text(mark,checked?LV_SYMBOL_OK:"+");lv_obj_align(mark,LV_ALIGN_RIGHT_MID,0,0);lv_obj_set_style_text_color(mark,lv_color_hex(checked?0x69E6BC:0xB5DCE8),0);
        lv_obj_add_event_cb(b,[](lv_event_t* e){unsigned i=unsigned(reinterpret_cast<uintptr_t>(lv_event_get_user_data(e)));if(!history_pick||!history_page_data||i>=history_page_data->count)return;char path[maps::scope_path_capacity];snprintf(path,sizeof(path),"%s/%s",track_mode?maps::track_data_root:waypoint_group_root,history_page_data->names[i]);if(!maps::set_collection(*history_pick,path,!maps::collection_selected(*history_pick,path))){history_message="Selection limit reached.";}else history_message="";history_render();},LV_EVENT_CLICKED,reinterpret_cast<void*>(uintptr_t(i)));
    }
    lv_obj_update_layout(history_body);lv_obj_scroll_to_y(history_body,scroll,LV_ANIM_OFF);
}
void history_open(const maps::Scope* initial=nullptr){
    history_poll();history_close();watch_keyboard_hide(keyboard);auto* mem=storage_allocate(sizeof(maps::Scope));if(!mem){lv_label_set_text(track_mode?track_status:status,"Not enough memory");return;}history_pick=new(mem) maps::Scope{};maps::clear_collections(*history_pick);if(initial)*history_pick=*initial;
    history_page=0;history_media=storage_stats().media_generation;history_epoch=vault::session_epoch();history_message="";
    history_panel=lv_obj_create(screen);lv_obj_set_size(history_panel,356,438);lv_obj_center(history_panel);lv_obj_set_style_bg_color(history_panel,lv_color_hex(0x09141E),0);lv_obj_set_style_bg_opa(history_panel,LV_OPA_COVER,0);lv_obj_set_style_radius(history_panel,18,0);lv_obj_set_style_pad_all(history_panel,8,0);lv_obj_clear_flag(history_panel,LV_OBJ_FLAG_SCROLLABLE);
    auto* title=text_label(history_panel,track_mode?"TRACK HISTORY":"WAYPOINT HISTORY",0);lv_obj_set_width(title,330);
    auto* back=button(history_panel,LV_SYMBOL_LEFT " Back",-117,28,[](lv_event_t*){history_close();});lv_obj_set_width(lv_obj_get_parent(back),99);
    auto* refresh=button(history_panel,LV_SYMBOL_REFRESH,0,28,[](lv_event_t*){history_request();});lv_obj_set_width(lv_obj_get_parent(refresh),52);
    auto* view=button(history_panel,"View on map",100,28,[](lv_event_t*){if(!history_pick||!maps::collection_count(*history_pick)){history_message="Select one or more records.";history_render();return;}auto rc=maps::maps_open_history(track_mode?maps::MapCaller::TrackLogger:maps::MapCaller::Waypoints,*history_pick);if(rc!=maps::MapServiceStatus::Ready){history_message=maps::map_service_status_name(rc);history_render();}});lv_obj_set_width(lv_obj_get_parent(view),132);
    history_summary=text_label(history_panel,"",80);lv_obj_set_width(history_summary,330);
    history_body=lv_obj_create(history_panel);lv_obj_remove_style_all(history_body);lv_obj_set_size(history_body,334,track_mode?215:265);lv_obj_align(history_body,LV_ALIGN_TOP_MID,0,107);lv_obj_set_flex_flow(history_body,LV_FLEX_FLOW_COLUMN);lv_obj_set_style_pad_row(history_body,5,0);lv_obj_set_flex_align(history_body,LV_FLEX_ALIGN_START,LV_FLEX_ALIGN_CENTER,LV_FLEX_ALIGN_CENTER);lv_obj_set_scroll_dir(history_body,LV_DIR_VER);lv_obj_add_flag(history_body,LV_OBJ_FLAG_SCROLLABLE);
    if(track_mode){history_export=lv_obj_get_parent(button(history_panel,"Export GPX",0,328,[](lv_event_t*){export_start();}));lv_obj_set_width(history_export,322);}
    history_prev=lv_obj_get_parent(button(history_panel,"Previous",-86,377,[](lv_event_t*){if(history_page&&!history_pending){--history_page;history_request();}}));lv_obj_set_width(history_prev,150);
    history_next=lv_obj_get_parent(button(history_panel,"Next",86,377,[](lv_event_t*){if(!history_pending&&history_page<1024&&history_page_data&&history_page_data->more){++history_page;history_request();}}));lv_obj_set_width(history_next,150);
    history_request();
}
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
    if(t){invalidate_recovery_check();lv_obj_add_flag(way,LV_OBJ_FLAG_HIDDEN);lv_obj_clear_flag(track,LV_OBJ_FLAG_HIDDEN);}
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
    live_label=button(way,"Start live waypoints",-84,410,[](lv_event_t*){if(*waypoints::active()){waypoints::select_saved(waypoints::active());waypoints::end();}else if(points_ready)waypoints::begin(group,true);update();});lv_obj_set_width(lv_obj_get_parent(live_label),208);
    auto* history=button(way,"History",122,410,[](lv_event_t*){history_open();});lv_obj_set_width(lv_obj_get_parent(history),125);
    live_state=text_label(way,"Live: Off",459);lv_obj_set_width(live_state,330);lv_label_set_long_mode(live_state,LV_LABEL_LONG_DOT);lv_obj_set_style_text_font(live_state,&lv_font_montserrat_14,0);
    keyboard=watch_keyboard_create(screen);lv_obj_add_event_cb(name,[](lv_event_t*){watch_keyboard_show(keyboard,name);},LV_EVENT_FOCUSED,nullptr);
    lv_obj_add_event_cb(keyboard,[](lv_event_t*){watch_keyboard_hide(keyboard);},LV_EVENT_READY,nullptr);
    lv_obj_add_event_cb(keyboard,[](lv_event_t*){watch_keyboard_hide(keyboard);},LV_EVENT_CANCEL,nullptr);
    lv_obj_set_style_pad_all(track,0,0);
    auto* track_heading=text_label(track,"TRACK LOGGER",26);lv_obj_set_style_text_font(track_heading,&lv_font_montserrat_24,0);
    track_status=text_label(track,"Idle",65);lv_obj_set_style_text_font(track_status,&lv_font_montserrat_18,0);
    track_label=track_button("START",0,170,350,78,0x22694E,[](lv_event_t*){track_toggle();});
    lv_obj_set_style_text_font(track_label,&lv_font_montserrat_24,0);
    pause_label=track_button("Pause",0,261,350,74,0x245B89,[](lv_event_t*){if(track_mode&&gps_navigation_screen_is_active()&&track_logger_status().recording&&!power_screen_off()&&!power_screen_locked()&&!pin_lock_active()){track_logger_pause();update();}});
    interval_label=track_button("Interval: 5 s",0,261,350,74,0x245B89,[](lv_event_t*){
        if(track_mode&&gps_navigation_screen_is_active()&&!track_logger_running()&&!lv_obj_has_flag(lv_obj_get_parent(interval_label),LV_OBJ_FLAG_HIDDEN)){interval=interval==1?5:interval==5?15:interval==15?30:1;update();}
    });
    track_button("Open Maps",-89,349,172,74,0x29465A,[](lv_event_t*){maps::MapLaunchRequest q;q.caller=maps::MapCaller::TrackLogger;maps::maps_open(q);});
    track_button("History",89,349,172,74,0x29465A,[](lv_event_t*){history_open();});
    lv_obj_add_flag(lv_obj_get_parent(pause_label),LV_OBJ_FLAG_HIDDEN);lv_obj_add_state(lv_obj_get_parent(pause_label),LV_STATE_DISABLED);
    lv_obj_add_event_cb(screen,[](lv_event_t*){
        gps_navigation_screen_stop();
        watch_keyboard_hide(keyboard);
    },LV_EVENT_SCREEN_UNLOAD_START,nullptr);

    lv_timer_create([](lv_timer_t*){update();},1000,nullptr);
    lv_timer_create([](lv_timer_t*){history_poll();if(recovery_pending&&recovery_done.load(std::memory_order_acquire)&&track_mode&&gps_navigation_screen_is_active())update();},100,nullptr);
}
void gps_waypoints_show(){show(false);}
void gps_track_show(){show(true);}
void gps_navigation_history_return(bool tracking,const maps::Scope& selection){
    auto* copy=static_cast<maps::Scope*>(storage_allocate(sizeof(maps::Scope)));if(copy)new(copy) maps::Scope(selection);
    show(tracking);if(copy&&gps_navigation_screen_is_active())history_open(copy);if(copy){encryption::clear(copy,sizeof(*copy));std::free(copy);}
}
bool gps_navigation_screen_is_active(){return screen&&lv_screen_active()==screen;}
bool gps_navigation_history_back(){if(gps_navigation_screen_is_active()&&history_panel){history_close();return true;}return false;}
void gps_navigation_screen_stop(){history_close();close_group_modal();waypoints::release(current);current=nullptr;count=0;points_ready=false;group_page_count=0;group_page_more=false;group_listing_result=vault::Result::Missing;if(group_menu)lv_dropdown_set_options(group_menu,"Unavailable");if(menu)lv_dropdown_set_options(menu,"No waypoints");if(name)lv_textarea_set_text(name,"");gps_manager_release(GpsClient::Waypoints);}
void gps_track_start(){track_logger_start(interval);}
void gps_track_stop(){track_logger_stop();}

namespace {
lv_obj_t* track_reminder=nullptr;
lv_obj_t* reminder_origin=nullptr;
enum class ReminderKind : uint8_t { None, Stationary, AutoSaved, AutoRecovery };
ReminderKind shown_reminder=ReminderKind::None;
ReminderKind pending_reminder(){
    const auto notice=track_logger_auto_stop_notice();
    if(notice==TrackAutoStopNotice::Saved)return ReminderKind::AutoSaved;
    if(notice==TrackAutoStopNotice::RecoveryRequired)return ReminderKind::AutoRecovery;
    return track_logger_stationary_reminder_pending()?ReminderKind::Stationary:ReminderKind::None;
}
void close_track_reminder(){if(track_reminder)lv_obj_delete(track_reminder);}
bool reminder_awake(){return !power_screen_off()&&!power_screen_locked()&&!power_shutting_down()&&!power_motion_glance()&&
    !pin_lock_active()&&!pin_settings_is_active()&&!pin_challenge_is_active()&&!alarm_is_ringing()&&
    !(timer_expired()&&timer_screen_is_active());}
bool reminder_button(lv_obj_t* card,const char* title,int x,int y,int width,uint32_t color,lv_event_cb_t cb){
    auto* b=lv_button_create(card);if(!b)return false;
    lv_obj_set_size(b,width,58);lv_obj_align(b,LV_ALIGN_TOP_MID,x,y);
    lv_obj_set_style_bg_color(b,lv_color_hex(color),0);
    auto* label=lv_label_create(b);if(!label)return false;
    lv_label_set_text(label,title);lv_obj_set_style_text_color(label,lv_color_white(),0);
    lv_obj_set_style_text_font(label,&lv_font_montserrat_20,0);lv_obj_center(label);
    lv_obj_add_event_cb(b,cb,LV_EVENT_CLICKED,nullptr);return true;
}
void reminder_action(bool stop){
    const bool allowed=reminder_awake()&&shown_reminder==ReminderKind::Stationary&&pending_reminder()==shown_reminder&&reminder_origin==lv_screen_active();
    close_track_reminder();
    if(!allowed)return;
    if(stop)track_logger_stop();else track_logger_pause();
    update();
}
}
bool gps_track_reminder_visible(){return track_reminder!=nullptr;}
bool gps_track_reminder_cancel(){
    if(!track_reminder||!reminder_awake())return false;
    if(reminder_origin==lv_screen_active()&&pending_reminder()==shown_reminder){
        if(shown_reminder==ReminderKind::Stationary)track_logger_dismiss_stationary_reminder();
        else track_logger_dismiss_auto_stop_notice();
    }
    close_track_reminder();return true;
}
void gps_track_reminder_tick(){
    const auto kind=pending_reminder();
    if(kind==ReminderKind::None||!reminder_awake()||
       (track_reminder&&(kind!=shown_reminder||reminder_origin!=lv_screen_active()||lv_obj_get_child_count(lv_layer_top())>1||lv_obj_get_child_count(lv_layer_sys()))))close_track_reminder();
    if(track_reminder||kind==ReminderKind::None||!reminder_awake())return;
    // Defer rather than overlay a PIN, sensitive tool, keyboard, other
    // top-layer modal or active touch. Screen capture already rejects the
    // top layer, so the recording reminder remains local to the watch.
    static uint32_t last_attempt=0;
    const auto now=lv_tick_get();if(uint32_t(now-last_attempt)<250)return;last_attempt=now;
    if(ui_scroll_busy()||!panel_screen_content_safe())return;
    track_reminder=lv_obj_create(lv_layer_top());if(!track_reminder)return;
    reminder_origin=lv_screen_active();shown_reminder=kind;
    lv_obj_add_event_cb(track_reminder,[](lv_event_t* e){if(lv_event_get_target(e)==track_reminder){track_reminder=reminder_origin=nullptr;shown_reminder=ReminderKind::None;}},LV_EVENT_DELETE,nullptr);
    lv_obj_set_size(track_reminder,LV_PCT(100),LV_PCT(100));lv_obj_center(track_reminder);
    lv_obj_set_style_bg_color(track_reminder,lv_color_black(),0);lv_obj_set_style_bg_opa(track_reminder,LV_OPA_70,0);
    lv_obj_set_style_border_width(track_reminder,0,0);lv_obj_set_style_pad_all(track_reminder,0,0);
    lv_obj_clear_flag(track_reminder,LV_OBJ_FLAG_SCROLLABLE);lv_obj_clear_flag(track_reminder,LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_flag(track_reminder,LV_OBJ_FLAG_CLICKABLE);
    auto* card=lv_obj_create(track_reminder);if(!card){close_track_reminder();return;}
    lv_obj_set_size(card,350,255);lv_obj_center(card);lv_obj_set_style_pad_all(card,0,0);
    lv_obj_set_style_bg_color(card,lv_color_hex(0x172330),0);lv_obj_set_style_border_color(card,lv_color_hex(0x64748B),0);
    lv_obj_set_style_radius(card,18,0);lv_obj_clear_flag(card,LV_OBJ_FLAG_SCROLLABLE);lv_obj_clear_flag(card,LV_OBJ_FLAG_GESTURE_BUBBLE);
    auto* message=lv_label_create(card);if(!message){close_track_reminder();return;}
    lv_obj_set_width(message,320);lv_label_set_long_mode(message,LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_font(message,&lv_font_montserrat_20,0);lv_obj_set_style_text_color(message,lv_color_white(),0);
    lv_obj_set_style_text_align(message,LV_TEXT_ALIGN_CENTER,0);
    lv_obj_align(message,LV_ALIGN_TOP_MID,0,22);
    if(kind==ReminderKind::Stationary){
        lv_label_set_text(message,"Stationary for 15 minutes\nStill recording.\nAuto-stop at 60 minutes.");
        if(!reminder_button(card,"Pause",-80,104,146,0x245B89,[](lv_event_t*){reminder_action(false);})||
           !reminder_button(card,"Stop",80,104,146,0xA33737,[](lv_event_t*){reminder_action(true);})||
           !reminder_button(card,"Cancel",0,176,306,0x404C5A,[](lv_event_t*){gps_track_reminder_cancel();}))close_track_reminder();
    }else{
        lv_label_set_text(message,kind==ReminderKind::AutoSaved?
            "Live Tracker stopped\nStationary for 60 minutes.\nYour track has been saved.":
            "Live Tracker stopped\nStationary for 60 minutes.\nSave incomplete.\nUse Recover in Track Logger.");
        if(!reminder_button(card,"OK",0,176,306,0x245B89,[](lv_event_t*){gps_track_reminder_cancel();}))close_track_reminder();
    }
}
