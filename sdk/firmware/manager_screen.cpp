#include "manager_screen.h"
#include "platform_hooks.h"
#include "manager_service.h"
#include "json_session.h"
#include "keyboard_manager.h"
#include "tools_screen.h"
#include "settings_screen.h"
#include <lvgl.h>
#include <vector>
#include <algorithm>
using namespace twatch::addons;
namespace {
lv_obj_t *screen=nullptr,*body=nullptr,*editor=nullptr,*field=nullptr,*keyboard=nullptr;
bool from_settings=false,dirty=false,sd_page=false;
unsigned last_revision=0;
Action editor_action=Action::SetUrl;
std::string selection,permission_review,launch_error;
Request confirm;
bool confirm_pending=false;
std::vector<Request> actions;
std::vector<std::string> packages;
const char* permissions[]={"Power","Time","Sensors","GPS","Private storage","HTTPS","Bluetooth","LoRa","Audio","Notifications","Background","Diagnostics"};
std::string permission_names(tw_permissions m){
    std::string s;
    for(unsigned i=0;i<12;++i)if(m&(1u<<i)){if(!s.empty())s+=", ";s+=permissions[i];}
    return s.empty()?"None":s;
}
void label(const std::string& text){
    auto* l=lv_label_create(body);lv_obj_set_width(l,lv_pct(100));lv_label_set_long_mode(l,LV_LABEL_LONG_WRAP);
    lv_label_set_text(l,text.c_str());lv_obj_set_style_text_color(l,lv_color_white(),0);
}
lv_obj_t* button(const char* text,lv_event_cb_t cb,uintptr_t id=0){
    auto* b=lv_button_create(body);lv_obj_set_width(b,lv_pct(100));lv_obj_set_height(b,LV_SIZE_CONTENT);lv_obj_set_style_min_height(b,44,0);
    auto* l=lv_label_create(b);lv_label_set_text(l,text);lv_obj_set_width(l,lv_pct(100));lv_label_set_long_mode(l,LV_LABEL_LONG_WRAP);lv_obj_set_style_text_align(l,LV_TEXT_ALIGN_CENTER,0);lv_obj_center(l);
    lv_obj_add_event_cb(b,cb,LV_EVENT_CLICKED,reinterpret_cast<void*>(id));return b;
}
void submit(Request r){
    confirm_pending=false;permission_review.clear();launch_error.clear();
    if(manager_start(std::move(r)))dirty=true;
}
void action(const char* text,Request r){
    auto id=actions.size();actions.push_back(std::move(r));
    auto* b=button(text,[](lv_event_t* e){
        auto i=reinterpret_cast<uintptr_t>(lv_event_get_user_data(e));if(i>=actions.size()||manager_busy())return;
        auto r=actions[i];
        if(r.action==Action::Remove||r.action==Action::Rollback||r.action==Action::ImportSdBatch||(r.action==Action::SetTool&&r.grants)||(r.action==Action::SetAutoStart&&r.enabled)){
            confirm=std::move(r);confirm_pending=true;dirty=true;
        }else submit(std::move(r));
    },id);
    if(manager_busy()||(json_sessions_active()&&actions[id].action!=Action::SetAutoStart))lv_obj_add_state(b,LV_STATE_DISABLED);
}
void open_editor(Action a){
    editor_action=a;
    lv_textarea_set_placeholder_text(field,a==Action::InstallDirect?"HTTPS .twp package URL":"HTTPS catalog URL");
    lv_textarea_set_text(field,a==Action::InstallDirect?"https://":manager_view().url.c_str());
    lv_obj_clear_flag(editor,LV_OBJ_FLAG_HIDDEN);watch_keyboard_show(keyboard,field);
}
const Installed* installed(const std::string& id){
    for(auto& p:manager_view().installed.packages)if(p.id==id)return &p;return nullptr;
}
const Remote* remote(const std::string& id){
    for(auto& p:manager_view().remote.packages)if(p.id==id)return &p;return nullptr;
}
void rebuild(){
    if(!screen)return;
    lv_obj_clean(body);actions.clear();packages.clear();dirty=false;
    const auto& v=manager_view();
    label(manager_busy()?"Working...":message(v.result));
    if(!launch_error.empty())label(launch_error);
    label("Background running: "+std::to_string(json_background_count()));
    button("Stop all background add-ons",[](lv_event_t*){json_background_stop();dirty=true;});
    if(json_sessions_active())label("Stop active tools before installing, updating or changing permissions.");
    if(manager_busy())return;
    if(!v.detail.empty())label(v.detail);
    if(confirm_pending){
        label(confirm.action==Action::Remove?"Remove package? Private data is retained.":
              confirm.action==Action::Rollback?"Restore previous verified version?":
              confirm.action==Action::ImportSdBatch?"Import all listed signed packages? Each is installed separately.":
              confirm.action==Action::SetAutoStart?"Start this approved Lua tool automatically after watch boot, even if locked?":
              "Grant permissions: "+permission_names(confirm.grants)+"?");
        if(confirm.action==Action::ImportSdBatch)for(auto& f:confirm.files)label(f);
        button("Confirm",[](lv_event_t*){submit(confirm);});
        button("Cancel",[](lv_event_t*){confirm_pending=false;dirty=true;});
        return;
    }
    if(!v.trusted){
        label("No trusted publisher. Copy the PUBLIC P-256 key to SD /Settings/addons-publisher.pem.");
        action("Inspect public key",{Action::InspectKey});
        if(!v.candidate.empty()){
            label("Compare SHA-256 fingerprint with the publisher:\n"+v.candidate);
            Request r{Action::TrustKey};r.value=v.candidate;action("Trust this fingerprint",std::move(r));
        }
    }else if(sd_page){
        label("SD card /Addons — choose a signed .twp package.");
        action("Scan SD card",{Action::ListSd});
        for(auto& name:v.sd_packages){
            Request r{Action::ImportSd};r.value=name;action(name.c_str(),std::move(r));
        }
        if(v.sd_packages.size()>1){
            Request r{Action::ImportSdBatch};r.files=v.sd_packages;action("Import all shown",std::move(r));
        }
        if(v.sd_packages.empty())label("No package files listed. Copy .twp files to /Addons and scan.");
        button("Package list",[](lv_event_t*){sd_page=false;dirty=true;});
        return;
    }else if(!selection.empty()){
        auto* p=installed(selection);auto* r=remote(selection);
        label(selection);
        if(p){label("Installed "+p->active.ver.str()+(p->valid?"":" (quarantined)"));
            if(p->previous.present())action("Rollback",{Action::Rollback,selection});
            action("Remove",{Action::Remove,selection});
            if(p->valid)for(auto& t:p->manifest.tools){
                const Choice* c=nullptr;for(auto& x:p->choices)if(x.id==t.id)c=&x;
                if(!c)continue;
                if(c->enabled&&(t.runtime==Json||t.runtime==Lua)){
                    Request q{Action::OpenJson};q.value="addon:"+selection+"/"+t.id;
                    auto n=actions.size();actions.push_back(q);
                    button(t.runtime==Lua?"Open Lua tool":"Open JSON tool",[](lv_event_t* e){auto i=reinterpret_cast<uintptr_t>(lv_event_get_user_data(e));if(i<actions.size())addon_manager_launch(actions[i].value.c_str());},n);
                }
                label(t.name+(c->enabled?" (enabled)":" (disabled)")+"\nRequested: "+permission_names(t.requested)+"\nGranted: "+permission_names(c->granted));
                if(c->enabled&&t.runtime==Lua&&(c->granted&TW_PERM_BACKGROUND)){
                    const std::string ref="addon:"+selection+"/"+t.id;
                    const bool running=json_background_running(ref.c_str()),pending=json_background_pending(ref.c_str());
                    label(std::string("Background: ")+(running?"Running":pending?"Starting":"Stopped")+
                          "\nAuto-start: "+(c->auto_start?"On":"Off"));
                    if(auto* error=json_background_error(ref.c_str()))label(error);
                    Request bg{Action::OpenJson};bg.value=ref;
                    const auto n=actions.size();actions.push_back(bg);
                    auto* b=button(running||pending?"Stop background tool":"Start background tool",[](lv_event_t* e){
                        auto i=reinterpret_cast<uintptr_t>(lv_event_get_user_data(e));if(i>=actions.size())return;
                        const auto ref=actions[i].value;
                        if(json_background_running(ref.c_str())||json_background_pending(ref.c_str()))json_background_stop(ref.c_str());
                        else json_background_start(ref.c_str());
                        dirty=true;
                    },n);
                    if(manager_busy()&&!running&&!pending)lv_obj_add_state(b,LV_STATE_DISABLED);
                    Request a{Action::SetAutoStart,selection,t.id};a.enabled=!c->auto_start;
                    action(c->auto_start?"Disable auto-start":"Enable auto-start",a);
                }
                Request q{Action::SetTool,selection,t.id};q.enabled=!c->enabled;q.grants=c->enabled?0:c->granted;
                action(c->enabled?"Disable and revoke":"Enable with current grants",q);
                if(t.requested&&!c->enabled){q.enabled=true;q.grants=t.requested;action("Review & grant requested",q);}
            }
        }
        if(r){
            label("Repository "+r->ver.str());
            Compatibility compat;
            if(!compatible(*r,compat))label("Incompatible SDK or native ABI");
            else if(!p||p->active.ver<r->ver||(!p->valid&&p->active.ver==r->ver))action(p?"Update / repair":"Install",{Action::Install,selection});
            else label("No newer version");
        }else label("Not listed in current catalog");
        label("JSON and Lua tools can run; native ELF remains disabled.");
        button("Package list",[](lv_event_t*){selection.clear();dirty=true;});
        return;
    }else{
        label("Trusted publisher SHA-256:\n"+v.fingerprint);
        if(v.ready&&!json_sessions_active()){
            action("Refresh repository",{Action::Refresh});
            button("Install from HTTPS URL",[](lv_event_t*){open_editor(Action::InstallDirect);});
            button("Import from SD card",[](lv_event_t*){sd_page=true;submit({Action::ListSd});dirty=true;});
        }
        for(auto& p:v.installed.packages)packages.push_back(p.id);
        for(auto& r:v.remote.packages)if(std::find(packages.begin(),packages.end(),r.id)==packages.end())packages.push_back(r.id);
        std::sort(packages.begin(),packages.end());
        for(unsigned i=0;i<packages.size();++i){
            auto* p=installed(packages[i]);auto* r=remote(packages[i]);
            std::string title=p&&p->valid?p->manifest.name:r?r->name:packages[i];
            if(p)title+=r&&p->active.ver<r->ver?" (update)":" (installed)";
            else title+=" (available)";
            button(title.c_str(),[](lv_event_t* e){auto i=reinterpret_cast<uintptr_t>(lv_event_get_user_data(e));if(i<packages.size()){selection=packages[i];dirty=true;}},i);
        }
        if(packages.empty())label("No packages in the installed or cached catalog.");
    }
    label("Catalog source:\n"+v.url);
    if(!json_sessions_active())button("Change source URL",[](lv_event_t*){open_editor(Action::SetUrl);});
    action("Reload local state",{Action::Load});
}
void create(){
    screen=lv_obj_create(nullptr);lv_obj_set_style_bg_color(screen,lv_color_black(),0);
    lv_obj_clear_flag(screen,LV_OBJ_FLAG_SCROLLABLE);
    auto* title=lv_label_create(screen);lv_label_set_text(title,"ADD-ON MANAGER");
    lv_obj_set_style_text_color(title,lv_color_hex(0x55dd88),0);lv_obj_align(title,LV_ALIGN_TOP_MID,0,22);
    body=lv_obj_create(screen);lv_obj_set_size(body,342,334);lv_obj_align(body,LV_ALIGN_CENTER,0,0);
    lv_obj_set_style_bg_color(body,lv_color_hex(0x101a18),0);lv_obj_set_style_pad_all(body,10,0);
    lv_obj_set_flex_flow(body,LV_FLEX_FLOW_COLUMN);lv_obj_set_style_pad_row(body,8,0);lv_obj_set_scroll_dir(body,LV_DIR_VER);
    auto* back=lv_button_create(screen);lv_obj_set_size(back,116,42);lv_obj_align(back,LV_ALIGN_BOTTOM_MID,0,-26);
    auto* b=lv_label_create(back);lv_label_set_text(b,"Back");lv_obj_center(b);
    lv_obj_add_event_cb(back,[](lv_event_t*){addon_manager_screen_back();},LV_EVENT_CLICKED,nullptr);
    editor=lv_obj_create(screen);lv_obj_set_size(editor,lv_pct(100),lv_pct(100));lv_obj_center(editor);
    lv_obj_set_style_bg_color(editor,lv_color_black(),0);
    field=lv_textarea_create(editor);lv_obj_set_size(field,340,90);lv_obj_align(field,LV_ALIGN_TOP_MID,0,45);
    lv_textarea_set_max_length(field,512);lv_textarea_set_placeholder_text(field,"HTTPS catalog URL");
    keyboard=watch_keyboard_create(editor);
    lv_obj_add_event_cb(keyboard,[](lv_event_t*){
        if(!https_url(lv_textarea_get_text(field)))return;
        Request r{editor_action};r.value=lv_textarea_get_text(field);
        watch_keyboard_hide(keyboard);lv_obj_add_flag(editor,LV_OBJ_FLAG_HIDDEN);submit(std::move(r));
    },LV_EVENT_READY,nullptr);
    lv_obj_add_event_cb(keyboard,[](lv_event_t*){watch_keyboard_hide(keyboard);lv_obj_add_flag(editor,LV_OBJ_FLAG_HIDDEN);},LV_EVENT_CANCEL,nullptr);
    lv_obj_add_flag(editor,LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_event_cb(screen,[](lv_event_t*){watch_keyboard_hide(keyboard);lv_obj_add_flag(editor,LV_OBJ_FLAG_HIDDEN);confirm_pending=false;},LV_EVENT_SCREEN_UNLOADED,nullptr);
}
}
void addon_manager_screen_show(bool settings){
    if(!addon_sdk_enabled())return;
    if(!screen)create();
    from_settings=settings;selection.clear();sd_page=false;confirm_pending=false;launch_error.clear();
    lv_scr_load(screen);if(!manager_busy()&&!json_sessions_active())manager_start({Action::Load});dirty=true;rebuild();
}
#ifdef TWATCH_SIMULATOR
void addon_manager_screen_close(){
    if(screen&&lv_screen_active()==screen){
        if(from_settings)settings_screen_show();else tools_screen_show();
    }
}
#endif
bool addon_manager_screen_back(){
    if(!screen||lv_screen_active()!=screen)return false;
    if(!lv_obj_has_flag(editor,LV_OBJ_FLAG_HIDDEN)){watch_keyboard_hide(keyboard);lv_obj_add_flag(editor,LV_OBJ_FLAG_HIDDEN);return true;}
    if(confirm_pending){confirm_pending=false;dirty=true;return true;}
    if(sd_page){sd_page=false;dirty=true;return true;}
    if(!selection.empty()){selection.clear();dirty=true;return true;}
    if(from_settings)settings_screen_show();else tools_screen_show();return true;
}
void addon_manager_screen_tick(){
    const unsigned current=json_session_revision();
    if(current!=last_revision){last_revision=current;dirty=true;}
    if(manager_poll()){dirty=true;if(manager_view().action!=Action::OpenJson)tools_screen_apply_layout();json_launch_completed();}
    if(screen&&lv_screen_active()==screen&&dirty)rebuild();
}

bool addon_manager_launch(const char* ref){return json_launch_request(ref);}
void addon_manager_launch_failed(const char* detail){
    if(!addon_sdk_enabled())return;
    if(!screen)create();
    selection.clear();sd_page=false;confirm_pending=false;launch_error=detail;
    lv_scr_load(screen);dirty=true;
}
