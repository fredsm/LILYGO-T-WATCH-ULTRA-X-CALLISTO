#include "screen_owner.h"
#include "nfc_saved_screen.h"
#include "nfc_emulator_screen.h"
#include "nfc_profiles.h"
#include "nfc_write_screen.h"
#include "nfc_screen.h"
#include "pin_lock_screen.h"
#include "storage_manager.h"
#include "power_manager.h"
#include "memory_manager.h"
#include <new>
#include "keyboard_manager.h"
#include "shortcut_registry.h"
#include "tools_screen.h"
#include "tool_policy.h"
#include "vault_manager.h"
#include <lvgl.h>
#include <string>
#include <cstring>
#include <cstdio>

namespace {
lv_obj_t *screen=nullptr,*form,*choices,*name,*kind,*payload,*status,*keyboard;
lv_obj_t *group_field,*filter_field,*group_picker,*import_picker;lv_timer_t* timer=nullptr;
nfc_library::Page* entries=nullptr;unsigned page=0,group_page=0;bool more_groups=false;
void clear_entries(){if(entries){encryption::clear(entries,sizeof(*entries));tw_memory::release(MemoryOwner::NFC,entries,sizeof(*entries));entries=nullptr;}}
char selected_name[25]{},selected_group[25]{},listed_group[25]{};
NfcRequest pending=0;
bool confirm_delete=false;
bool from_reader=false;
bool loading=false;uint32_t view_epoch=0,view_media=0;
bool view_valid();
lv_obj_t* label(const char* t){
    auto* l=lv_label_create(form);lv_obj_set_width(l,lv_pct(100));
    lv_label_set_long_mode(l,LV_LABEL_LONG_WRAP);lv_obj_set_style_text_color(l,lv_color_white(),0);lv_label_set_text(l,t);return l;
}
void set_status(const char* t){if(status)lv_label_set_text(status,t);}
void fill(const NfcProfile& p){
    loading=true;lv_textarea_set_text(name,p.name);lv_textarea_set_text(payload,p.payload);
    lv_dropdown_set_selected(kind,p.kind==NfcPayloadKind::Uri?1:0);loading=false;
}
void select_slot(unsigned i){
    confirm_delete=false;encryption::clear(selected_name,sizeof(selected_name));encryption::clear(selected_group,sizeof(selected_group));
    NfcProfile p;
    const char* group=listed_group;
    if(view_valid()&&i&&i<=entries->count&&nfc_library::load(group,entries->names[i-1],p)){
        strcpy(selected_name,p.name);strcpy(selected_group,group);
        set_status("Edit saved profile");
    }else set_status(i?"Profile unavailable or protected":"Create a new profile");
    fill(p);encryption::clear(&p,sizeof(p));
}
void reload(const char* select=nullptr){
    view_epoch=vault::session_epoch();view_media=storage_stats().media_generation;
    if(!entries){auto* mem=tw_memory::allocate(MemoryOwner::NFC,sizeof(nfc_library::Page));if(!mem){set_status("Not enough PSRAM");return;}entries=new(mem) nfc_library::Page{};}
    const bool ok=nfc_library::list(lv_textarea_get_text(group_field),page,lv_textarea_get_text(filter_field),*entries);
    snprintf(listed_group,sizeof(listed_group),"%s",lv_textarea_get_text(group_field));
    std::string opts="New profile";unsigned index=0;
    for(unsigned i=0;i<entries->count;++i){opts+='\n';opts+=entries->names[i];if(select&&!strcmp(select,entries->names[i]))index=i+1;}
    loading=true;lv_dropdown_set_options(choices,opts.c_str());lv_dropdown_set_selected(choices,index);loading=false;
    select_slot(index);if(!ok)set_status("SD unavailable or invalid group");
}
void browse_groups(){
    nfc_library::Page groups;bool ok=nfc_library::groups(group_page,groups);more_groups=ok&&groups.more;
    std::string opts="Enter group name";
    for(unsigned i=0;i<groups.count;++i){opts+='\n';opts+=groups.names[i];}
    loading=true;lv_dropdown_set_options(group_picker,opts.c_str());lv_dropdown_set_selected(group_picker,0);loading=false;
    if(!ok)set_status("SD unavailable");
}
bool view_valid(){return entries&&view_epoch==vault::session_epoch()&&view_media==storage_stats().media_generation&&
    tool_policy_enabled("tool:nfc/saved")&&!power_screen_off()&&!power_screen_locked()&&!pin_lock_active();}
NfcProfile current(){
    NfcProfile p;if(!view_valid())return p;snprintf(p.name,sizeof(p.name),"%s",lv_textarea_get_text(name));
    snprintf(p.payload,sizeof(p.payload),"%s",lv_textarea_get_text(payload));
    p.kind=lv_dropdown_get_selected(kind)?NfcPayloadKind::Uri:NfcPayloadKind::Text;return p;
}
void save(){
    if(pending){set_status("Finish reading first");return;}
    if(strlen(lv_textarea_get_text(name))>NFC_PROFILE_NAME_MAX||strlen(lv_textarea_get_text(payload))>NFC_PROFILE_PAYLOAD_MAX){set_status("Profile too long");return;}
    auto p=current();const auto* group=lv_textarea_get_text(group_field);
    bool replace=selected_name[0]&&!strcmp(p.name,selected_name)&&!strcmp(group,selected_group);
    if(!nfc_library::save(group,p,replace)){set_status("Invalid, exists or storage unavailable");return;}
    watch_keyboard_hide(keyboard);reload(p.name);set_status("Saved on SD");
}
void remove(){
    if(!view_valid()||!selected_name[0]){set_status("Refresh and select a saved profile");return;}
    if(!confirm_delete){confirm_delete=true;set_status("Press Delete again to confirm");return;}
    if(!nfc_library::remove(selected_group,selected_name)){set_status("Delete failed");return;}
    reload();set_status("Deleted");
}
void rename(){
    if(!view_valid()||!selected_name[0]){set_status("Refresh and select a profile, then edit its name");return;}
    auto p=current();auto* g=lv_textarea_get_text(group_field);
    if(!strcmp(p.name,selected_name)&&!strcmp(g,selected_group)){set_status("Change the name or group first");return;}
    if(!nfc_library::save(g,p,false)){set_status("New name unavailable");return;}
    if(!nfc_library::remove(selected_group,selected_name)){reload(p.name);set_status("Copied; original retained");return;}
    reload(p.name);set_status("Renamed");
}
void import(){
    confirm_delete=false;
    if(!view_valid()){set_status("Refresh group to authorize");return;}
    if(pending){nfc_saved_screen_stop();set_status("Read cancelled");return;}
    pending=nfc_reader_request(NfcReadMode::Ndef);
    if(!pending){set_status("NFC unavailable or busy");return;}
    set_status("Tap your NDEF tag (10s)");
}
void service(){
    if(nfc_saved_screen_is_active()&&(view_epoch!=vault::session_epoch()||view_media!=storage_stats().media_generation||((power_screen_off()||power_screen_locked()||pin_lock_active())&&(entries||pending||*lv_textarea_get_text(payload))))){
        nfc_saved_screen_stop();nfc_profiles_clear_cache();fill(NfcProfile{});selected_name[0]=0;
        loading=true;lv_dropdown_set_options(choices,"New profile");loading=false;clear_entries();
        view_epoch=vault::session_epoch();view_media=storage_stats().media_generation;
        set_status("Access changed; refresh to authorize.");return;
    }
    if(!pending)return;
    if(!nfc_saved_screen_is_active()||!tool_policy_enabled("tool:nfc/saved")){nfc_saved_screen_stop();return;}
    if(nfc_reader_status(pending)==NfcReadStatus::Pending)return;
    NfcReadResult r;bool ok=nfc_reader_take(pending,r);pending=0;
    auto p=current();if(!p.name[0])strcpy(p.name,"Imported NDEF");
    if(!ok||!nfc_profile_from_read(r,p)){set_status("Requires a single supported NDEF text/URI");return;}
    fill(p);set_status("Review content, then Save. No UID copied.");
}
void button(const char* t,lv_event_cb_t cb){
    auto* b=lv_button_create(form);lv_obj_set_size(b,lv_pct(100),50);
    auto* l=lv_label_create(b);lv_label_set_text(l,t);lv_obj_center(l);
    lv_obj_add_event_cb(b,cb,LV_EVENT_CLICKED,nullptr);
}
void import_file(){
    if(!view_valid()||pending){set_status("Refresh group or finish reading first");return;}
    NfcProfile p;unsigned mode=lv_dropdown_get_selected(import_picker);
    const char* file=lv_textarea_get_text(name);
    bool ok=mode%2?nfc_library::import_native(file,p,mode>=2):nfc_library::import_ndef(file,p,mode>=2);
    if(ok){selected_name[0]=selected_group[0]=0;confirm_delete=false;loading=true;lv_dropdown_set_selected(choices,0);loading=false;fill(p);}
    set_status(ok?"Review and Save (new profile)":"Import not found, protected or unsupported");encryption::clear(&p,sizeof(p));
}
lv_obj_t* field(const char* title,unsigned max){
    label(title);auto* field=lv_textarea_create(form);lv_obj_set_width(field,lv_pct(100));lv_textarea_set_one_line(field,true);
    lv_textarea_set_max_length(field,max);lv_obj_add_event_cb(field,[](lv_event_t* e){
        auto* t=static_cast<lv_obj_t*>(lv_event_get_target(e));lv_obj_update_layout(form);
        lv_area_t a;lv_obj_get_coords(t,&a);lv_obj_scroll_to_y(form,lv_obj_get_scroll_y(form)+a.y1-90,LV_ANIM_OFF);watch_keyboard_show(keyboard,t);
    },LV_EVENT_FOCUSED,nullptr);
    lv_obj_add_event_cb(field,[](lv_event_t*){if(!loading)confirm_delete=false;},LV_EVENT_VALUE_CHANGED,nullptr);
    return field;
}
void create(){
    screen=owned_screen_create("tool:nfc/saved","nfc saved");lv_obj_set_style_bg_color(screen,lv_color_black(),0);lv_obj_clear_flag(screen,LV_OBJ_FLAG_SCROLLABLE);
    form=lv_obj_create(screen);lv_obj_set_size(form,lv_pct(100),lv_pct(100));lv_obj_center(form);
    lv_obj_set_style_bg_color(form,lv_color_black(),0);lv_obj_set_style_border_width(form,0,0);
    lv_obj_set_style_pad_all(form,30,0);lv_obj_set_style_pad_row(form,10,0);
    lv_obj_set_flex_flow(form,LV_FLEX_FLOW_COLUMN);lv_obj_set_scroll_dir(form,LV_DIR_VER);
    auto* title=label("SAVED TAGS");lv_obj_set_style_text_font(title,&lv_font_montserrat_24,0);
    group_field=field("Group (folder)",24);lv_textarea_set_text(group_field,"Default");
    group_picker=lv_dropdown_create(form);lv_obj_set_width(group_picker,lv_pct(100));lv_dropdown_set_options(group_picker,"Enter group name");
    lv_obj_add_event_cb(group_picker,[](lv_event_t*){if(!loading&&lv_dropdown_get_selected(group_picker)){
        auto p=current();bool keep=!selected_name[0]&&nfc_profile_valid(p);
        char group[25];lv_dropdown_get_selected_str(group_picker,group,sizeof(group));lv_textarea_set_text(group_field,group);page=0;reload();
        if(keep&&view_valid()){fill(p);set_status("Review and Save in selected group");}encryption::clear(&p,sizeof(p));
    }},LV_EVENT_VALUE_CHANGED,nullptr);
    button("Browse groups",[](lv_event_t*){group_page=0;browse_groups();});
    button("Next groups",[](lv_event_t*){if(more_groups)++group_page;else group_page=0;browse_groups();});
    filter_field=field("Filter names",24);
    choices=lv_dropdown_create(form);lv_obj_set_width(choices,lv_pct(100));
    lv_obj_add_event_cb(choices,[](lv_event_t*){if(!loading){auto i=lv_dropdown_get_selected(choices);if(entries&&i<=entries->count)select_slot(i);}},LV_EVENT_VALUE_CHANGED,nullptr);
    status=label("");
    button("Refresh group",[](lv_event_t*){page=0;reload();});
    button("Previous page",[](lv_event_t*){if(page)--page;reload();});
    button("Next page",[](lv_event_t*){if(entries&&entries->more)++page;reload();});
    name=field("Profile name",NFC_PROFILE_NAME_MAX);
    label("Content type");kind=lv_dropdown_create(form);lv_obj_set_width(kind,lv_pct(100));lv_dropdown_set_options(kind,"Text\nURI (URL / phone / etc.)");
    payload=field("NDEF content (220 bytes)",NFC_PROFILE_PAYLOAD_MAX);
    lv_textarea_set_one_line(payload,false);lv_obj_set_height(payload,90);
    button("Save profile",[](lv_event_t*){save();});
    button("Read NDEF content",[](lv_event_t*){import();});
    button("Rename / move",[](lv_event_t*){rename();});
    button("Delete",[](lv_event_t*){remove();});
    button("Write this content",[](lv_event_t*){auto p=current();if(!nfc_profile_valid(p)||!nfc_write_screen_prefill(p)){set_status("Writer unavailable or invalid content");}});
    label("Import by profile name");import_picker=lv_dropdown_create(form);lv_obj_set_width(import_picker,lv_pct(100));
    lv_dropdown_set_options(import_picker,"Import .ndef\nImport .nfc\nRestore .ndef export\nRestore .nfc export");
    button("Import / restore",[](lv_event_t*){import_file();});
    button("Export .ndef",[](lv_event_t*){set_status(nfc_library::export_ndef(current())?"Exported (existing protection applies)":"Export failed or exists");});
    button("Export .nfc backup",[](lv_event_t*){set_status(nfc_library::export_native(current())?"Exported (existing protection applies)":"Export failed or exists");});
    button("Copy legacy profiles",[](lv_event_t*){if(!view_valid()||pending){set_status("Refresh group or finish reading first");return;}unsigned copied=0;bool ok=nfc_library::migrate_legacy(copied);lv_textarea_set_text(group_field,"Legacy");page=0;reload();char msg[80];snprintf(msg,sizeof(msg),"%u copied; originals retained%s",copied,ok?"":" (check conflicts)");set_status(msg);});
    keyboard=watch_keyboard_create(screen,KeyboardProfile::Compact);
    lv_obj_add_event_cb(keyboard,[](lv_event_t*){watch_keyboard_hide(keyboard);},LV_EVENT_READY,nullptr);
    lv_obj_add_event_cb(keyboard,[](lv_event_t*){watch_keyboard_hide(keyboard);},LV_EVENT_CANCEL,nullptr);
    lv_obj_add_event_cb(screen,[](lv_event_t*){nfc_saved_screen_stop();watch_keyboard_hide(keyboard);fill(NfcProfile{});lv_textarea_set_text(filter_field,"");lv_textarea_set_text(group_field,"Default");loading=true;lv_dropdown_set_options(choices,"New profile");loading=false;nfc_profiles_clear_cache();if(timer)lv_timer_pause(timer);},LV_EVENT_SCREEN_UNLOAD_START,nullptr);
    timer=lv_timer_create([](lv_timer_t*){service();},100,nullptr);lv_timer_pause(timer);
}
}
void nfc_saved_screen_show(){
    if(!tool_policy_enabled("tool:nfc/saved"))return;
    if(!screen)create();from_reader=false;page=group_page=0;reload();browse_groups();lv_timer_resume(timer);
    lv_obj_scroll_to_y(form,0,LV_ANIM_OFF);lv_screen_load(screen);
}
bool nfc_saved_screen_prefill(const NfcProfile& profile){
    if(!nfc_profile_valid(profile)||!tool_policy_enabled("tool:nfc/saved")||power_screen_off()||power_screen_locked()||pin_lock_active())return false;
    nfc_saved_screen_show();from_reader=true;fill(profile);set_status("Review content, choose group and name, then Save");return true;
}
void nfc_saved_screen_resume(){bool parent=from_reader;nfc_saved_screen_show();from_reader=parent;}
bool nfc_saved_screen_is_active(){return screen&&lv_screen_active()==screen;}
void nfc_saved_screen_stop(){
    if(pending){nfc_reader_cancel(pending);NfcReadResult discarded;nfc_reader_take(pending,discarded);pending=0;}
    if(screen){fill(NfcProfile{});encryption::clear(selected_name,sizeof(selected_name));encryption::clear(selected_group,sizeof(selected_group));encryption::clear(listed_group,sizeof(listed_group));loading=true;lv_dropdown_set_options(choices,"New profile");lv_dropdown_set_options(group_picker,"Enter group name");loading=false;clear_entries();}
    nfc_profiles_clear_cache();
}
bool nfc_saved_screen_back(){if(!nfc_saved_screen_is_active())return false;nfc_saved_screen_stop();if(from_reader){from_reader=false;nfc_tools_return();return true;}if(!tool_folder_return("NFC"))tools_screen_show();return true;}
