#include "../../src/screen_owner.h"
#include "manager_screen.h"
#include "tool_policy.h"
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
lv_obj_t *screen=nullptr,*body=nullptr,*editor=nullptr,*field=nullptr,*keyboard=nullptr,*editor_title=nullptr,*editor_error=nullptr;
bool from_settings=false,dirty=false,sd_page=false,reset_scroll=true;
unsigned last_revision=0;
Action editor_action=Action::SetUrl;
std::string selection,permission_review,launch_error;
Request confirm;
bool confirm_pending=false;
std::vector<Request> actions;
std::vector<std::string> packages;
const char* permissions[]={"Power","Time","Sensors","GPS","Private storage","HTTPS","Bluetooth","LoRa","Audio","Notifications","Background","Diagnostics","Open Maps","Map data","Personal places"};
std::string permission_names(tw_permissions m){
    std::string s;
    for(unsigned i=0;i<15;++i)if(m&(1u<<i)){if(!s.empty())s+=", ";s+=permissions[i];}
    return s.empty()?"None":s;
}
lv_obj_t* label(const std::string& text){
    auto* l=lv_label_create(body);lv_obj_set_width(l,lv_pct(100));lv_label_set_long_mode(l,LV_LABEL_LONG_WRAP);
    lv_label_set_text(l,text.c_str());lv_obj_set_style_text_color(l,lv_color_white(),0);return l;
}
void heading(const char* text){
    auto* l=label(text);lv_obj_set_style_text_font(l,&lv_font_montserrat_18,0);
    lv_obj_set_style_text_color(l,lv_color_hex(0x00cc88),0);
}
lv_obj_t* button(const char* text,lv_event_cb_t cb,uintptr_t id=0){
    auto* b=lv_button_create(body);lv_obj_set_width(b,lv_pct(100));lv_obj_set_height(b,LV_SIZE_CONTENT);lv_obj_set_style_min_height(b,50,0);
    lv_obj_set_style_radius(b,8,0);lv_obj_set_style_bg_color(b,lv_color_hex(0x174035),0);
    lv_obj_clear_flag(b,LV_OBJ_FLAG_SCROLLABLE);
    auto* l=lv_label_create(b);lv_label_set_text(l,text);lv_obj_set_width(l,lv_pct(100));lv_label_set_long_mode(l,LV_LABEL_LONG_WRAP);lv_obj_set_style_text_align(l,LV_TEXT_ALIGN_CENTER,0);lv_obj_center(l);
    lv_obj_add_event_cb(b,cb,LV_EVENT_CLICKED,reinterpret_cast<void*>(id));return b;
}
void submit(Request r){
    confirm_pending=false;permission_review.clear();launch_error.clear();
    if(manager_start(std::move(r))){dirty=true;reset_scroll=true;}
}
void action(const char* text,Request r){
    auto id=actions.size();actions.push_back(std::move(r));
    auto* b=button(text,[](lv_event_t* e){
        auto i=reinterpret_cast<uintptr_t>(lv_event_get_user_data(e));if(i>=actions.size()||manager_busy())return;
        auto r=actions[i];
        if(r.action==Action::Remove||r.action==Action::Rollback||r.action==Action::ImportSdBatch||(r.action==Action::SetTool&&r.grants)||(r.action==Action::SetAutoStart&&r.enabled)){
            confirm=std::move(r);confirm_pending=true;dirty=true;reset_scroll=true;
        }else submit(std::move(r));
    },id);
    if(manager_busy()||(json_sessions_active()&&actions[id].action!=Action::SetAutoStart))lv_obj_add_state(b,LV_STATE_DISABLED);
}
void open_editor(Action a){
    editor_action=a;
    lv_obj_scroll_to_y(screen,0,LV_ANIM_OFF);
    lv_label_set_text(editor_title,a==Action::InstallDirect?"Install signed package":"Catalog source URL");
    lv_label_set_text(editor_error,"HTTPS URL required");
    lv_textarea_set_placeholder_text(field,a==Action::InstallDirect?"HTTPS .twp package URL":"HTTPS catalog URL");
    lv_textarea_set_text(field,a==Action::InstallDirect?"https://":manager_view().url.c_str());
    lv_obj_clear_flag(editor,LV_OBJ_FLAG_HIDDEN);lv_obj_move_foreground(editor);watch_keyboard_show(keyboard,field);
}
const Installed* installed(const std::string& id){
    for(auto& p:manager_view().installed.packages)if(p.id==id)return &p;return nullptr;
}
const Remote* remote(const std::string& id){
    for(auto& p:manager_view().remote.packages)if(p.id==id)return &p;return nullptr;
}
void rebuild(){
    if(!screen)return;
    if(reset_scroll){lv_obj_scroll_to_y(screen,0,LV_ANIM_OFF);reset_scroll=false;}
    lv_obj_clean(body);actions.clear();packages.clear();dirty=false;
    const auto& v=manager_view();
    label(manager_busy()?"Status: Working...":std::string("Status: ")+message(v.result));
    if(!launch_error.empty())label(launch_error);
    label("Background running: "+std::to_string(json_background_count()));
    button("Stop all background add-ons",[](lv_event_t*){json_background_stop();dirty=true;});
    if(json_sessions_active())label("Stop active tools before installing, updating or changing permissions.");
    if(manager_busy())return;
    if(!v.detail.empty())label(v.detail);
    if(confirm_pending){
        heading("Confirm action");
        label(confirm.action==Action::Remove?"Remove package? Private data is retained.":
              confirm.action==Action::Rollback?"Restore previous verified version?":
              confirm.action==Action::ImportSdBatch?"Import all listed signed packages? Each is installed separately.":
              confirm.action==Action::SetAutoStart?"Start this approved Lua tool automatically after watch boot, even if locked?":
              "Grant permissions: "+permission_names(confirm.grants)+"?");
        if(confirm.action==Action::ImportSdBatch)for(auto& f:confirm.files)label(f);
        if(confirm.action==Action::SetTool&&(confirm.grants&TW_PERM_NETWORK_HTTPS)){
            if(auto* p=installed(confirm.package))for(auto& t:p->manifest.tools)if(t.id==confirm.tool){
                label(t.https_origins.empty()?"HTTPS: no approved origins (requests denied)":"Approve HTTPS origins:");
                for(const auto& origin:t.https_origins)label(origin);
            }
        }
        button("Confirm",[](lv_event_t*){submit(confirm);});
        button("Cancel",[](lv_event_t*){confirm_pending=false;dirty=true;reset_scroll=true;});
        return;
    }
    if(!v.trusted){
        heading("Publisher setup required");
        label("Add-ons must be signed by a publisher you trust. Set this up once before installing packages.");
        label("1. Copy the publisher's PUBLIC P-256 key to the SD card:\n/Settings/addons-publisher.pem");
        label("2. Inspect the key and compare its SHA-256 fingerprint with your publisher.");
        action("Inspect public key",{Action::InspectKey});
        if(!v.candidate.empty()){
            label("3. Trust only if this fingerprint matches:\n"+v.candidate);
            Request r{Action::TrustKey};r.value=v.candidate;action("Trust this fingerprint",std::move(r));
        }
    }else if(sd_page){
        heading("Install from SD card");
        label("Copy signed .twp packages into /Addons, then scan and select a file.");
        action("Scan SD card",{Action::ListSd});
        for(auto& name:v.sd_packages){
            Request r{Action::ImportSd};r.value=name;action(name.c_str(),std::move(r));
        }
        if(v.sd_packages.size()>1){
            Request r{Action::ImportSdBatch};r.files=v.sd_packages;action("Import all shown",std::move(r));
        }
        if(v.sd_packages.empty())label("No package files listed. Copy .twp files to /Addons and scan.");
        return;
    }else if(!selection.empty()){
        auto* p=installed(selection);auto* r=remote(selection);
        heading("Package details");
        label(selection);
        if(p){label("Installed "+p->active.ver.str()+(p->valid?"":" (quarantined)"));
            if(p->previous.present())action("Rollback",{Action::Rollback,selection});
            action("Remove",{Action::Remove,selection});
            if(p->valid)for(auto& t:p->manifest.tools){
                const Choice* c=nullptr;for(auto& x:p->choices)if(x.id==t.id)c=&x;
                if(!c)continue;
                heading(t.name.c_str());
                label(std::string(t.runtime==Json?"JSON UI":t.runtime==Lua?"Lua":"Native ELF (experimental)")+
                      (c->enabled?" | Enabled":" | Disabled"));
                const std::string tool_ref="addon:"+selection+"/"+t.id;
                const bool globally_enabled=tool_policy_enabled(tool_ref.c_str());
                if(!globally_enabled)label("Disabled in Tools Manager");
                if(globally_enabled&&c->enabled&&(t.runtime==Json||t.runtime==Lua)){
                    Request q{Action::OpenJson};q.value="addon:"+selection+"/"+t.id;
                    auto n=actions.size();actions.push_back(q);
                    button(t.runtime==Lua?"Open Lua tool":"Open JSON tool",[](lv_event_t* e){auto i=reinterpret_cast<uintptr_t>(lv_event_get_user_data(e));if(i<actions.size())addon_manager_launch(actions[i].value.c_str());},n);
                }
                label("Requested permissions: "+permission_names(t.requested)+"\nGranted: "+permission_names(c->granted));
                if(t.requested&TW_PERM_NETWORK_HTTPS){
                    label(t.https_origins.empty()?"HTTPS: no approved origins":"HTTPS origins:");
                    for(const auto& origin:t.https_origins)label(origin);
                }
                if(globally_enabled&&c->enabled&&t.runtime==Lua&&(c->granted&TW_PERM_BACKGROUND)){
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
        return;
    }else{
        heading("Install add-ons");
        label("Install a signed .twp package from a URL, SD card or repository.");
        if(v.ready&&!json_sessions_active()){
            button("Install from HTTPS URL",[](lv_event_t*){open_editor(Action::InstallDirect);});
            button("Import from SD card",[](lv_event_t*){sd_page=true;submit({Action::ListSd});dirty=true;reset_scroll=true;});
            action("Refresh repository",{Action::Refresh});
        }
        auto package_button=[&](const std::string& id){
            auto* p=installed(id);auto* r=remote(id);
            std::string title=p&&p->valid?p->manifest.name:r?r->name:id;
            if(p)title+=" | "+p->active.ver.str()+(r&&p->active.ver<r->ver?" (update available)":p->valid?" (installed)":" (quarantined)");
            else title+=" | "+r->ver.str();
            auto n=packages.size();packages.push_back(id);
            button(title.c_str(),[](lv_event_t* e){auto i=reinterpret_cast<uintptr_t>(lv_event_get_user_data(e));if(i<packages.size()){selection=packages[i];dirty=true;reset_scroll=true;}},n);
        };
        std::vector<std::string> ids;
        heading("Installed packages");
        for(auto& p:v.installed.packages)ids.push_back(p.id);
        std::sort(ids.begin(),ids.end());
        for(auto& id:ids)package_button(id);
        if(ids.empty())label("No add-ons installed yet.");
        heading("Available from repository");
        ids.clear();
        for(auto& r:v.remote.packages)if(!installed(r.id))ids.push_back(r.id);
        std::sort(ids.begin(),ids.end());
        for(auto& id:ids)package_button(id);
        if(ids.empty())label("No additional packages in the cached catalog. Refresh repository to check.");
        heading("Trusted publisher");
        label("SHA-256 fingerprint:\n"+v.fingerprint);
    }
    heading("Repository settings");
    label("Catalog source:\n"+v.url);
    label("Private GitHub releases: create an API Secret in Vault with username Authorization, detail OWNER/REPO, reference addon-github-OWNER%2FREPO and grant Add-on Manager. No token in URLs.");
    if(!json_sessions_active())button("Change source URL",[](lv_event_t*){open_editor(Action::SetUrl);});
    action("Reload local state",{Action::Load});
}
void create(){
    screen=owned_screen_create("Add-on Manager","Add-on Manager");lv_obj_set_style_bg_color(screen,lv_color_black(),0);
    lv_obj_set_style_border_width(screen,0,0);
    lv_obj_set_style_pad_all(screen,0,0);lv_obj_set_style_pad_top(screen,32,0);lv_obj_set_style_pad_bottom(screen,64,0);
    lv_obj_set_style_pad_row(screen,12,0);
    lv_obj_add_flag(screen,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(screen,LV_DIR_VER);lv_obj_set_scrollbar_mode(screen,LV_SCROLLBAR_MODE_AUTO);
    lv_obj_set_flex_flow(screen,LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(screen,LV_FLEX_ALIGN_START,LV_FLEX_ALIGN_CENTER,LV_FLEX_ALIGN_CENTER);
    auto* title=lv_label_create(screen);lv_label_set_text(title,"ADD-ON MANAGER");
    lv_obj_set_style_text_font(title,&lv_font_montserrat_20,0);
    lv_obj_set_style_text_color(title,lv_color_hex(0x00cc88),0);
    // The transparent content holder expands to its children. Only the
    // screen scrolls, including its title; there is no nested scroll panel.
    body=lv_obj_create(screen);lv_obj_remove_style_all(body);
    lv_obj_set_size(body,350,LV_SIZE_CONTENT);
    lv_obj_clear_flag(body,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(body,LV_FLEX_FLOW_COLUMN);lv_obj_set_style_pad_row(body,10,0);
    editor=lv_obj_create(screen);lv_obj_set_size(editor,410,502);
    lv_obj_add_flag(editor,LV_OBJ_FLAG_FLOATING);
    lv_obj_clear_flag(editor,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_align(editor,LV_ALIGN_TOP_MID,0,-32);
    lv_obj_set_style_bg_color(editor,lv_color_black(),0);
    lv_obj_set_style_border_width(editor,0,0);
    lv_obj_set_style_pad_all(editor,0,0);
    editor_title=lv_label_create(editor);lv_obj_set_style_text_font(editor_title,&lv_font_montserrat_20,0);
    lv_obj_align(editor_title,LV_ALIGN_TOP_MID,0,24);
    field=lv_textarea_create(editor);lv_obj_set_size(field,350,90);lv_obj_align(field,LV_ALIGN_TOP_MID,0,54);
    lv_textarea_set_max_length(field,512);lv_textarea_set_placeholder_text(field,"HTTPS catalog URL");
    editor_error=lv_label_create(editor);lv_obj_set_width(editor_error,350);lv_label_set_long_mode(editor_error,LV_LABEL_LONG_WRAP);
    lv_obj_align(editor_error,LV_ALIGN_TOP_MID,0,150);
    keyboard=watch_keyboard_create(editor);
    auto save=[](lv_event_t*){
        if(!https_url(lv_textarea_get_text(field))){lv_label_set_text(editor_error,"Enter a valid HTTPS URL.");return;}
        Request r{editor_action};r.value=lv_textarea_get_text(field);
        watch_keyboard_hide(keyboard);lv_obj_add_flag(editor,LV_OBJ_FLAG_HIDDEN);submit(std::move(r));
    };
    auto cancel=[](lv_event_t*){watch_keyboard_hide(keyboard);lv_obj_add_flag(editor,LV_OBJ_FLAG_HIDDEN);};
    lv_obj_add_event_cb(keyboard,save,LV_EVENT_READY,nullptr);
    lv_obj_add_event_cb(keyboard,cancel,LV_EVENT_CANCEL,nullptr);
    for(int i=0;i<2;++i){
        auto* b=lv_button_create(editor);lv_obj_set_size(b,156,40);
        lv_obj_align(b,LV_ALIGN_TOP_MID,i?86:-86,184);
        auto* l=lv_label_create(b);lv_label_set_text(l,i?"Cancel":"Save");lv_obj_center(l);
        lv_obj_add_event_cb(b,i?+cancel:+save,LV_EVENT_CLICKED,nullptr);
    }
    lv_obj_add_flag(editor,LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_event_cb(screen,[](lv_event_t*){watch_keyboard_hide(keyboard);lv_obj_add_flag(editor,LV_OBJ_FLAG_HIDDEN);confirm_pending=false;},LV_EVENT_SCREEN_UNLOADED,nullptr);
}
}
void addon_manager_screen_show(bool settings){
    if(!addon_sdk_enabled())return;
    if(!screen)create();
    from_settings=settings;selection.clear();sd_page=false;confirm_pending=false;launch_error.clear();reset_scroll=true;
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
    if(confirm_pending){confirm_pending=false;dirty=true;reset_scroll=true;return true;}
    if(sd_page){sd_page=false;dirty=true;reset_scroll=true;return true;}
    if(!selection.empty()){selection.clear();dirty=true;reset_scroll=true;return true;}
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
    selection.clear();sd_page=false;confirm_pending=false;launch_error=detail;reset_scroll=true;
    lv_scr_load(screen);dirty=true;
}
