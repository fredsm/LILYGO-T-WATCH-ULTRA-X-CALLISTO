#include "screen_owner.h"
#include "ble_signature_screen.h"
#include "ble_signatures.h"
#include "ble_signature_files.h"
#include "ble_pair_screen.h"
#include "ble_pair_audit.h"
#include "tool_policy.h"
#include "keyboard_manager.h"
#include <LilyGoLib.h>
#include <cstring>
#include <cstdio>
#include <cstdlib>

namespace {
lv_obj_t *screen=nullptr,*list=nullptr,*editor=nullptr,*status=nullptr,*keyboard=nullptr;
lv_obj_t *label_field=nullptr,*name_field=nullptr,*mode_field=nullptr,*type_field=nullptr,*pattern_field=nullptr,*rssi_field=nullptr;
lv_obj_t *hint=nullptr,*monitor_button=nullptr,*delete_button=nullptr;
unsigned editing=0;
enum class Page { Rules, Builtin, History, Settings };
Page page=Page::Rules;
enum class Confirm { None, Import, Export, Clear };
Confirm confirm=Confirm::None;
uint32_t last_revision=0;
bool last_running=false;
constexpr uint8_t types[]={0,0xff,0x16,0x21,0x20,0x02,0x03,0x06,0x07};
void refresh();
void select_page(Page p){page=p;confirm=Confirm::None;refresh();}
void edit(unsigned index,const char* prefill=nullptr);
lv_obj_t* title(lv_obj_t* parent,const char* s,int x,int y,int w=360){
    auto* o=lv_label_create(parent);lv_label_set_text(o,s);lv_obj_set_pos(o,x,y);lv_obj_set_width(o,w);
    lv_obj_set_style_text_color(o,lv_color_hex(0x65e6b3),0);lv_obj_set_style_text_font(o,&lv_font_montserrat_16,0);return o;
}
lv_obj_t* button(lv_obj_t* parent,const char* s,int x,int y,int w,int h,lv_event_cb_t cb,void* data=nullptr){
    auto* b=lv_btn_create(parent);lv_obj_set_size(b,w,h);lv_obj_set_pos(b,x,y);
    lv_obj_set_style_bg_color(b,lv_color_hex(0x16473f),0);auto* l=lv_label_create(b);lv_label_set_text(l,s);lv_obj_center(l);
    lv_obj_add_event_cb(b,cb,LV_EVENT_CLICKED,data);return b;
}
void show_list(){watch_keyboard_hide(keyboard);lv_obj_add_flag(editor,LV_OBJ_FLAG_HIDDEN);lv_obj_clear_flag(list,LV_OBJ_FLAG_HIDDEN);refresh();}
void leave(){watch_keyboard_hide(keyboard);ble_pair_screen_show();}
void toggle(lv_event_t*){
    if(ble_signatures_monitoring()){ble_signatures_stop();bpa_stop();}
    else if(ble_signatures_start()){
        if(!bpa_start()){ble_signatures_stop();lv_label_set_text(status,"BLE unavailable");return;}
        last_revision=ble_signatures_alert_revision();
    }else{lv_label_set_text(status,"Select at least one valid signature");return;}
    refresh();
}
void select_all(bool enabled){
    bool ok=page==Page::Builtin?ble_signatures_select_builtins(enabled?BLE_BUILTIN_ALL:0):ble_signatures_select_all(enabled);
    if(!ok){lv_label_set_text(status,"Stop monitoring or retry save");return;}refresh();
}
const char* file_result(BleSignatureFileResult r){
    switch(r){
      case BleSignatureFileResult::Ok:return "Done";
      case BleSignatureFileResult::Busy:return "Stop monitor / release SD USB";
      case BleSignatureFileResult::Missing:return "No /BLE/signatures.json";
      case BleSignatureFileResult::Invalid:return "Invalid signature JSON";
      default:return "Could not save";
    }
}
void refresh(){
    if(!screen||!list||!lv_obj_has_flag(editor,LV_OBJ_FLAG_HIDDEN))return;
    lv_obj_clean(list);
    const bool running=ble_signatures_monitoring();
    lv_label_set_text(lv_obj_get_child(monitor_button,0),running?"STOP":"MONITOR");
    lv_label_set_text_fmt(status,"%s | %u custom | %u alerts",running?"Monitoring":"Stopped",ble_signatures_count(),ble_signatures_alert_count());
    if(ble_signatures_history_save_failed())lv_label_set_text(status,"Alert history save failed");
    if(page==Page::Builtin){
        auto* heading=lv_label_create(list);lv_label_set_text(heading,"Built-in signature groups");
        const auto mask=ble_signatures_builtin_selection();
        for(unsigned i=0;i<BLE_BUILTIN_COUNT;++i){
            auto* row=lv_obj_create(list);lv_obj_set_size(row,lv_pct(100),58);lv_obj_set_style_pad_all(row,3,0);lv_obj_clear_flag(row,LV_OBJ_FLAG_SCROLLABLE);
            auto* cb=lv_checkbox_create(row);lv_checkbox_set_text(cb,ble_builtin_label(BleBuiltin(i)));lv_obj_set_pos(cb,2,0);
            if(mask&(1u<<i))lv_obj_add_state(cb,LV_STATE_CHECKED);
            if(running)lv_obj_add_state(cb,LV_STATE_DISABLED);
            lv_obj_add_event_cb(cb,[](lv_event_t* e){
                auto* obj=static_cast<lv_obj_t*>(lv_event_get_target(e));unsigned i=unsigned(reinterpret_cast<uintptr_t>(lv_event_get_user_data(e)));
                auto old=ble_signatures_builtin_selection();auto bit=1u<<i;
                auto next=lv_obj_has_state(obj,LV_STATE_CHECKED)?old|bit:old&~bit;
                if(!ble_signatures_select_builtins(next)){
                    if(old&bit)lv_obj_add_state(obj,LV_STATE_CHECKED);else lv_obj_clear_state(obj,LV_STATE_CHECKED);
                    lv_label_set_text(status,"Stop monitor or retry save");
                }
            },LV_EVENT_VALUE_CHANGED,reinterpret_cast<void*>(uintptr_t(i)));
            auto* info=lv_label_create(row);lv_obj_set_width(info,lv_pct(100));lv_obj_set_pos(info,2,28);lv_obj_set_style_text_font(info,&lv_font_montserrat_14,0);
            lv_label_set_text(info,ble_builtin_description(BleBuiltin(i)));
        }
        return;
    }
    if(page==Page::Settings){
        auto* label=lv_label_create(list);lv_label_set_text(label,"/BLE/signatures.json");
        auto* row=lv_obj_create(list);lv_obj_set_size(row,lv_pct(100),48);lv_obj_set_style_pad_all(row,0,0);lv_obj_clear_flag(row,LV_OBJ_FLAG_SCROLLABLE);
        auto* import=button(row,confirm==Confirm::Import?"REPLACE?":"IMPORT",2,2,160,42,[](lv_event_t*){
            if(confirm!=Confirm::Import){confirm=Confirm::Import;refresh();lv_label_set_text(status,"Tap REPLACE to replace all rules");return;}
            confirm=Confirm::None;auto result=ble_signatures_import_sd();refresh();lv_label_set_text(status,file_result(result));
        });
        if(running)lv_obj_add_state(import,LV_STATE_DISABLED);
        button(row,confirm==Confirm::Export?"OVERWRITE?":"EXPORT",171,2,160,42,[](lv_event_t*){
            if(confirm!=Confirm::Export){confirm=Confirm::Export;refresh();lv_label_set_text(status,"Tap OVERWRITE to save SD file");return;}
            confirm=Confirm::None;auto result=ble_signatures_export_sd();refresh();lv_label_set_text(status,file_result(result));
        });
        auto* v=lv_checkbox_create(list);lv_checkbox_set_text(v,"Vibrate on match");
        if(ble_signatures_vibrate())lv_obj_add_state(v,LV_STATE_CHECKED);
        lv_obj_add_event_cb(v,[](lv_event_t* e){
            auto* obj=static_cast<lv_obj_t*>(lv_event_get_target(e));
            if(!ble_signatures_set_vibrate(lv_obj_has_state(obj,LV_STATE_CHECKED))){
                if(ble_signatures_vibrate())lv_obj_add_state(obj,LV_STATE_CHECKED);else lv_obj_clear_state(obj,LV_STATE_CHECKED);
                lv_label_set_text(status,"Could not save vibration setting");
            }
        },LV_EVENT_VALUE_CHANGED,nullptr);
        auto* keep=lv_checkbox_create(list);lv_checkbox_set_text(keep,"Keep last 20 alerts");
        if(ble_signatures_keep_history())lv_obj_add_state(keep,LV_STATE_CHECKED);
        lv_obj_add_event_cb(keep,[](lv_event_t* e){
            auto* obj=static_cast<lv_obj_t*>(lv_event_get_target(e));
            bool ok=ble_signatures_set_keep_history(lv_obj_has_state(obj,LV_STATE_CHECKED));
            if(ble_signatures_keep_history())lv_obj_add_state(obj,LV_STATE_CHECKED);else lv_obj_clear_state(obj,LV_STATE_CHECKED);
            lv_label_set_text(status,ok?"History preference saved":"History save failed");
        },LV_EVENT_VALUE_CHANGED,nullptr);
        auto* info=lv_label_create(list);lv_obj_set_width(info,lv_pct(100));lv_label_set_text(info,"Saved history is local. Turning off removes its saved copy.");
        return;
    }
    if(page==Page::History){
        auto* row=lv_obj_create(list);lv_obj_set_size(row,lv_pct(100),48);lv_obj_set_style_pad_all(row,0,0);lv_obj_clear_flag(row,LV_OBJ_FLAG_SCROLLABLE);
        auto* clear=button(row,confirm==Confirm::Clear?"CONFIRM CLEAR":"CLEAR HISTORY",5,2,320,42,[](lv_event_t*){
            if(confirm!=Confirm::Clear){confirm=Confirm::Clear;refresh();return;}
            confirm=Confirm::None;bool ok=ble_signatures_clear_alerts();refresh();if(!ok)lv_label_set_text(status,"Could not clear saved history");
        });
        if(!ble_signatures_alert_count())lv_obj_add_state(clear,LV_STATE_DISABLED);
        for(unsigned i=0;i<ble_signatures_alert_count();++i){
            const auto* a=ble_signatures_alert(i);auto* l=lv_label_create(list);
            if(a->utc[0])lv_label_set_text_fmt(l,"%s | %d dBm\n%s",a->label,int(a->rssi),a->utc);
            else if(a->restored)lv_label_set_text_fmt(l,"%s | %d dBm\nPrevious session +%lu s",a->label,int(a->rssi),(unsigned long)(a->seen_ms/1000));
            else lv_label_set_text_fmt(l,"%s | %d dBm | +%lu s",a->label,int(a->rssi),(unsigned long)(a->seen_ms/1000));
            lv_obj_set_width(l,lv_pct(100));
        }
        if(!ble_signatures_alert_count())lv_label_set_text(lv_label_create(list),"No matches yet.");
        return;
    }
    for(unsigned i=0;i<ble_signatures_count();++i){
        const auto* r=ble_signatures_get(i);
        auto* row=lv_obj_create(list);lv_obj_set_size(row,lv_pct(100),50);lv_obj_set_style_pad_all(row,3,0);lv_obj_clear_flag(row,LV_OBJ_FLAG_SCROLLABLE);
        auto* c=lv_checkbox_create(row);lv_checkbox_set_text(c,r->label);lv_obj_set_width(c,240);lv_obj_align(c,LV_ALIGN_LEFT_MID,0,0);
        if(r->enabled)lv_obj_add_state(c,LV_STATE_CHECKED);
        if(running)lv_obj_add_state(c,LV_STATE_DISABLED);
        lv_obj_add_event_cb(c,[](lv_event_t* ev){
            auto i=unsigned(reinterpret_cast<uintptr_t>(lv_event_get_user_data(ev)));auto* r=ble_signatures_get(i);if(!r)return;
            auto* cb=static_cast<lv_obj_t*>(lv_event_get_target(ev));auto next=*r;next.enabled=lv_obj_has_state(cb,LV_STATE_CHECKED);
            if(!ble_signatures_put(i,next)){
                if(r->enabled)lv_obj_add_state(cb,LV_STATE_CHECKED);else lv_obj_clear_state(cb,LV_STATE_CHECKED);
                lv_label_set_text(status,"Cannot save selection");
            }
        },LV_EVENT_VALUE_CHANGED,reinterpret_cast<void*>(uintptr_t(i)));
        auto* b=button(row,"EDIT",245,2,78,39,[](lv_event_t* ev){edit(unsigned(reinterpret_cast<uintptr_t>(lv_event_get_user_data(ev))));},reinterpret_cast<void*>(uintptr_t(i)));
        if(running)lv_obj_add_state(b,LV_STATE_DISABLED);
    }
    if(!ble_signatures_count())lv_label_set_text(lv_label_create(list),"Tap NEW to add a rule.");
}
lv_obj_t* field(const char* caption,int y,unsigned limit,const char* placeholder){
    title(editor,caption,10,y);
    auto* o=lv_textarea_create(editor);lv_obj_set_pos(o,10,y+20);lv_obj_set_size(o,330,38);
    lv_textarea_set_one_line(o,true);lv_textarea_set_max_length(o,limit);lv_textarea_set_placeholder_text(o,placeholder);
    lv_obj_add_event_cb(o,[](lv_event_t* ev){
        lv_keyboard_set_mode(keyboard,LV_KEYBOARD_MODE_TEXT_LOWER);
        watch_keyboard_show(keyboard,static_cast<lv_obj_t*>(lv_event_get_target(ev)));
    },LV_EVENT_FOCUSED,nullptr);return o;
}
void edit(unsigned index,const char* prefill){
    if(ble_signatures_monitoring()){lv_label_set_text(status,"Stop monitoring to edit");return;}
    if(index>=BLE_SIGNATURE_MAX){lv_label_set_text(status,"Signature limit reached");return;}
    page=Page::Rules;confirm=Confirm::None;editing=index;BleSignature r{};if(auto* old=ble_signatures_get(index))r=*old;
    if(prefill){snprintf(r.name,sizeof(r.name),"%s",prefill);snprintf(r.label,sizeof(r.label),"%s",prefill);}
    lv_textarea_set_text(label_field,r.label);lv_textarea_set_text(name_field,r.name);
    lv_dropdown_set_selected(mode_field,unsigned(r.name_match));
    unsigned t=0;for(unsigned i=0;i<sizeof(types);++i)if(types[i]==r.ad_type)t=i;
    lv_dropdown_set_selected(type_field,t);
    char b[49];ble_signature_format_pattern(r,b,sizeof(b));lv_textarea_set_text(pattern_field,b);
    snprintf(b,sizeof(b),"%d",int(r.min_rssi));lv_textarea_set_text(rssi_field,b);
    if(index<ble_signatures_count())lv_obj_clear_flag(delete_button,LV_OBJ_FLAG_HIDDEN);else lv_obj_add_flag(delete_button,LV_OBJ_FLAG_HIDDEN);
    lv_label_set_text(hint,"Name and AD fields are ANDed. Hex ?? = wildcard.");
    lv_obj_add_flag(list,LV_OBJ_FLAG_HIDDEN);lv_obj_clear_flag(editor,LV_OBJ_FLAG_HIDDEN);lv_obj_move_foreground(editor);
    lv_obj_scroll_to_y(editor,0,LV_ANIM_OFF);
}
void save(lv_event_t*){
    BleSignature r{};if(auto* old=ble_signatures_get(editing))r=*old;
    snprintf(r.label,sizeof(r.label),"%s",lv_textarea_get_text(label_field));snprintf(r.name,sizeof(r.name),"%s",lv_textarea_get_text(name_field));
    r.name_match=BleNameMatch(lv_dropdown_get_selected(mode_field));
    r.ad_type=types[lv_dropdown_get_selected(type_field)];
    char* end=nullptr;const char* start=lv_textarea_get_text(rssi_field);long value=strtol(start,&end,10);
    if(end==start||*end||value<-120||value>0){lv_label_set_text(hint,"RSSI must be -120 to 0");return;}
    r.min_rssi=int8_t(value);
    if(!ble_signature_parse_pattern(lv_textarea_get_text(pattern_field),r)||!ble_signature_valid(r)){
        lv_label_set_text(hint,"Invalid rule: label and name or constrained hex required");return;
    }
    if(!ble_signatures_put(editing,r)){lv_label_set_text(hint,"Could not persist signature");return;}
    page=Page::Rules;confirm=Confirm::None;show_list();
}
void tick(lv_timer_t*){
    if(ble_signatures_monitoring()){
        if(!bpa_is_running())ble_signatures_stop();
        else bpa_count(); // queue drain only on UI task, not the BLE callback
    }
    ble_signatures_service(millis());
    uint32_t rev=ble_signatures_alert_revision();
    bool changed=rev!=last_revision;last_revision=rev;
    if(changed&&ble_signatures_monitoring()&&ble_signatures_alert_count()&&ble_signatures_vibrate())instance.vibrator();
    bool running=ble_signatures_monitoring(),state_changed=running!=last_running;last_running=running;
    if(screen&&lv_screen_active()==screen&&(changed||state_changed)&&lv_obj_has_flag(editor,LV_OBJ_FLAG_HIDDEN)){
        if(page!=Page::Settings||state_changed)refresh();if(changed&&running&&ble_signatures_alert_count()&&confirm==Confirm::None){const auto* a=ble_signatures_alert(0);lv_label_set_text_fmt(status,"Match: %s | %d dBm",a->label,int(a->rssi));}
    }
}
}
void ble_signature_screen_create(){
    screen=owned_screen_create("tool:ble-audit/scanner","ble signature");lv_obj_set_style_bg_color(screen,lv_color_black(),0);lv_obj_clear_flag(screen,LV_OBJ_FLAG_SCROLLABLE);
    auto* h=title(screen,"BLE Signatures",45,12,320);lv_obj_set_style_text_font(h,&lv_font_montserrat_28,0);
    status=title(screen,"Stopped",25,58);
    monitor_button=button(screen,"MONITOR",25,90,170,44,toggle);
    button(screen,"NEW",215,90,170,44,[](lv_event_t*){edit(ble_signatures_count());});
    button(screen,"ALL",30,147,105,41,[](lv_event_t*){if(page!=Page::Builtin)page=Page::Rules;confirm=Confirm::None;select_all(true);});
    button(screen,"NONE",151,147,105,41,[](lv_event_t*){if(page!=Page::Builtin)page=Page::Rules;confirm=Confirm::None;select_all(false);});
    button(screen,"HISTORY",272,147,105,41,[](lv_event_t*){select_page(page==Page::History?Page::Rules:Page::History);});
    list=lv_obj_create(screen);lv_obj_set_pos(list,27,200);lv_obj_set_size(list,356,205);
    lv_obj_set_flex_flow(list,LV_FLEX_FLOW_COLUMN);lv_obj_set_style_pad_all(list,5,0);lv_obj_set_style_pad_row(list,4,0);
    button(screen,"BACK",25,420,100,42,[](lv_event_t*){leave();});
    button(screen,"BUILT-IN",135,420,140,42,[](lv_event_t*){select_page(page==Page::Builtin?Page::Rules:Page::Builtin);});
    button(screen,"SETTINGS",285,420,105,42,[](lv_event_t*){select_page(page==Page::Settings?Page::Rules:Page::Settings);});
    editor=lv_obj_create(screen);lv_obj_set_pos(editor,25,52);lv_obj_set_size(editor,360,410);
    lv_obj_set_scroll_dir(editor,LV_DIR_VER);lv_obj_set_style_pad_all(editor,0,0);lv_obj_set_style_bg_color(editor,lv_color_hex(0x142523),0);
    label_field=field("Signature label",5,24,"My test sensor");
    name_field=field("Device name (optional)",69,24,"Test name");
    title(editor,"Name match",10,135,145);mode_field=lv_dropdown_create(editor);lv_obj_set_pos(mode_field,165,130);lv_obj_set_size(mode_field,175,39);
    lv_dropdown_set_options(mode_field,"Exact\nPrefix\nContains");
    title(editor,"AD field",10,181,145);type_field=lv_dropdown_create(editor);lv_obj_set_pos(type_field,165,176);lv_obj_set_size(type_field,175,39);
    lv_dropdown_set_options(type_field,"None\nManufacturer\nService data 16\nService data 128\nService data 32\nUUID list 16 part\nUUID list 16 full\nUUID list 128 part\nUUID list 128 full");
    pattern_field=field("Hex pattern (field starts with)",224,48,"AA BB ?? CC");
    rssi_field=field("Minimum RSSI (dBm)",288,4,"-90");
    hint=title(editor,"",10,352,330);lv_label_set_long_mode(hint,LV_LABEL_LONG_WRAP);
    button(editor,"SAVE",10,410,100,42,save);
    delete_button=button(editor,"DELETE",120,410,100,42,[](lv_event_t*){
        if(ble_signatures_remove(editing))show_list();else lv_label_set_text(hint,"Delete failed");
    });
    button(editor,"CANCEL",230,410,110,42,[](lv_event_t*){show_list();});
    keyboard=watch_keyboard_create(screen,KeyboardProfile::Compact);
    lv_obj_add_event_cb(keyboard,[](lv_event_t*){watch_keyboard_hide(keyboard);},LV_EVENT_READY,nullptr);
    lv_obj_add_event_cb(keyboard,[](lv_event_t*){watch_keyboard_hide(keyboard);},LV_EVENT_CANCEL,nullptr);
    watch_keyboard_hide(keyboard);
    lv_obj_add_flag(editor,LV_OBJ_FLAG_HIDDEN);
    lv_timer_create(tick,250,nullptr);
}
void ble_signature_screen_show(){
    if(!tool_policy_enabled("tool:ble-audit/scanner"))return;
    ble_signatures_load();page=Page::Rules;confirm=Confirm::None;show_list();lv_scr_load(screen);
}
void ble_signature_screen_prefill(const char* name){ble_signature_screen_show();if(ble_signature_screen_is_active())edit(ble_signatures_count(),name);}
bool ble_signature_screen_is_active(){return screen&&lv_screen_active()==screen;}
void ble_signature_screen_stop(){if(keyboard)watch_keyboard_hide(keyboard);} // monitor is explicitly stopped by button, policy, or Task Manager
