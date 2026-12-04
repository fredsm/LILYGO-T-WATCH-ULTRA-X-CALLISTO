#include "tool_policy.h"
#include "threat_radar_screen.h"
#include "threat_radar.h"
#include "wardriver_screen.h"
#include "map_screen.h"
#include "storage_manager.h"
#include <SD.h>
#include <lvgl.h>
#include <stdio.h>
#include <string.h>

namespace {
lv_obj_t *screen=nullptr,*list=nullptr,*status=nullptr,*history_label=nullptr;
bool history=false, report=false;
char reports[12][96]{};
constexpr int rows=16;
TrThreat contacts[rows]{};
int count=0;
uint32_t render_hash=0;
lv_color_t color(uint8_t level){
    return level>=TR_LVL_LIKELY?lv_color_hex(0xff9922):lv_color_hex(0xffcc00);
}
void text(const char* value){
    auto* l=lv_label_create(list);lv_obj_set_width(l,360);lv_label_set_long_mode(l,LV_LABEL_LONG_WRAP);
    lv_label_set_text(l,value);
}
// Read only the last bounded window of a local text file.
bool read_tail(const char* path,char* buf,size_t cap){
    StorageAccess access;
    if(!access){text("SD unavailable");return false;}
    File f=SD.open(path,FILE_READ);
    if(!f){text("No saved history yet");return false;}
    size_t start=f.size()>cap?f.size()-cap:0;
    if(start&&!f.seek(start)){text("Unable to read history");f.close();return false;}
    size_t n=f.read(reinterpret_cast<uint8_t*>(buf),cap);buf[n]=0;f.close();
    if(start){auto* newline=strchr(buf,'\n');if(newline)memmove(buf,newline+1,strlen(newline+1)+1);}
    return true;
}
void refresh(){
    if(history)return;
    TrThreat next[rows]{};
    int n=threatradar_get_threats(next,rows);
    uint32_t hash=2166136261u;
    for(int i=0;i<n;++i){
        const auto* bytes=reinterpret_cast<const uint8_t*>(&next[i]);
        for(size_t j=0;j<sizeof(TrThreat);++j)hash=(hash^bytes[j])*16777619u;
    }
    hash=(hash^uint32_t(wardriver_is_running()))*16777619u;
    if(hash==render_hash&&n==count)return;
    render_hash=hash;memcpy(contacts,next,n*sizeof(TrThreat));
    count=n;lv_obj_clean(list);
    lv_label_set_text_fmt(status,"%s | %d indicators",wardriver_is_running()?"Survey running":"Survey stopped",n);
    text("Receiver locations only. Repeated sightings do not prove following.");
    if(!n){text("No co-movement indicators yet. Move with GPS enabled and allow at least 5 min.");return;}
    for(int i=0;i<n;++i){
        auto& t=contacts[i];
        auto* b=lv_button_create(list);lv_obj_set_size(b,360,92);
        lv_obj_set_style_bg_color(b,lv_color_hex(0x222222),0);
        auto* l=lv_label_create(b);lv_obj_set_width(l,340);lv_label_set_long_mode(l,LV_LABEL_LONG_WRAP);
        lv_obj_set_style_text_color(l,color(t.level),0);
        lv_label_set_text_fmt(l,"%s %s | %s\n%u m · %u min · %u pts\n..%02X:%02X:%02X | %d dBm | Map",
            t.radio=='W'?"WiFi":"BLE",threatradar_category_name(t.category),threatradar_level_name(t.level),
            unsigned(t.span_m),unsigned(t.span_min),unsigned(t.waypoints),t.mac[3],t.mac[4],t.mac[5],int(t.best_rssi));
        lv_obj_center(l);
        // A map selection deliberately ends an active survey; coordinates mark
        // the WATCH's first receiver location, never a transmitter position.
        lv_obj_add_event_cb(b,[](lv_event_t* e){
            auto i=static_cast<int>(reinterpret_cast<intptr_t>(lv_event_get_user_data(e)));
            if(i>=count||!tool_policy_enabled("GPS"))return;
            auto t=contacts[i];wardriver_screen_stop();
            map_screen_observation(t.first_lat,t.first_lon);
        },LV_EVENT_CLICKED,reinterpret_cast<void*>(intptr_t(i)));
    }
}
void show_history(){
    history=true;report=false;lv_obj_clean(list);lv_label_set_text(status,"Recent local sessions");
    lv_label_set_text(history_label,"Results");
    text("Latest surveys. Tap a session for its local motion report. Full CSV files are in /Wardrive.");
    char buf[3501];if(!read_tail("/Wardrive/History.txt",buf,sizeof(buf)-1))return;
    const char* lines[12]{};int n=0;char* save=nullptr;
    for(char* line=strtok_r(buf,"\n",&save);line;line=strtok_r(nullptr,"\n",&save)){
        if(n==12){memmove(lines,lines+1,11*sizeof(lines[0]));--n;}
        lines[n++]=line;
    }
    for(int i=n-1;i>=0;--i){
        const char* sep=strchr(lines[i],' ');
        if(!sep||strncmp(lines[i],"Motion_",7)||size_t(sep-lines[i])>=70)continue;
        char name[72]{};memcpy(name,lines[i],sep-lines[i]);
        // Do not interpret arbitrary SD text as a filesystem path.
        if(strchr(name,'/')||strchr(name,'\\')||strstr(name,"..")||!strstr(name,".txt"))continue;
        snprintf(reports[i],sizeof(reports[i]),"/Wardrive/%s",name);
        auto* b=lv_button_create(list);lv_obj_set_size(b,360,88);
        auto* l=lv_label_create(b);lv_obj_set_width(l,338);lv_label_set_long_mode(l,LV_LABEL_LONG_WRAP);
        lv_label_set_text(l,lines[i]);lv_obj_center(l);
        lv_obj_add_event_cb(b,[](lv_event_t* e){
            int idx=int(reinterpret_cast<intptr_t>(lv_event_get_user_data(e)));
            report=true;lv_obj_clean(list);lv_label_set_text(status,"Saved movement report");
            lv_label_set_text(history_label,"History");
            char detail[3501];if(read_tail(reports[idx],detail,sizeof(detail)-1))text(detail);
        },LV_EVENT_CLICKED,reinterpret_cast<void*>(intptr_t(i)));
    }
}
void back(){wardriver_screen_show();}
}
void threat_radar_screen_create(){
    if(screen)return;
    screen=lv_obj_create(nullptr);lv_obj_set_style_bg_color(screen,lv_color_black(),0);
    lv_obj_clear_flag(screen,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(screen,[](lv_event_t*){if(!wardriver_internal_navigation())wardriver_screen_stop();},LV_EVENT_SCREEN_UNLOAD_START,nullptr);
    lv_obj_add_event_cb(screen,[](lv_event_t* e){
        auto* in=lv_event_get_indev(e);if(in&&(lv_indev_get_gesture_dir(in)==LV_DIR_TOP||lv_indev_get_gesture_dir(in)==LV_DIR_RIGHT))back();
    },LV_EVENT_GESTURE,nullptr);
    auto* title=lv_label_create(screen);lv_label_set_text(title,"CO-MOVEMENT");lv_obj_align(title,LV_ALIGN_TOP_MID,0,25);
    status=lv_label_create(screen);lv_obj_align(status,LV_ALIGN_TOP_MID,0,55);
    list=lv_obj_create(screen);lv_obj_set_size(list,390,292);lv_obj_align(list,LV_ALIGN_TOP_MID,0,82);
    lv_obj_set_flex_flow(list,LV_FLEX_FLOW_COLUMN);lv_obj_set_flex_align(list,LV_FLEX_ALIGN_START,LV_FLEX_ALIGN_CENTER,LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_bg_color(list,lv_color_black(),0);lv_obj_set_style_border_width(list,0,0);
    auto make=[](const char* name,int x,lv_event_cb_t cb){
        auto* b=lv_button_create(screen);lv_obj_set_size(b,168,44);lv_obj_align(b,LV_ALIGN_TOP_MID,x,385);
        auto* l=lv_label_create(b);lv_label_set_text(l,name);lv_obj_center(l);
        lv_obj_add_event_cb(b,cb,LV_EVENT_CLICKED,nullptr);return l;
    };
    make("Survey",-88,[](lv_event_t*){back();});
    history_label=make("History",88,[](lv_event_t*){
        if(report){show_history();}else if(history){render_hash=0;history=false;lv_label_set_text(history_label,"History");refresh();}else show_history();
    });
    lv_timer_create([](lv_timer_t*){
        if(threat_radar_screen_is_active()&&!history&&!lv_obj_is_scrolling(list))refresh();
    },2000,nullptr);
}
void threat_radar_screen_show(){
    if(!tool_policy_enabled("Wardriver"))return;
    threat_radar_screen_create();render_hash=0;history=false;report=false;lv_label_set_text(history_label,"History");refresh();lv_screen_load(screen);
}
bool threat_radar_screen_is_active(){return screen&&lv_screen_active()==screen;}

void threat_radar_screen_show_history(){if(!tool_policy_enabled("Wardriver"))return;threat_radar_screen_show();show_history();}
