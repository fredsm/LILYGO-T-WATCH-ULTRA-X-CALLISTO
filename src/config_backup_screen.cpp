#include "screen_owner.h"
#include "config_backup.h"
#include "firmware_version.h"
#include "settings_screen.h"
#include "pin_lock_screen.h"
#include "webpanel.h"
#include "power_manager.h"
#include <lvgl.h>
#include <string>
#include <vector>
namespace {
lv_obj_t* screen=nullptr;
std::string selected,pending,notice;
std::vector<std::string> names;
unsigned page=0;bool more=false;
void render();
void label(const char* text){
    auto* l=lv_label_create(screen);lv_obj_set_width(l,340);lv_label_set_long_mode(l,LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_align(l,LV_TEXT_ALIGN_CENTER,0);lv_obj_set_style_text_color(l,lv_color_white(),0);lv_label_set_text(l,text);
}
void button(const char* text,lv_event_cb_t cb,uintptr_t data=0){
    auto* b=lv_button_create(screen);lv_obj_set_size(b,340,46);auto* l=lv_label_create(b);lv_obj_set_width(l,322);lv_label_set_long_mode(l,LV_LABEL_LONG_DOT);lv_obj_set_style_text_align(l,LV_TEXT_ALIGN_CENTER,0);lv_label_set_text(l,text);lv_obj_center(l);
    lv_obj_add_event_cb(b,cb,LV_EVENT_CLICKED,reinterpret_cast<void*>(data));
}
void render(){
    if(!screen)return;lv_obj_clean(screen);
    label("BACKUP & RESTORE");label("Firmware " TWATCH_FW_VERSION " (" TWATCH_FW_EDITION ")");
    std::string build="Build: ";build+=std::string(TWATCH_BUILD_ID).substr(0,12);label(build.c_str());
    label("Configuration only. Same firmware build required.");
    if(!notice.empty())label(notice.c_str());
    button("Create backup on SD",[](lv_event_t*){std::string name;config_backup_create(name,notice);selected=name;render();});
    button("Refresh list",[](lv_event_t*){notice.clear();render();});
    if(!selected.empty()){
        label(("Selected: "+selected).c_str());
        button("Restore selected (PIN)",[](lv_event_t*){if(!config_backup_request_restore(selected.c_str())){if(notice.empty()||notice=="Compatible backup")notice="Set a Watch PIN first or retry when unlocked.";render();}});
    }
    if(!config_backup_list(names,page,&more)){label("SD unavailable");return;}
    if(names.empty())label("No backups on this page");
    if(page)button("Previous page",[](lv_event_t*){--page;render();});
    if(more)button("Next page",[](lv_event_t*){++page;render();});
    for(size_t i=0;i<names.size();++i)button(names[i].c_str(),[](lv_event_t* e){auto i=reinterpret_cast<uintptr_t>(lv_event_get_user_data(e));if(i<names.size()){selected=names[i];config_backup_inspect(selected.c_str(),notice);render();lv_obj_scroll_to_y(screen,0,LV_ANIM_OFF);}},i);
}
}
void config_backup_screen_show(){
    if(!screen){screen=owned_screen_create("Settings","config backup");lv_obj_set_flex_flow(screen,LV_FLEX_FLOW_COLUMN);lv_obj_set_flex_align(screen,LV_FLEX_ALIGN_START,LV_FLEX_ALIGN_CENTER,LV_FLEX_ALIGN_CENTER);
        lv_obj_add_event_cb(screen,[](lv_event_t* e){auto* old=static_cast<lv_obj_t*>(lv_event_get_target(e));screen=nullptr;std::vector<std::string>().swap(names);selected.clear();page=0;lv_obj_delete_async(old);},LV_EVENT_SCREEN_UNLOADED,nullptr);
        lv_obj_set_style_pad_top(screen,32,0);lv_obj_set_style_pad_bottom(screen,45,0);lv_obj_set_style_pad_row(screen,7,0);lv_obj_set_style_bg_color(screen,lv_color_black(),0);}
    render();lv_screen_load(screen);
}
bool config_backup_screen_is_active(){return screen&&lv_screen_active()==screen;}
bool config_backup_screen_back(){if(!config_backup_screen_is_active())return false;settings_screen_show();return true;}
bool config_backup_request_restore(const char* name,std::string* reason){
    if(!pending.empty()&&!pin_challenge_is_active())pending.clear();
    if(!pending.empty()||!pin_settings_configured()||pin_lock_active()||power_screen_off()){
        if(reason)*reason="Watch PIN approval unavailable";return false;
    }
    if(!config_backup_inspect(name,notice)){if(reason)*reason=notice;return false;}
    pending=name;
    if(!pin_challenge_show("RESTORE BACKUP",[](bool ok){
        auto file=pending;pending.clear();
        if(ok&&!pin_lock_active()&&!power_screen_off()){
            if(webpanel_is_running())webpanel_stop();
            config_backup_restore(file.c_str(),notice);
        }else notice="Restore cancelled";
        if(!pin_lock_active()&&!power_screen_off())config_backup_screen_show();
    })){pending.clear();if(reason)*reason="Watch PIN approval unavailable";return false;}
    return true;
}
