#include "screen_owner.h"
#include "vault_screen.h"
#include "vault_manager.h"
#include "vault_requirements.h"
#include "gps_aga.h"
#include "gps_external.h"
#include "map_profile_config.h"
#include "api_client.h"
#include "secure_storage.h"
#include "encryption_manager.h"
#include "storage_manager.h"
#include "record_mirror.h"
#include "memory_manager.h"
#include "wifi_creds.h"
#include "tool_policy.h"
#include "tools_screen.h"
#include "keyboard_manager.h"
#include "task_policy.h"
#include "power_manager.h"
#include <lvgl.h>
#include <atomic>
#include <cstring>
#include <cstdio>
#include <new>
#include <string>

namespace {
using namespace vault;
enum class Page { Home, Unlock, Setup, List, Edit, Grants, Delete, Import, Export, Backup, Restore, History, Management, ProtectionMenu, Protection, Dataset, Requirements, RequirementDetail, Provision, ChangePassphrase };
enum class Op { Create, Unlock, List, Read, Add, Update, Grants, Delete, Import, Export, Backup, Restore, Migrate, FullLock, Permitted, Protect, Unprotect, Requirements, Provision, ChangePassphrase };
using vault_requirements::Rule;
using vault_requirements::Requirement;
constexpr unsigned requirements_per_page=5;
enum class GrantState:uint8_t {Unavailable,Missing,Ready};
struct Job {
    Op op;uint32_t epoch;
    char id[id_size]{},arg[241]{},phrase[129]{},new_phrase[129]{},reference[reference_size]{};
    Record record{};Grants grants{};
    Entry entries[max_records]{};size_t count=0;
    Requirement requirements[requirements_per_page]{};unsigned requirement_page=0,requirement_count=0,requirement_total=0;
    gps_aga::Config aga{};gps_external::Config external{};
    ToolId caller=ToolId::Vault;
    secure_storage::ProtectionInfo protection[unsigned(secure_storage::Dataset::Count)]{};
    GrantState protection_granted[unsigned(secure_storage::Dataset::Count)]{};
    Result result=Result::Io;std::atomic<bool> done{false};
};
lv_obj_t *screen=nullptr,*keyboard=nullptr,*status=nullptr,*fields[11]{},*drop=nullptr,*checkbox=nullptr,*mirror_status=nullptr;
lv_timer_t* timer=nullptr;
Job* job=nullptr;
Page page=Page::Home;
State rendered_state=State::PermittedLock;
struct UiData {
    Entry entries[max_records]{};size_t count=0;
    bool protection_keys_loaded=false;
    secure_storage::ProtectionInfo protection[unsigned(secure_storage::Dataset::Count)]{};
    GrantState protection_granted[unsigned(secure_storage::Dataset::Count)]{};
    Requirement requirements[requirements_per_page]{};unsigned requirement_count=0,requirement_total=0;
    Requirement provision{};
    Record editing{};char reference[reference_size]{};Grants grants{};encryption::SessionKey confirm_key;
};
UiData* ui=nullptr;
char selected[id_size]{};
std::string message;
bool editing_existing=false,revealed=false,confirming=false,open_records_after_unlock=false;
unsigned requirement_page=0,requirement_index=0,dataset_index=0;
bool record_from_requirements=false,record_from_list=false,show_headers=false;
uint32_t last_action=0;
constexpr uint32_t idle_ms=5*60*1000;
void render();
void fetch_list();
void show_error(const char*);
void touch(){last_action=lv_tick_get();}
void scrub_fields(){for(auto* f:fields)if(f&&lv_obj_is_valid(f))lv_textarea_set_text(f,"");}
void scrub_labels(lv_obj_t* node){if(!node)return;if(lv_obj_check_type(node,&lv_label_class))lv_label_set_text(node,"");for(unsigned i=0;i<lv_obj_get_child_count(node);++i)scrub_labels(lv_obj_get_child(node,i));}
bool ensure_ui(){
    if(ui)return true;
    auto* p=tw_memory::allocate(MemoryOwner::VaultUI,sizeof(UiData));
    if(!p)return false;
    ui=new(p) UiData{};return true;
}
void scrub(){
    scrub_fields();
    if(ui){ui->~UiData();encryption::clear(ui,sizeof(UiData));tw_memory::release(MemoryOwner::VaultUI,ui,sizeof(UiData));ui=nullptr;}
    selected[0]=0;confirming=false;revealed=false;editing_existing=false;record_from_requirements=false;record_from_list=false;show_headers=false;
}
void clear_editor(){
    if(ui){encryption::clear(&ui->editing,sizeof(ui->editing));encryption::clear(ui->reference,sizeof(ui->reference));ui->grants={};ui->provision={};}
    selected[0]=0;editing_existing=false;revealed=false;show_headers=false;
}
void go(Page p){scrub_fields();page=p;message.clear();touch();render();}
lv_obj_t* label(const char* t){
    auto* l=lv_label_create(screen);lv_obj_set_width(l,350);lv_label_set_long_mode(l,LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_color(l,lv_color_white(),0);lv_obj_set_style_text_font(l,&lv_font_montserrat_16,0);lv_label_set_text(l,t);return l;
}
void button(const char* t,lv_event_cb_t cb,uintptr_t data=0){
    auto* b=lv_button_create(screen);lv_point_t dimensions{};lv_text_get_size(&dimensions,t,&lv_font_montserrat_18,0,0,326,LV_TEXT_FLAG_NONE);lv_obj_set_size(b,350,dimensions.y+26>56?dimensions.y+26:56);
    lv_obj_set_style_bg_color(b,lv_color_hex(0x25364B),0);lv_obj_set_style_bg_color(b,lv_color_hex(0x3F5874),LV_STATE_PRESSED);
    lv_obj_set_style_pad_ver(b,12,0);lv_obj_set_style_pad_hor(b,10,0);
    auto* l=lv_label_create(b);lv_obj_set_width(l,326);lv_label_set_long_mode(l,LV_LABEL_LONG_WRAP);lv_obj_set_style_text_align(l,LV_TEXT_ALIGN_CENTER,0);lv_obj_set_style_text_color(l,lv_color_white(),0);lv_obj_set_style_text_font(l,&lv_font_montserrat_18,0);lv_obj_set_style_text_line_space(l,0,0);lv_obj_set_style_text_letter_space(l,0,0);lv_label_set_text(l,t);lv_obj_center(l);
    lv_obj_add_event_cb(b,[](lv_event_t*){touch();},LV_EVENT_CLICKED,nullptr);
    lv_obj_add_event_cb(b,cb,LV_EVENT_CLICKED,reinterpret_cast<void*>(data));
}
lv_obj_t* input(unsigned i,const char* hint,const char* current,bool secret,size_t limit){
    label(hint);
    auto* f=lv_textarea_create(screen);fields[i]=f;lv_obj_set_size(f,350,52);
    lv_obj_set_style_bg_color(f,lv_color_hex(0x172434),0);lv_obj_set_style_text_color(f,lv_color_white(),0);lv_obj_set_style_text_color(f,lv_color_hex(0xBAC9D7),LV_PART_TEXTAREA_PLACEHOLDER);lv_obj_set_style_border_color(f,lv_color_hex(0x758CA5),0);
    lv_obj_set_style_text_font(f,&lv_font_montserrat_18,0);lv_obj_set_style_text_opa(f,LV_OPA_COVER,LV_PART_TEXTAREA_PLACEHOLDER);
    lv_obj_set_style_border_color(f,lv_color_white(),LV_PART_CURSOR);
    lv_textarea_set_one_line(f,true);lv_textarea_set_max_length(f,limit);
    lv_textarea_set_password_mode(f,secret);if(secret)lv_textarea_set_password_show_time(f,0);
    lv_textarea_set_placeholder_text(f,hint);if(current)lv_textarea_set_text(f,current);
    lv_obj_add_event_cb(f,[](lv_event_t* e){touch();watch_keyboard_show(keyboard,static_cast<lv_obj_t*>(lv_event_get_target(e)));},LV_EVENT_CLICKED,nullptr);
    lv_obj_add_event_cb(f,[](lv_event_t*){touch();},LV_EVENT_VALUE_CHANGED,nullptr);
    return f;
}
const char* value(unsigned i){return fields[i]?lv_textarea_get_text(fields[i]):"";}
template<size_t N> bool copy(char (&dst)[N],const char* src){size_t n=strlen(src);if(n>=N)return false;memcpy(dst,src,n+1);return true;}
lv_obj_t* dropdown(const char* options){
    auto* obj=lv_dropdown_create(screen);lv_obj_set_size(obj,350,52);lv_dropdown_set_options(obj,options);
    lv_obj_set_style_bg_color(obj,lv_color_hex(0x25364B),0);lv_obj_set_style_text_color(obj,lv_color_white(),0);
    lv_obj_set_style_text_font(obj,&lv_font_montserrat_16,0);
    auto* list=lv_dropdown_get_list(obj);if(list){lv_obj_set_style_bg_color(list,lv_color_hex(0x172434),0);lv_obj_set_style_text_font(list,&lv_font_montserrat_18,0);lv_obj_set_style_text_line_space(list,12,0);lv_obj_set_style_text_color(list,lv_color_white(),0);lv_obj_set_style_text_color(list,lv_color_white(),LV_PART_SELECTED);lv_obj_set_style_bg_color(list,lv_color_hex(0x3F5874),LV_PART_SELECTED);}
    return obj;
}
lv_obj_t* check(const char* title){auto* obj=lv_checkbox_create(screen);lv_checkbox_set_text(obj,title);lv_obj_set_style_text_color(obj,lv_color_white(),0);lv_obj_set_style_text_font(obj,&lv_font_montserrat_16,0);lv_obj_set_style_pad_all(obj,8,0);lv_obj_set_style_bg_color(obj,lv_color_hex(0x25364B),LV_PART_INDICATOR);lv_obj_set_style_border_color(obj,lv_color_hex(0x91ABB9),LV_PART_INDICATOR);lv_obj_set_style_bg_color(obj,lv_color_hex(0x307A62),LV_PART_INDICATOR|LV_STATE_CHECKED);return obj;}
void requirement_status(Job& j,Requirement& r){
    if(!r.configured){r.status=r.required?"Not configured":"Not required / not configured";return;}
    const Entry* entry=nullptr;
    for(size_t i=0;i<j.count;++i)if(!strcmp(j.entries[i].reference,r.reference)||!strcmp(j.entries[i].id,r.reference)){entry=&j.entries[i];break;}
    if(!entry){r.status="Missing record";return;}
    strcpy(r.id,entry->id);r.creatable=false;
    // The record is inspected only on the administrative worker and wiped.
    auto rc=read_user(entry->id,j.record);Grants grants{};
    if(rc==Result::Ok)rc=get_grants(entry->id,grants);
    if(rc!=Result::Ok)r.status="Unavailable";
    else if(!vault_requirements::matches(r.rule,j.record,r.user,r.detail))r.status="Incorrect record configuration";
    else if(!vault_requirements::has_grant(grants,r.grant))r.status="Permission missing";
    else r.status=r.rule==Rule::SdkHeader||r.rule==Rule::AddonToken?"Record ready (request binding checked at use)":"Ready";
    encryption::clear(&j.record,sizeof(j.record));
}
void collect_requirements(Job& j){
    j.result=list(j.entries,max_records,j.count);if(j.result!=Result::Ok)return;
    auto emit=[&](Requirement& r){
        unsigned i=j.requirement_total++;if(i/requirements_per_page!=j.requirement_page)return;
        requirement_status(j,r);j.requirements[j.requirement_count++]=r;
    };
    auto make=[&](const char* title,ToolId caller,Rule rule,const char* ref,const char* user,const char* detail,bool active){
        Requirement r;copy(r.name,title);r.caller=caller;r.rule=rule;r.kind=rule==Rule::Panel?Kind::Credential:Kind::Api;
        r.grant=tool_catalog_entry(unsigned(caller))->reference;r.required=active;
        r.configured=ref&&ref[0]&&copy(r.reference,ref);r.creatable=r.configured&&valid_named_reference(r.reference);
        if(user)copy(r.user,user);if(detail&&!copy(r.detail,detail)){r.configured=false;r.creatable=false;}
        emit(r);
    };
    auto provider=[&](const char* title,ToolId caller,const char* user,const char* url,const maps::MapAuth& auth,bool active){
        char origin[129]{};bool valid=maps::map_auth_origin(url,origin,sizeof(origin));
        make(title,caller,Rule::MapHeaders,valid?auth.reference:"",user,origin,active&&auth.reference[0]);
    };
    if(!j.aga.url[0]||!strcmp(j.aga.url,gps_aga::assistnow_url))make("GPS AssistNow",ToolId::Gps,Rule::Chipcode,j.aga.auth.reference[0]?j.aga.auth.reference:gps_aga::assistnow_reference,gps_aga::assistnow_user,gps_aga::assistnow_origin,j.aga.enabled);
    else provider("GPS Internet Assistance",ToolId::Gps,"gps-aga",j.aga.url,j.aga.auth,j.aga.enabled);
    provider("External GPS",ToolId::Gps,"gps-external",j.external.url,j.external.auth,j.external.mode!=gps_external::Mode::Internal);
    make("Panel Authentication",ToolId::Panel,Rule::Panel,vault_requirements::panel_reference,nullptr,nullptr,true);
    for(unsigned i=0;i<maps::online_provider_count;++i){maps::OnlineConfig c;maps::load_online_provider(i,c);provider(i?"Map Provider 2":"Map Provider 1",ToolId::Map,"maps",c.url,c.auth,c.selected&&c.mode!=maps::Connectivity::Offline);}
    {maps::DelegatedRouteConfig c;maps::load_delegated_route_config(c);provider("Routing Provider",ToolId::Map,"maps",c.url,c.auth,c.enabled);}
    {maps::RemoteSearchConfig c;maps::load_remote_search_config(c);provider("Search Provider",ToolId::Map,"maps",c.url,c.auth,c.mode!=maps::Connectivity::Offline);}
    {auto c=maps::map_config_scratch<maps::MapProfileConfig>();if(c&&maps::load_active_profile_config(*c))provider("Map Download",ToolId::Map,"maps",c->download.url,c->download.auth,true);else make("Map Download",ToolId::Map,Rule::MapHeaders,"","maps",nullptr,false);}
    // Only configured profile headers are requirements. Request bodies and
    // secrets are not copied into the overview.
    auto* profile=static_cast<ApiProfile*>(storage_allocate(sizeof(ApiProfile)));bool api=false;
    if(profile){new(profile) ApiProfile{};for(unsigned slot=0;slot<API_PROFILE_COUNT;++slot)if(api_client_load(slot,*profile))for(unsigned h=0;h<2;++h){const auto& header=profile->headers[h];if(!header.name[0])continue;
        api=true;char title[65];snprintf(title,sizeof(title),"API profile %u / header %u",slot+1,h+1);
        char origin[129]{};const char* p=strstr(profile->url,"://");size_t n=p?size_t(p-profile->url)+3+strcspn(p+3,"/?"):0;
        if(n&&n<sizeof(origin))memcpy(origin,profile->url,n);
        make(title,ToolId::Api,Rule::ApiHeader,n&&n<sizeof(origin)?header.reference:"",header.name,origin,true);
    }encryption::clear(profile,sizeof(*profile));std::free(profile);}
    else{j.result=Result::Limit;return;}
    if(!api)make("API Client headers",ToolId::Api,Rule::ApiHeader,"",nullptr,nullptr,false);
    bool wifi=false,sdk=false,addon=false;
    for(size_t i=0;i<j.count;++i){auto& e=j.entries[i];Requirement r;
        if(e.kind==Kind::Wifi){wifi=true;r.rule=Rule::Wifi;r.kind=Kind::Wifi;r.grant=tool_catalog_entry(unsigned(ToolId::Wifi))->reference;snprintf(r.name,sizeof(r.name),"WiFi: %.58s",e.title);}
        else if(e.kind==Kind::Api&&!strncmp(e.reference,"api-header-",11)){sdk=true;r.rule=Rule::SdkHeader;r.grant=sdk_https_grant;snprintf(r.name,sizeof(r.name),"SDK: %.59s",e.title);}
        else if(e.kind==Kind::Api&&!strncmp(e.reference,"addon-github-",13)){addon=true;r.rule=Rule::AddonToken;r.grant=addon_download_grant;snprintf(r.name,sizeof(r.name),"Add-on: %.55s",e.title);}
        else continue;
        r.configured=true;copy(r.reference,e.reference[0]?e.reference:e.id);emit(r);
    }
    for(unsigned i=0;i<3;++i)if(!(i==0?wifi:i==1?sdk:addon)){Requirement r;copy(r.name,i==0?"WiFi Network":i==1?"SDK HTTPS Header":"Add-on GitHub Token");r.kind=i==0?Kind::Wifi:Kind::Api;r.rule=i==0?Rule::Wifi:i==1?Rule::SdkHeader:Rule::AddonToken;r.grant=i==0?"WiFi":i==1?sdk_https_grant:addon_download_grant;emit(r);}
}
void collect_protection(Job& j){
    for(unsigned i=0;i<unsigned(secure_storage::Dataset::Count);++i){auto d=secure_storage::Dataset(i);auto& info=j.protection[i];
        if(!secure_storage::protection_info(d,info))continue;
        secure_storage::inspect_protection_data(d,info);if(!info.key[0])continue;
        auto* tool=secure_storage::protection_tool(d);Grants grants{};
        if(tool&&get_grants(info.key,grants)==Result::Ok)j.protection_granted[i]=vault_requirements::has_grant(grants,tool->reference)?GrantState::Ready:GrantState::Missing;
    }
}
void work(void* data){
    tw_memory::stack_enter(MemoryOwner::VaultUI,8192);
    auto& j=*static_cast<Job*>(data);
    if(j.epoch!=session_epoch()&&j.op!=Op::FullLock)j.result=Result::Locked;
    else switch(j.op){
        case Op::Create:j.result=create(j.phrase,j.epoch);break;
        case Op::Unlock:j.result=unlock(j.phrase,j.epoch);break;
        case Op::ChangePassphrase:j.result=change_passphrase(j.phrase,j.new_phrase,j.epoch);break;
        case Op::List:j.result=list(j.entries,max_records,j.count);if(j.result==Result::Ok&&j.arg[0])collect_protection(j);break;
        case Op::Read:j.result=read_user(j.id,j.record,j.reference);if(j.result==Result::Ok)j.result=get_grants(j.id,j.grants);break;
        case Op::Add:j.result=add(j.record,j.grants,j.id,j.reference);break;
        case Op::Update:j.result=update(j.id,j.record,j.reference);break;
        case Op::Grants:j.result=set_grants(j.id,j.grants);break;
        case Op::Delete:j.result=vault::remove(j.id);break;
        case Op::Import:j.result=import_file(j.arg,j.record.title,j.grants,j.id,j.reference);break;
        case Op::Export:j.result=export_file(j.id,j.arg);break;
        case Op::Backup:j.result=backup(j.arg);break;
        case Op::Restore:j.result=restore(j.arg,j.phrase,j.epoch);break;
        case Op::Migrate:j.result=wifi_creds_migrate_to_vault()?Result::Ok:Result::Io;break;
        case Op::FullLock:j.result=set_locked();break;
        case Op::Permitted:j.result=set_permitted();break;
        case Op::Protect:j.result=secure_storage::configure(secure_storage::Dataset(unsigned(j.arg[0])),j.id);break;
        case Op::Unprotect:j.result=secure_storage::configure(secure_storage::Dataset(unsigned(j.arg[0])),"");break;
        case Op::Requirements:collect_requirements(j);break;
        case Op::Provision:j.result=provision(j.caller,j.record,j.id,j.reference);break;
    }
    encryption::clear(j.phrase,sizeof(j.phrase));
    encryption::clear(j.new_phrase,sizeof(j.new_phrase));
    if(j.op!=Op::Read||j.result!=Result::Ok||j.epoch!=session_epoch()){encryption::clear(&j.record,sizeof(j.record));encryption::clear(j.reference,sizeof(j.reference));}
    if(j.result!=Result::Ok||j.epoch!=session_epoch())encryption::clear(j.entries,sizeof(j.entries));
    tw_memory::stack_leave(MemoryOwner::VaultUI,8192);
    j.done.store(true,std::memory_order_release);
#ifndef TWATCH_SIMULATOR
    vTaskDelete(nullptr);
#endif
}
Job* request(Op op){
    if(job)return nullptr;
    auto* p=tw_memory::allocate(MemoryOwner::VaultUI,sizeof(Job));if(!p){message="Not enough memory.";render();return nullptr;}
    auto* j=new(p) Job{};j->op=op;j->epoch=session_epoch();return j;
}
void release(Job* j){if(!j)return;j->~Job();encryption::clear(j,sizeof(Job));tw_memory::release(MemoryOwner::VaultUI,j,sizeof(Job));}
void submit(Job* j){
    if(!j)return;
#ifndef TWATCH_SIMULATOR
    if(tw_memory::largest_internal()<8192+1024){
        release(j);show_error("Not enough internal RAM for Vault worker.");return;
    }
#endif
    scrub_fields();job=j;message.clear();touch();
    if(watch_tasks::start_background(work,"vault_job",8192,j)!=pdPASS){job=nullptr;release(j);message="Worker unavailable.";}
    render();lv_timer_resume(timer);
}
void fetch_list(){clear_editor();page=Page::List;auto* j=request(Op::List);if(j)submit(j);else render();}
void fetch_protection(bool detail=false){
    page=detail?Page::Dataset:Page::Protection;
    if(ui){ui->count=0;ui->protection_keys_loaded=false;encryption::clear(ui->entries,sizeof(ui->entries));}
    auto* j=request(Op::List);if(j){j->arg[0]=1;submit(j);}else render();
}
void fetch_requirements(){
    clear_editor();page=Page::Requirements;
    if(ui){ui->requirement_count=0;ui->requirement_total=0;}
    auto* j=request(Op::Requirements);if(!j){render();return;}
    j->requirement_page=requirement_page;j->aga=gps_aga::config();j->external=gps_external::config();submit(j);
}
bool read_form(){
    Record r=ui->editing;
    bool ok=copy(r.title,value(0))&&(!fields[1]||copy(r.user,value(1)))&&(!fields[2]||copy(r.secret,value(2)))&&(!fields[3]||copy(r.detail,value(3)));
    if(r.kind==Kind::Key){encryption::clear(r.secret,sizeof(r.secret));encryption::clear(r.user,sizeof(r.user));}
    if(r.kind==Kind::Custom||r.kind==Kind::Api)for(unsigned i=0;i<3;++i)if(fields[4+2*i])ok=ok&&copy(r.fields[i].name,value(4+2*i))&&copy(r.fields[i].value,value(5+2*i));
    r.preferred=checkbox&&lv_obj_has_state(checkbox,LV_STATE_CHECKED)?1:0;
    if(fields[10])ok=ok&&copy(ui->reference,value(10));
    if(ok)ui->editing=r;
    encryption::clear(&r,sizeof(r));return ok;
}
void show_error(const char* s){if(status){lv_label_set_text(status,s);lv_obj_clear_flag(status,LV_OBJ_FLAG_HIDDEN);if(keyboard)watch_keyboard_hide(keyboard);lv_obj_scroll_to_view(status,LV_ANIM_OFF);}else{message=s;render();}}
void password_submit(){
    const char* pass=value(0);size_t n=strlen(pass);
    if(n<6||n>128){show_error("Use 6â€“128 bytes.");return;}
    if(page==Page::Setup&&!confirming){
        ui->confirm_key.set({encryption::KeyMode::Passphrase,reinterpret_cast<const uint8_t*>(pass),n,true});
        confirming=true;scrub_fields();render();return;
    }
    if(page==Page::Setup){auto key=ui->confirm_key.view();if(key.size!=n||memcmp(key.data,pass,n)){ui->confirm_key.reset();confirming=false;scrub_fields();render();show_error("Passphrases did not match.");return;}}
    auto* j=request(page==Page::Setup?Op::Create:page==Page::Restore?Op::Restore:Op::Unlock);
    if(!j)return;if(!copy(j->phrase,pass)||(page==Page::Restore&&!copy(j->arg,value(1)))){release(j);show_error("Input too long.");return;}
    ui->confirm_key.reset();confirming=false;submit(j);
}
void change_password_submit(){
    const char* current=value(0);const char* replacement=value(1);const char* confirm=value(2);
    const size_t old_n=strlen(current),new_n=strlen(replacement);
    if(old_n<6||old_n>128||new_n<6||new_n>128){show_error("Use 6â€“128 bytes.");return;}
    if(strcmp(replacement,confirm)){show_error("Passphrases did not match.");return;}
    if(!strcmp(current,replacement)){show_error("Choose a different passphrase.");return;}
    auto* j=request(Op::ChangePassphrase);if(!j)return;
    if(!copy(j->phrase,current)||!copy(j->new_phrase,replacement)){
        release(j);show_error("Input too long.");return;
    }
    submit(j);
}
void render(){
    if(!screen)return;
    rendered_state=state();
    // Scrub ordinary and secret text (including filenames and titles) before
    // freeing widget memory. LVGL itself is not secure-memory storage.
    scrub_fields();for(auto& f:fields)f=nullptr;
    keyboard=nullptr;status=nullptr;drop=nullptr;checkbox=nullptr;mirror_status=nullptr;
    lv_obj_clean(screen);lv_obj_scroll_to_y(screen,0,LV_ANIM_OFF);
    const char* heading=page==Page::Management?"VAULT MANAGEMENT":page==Page::ProtectionMenu?"DATA PROTECTION":page==Page::Protection||page==Page::Dataset?"DATASET ENCRYPTION":page==Page::Requirements||page==Page::RequirementDetail||page==Page::Provision?"CREDENTIAL REQUIREMENTS":page==Page::List?"RECORDS":page==Page::Edit?"VAULT RECORD":page==Page::Grants?"PERMITTED TOOLS":"VAULT";
    auto* title=label(heading);lv_obj_set_style_text_font(title,&lv_font_montserrat_22,0);
    if(job){label("Working...");return;}
    if(state()!=State::Unlocked&&page!=Page::Unlock&&page!=Page::Setup&&page!=Page::Restore&&page!=Page::History)page=Page::Home;
    if(!message.empty())label(message.c_str());status=label("");lv_obj_add_flag(status,LV_OBJ_FLAG_HIDDEN);lv_obj_set_style_text_color(status,lv_color_hex(0xFFD29B),0);
    if(page!=Page::Home&&page!=Page::History&&page!=Page::Management&&page!=Page::ProtectionMenu&&!ensure_ui()){
        label("Not enough PSRAM for Vault.");button("Return to Vault",[](lv_event_t*){scrub();go(Page::Home);});return;
    }
    if(page==Page::Home){
        label("Encrypted records in internal flash");
        mirror_status=label(record_mirror::vault_store().mirror_status());
        if(!configured()){
            label("Create your Vault. Your master passphrase is required for administration and backups.");
            button("Create Vault",[](lv_event_t*){confirming=false;go(Page::Setup);});
            button("Restore encrypted backup",[](lv_event_t*){go(Page::Restore);});
        }else{
            label(state()==State::Unlocked?"UNLOCKED":state()==State::Locked?"LOCKED":"PERMITTED LOCK");
            if(state()==State::Unlocked){
                button("Records / Search",[](lv_event_t*){fetch_list();});
                button("New record",[](lv_event_t*){if(!ensure_ui()){show_error("Not enough PSRAM for Vault.");return;}ui->editing=Record{};ui->reference[0]=0;ui->grants=Grants{};editing_existing=false;revealed=false;go(Page::Edit);});
                button("Data Protection Manager",[](lv_event_t*){go(Page::ProtectionMenu);});
                button("Vault Management",[](lv_event_t*){go(Page::Management);});
                button("Permitted Lock",[](lv_event_t*){submit(request(Op::Permitted));});
            }else{
                label(state()==State::Locked?"All Vault access is blocked. Unlock to view or manage records.":"Permitted tools can access approved records. Viewing or editing records requires the master passphrase.");
                button("Unlock Vault",[](lv_event_t*){open_records_after_unlock=false;go(Page::Unlock);});
                button("Records / Search",[](lv_event_t*){open_records_after_unlock=true;go(Page::Unlock);});
            }
            if(state()!=State::Locked)button("Lock Completely",[](lv_event_t*){submit(request(Op::FullLock));});
            if(state()!=State::Unlocked)button("Access History",[](lv_event_t*){go(Page::History);});
        }
        return;
    }
    if(page==Page::Management){
        label("Encrypted records in internal flash");
        mirror_status=label(record_mirror::vault_store().mirror_status());
        button("Sync to SD",[](lv_event_t*){record_mirror::vault_store().request(true);});
        button("Import secure file",[](lv_event_t*){go(Page::Import);});
        button("Encrypted backup",[](lv_event_t*){go(Page::Backup);});
        button("Change master passphrase",[](lv_event_t*){go(Page::ChangePassphrase);});
        if(wifi_creds_legacy_available()){label("Migration does not replace existing WiFi records.");button("Migrate previous WiFi",[](lv_event_t*){submit(request(Op::Migrate));});}
        button("Access History",[](lv_event_t*){go(Page::History);});
    }else if(page==Page::ProtectionMenu){
        button("Credential Requirements",[](lv_event_t*){requirement_page=0;fetch_requirements();});
        button("Dataset Encryption",[](lv_event_t*){fetch_protection();});
    }else if(page==Page::Setup||page==Page::Unlock||page==Page::Restore){
        if(page==Page::Setup)label(confirming?"Confirm master passphrase":"Choose master passphrase (6+ chars)");
        else label(page==Page::Restore?"Restore to a new Vault":"Enter master passphrase");
        input(0,"Master passphrase",nullptr,true,128);
        auto* show=check("Show passphrase");
        lv_obj_add_event_cb(show,[](lv_event_t* e){
            touch();if(fields[0])lv_textarea_set_password_mode(fields[0],!lv_obj_has_state(static_cast<lv_obj_t*>(lv_event_get_target(e)),LV_STATE_CHECKED));
        },LV_EVENT_VALUE_CHANGED,nullptr);
        if(page==Page::Restore)input(1,"Backup folder name",nullptr,false,48);
        button(page==Page::Unlock?"Unlock":page==Page::Restore?"Restore":confirming?"Create":"Continue",[](lv_event_t*){password_submit();});
    }else if(page==Page::ChangePassphrase){
        label("Change master passphrase");
        label("Use 6+ characters. Existing backups keep their original passphrase.");
        input(0,"Current master passphrase",nullptr,true,128);
        input(1,"New master passphrase",nullptr,true,128);
        input(2,"Confirm new passphrase",nullptr,true,128);
        auto* show=check("Show passphrases");
        lv_obj_add_event_cb(show,[](lv_event_t* e){
            touch();const bool hide=!lv_obj_has_state(static_cast<lv_obj_t*>(lv_event_get_target(e)),LV_STATE_CHECKED);
            for(unsigned i=0;i<3;++i)if(fields[i])lv_textarea_set_password_mode(fields[i],hide);
        },LV_EVENT_VALUE_CHANGED,nullptr);
        button("Save new passphrase",[](lv_event_t*){change_password_submit();});
    }else if(page==Page::List){
        input(0,"Search titles / references",nullptr,false,128);
        button("Search",[](lv_event_t*){
            std::string term=value(0);
            // Hide nonmatching record buttons only, leaving navigation intact.
            unsigned record_index=0;
            for(unsigned i=0;i<lv_obj_get_child_count(screen);++i){
                auto* b=lv_obj_get_child(screen,i);
                if(!lv_obj_check_type(b,&lv_button_class))continue;
                auto* l=lv_obj_get_child(b,0);if(!l||!lv_obj_check_type(l,&lv_label_class))continue;
                const char* t=lv_label_get_text(l);if(!strncmp(t,"[",1)&&record_index<ui->count){const auto& entry=ui->entries[record_index++];if(term.empty()||strstr(entry.title,term.c_str())||strstr(entry.reference,term.c_str()))lv_obj_clear_flag(b,LV_OBJ_FLAG_HIDDEN);else lv_obj_add_flag(b,LV_OBJ_FLAG_HIDDEN);}
            }
        });
        for(unsigned i=0;i<ui->count;++i){
            std::string line="["+std::string(kind_text(ui->entries[i].kind))+"] "+ui->entries[i].title;
            if(ui->entries[i].reference[0])line+=" | "+std::string(ui->entries[i].reference);
            button(line.c_str(),[](lv_event_t* e){unsigned i=reinterpret_cast<uintptr_t>(lv_event_get_user_data(e));if(i>=ui->count)return;auto* j=request(Op::Read);if(j){record_from_list=true;strcpy(j->id,ui->entries[i].id);submit(j);}},i);
        }
        if(!ui->count)label("No records yet.");
    }else if(page==Page::Edit){
        if(!editing_existing){
            drop=dropdown("Secure Note\nCredential\nWiFi Network\nAPI Secret\nAccess Code\nCustom Record\nEncryption Key");
            lv_dropdown_set_selected(drop,ui->editing.kind==Kind::Key?6:unsigned(ui->editing.kind));
            lv_obj_add_event_cb(drop,[](lv_event_t*){
                if(read_form()){auto kind=lv_dropdown_get_selected(drop)==6?Kind::Key:Kind(lv_dropdown_get_selected(drop));if(kind!=ui->editing.kind){
                    char title[65];strcpy(title,ui->editing.title);encryption::clear(&ui->editing,sizeof(ui->editing));ui->editing.kind=kind;strcpy(ui->editing.title,title);ui->reference[0]=0;show_headers=false;revealed=false;
                }render();}
            },LV_EVENT_VALUE_CHANGED,nullptr);
        }else label(kind_text(ui->editing.kind));
        const auto kind=ui->editing.kind;
        input(0,kind==Kind::Wifi?"Title / SSID":"Title",ui->editing.title,false,64);
        if(kind==Kind::Credential||kind==Kind::Api||kind==Kind::Custom)input(1,kind==Kind::Api?"Username / service identifier":"Username",ui->editing.user,false,64);
        if(kind!=Kind::Key&&kind!=Kind::File)input(2,kind==Kind::Wifi?"WiFi password":kind==Kind::Note?"Note text":kind==Kind::Credential?"Password":kind==Kind::Api?"Secret / token":"Secret / note text",ui->editing.secret,!revealed,512);
        if(kind==Kind::Api||kind==Kind::Credential||kind==Kind::Custom||kind==Kind::Key)input(3,kind==Kind::Api?"HTTPS origin / repository":"Detail (optional)",ui->editing.detail,false,128);
        if(kind==Kind::Key)label("Vault generates and encrypts this key automatically.");
        if(kind==Kind::Api)button(show_headers?"Hide optional HTTP headers":"Show optional HTTP headers",[](lv_event_t*){if(read_form()){show_headers=!show_headers;render();}else show_error("Check field length.");});
        if(kind==Kind::Custom||(kind==Kind::Api&&show_headers))for(unsigned i=0;i<3;++i){
            input(4+2*i,kind==Kind::Api?"Optional HTTP header name":"Custom field name",ui->editing.fields[i].name,false,32);
            input(5+2*i,kind==Kind::Api?"Optional HTTP header value":"Custom field value",ui->editing.fields[i].value,!revealed,128);
        }
        if(ui->editing.kind==Kind::Wifi){
            if(editing_existing&&ui->reference[0])label((std::string("Reference: ")+ui->reference).c_str());else if(editing_existing)label("Reference: unavailable (legacy duplicate SSID)");else label("Reference: auto-generated from SSID");
        }else input(10,"Reference (optional: tool-feature-item)",ui->reference,false,reference_size-1);
        if(kind==Kind::Wifi){checkbox=check("Preferred WiFi network");if(ui->editing.preferred)lv_obj_add_state(checkbox,LV_STATE_CHECKED);}
        if(fields[2])button(revealed?"Hide secret":"Reveal secret",[](lv_event_t*){if(drop)ui->editing.kind=(lv_dropdown_get_selected(drop)==6?Kind::Key:Kind(lv_dropdown_get_selected(drop)));if(read_form()){revealed=!revealed;lv_textarea_set_password_mode(fields[2],!revealed);for(unsigned i=0;i<3;++i)if(fields[5+2*i])lv_textarea_set_password_mode(fields[5+2*i],!revealed);}else show_error("Field too long.");});
        button("Save record",[](lv_event_t*){
            if(drop)ui->editing.kind=(lv_dropdown_get_selected(drop)==6?Kind::Key:Kind(lv_dropdown_get_selected(drop)));if(!read_form()){show_error("Field too long.");return;}
            auto* j=request(editing_existing?Op::Update:Op::Add);if(!j)return;
            j->record=ui->editing;strcpy(j->reference,ui->reference);strcpy(j->id,selected);j->grants=ui->grants;
            if(!editing_existing&&ui->editing.kind==Kind::Wifi)strcpy(j->grants.refs[0],"WiFi");
            submit(j);
        });
        if(editing_existing){
            button("Permitted tools",[](lv_event_t*){if(read_form())go(Page::Grants);else show_error("Check field length.");});
            if(ui->editing.kind==Kind::Key){
                label("Always encrypted. Assign this key from Dataset Encryption.");
                button("Dataset Encryption",[](lv_event_t*){fetch_protection();});
            }
            if(ui->editing.kind==Kind::File)button("Export plaintext copy",[](lv_event_t*){go(Page::Export);});
            button("Delete record",[](lv_event_t*){go(Page::Delete);});
        }
    }else if(page==Page::Requirements){
        button("Refresh requirements",[](lv_event_t*){fetch_requirements();});
        for(unsigned i=0;i<ui->requirement_count;++i){const auto& r=ui->requirements[i];
            button((std::string(r.name)+"\n"+r.status).c_str(),[](lv_event_t* e){requirement_index=reinterpret_cast<uintptr_t>(lv_event_get_user_data(e));go(Page::RequirementDetail);},i);
        }
        if(requirement_page>0)button("Previous",[](lv_event_t*){--requirement_page;fetch_requirements();});
        if((requirement_page+1)*requirements_per_page<ui->requirement_total)button("Next",[](lv_event_t*){++requirement_page;fetch_requirements();});
    }else if(page==Page::RequirementDetail){
        if(requirement_index<ui->requirement_count){const auto& r=ui->requirements[requirement_index];
            label(r.name);label(r.status);label((std::string("Record type: ")+kind_text(r.kind)).c_str());
            label((std::string("Reference: ")+(r.reference[0]?r.reference:"Defined in tool settings")).c_str());
            label((std::string("Permit: ")+r.grant).c_str());
            if(r.caller!=ToolId::Vault&&!tool_policy_enabled(r.grant))label("Tool currently disabled");
            if(r.user[0])label((std::string("Expected username: ")+r.user).c_str());if(r.detail[0])label((std::string("Expected detail: ")+r.detail).c_str());
            if(r.rule==Rule::Chipcode){label("Secret: registered 28-character Chipcode");if(!r.required)label("AssistNow is disabled. Use this reference in GPS settings when enabling it.");}
            else if(r.rule==Rule::MapHeaders)label("Secret: Bearer / Basic or HTTP headers.");
            else if(r.rule==Rule::Panel)label("Username; password of at least 8 characters.");
            else if(r.rule==Rule::SdkHeader)label("Reference: api-header-NAME; title = header; username = package/tool; detail = HTTPS origin.");
            else if(r.rule==Rule::AddonToken)label("Reference: addon-github-OWNER%2FREPO; username = Authorization; detail = OWNER/REPO.");
            if(r.id[0])button("View record",[](lv_event_t*){auto* j=request(Op::Read);if(j){record_from_requirements=true;strcpy(j->id,ui->requirements[requirement_index].id);submit(j);}});
            else if(r.creatable)button("Create missing record",[](lv_event_t*){ui->provision=ui->requirements[requirement_index];go(Page::Provision);});
            else if(r.rule==Rule::Wifi)button("New WiFi record",[](lv_event_t*){clear_editor();ui->editing.kind=Kind::Wifi;record_from_requirements=true;go(Page::Edit);});
            else label("Set the reference in the consumer's configuration or create the record manually.");
        }
    }else if(page==Page::Provision){
        const auto& r=ui->provision;
        label(r.name);label((std::string("Reference: ")+r.reference+"\nPermit: "+r.grant).c_str());
        input(0,"Title",r.name,false,64);
        if(r.rule==Rule::Panel)input(1,"Username",nullptr,false,64);else label((std::string("Username: ")+r.user+"\nDetail: "+r.detail).c_str());
        input(2,r.rule==Rule::Chipcode?"Chipcode":r.rule==Rule::Panel?"Password":"Secret / token",nullptr,true,512);
        if(r.rule==Rule::MapHeaders){label("Use Bearer / Basic, or HTTP headers.");for(unsigned i=0;i<3;++i){input(4+i*2,"Header name",nullptr,false,32);input(5+i*2,"Header value",nullptr,true,128);}}
        button("Reveal / hide secret",[](lv_event_t*){if(fields[2]){bool hide=!lv_textarea_get_password_mode(fields[2]);lv_textarea_set_password_mode(fields[2],hide);for(unsigned i=0;i<3;++i)if(fields[5+2*i])lv_textarea_set_password_mode(fields[5+2*i],hide);}});
        button("Create and permit tool",[](lv_event_t*){
            const auto& r=ui->provision;auto* j=request(Op::Provision);if(!j)return;
            j->caller=r.caller;j->record.kind=r.kind;
            bool ok=copy(j->record.title,value(0))&&copy(j->record.user,r.rule==Rule::Panel?value(1):r.user)&&copy(j->record.detail,r.detail)&&copy(j->record.secret,value(2))&&copy(j->reference,r.reference);
            if(r.rule==Rule::MapHeaders)for(unsigned i=0;i<3;++i)ok=ok&&copy(j->record.fields[i].name,value(4+2*i))&&copy(j->record.fields[i].value,value(5+2*i));
            if(!ok||!vault_requirements::matches(r.rule,j->record,r.user,r.detail)){release(j);show_error("Check the required fields.");return;}submit(j);
        });
    }else if(page==Page::Protection){
        button("Refresh encryption policies",[](lv_event_t*){fetch_protection();});
        if(!ui->protection_keys_loaded)label("Policy information unavailable.");
        else for(unsigned i=0;i<unsigned(secure_storage::Dataset::Count);++i){const auto d=secure_storage::Dataset(i);auto& info=ui->protection[i];
            button((std::string(secure_storage::label(d))+"\nEncrypt new data: "+(!info.available?"Unavailable":info.key[0]?"ON":"OFF")).c_str(),[](lv_event_t* e){dataset_index=reinterpret_cast<uintptr_t>(lv_event_get_user_data(e));go(Page::Dataset);},i);
        }
    }else if(page==Page::Dataset){
        auto d=secure_storage::Dataset(dataset_index);const auto& info=ui->protection[dataset_index];label(secure_storage::label(d));
        if(!info.available){label("Policy unavailable");}
        else{
            label(info.key[0]?"Encrypt new data: ON":"Encrypt new data: OFF");
            const Entry* found=nullptr;for(size_t i=0;i<ui->count;++i)if(ui->entries[i].kind==Kind::Key&&!strcmp(ui->entries[i].id,info.key))found=&ui->entries[i];
            label((std::string("Assigned key: ")+(found?found->title:info.key[0]?"Missing":"Not assigned")).c_str());
            if(found&&found->reference[0])label((std::string("Reference: ")+found->reference).c_str());
            const auto grant=ui->protection_granted[dataset_index];
            label(!info.key[0]?"Key availability: Not assigned":!found?"Key availability: Missing":grant==GrantState::Ready?"Key availability: Ready":grant==GrantState::Missing?"Key availability: Permission missing":"Key availability: Unavailable");
            if(auto* tool=secure_storage::protection_tool(d))label((std::string("Permit: ")+tool->reference).c_str());
            label((std::string("Existing data: ")+info.data_status).c_str());
            if(info.sealed)label("Policy: Previously protected");else if(info.key[0])label("Policy: Key assigned for future writes");
            if(info.sealed&&d!=secure_storage::Dataset::GpsDatabase)label("Existing protected data retains its key. Policy changes are restricted.");
            else{
                if(info.key[0])button("Disable new data encryption",[](lv_event_t*){auto* j=request(Op::Unprotect);if(j){j->arg[0]=char(dataset_index);submit(j);}});
                static constexpr const char* key_names[]={"waypoints","nfc-before","nfc-after","nfc-profiles","car-history","gps-backup"};
                char suggested[reference_size]{};make_reference("data","encryption",key_names[dataset_index],suggested);
                bool present=false;for(size_t i=0;i<ui->count;++i)if(!strcmp(ui->entries[i].reference,suggested))present=true;
                if(!info.key[0])label((std::string("Suggested reference: ")+suggested).c_str());
                if(!present)button("Create encryption key",[](lv_event_t*){
                    auto dataset=secure_storage::Dataset(dataset_index);const auto* tool=secure_storage::protection_tool(dataset);if(!tool)return;
                    auto* j=request(Op::Provision);if(!j)return;j->caller=ToolId(tool_catalog_index(tool->reference));j->record.kind=Kind::Key;
                    snprintf(j->record.title,sizeof(j->record.title),"%s key",secure_storage::label(dataset));
                    if(!make_reference("data","encryption",key_names[dataset_index],j->reference)){release(j);show_error("Invalid key reference.");return;}submit(j);
                });
                std::string options="Select an encryption key";
                for(size_t i=0;i<ui->count;++i)if(ui->entries[i].kind==Kind::Key){options+='\n';for(const char* c=ui->entries[i].title;*c;++c)options+=static_cast<unsigned char>(*c)<32?' ':*c;if(ui->entries[i].reference[0]){options+=" | ";options+=ui->entries[i].reference;}}
                drop=dropdown(options.c_str());
                button("Assign key and enable encryption",[](lv_event_t*){
                    unsigned n=lv_dropdown_get_selected(drop);if(!n){show_error("Select a key first.");return;}
                    for(size_t i=0;i<ui->count;++i)if(ui->entries[i].kind==Kind::Key&&!--n){auto* j=request(Op::Protect);if(j){j->arg[0]=char(dataset_index);strcpy(j->id,ui->entries[i].id);submit(j);}return;}
                });
            }
        }
    }else if(page==Page::Grants){
        label("Only these tools may access this record in Permitted Lock.");
        for(unsigned g=0;g<max_grants;++g)if(ui->grants.refs[g][0])button((std::string("Remove: ")+ui->grants.refs[g]).c_str(),[](lv_event_t* e){unsigned g=reinterpret_cast<uintptr_t>(lv_event_get_user_data(e));if(g<max_grants){ui->grants.refs[g][0]=0;render();}},g);
        std::string opts;
        for(unsigned i=0;i<TOOL_CATALOG_COUNT;++i){if(i)opts+='\n';opts+=tool_catalog_entry(i)->reference;}
        if(ui->editing.kind==Kind::Api){opts+='\n';opts+=sdk_https_grant;opts+='\n';opts+=addon_download_grant;}
        drop=dropdown(opts.c_str());
        button("Add selected tool",[](lv_event_t*){
            auto index=lv_dropdown_get_selected(drop);auto* e=tool_catalog_entry(index);
            const char* grant=e?e->reference:(ui->editing.kind==Kind::Api?(index==TOOL_CATALOG_COUNT?sdk_https_grant:index==TOOL_CATALOG_COUNT+1?addon_download_grant:nullptr):nullptr);
            if(!grant)return;
            for(auto& ref:ui->grants.refs)if(!strcmp(ref,grant))return;
            for(auto& ref:ui->grants.refs)if(!ref[0]){snprintf(ref,sizeof(ref),"%s",grant);render();return;}
            show_error("Maximum 4 permitted tools per record.");
        });
        button("Save permissions",[](lv_event_t*){auto* j=request(Op::Grants);if(j){strcpy(j->id,selected);j->grants=ui->grants;submit(j);}});
    }else if(page==Page::Delete){
        label("Permanently delete the selected Vault record? Encrypted backups are unchanged.");
        button("Confirm delete",[](lv_event_t*){auto* j=request(Op::Delete);if(j){strcpy(j->id,selected);submit(j);}});
    }else if(page==Page::Import||page==Page::Export||page==Page::Backup){
        label(page==Page::Import?"Import encrypted copy; original remains.":page==Page::Export?"Export decrypted copy. This creates a plaintext file.":"Create portable encrypted backup folder.");
        input(0,page==Page::Backup?"Backup folder name":"/SD file path",nullptr,false,page==Page::Backup?48:240);
        if(page==Page::Import){input(1,"Record title",nullptr,false,64);input(2,"Reference (optional: tool-feature-item)",nullptr,false,reference_size-1);}
        button(page==Page::Import?"Import":page==Page::Export?"Export":"Backup",[](lv_event_t*){
            auto* j=request(page==Page::Import?Op::Import:page==Page::Export?Op::Export:Op::Backup);if(!j)return;
            if(!copy(j->arg,value(0))||(page==Page::Import&&(!copy(j->record.title,value(1))||!copy(j->reference,value(2))))){release(j);show_error("Input too long.");return;}
            strcpy(j->id,selected);submit(j);
        });
    }else if(page==Page::History){
        label("Recent requests since boot (no secret values).");
        Audit a[8];size_t n=audit(a,8);
        for(size_t i=0;i<n;++i){char line[170];snprintf(line,sizeof(line),"%lu ms | %s\n%.8s | %s",(unsigned long)a[i].time_ms,a[i].tool,a[i].id,text(a[i].result));label(line);}
    }
    button("Back",[](lv_event_t*){vault_screen_back();});
    bool has_input=false;for(auto* f:fields)if(f)has_input=true;
    if(has_input){keyboard=watch_keyboard_create(screen,(page==Page::Setup||page==Page::Unlock||page==Page::Restore||page==Page::ChangePassphrase)?KeyboardProfile::Passphrase:KeyboardProfile::Standard);
        lv_obj_add_event_cb(keyboard,[](lv_event_t*){watch_keyboard_hide(keyboard);touch();},LV_EVENT_READY,nullptr);
        lv_obj_add_event_cb(keyboard,[](lv_event_t*){watch_keyboard_hide(keyboard);touch();},LV_EVENT_CANCEL,nullptr);}
}
void tick(lv_timer_t*){
    if(vault_screen_is_active()&&mirror_status){const auto* s=record_mirror::vault_store().mirror_status();if(strcmp(lv_label_get_text(mirror_status),s))lv_label_set_text(mirror_status,s);}
    // A lock requested elsewhere (e.g. Panel) must immediately scrub the
    // visible record list/editor rather than waiting for another local action.
    if(vault_screen_is_active()&&!job&&rendered_state==State::Unlocked&&state()!=State::Unlocked){
        open_records_after_unlock=false;scrub();page=Page::Home;message="Vault locked.";render();
    }
    if(vault_screen_is_active()&&!job&&state()==State::Unlocked&&lv_tick_get()-last_action>=idle_ms){auto_lock();scrub();page=Page::Home;message="Vault idle timeout.";render();}
    if(job&&job->done.load(std::memory_order_acquire)){
        Job* j=job;job=nullptr;
        if(vault_screen_is_active()&&!power_screen_off()&&!power_screen_locked()){
            message=j->op==Op::ChangePassphrase&&j->result==Result::Ok?"Master passphrase changed.":(j->op==Op::Protect||j->op==Op::Unprotect)&&j->result==Result::Denied?"Existing protected data or policy prevents this change.":j->result==Result::Ok&&(j->op==Op::List||j->op==Op::Read||j->op==Op::Requirements)?"":text(j->result);
            if(j->result==Result::Ok&&state()==State::Unlocked&&j->epoch==session_epoch()){
                if((j->op==Op::List||j->op==Op::Read||j->op==Op::Requirements)&&!ensure_ui()){scrub();page=Page::Home;message="Not enough PSRAM for Vault.";release(j);render();return;}
                if(j->op==Op::List){ui->count=j->count;memcpy(ui->entries,j->entries,ui->count*sizeof(Entry));if(page==Page::Protection||page==Page::Dataset){ui->protection_keys_loaded=true;memcpy(ui->protection,j->protection,sizeof(ui->protection));memcpy(ui->protection_granted,j->protection_granted,sizeof(ui->protection_granted));}else page=Page::List;}
                else if(j->op==Op::Read){ui->editing=j->record;strcpy(ui->reference,j->reference);ui->grants=j->grants;strcpy(selected,j->id);editing_existing=true;revealed=false;show_headers=false;for(auto& field:j->record.fields)if(field.name[0]||field.value[0])show_headers=true;page=Page::Edit;}
                else if(j->op==Op::Unlock&&open_records_after_unlock){
                    open_records_after_unlock=false;release(j);touch();fetch_list();return;
                }else if(j->op==Op::Requirements){ui->requirement_count=j->requirement_count;ui->requirement_total=j->requirement_total;memcpy(ui->requirements,j->requirements,sizeof(ui->requirements));page=Page::Requirements;}
                else if(j->op==Op::Provision){release(j);if(page==Page::Dataset)fetch_protection(true);else fetch_requirements();return;}
                else if((j->op==Op::Protect||j->op==Op::Unprotect)&&page==Page::Dataset){release(j);fetch_protection(true);return;}
                else if(j->op==Op::Grants||j->op==Op::Export){page=Page::Edit;}
                else if(j->op==Op::Add||j->op==Op::Update||j->op==Op::Delete){if(record_from_requirements){record_from_requirements=false;release(j);fetch_requirements();return;}if(record_from_list){record_from_list=false;release(j);fetch_list();return;}scrub();page=Page::Home;}
                else{scrub();page=Page::Home;}
            }else if(j->result==Result::Ok||state()!=State::Unlocked){
                if(page!=Page::Unlock&&page!=Page::Setup&&page!=Page::Restore){scrub();page=Page::Home;}
                if(j->result==Result::Ok){scrub();page=Page::Home;}
            }
            touch();render();
        }else if(vault_screen_is_active()){scrub();page=Page::Home;message.clear();render();}
        release(j);
    }
    if(!vault_screen_is_active()&&!job)lv_timer_pause(timer);
}
}
void vault_screen_create(){
    if(screen)return;screen=owned_screen_create("Vault","vault");
    lv_obj_set_style_bg_color(screen,lv_color_black(),0);lv_obj_set_style_pad_top(screen,32,0);lv_obj_set_style_pad_bottom(screen,60,0);lv_obj_set_style_pad_row(screen,9,0);
    lv_obj_set_flex_flow(screen,LV_FLEX_FLOW_COLUMN);lv_obj_set_flex_align(screen,LV_FLEX_ALIGN_START,LV_FLEX_ALIGN_CENTER,LV_FLEX_ALIGN_CENTER);
    lv_obj_add_event_cb(screen,[](lv_event_t*){touch();},LV_EVENT_SCROLL,nullptr);
    lv_obj_add_event_cb(screen,[](lv_event_t*){open_records_after_unlock=false;auto_lock();scrub();scrub_labels(screen);page=Page::Home;if(!job)lv_timer_pause(timer);},LV_EVENT_SCREEN_UNLOAD_START,nullptr);
    lv_obj_add_event_cb(screen,[](lv_event_t*){
        // Navigation retains the small screen shell but not its page widgets.
        lv_obj_clean(screen);for(auto& f:fields)f=nullptr;
        keyboard=status=drop=checkbox=mirror_status=nullptr;
    },LV_EVENT_SCREEN_UNLOADED,nullptr);
    timer=lv_timer_create(tick,200,nullptr);lv_timer_pause(timer);
}
void vault_screen_show(){if(!tool_policy_enabled("Vault"))return;vault_screen_create();open_records_after_unlock=false;scrub();page=Page::Home;message.clear();touch();render();lv_screen_load(screen);lv_timer_resume(timer);}
bool vault_screen_is_active(){return screen&&lv_screen_active()==screen;}
bool vault_screen_back(){if(!vault_screen_is_active())return false;if(page!=Page::Home&&!job){open_records_after_unlock=false;
    if(page==Page::Dataset){go(Page::Protection);return true;}
    if(page==Page::Protection||page==Page::Requirements){scrub();go(Page::ProtectionMenu);return true;}
    if(page==Page::RequirementDetail){go(Page::Requirements);return true;}
    if(page==Page::Provision){go(Page::RequirementDetail);return true;}
    if(page==Page::Edit&&record_from_requirements){record_from_requirements=false;fetch_requirements();return true;}
    if(page==Page::Edit&&record_from_list){record_from_list=false;fetch_list();return true;}
    if(page==Page::Grants||page==Page::Delete||page==Page::Export){go(Page::Edit);return true;}
    if(page==Page::Import||page==Page::Backup||page==Page::ChangePassphrase){scrub();go(Page::Management);return true;}
    scrub();go(Page::Home);return true;}tools_screen_show();return true;}
void vault_screen_stop(){auto_lock();if(vault_screen_is_active()){scrub();tools_screen_show();}}
void vault_screen_power_hidden(){if(vault_screen_is_active()){open_records_after_unlock=false;scrub();page=Page::Home;message.clear();render();}}

