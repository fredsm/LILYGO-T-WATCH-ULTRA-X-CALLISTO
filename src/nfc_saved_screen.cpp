#include "screen_owner.h"
#include "nfc_saved_screen.h"
#include "nfc_emulator_screen.h"
#include "nfc_profiles.h"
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
int slots[NFC_PROFILE_LIMIT+1],selected_slot=-1;
unsigned count=0;
NfcRequest pending=0;
int confirm_slot=-1;
bool loading=false;uint32_t view_epoch=0;
lv_obj_t* label(const char* t){
    auto* l=lv_label_create(form);lv_obj_set_width(l,lv_pct(100));
    lv_label_set_long_mode(l,LV_LABEL_LONG_WRAP);lv_obj_set_style_text_color(l,lv_color_white(),0);lv_label_set_text(l,t);return l;
}
void set_status(const char* t){if(status)lv_label_set_text(status,t);}
void fill(const NfcProfile& p){
    loading=true;lv_textarea_set_text(name,p.name);lv_textarea_set_text(payload,p.payload);
    lv_dropdown_set_selected(kind,p.kind==NfcPayloadKind::Uri?1:0);loading=false;
}
void select_slot(int slot){
    nfc_saved_screen_stop();selected_slot=slot;confirm_slot=-1;
    NfcProfile p;if(slot<0||!nfc_profile_get(slot,p,ToolId::NfcSaved))p=NfcProfile{};
    fill(p);set_status(slot<0?"Create a new profile":"Edit saved profile");
}
void reload(int select){
    view_epoch=vault::session_epoch();
    count=1;slots[0]=-1;std::string opts="New profile";unsigned index=0;
    for(unsigned i=0;i<NFC_PROFILE_LIMIT;++i){NfcProfile p;if(!nfc_profile_get(i,p,ToolId::NfcSaved))continue;
        opts+="\n";opts+=p.name;slots[count]=i;if(int(i)==select)index=count;++count;
    }
    loading=true;lv_dropdown_set_options(choices,opts.c_str());lv_dropdown_set_selected(choices,index);loading=false;
    select_slot(slots[index]);
}
NfcProfile current(){
    NfcProfile p;snprintf(p.name,sizeof(p.name),"%s",lv_textarea_get_text(name));
    snprintf(p.payload,sizeof(p.payload),"%s",lv_textarea_get_text(payload));
    p.kind=lv_dropdown_get_selected(kind)?NfcPayloadKind::Uri:NfcPayloadKind::Text;return p;
}
void save(){
    if(pending){set_status("Finish reading first");return;}
    if(strlen(lv_textarea_get_text(name))>NFC_PROFILE_NAME_MAX||strlen(lv_textarea_get_text(payload))>NFC_PROFILE_PAYLOAD_MAX){set_status("Profile too long");return;}
    int slot=nfc_profile_save(selected_slot,current());
    if(slot<0){set_status("Invalid, duplicate, full or storage unavailable");return;}
    watch_keyboard_hide(keyboard);reload(slot);set_status("Saved locally");
}
void remove(){
    if(selected_slot<0){set_status("Select a saved profile");return;}
    if(confirm_slot!=selected_slot){confirm_slot=selected_slot;set_status("Press Delete again to confirm");return;}
    if(!nfc_profile_remove(selected_slot)){set_status("Delete failed");return;}
    reload(-1);set_status("Deleted");
}
void import(){
    confirm_slot=-1;
    if(!tool_policy_enabled("tool:nfc/saved")){set_status("Saved Cards disabled");return;}
    if(pending){nfc_saved_screen_stop();set_status("Read cancelled");return;}
    pending=nfc_reader_request(NfcReadMode::Ndef);
    if(!pending){set_status("NFC unavailable or busy");return;}
    set_status("Tap your NDEF tag (10s)");
}
void service(){
    if(nfc_saved_screen_is_active()&&view_epoch!=vault::session_epoch()){
        nfc_profiles_clear_cache();reload(-1);set_status("Vault access changed; reselect profile.");
    }
    if(!pending)return;
    if(!nfc_saved_screen_is_active()||!tool_policy_enabled("tool:nfc/saved")){nfc_saved_screen_stop();return;}
    if(nfc_reader_status(pending)==NfcReadStatus::Pending)return;
    NfcReadResult r;bool ok=nfc_reader_take(pending,r);pending=0;
    auto p=current();if(!p.name[0])strcpy(p.name,"Imported NDEF");
    if(!ok||!nfc_profile_from_read(r,p)){set_status("No supported complete NDEF text/URL");return;}
    fill(p);set_status("Review content, then Save. No UID copied.");
}
void button(const char* t,lv_event_cb_t cb){
    auto* b=lv_button_create(form);lv_obj_set_size(b,lv_pct(100),50);
    auto* l=lv_label_create(b);lv_label_set_text(l,t);lv_obj_center(l);
    lv_obj_add_event_cb(b,cb,LV_EVENT_CLICKED,nullptr);
}
lv_obj_t* field(const char* title,unsigned max){
    label(title);auto* field=lv_textarea_create(form);lv_obj_set_width(field,lv_pct(100));lv_textarea_set_one_line(field,true);
    lv_textarea_set_max_length(field,max);lv_obj_add_event_cb(field,[](lv_event_t* e){
        auto* t=static_cast<lv_obj_t*>(lv_event_get_target(e));lv_obj_update_layout(form);
        lv_area_t a;lv_obj_get_coords(t,&a);lv_obj_scroll_to_y(form,lv_obj_get_scroll_y(form)+a.y1-90,LV_ANIM_OFF);watch_keyboard_show(keyboard,t);
    },LV_EVENT_FOCUSED,nullptr);
    lv_obj_add_event_cb(field,[](lv_event_t*){if(!loading)confirm_slot=-1;},LV_EVENT_VALUE_CHANGED,nullptr);
    return field;
}
void create(){
    screen=owned_screen_create("tool:nfc/saved","nfc saved");lv_obj_set_style_bg_color(screen,lv_color_black(),0);lv_obj_clear_flag(screen,LV_OBJ_FLAG_SCROLLABLE);
    form=lv_obj_create(screen);lv_obj_set_size(form,lv_pct(100),lv_pct(100));lv_obj_center(form);
    lv_obj_set_style_bg_color(form,lv_color_black(),0);lv_obj_set_style_border_width(form,0,0);
    lv_obj_set_style_pad_all(form,30,0);lv_obj_set_style_pad_row(form,10,0);
    lv_obj_set_flex_flow(form,LV_FLEX_FLOW_COLUMN);lv_obj_set_scroll_dir(form,LV_DIR_VER);
    auto* title=label("SAVED CARDS");lv_obj_set_style_text_font(title,&lv_font_montserrat_24,0);
    label("Local NDEF profiles only (8 slots). Not card clones.");
    choices=lv_dropdown_create(form);lv_obj_set_width(choices,lv_pct(100));
    lv_obj_add_event_cb(choices,[](lv_event_t*){if(!loading){auto i=lv_dropdown_get_selected(choices);if(i<count)select_slot(slots[i]);}},LV_EVENT_VALUE_CHANGED,nullptr);
    status=label("");
    name=field("Profile name",NFC_PROFILE_NAME_MAX);
    label("Content type");kind=lv_dropdown_create(form);lv_obj_set_width(kind,lv_pct(100));lv_dropdown_set_options(kind,"Text\nHTTP(S) URL");
    payload=field("NDEF content (220 bytes)",NFC_PROFILE_PAYLOAD_MAX);
    lv_textarea_set_one_line(payload,false);lv_obj_set_height(payload,90);
    button("Save profile",[](lv_event_t*){save();});
    button("Read NDEF content",[](lv_event_t*){import();});
    button("Open in Emulator",[](lv_event_t*){
        if(selected_slot<0){set_status("Save the profile first");return;}
        if(!tool_policy_enabled("tool:nfc/emulator")){set_status("Emulator disabled");return;}
        nfc_saved_screen_stop();nfc_emulator_screen_show_profile(selected_slot);
    });
    button("Delete",[](lv_event_t*){remove();});
    keyboard=watch_keyboard_create(screen,KeyboardProfile::Compact);
    lv_obj_add_event_cb(keyboard,[](lv_event_t*){watch_keyboard_hide(keyboard);},LV_EVENT_READY,nullptr);
    lv_obj_add_event_cb(keyboard,[](lv_event_t*){watch_keyboard_hide(keyboard);},LV_EVENT_CANCEL,nullptr);
    lv_obj_add_event_cb(screen,[](lv_event_t*){nfc_saved_screen_stop();watch_keyboard_hide(keyboard);fill(NfcProfile{});loading=true;lv_dropdown_set_options(choices,"New profile");loading=false;nfc_profiles_clear_cache();},LV_EVENT_SCREEN_UNLOAD_START,nullptr);
    lv_timer_create([](lv_timer_t*){service();},100,nullptr);
}
}
void nfc_saved_screen_show(){
    if(!tool_policy_enabled("tool:nfc/saved"))return;
    if(!screen)create();bool ok=nfc_profiles_load();reload(-1);if(!ok)set_status("Profile store unavailable or invalid");
    lv_obj_scroll_to_y(form,0,LV_ANIM_OFF);lv_screen_load(screen);
}
bool nfc_saved_screen_is_active(){return screen&&lv_screen_active()==screen;}
void nfc_saved_screen_stop(){
    if(pending){nfc_reader_cancel(pending);NfcReadResult discarded;nfc_reader_take(pending,discarded);pending=0;}
}
bool nfc_saved_screen_back(){if(!nfc_saved_screen_is_active())return false;nfc_saved_screen_stop();if(!tool_folder_return("NFC"))tools_screen_show();return true;}
