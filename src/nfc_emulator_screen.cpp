#include "screen_owner.h"
#include "nfc_emulator_screen.h"
#include "nfc_saved_screen.h"
#include "nfc_emulator.h"
#include "shortcut_registry.h"
#include "tools_screen.h"
#include "tool_policy.h"
#include "vault_manager.h"
#include <lvgl.h>
#include <string>
#include <cstring>

namespace {
lv_obj_t *screen=nullptr,*choices,*preview,*status,*start_button,*start_label;
int slots[NFC_PROFILE_LIMIT+1];
unsigned count=0;uint32_t view_epoch=0;
NfcProfile sample(){
    NfcProfile p;strcpy(p.name,"Built-in test text");strcpy(p.payload,"T-Watch Ultra NFC test");return p;
}
bool selected(NfcProfile& p){
    unsigned i=lv_dropdown_get_selected(choices);
    if(i>=count)return false;
    if(slots[i]<0){p=sample();return true;}
    return nfc_profile_get(slots[i],p);
}
lv_obj_t* label(const char* t){
    auto* l=lv_label_create(screen);lv_obj_set_width(l,lv_pct(100));
    lv_label_set_long_mode(l,LV_LABEL_LONG_WRAP);lv_obj_set_style_text_color(l,lv_color_white(),0);lv_label_set_text(l,t);return l;
}
lv_obj_t* button(const char* t,lv_event_cb_t cb){
    auto* b=lv_button_create(screen);lv_obj_set_size(b,lv_pct(100),52);
    auto* l=lv_label_create(b);lv_label_set_text(l,t);lv_obj_center(l);
    lv_obj_add_event_cb(b,cb,LV_EVENT_CLICKED,nullptr);return b;
}
void update(){
    if(!nfc_emulator_screen_is_active())return;
    if(view_epoch!=vault::session_epoch()){
        view_epoch=vault::session_epoch();nfc_emulator_stop();nfc_profiles_clear_cache();
        count=1;slots[0]=-1;lv_dropdown_set_options(choices,"Built-in test text");
        lv_label_set_text(preview,"Vault access changed; reopen to load profiles.");
    }
    bool running=nfc_emulator_running();
    lv_label_set_text(status,nfc_emulator_status());
    lv_label_set_text(start_label,running?"STOP":"START (60s)");
    if(running)lv_obj_add_state(choices,LV_STATE_DISABLED);else lv_obj_clear_state(choices,LV_STATE_DISABLED);
}
void update_preview(){
    NfcProfile p;if(!selected(p)){lv_label_set_text(preview,"No profile");return;}
    std::string text=p.kind==NfcPayloadKind::Uri?"URL: ":"Text: ";text+=p.payload;
    lv_label_set_text(preview,text.c_str());
}
void create(){
    screen=owned_screen_create("tool:nfc/emulator","nfc emulator");lv_obj_set_style_bg_color(screen,lv_color_black(),0);
    lv_obj_set_style_pad_all(screen,30,0);lv_obj_set_style_pad_row(screen,12,0);
    lv_obj_set_flex_flow(screen,LV_FLEX_FLOW_COLUMN);lv_obj_set_scroll_dir(screen,LV_DIR_VER);
    auto* title=label("NFC EMULATOR");lv_obj_set_style_text_font(title,&lv_font_montserrat_24,0);
    label("Read-only Type 4 NDEF test tag. No copied card identity.");
    choices=lv_dropdown_create(screen);lv_obj_set_width(choices,lv_pct(100));
    lv_obj_add_event_cb(choices,[](lv_event_t*){update_preview();},LV_EVENT_VALUE_CHANGED,nullptr);
    preview=label("");status=label("Stopped");
    start_button=button("START (60s)",[](lv_event_t*){
        if(nfc_emulator_running())nfc_emulator_stop();
        else {NfcProfile p;if(selected(p))nfc_emulator_start(p);}
        update();
    });start_label=lv_obj_get_child(start_button,0);
    button("Saved Cards",[](lv_event_t*){nfc_emulator_stop();nfc_saved_screen_show();});
    label("Requires NFC-A listen and ISO-DEP support. The current pinned driver reports unsupported; Start checks capability.");
    lv_obj_add_event_cb(screen,[](lv_event_t*){nfc_emulator_stop();nfc_profiles_clear_cache();lv_label_set_text(preview,"");lv_dropdown_set_options(choices,"Built-in test text");},LV_EVENT_SCREEN_UNLOAD_START,nullptr);
    lv_timer_create([](lv_timer_t*){update();},250,nullptr);
}
}
void nfc_emulator_screen_show_profile(int slot){
    if(!tool_policy_enabled("tool:nfc/emulator"))return;
    if(!screen)create();
    nfc_emulator_stop();view_epoch=vault::session_epoch();count=1;slots[0]=-1;unsigned selected_index=0;
    std::string opts="Built-in test text";
    for(unsigned i=0;i<NFC_PROFILE_LIMIT;++i){NfcProfile p;if(!nfc_profile_get(i,p))continue;
        opts+="\n";opts+=p.name;slots[count]=i;if(int(i)==slot)selected_index=count;++count;
    }
    lv_dropdown_set_options(choices,opts.c_str());lv_dropdown_set_selected(choices,selected_index);
    update_preview();lv_obj_scroll_to_y(screen,0,LV_ANIM_OFF);lv_screen_load(screen);update();
}
void nfc_emulator_screen_show(){nfc_emulator_screen_show_profile(-1);}
bool nfc_emulator_screen_is_active(){return screen&&lv_screen_active()==screen;}
void nfc_emulator_screen_stop(){nfc_emulator_stop();}
bool nfc_emulator_screen_back(){if(!nfc_emulator_screen_is_active())return false;nfc_emulator_stop();if(!tool_folder_return("NFC"))tools_screen_show();return true;}
