#include "screen_owner.h"
#include "vault_screen.h"
#include "vault_manager.h"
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
enum class Page { Home, Unlock, Setup, List, Edit, Grants, Delete, Import, Export, Backup, Restore, History, Protection, ChangePassphrase };
enum class Op { Create, Unlock, List, Read, Add, Update, Grants, Delete, Import, Export, Backup, Restore, Migrate, FullLock, Permitted, Protect, Unprotect, ChangePassphrase };
struct Job {
    Op op;uint32_t epoch;
    char id[id_size]{},arg[241]{},phrase[129]{},new_phrase[129]{},reference[reference_size]{};
    Record record{};Grants grants{};
    Entry entries[max_records]{};size_t count=0;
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
    Record editing{};char reference[reference_size]{};Grants grants{};encryption::SessionKey confirm_key;
};
UiData* ui=nullptr;
char selected[id_size]{};
std::string message;
bool editing_existing=false,revealed=false,confirming=false,open_records_after_unlock=false;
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
    selected[0]=0;confirming=false;revealed=false;editing_existing=false;
}
void go(Page p){scrub_fields();page=p;message.clear();touch();render();}
lv_obj_t* label(const char* t){
    auto* l=lv_label_create(screen);lv_obj_set_width(l,350);lv_label_set_long_mode(l,LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_color(l,lv_color_white(),0);lv_label_set_text(l,t);return l;
}
void button(const char* t,lv_event_cb_t cb,uintptr_t data=0){
    auto* b=lv_button_create(screen);lv_obj_set_size(b,350,46);
    auto* l=lv_label_create(b);lv_obj_set_width(l,330);lv_label_set_long_mode(l,LV_LABEL_LONG_DOT);lv_obj_set_style_text_align(l,LV_TEXT_ALIGN_CENTER,0);lv_label_set_text(l,t);lv_obj_center(l);
    lv_obj_add_event_cb(b,[](lv_event_t*){touch();},LV_EVENT_CLICKED,nullptr);
    lv_obj_add_event_cb(b,cb,LV_EVENT_CLICKED,reinterpret_cast<void*>(data));
}
lv_obj_t* input(unsigned i,const char* hint,const char* current,bool secret,size_t limit){
    auto* f=lv_textarea_create(screen);fields[i]=f;lv_obj_set_size(f,350,48);
    lv_textarea_set_one_line(f,true);lv_textarea_set_max_length(f,limit);
    lv_textarea_set_password_mode(f,secret);if(secret)lv_textarea_set_password_show_time(f,0);
    lv_textarea_set_placeholder_text(f,hint);if(current)lv_textarea_set_text(f,current);
    lv_obj_add_event_cb(f,[](lv_event_t* e){touch();watch_keyboard_show(keyboard,static_cast<lv_obj_t*>(lv_event_get_target(e)));},LV_EVENT_CLICKED,nullptr);
    lv_obj_add_event_cb(f,[](lv_event_t*){touch();},LV_EVENT_VALUE_CHANGED,nullptr);
    return f;
}
const char* value(unsigned i){return fields[i]?lv_textarea_get_text(fields[i]):"";}
template<size_t N> bool copy(char (&dst)[N],const char* src){size_t n=strlen(src);if(n>=N)return false;memcpy(dst,src,n+1);return true;}
void work(void* data){
    tw_memory::stack_enter(MemoryOwner::VaultUI,8192);
    auto& j=*static_cast<Job*>(data);
    if(j.epoch!=session_epoch()&&j.op!=Op::FullLock)j.result=Result::Locked;
    else switch(j.op){
        case Op::Create:j.result=create(j.phrase,j.epoch);break;
        case Op::Unlock:j.result=unlock(j.phrase,j.epoch);break;
        case Op::ChangePassphrase:j.result=change_passphrase(j.phrase,j.new_phrase,j.epoch);break;
        case Op::List:j.result=list(j.entries,max_records,j.count);break;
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
void fetch_list(){page=Page::List;auto* j=request(Op::List);if(j)submit(j);else render();}
void fetch_protection(){
    page=Page::Protection;
    if(ui){ui->count=0;ui->protection_keys_loaded=false;encryption::clear(ui->entries,sizeof(ui->entries));}
    auto* j=request(Op::List);if(j)submit(j);else render();
}
bool read_form(){
    Record r=ui->editing;
    bool ok=copy(r.title,value(0))&&copy(r.user,value(1))&&copy(r.secret,value(2))&&copy(r.detail,value(3));
    if(r.kind==Kind::Key){encryption::clear(r.secret,sizeof(r.secret));encryption::clear(r.user,sizeof(r.user));}
    if(r.kind==Kind::Custom)for(unsigned i=0;i<3;++i)if(fields[4+2*i])ok=ok&&copy(r.fields[i].name,value(4+2*i))&&copy(r.fields[i].value,value(5+2*i));
    r.preferred=checkbox&&lv_obj_has_state(checkbox,LV_STATE_CHECKED)?1:0;
    if(fields[10])ok=ok&&copy(ui->reference,value(10));
    if(ok)ui->editing=r;
    encryption::clear(&r,sizeof(r));return ok;
}
void show_error(const char* s){if(status)lv_label_set_text(status,s);else{message=s;render();}}
void password_submit(){
    const char* pass=value(0);size_t n=strlen(pass);
    if(n<6||n>128){show_error("Use 6–128 bytes.");return;}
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
    if(old_n<6||old_n>128||new_n<6||new_n>128){show_error("Use 6–128 bytes.");return;}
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
    auto* title=label("VAULT");lv_obj_set_style_text_font(title,&lv_font_montserrat_24,0);
    if(job){label("Working...");label("Please wait. Keep SD inserted for imports and backups.");return;}
    if(state()!=State::Unlocked&&page!=Page::Unlock&&page!=Page::Setup&&page!=Page::Restore&&page!=Page::History)page=Page::Home;
    if(!message.empty())label(message.c_str());status=label("");
    if(page!=Page::Home&&page!=Page::History&&!ensure_ui()){
        label("Not enough PSRAM for Vault.");button("Return to Vault",[](lv_event_t*){scrub();go(Page::Home);});return;
    }
    if(page==Page::Home){
        mirror_status=label(record_mirror::vault_store().status());
        button("Sync to SD",[](lv_event_t*){record_mirror::vault_store().request(true);if(mirror_status)lv_label_set_text(mirror_status,record_mirror::vault_store().status());});
        if(!configured()){
            label("Create your Vault. Your master passphrase is required for administration and backups.");
            button("Create Vault",[](lv_event_t*){confirming=false;go(Page::Setup);});
            button("Restore encrypted backup",[](lv_event_t*){go(Page::Restore);});
        }else{
            label(state()==State::Unlocked?"UNLOCKED":state()==State::Locked?"LOCKED":"PERMITTED LOCK");
            if(state()==State::Unlocked){
                button("Records / Search",[](lv_event_t*){fetch_list();});
                button("Data protection settings",[](lv_event_t*){fetch_protection();});
                button("New record",[](lv_event_t*){if(!ensure_ui()){show_error("Not enough PSRAM for Vault.");return;}ui->editing=Record{};ui->reference[0]=0;ui->grants=Grants{};editing_existing=false;revealed=false;go(Page::Edit);});
                button("Import secure file",[](lv_event_t*){go(Page::Import);});
                button("Encrypted backup",[](lv_event_t*){go(Page::Backup);});
                button("Change master passphrase",[](lv_event_t*){go(Page::ChangePassphrase);});
                if(wifi_creds_legacy_available())button("Migrate previous WiFi",[](lv_event_t*){submit(request(Op::Migrate));});
                button("Permitted Lock",[](lv_event_t*){submit(request(Op::Permitted));});
            }else{
                label(state()==State::Locked?"All Vault access is blocked. Unlock to view or manage records.":"Permitted tools can access approved records. Viewing or editing records requires the master passphrase.");
                button("Unlock Vault",[](lv_event_t*){open_records_after_unlock=false;go(Page::Unlock);});
                button("Records / Search",[](lv_event_t*){open_records_after_unlock=true;go(Page::Unlock);});
            }
            if(state()!=State::Locked)button("Lock Completely",[](lv_event_t*){submit(request(Op::FullLock));});
            button("Access History",[](lv_event_t*){go(Page::History);});
        }
        return;
    }
    if(page==Page::Setup||page==Page::Unlock||page==Page::Restore){
        if(page==Page::Setup)label(confirming?"Confirm master passphrase":"Choose master passphrase (6+ chars)");
        else label(page==Page::Restore?"Restore to a new Vault":"Enter master passphrase");
        input(0,"Master passphrase",nullptr,true,128);
        auto* show=lv_checkbox_create(screen);lv_checkbox_set_text(show,"Show passphrase");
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
        auto* show=lv_checkbox_create(screen);lv_checkbox_set_text(show,"Show passphrases");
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
            button(line.c_str(),[](lv_event_t* e){unsigned i=reinterpret_cast<uintptr_t>(lv_event_get_user_data(e));if(i>=ui->count)return;auto* j=request(Op::Read);if(j){strcpy(j->id,ui->entries[i].id);submit(j);}},i);
        }
        if(!ui->count)label("No records yet.");
    }else if(page==Page::Edit){
        if(!editing_existing){
            drop=lv_dropdown_create(screen);lv_obj_set_width(drop,350);lv_dropdown_set_options(drop,"Secure Note\nCredential\nWiFi Network\nAPI Secret\nAccess Code\nCustom Record\nEncryption Key");
            lv_dropdown_set_selected(drop,ui->editing.kind==Kind::Key?6:unsigned(ui->editing.kind));
            lv_obj_add_event_cb(drop,[](lv_event_t*){
                if(read_form()){if(ui->editing.kind==Kind::Wifi)ui->reference[0]=0;ui->editing.kind=(lv_dropdown_get_selected(drop)==6?Kind::Key:Kind(lv_dropdown_get_selected(drop)));render();}
            },LV_EVENT_VALUE_CHANGED,nullptr);
        }else label(kind_text(ui->editing.kind));
        if(ui->editing.kind==Kind::Api)label("SDK header: title = header name, username = package/tool, detail = HTTPS origin, reference = api-header-name. Grant SDK HTTPS to authorize.");
        if(ui->editing.kind==Kind::Api)label("Add-on GitHub: username = Authorization, detail = OWNER/REPO, reference = addon-github-OWNER%2FREPO, secret = token. Grant Add-on Manager.");
        input(0,"Title / SSID",ui->editing.title,false,64);
        if(ui->editing.kind!=Kind::Key)input(1,"Username / custom field",ui->editing.user,false,64);
        if(ui->editing.kind!=Kind::Key)input(2,"Secret / note text",ui->editing.secret,!revealed,512);
        input(3,"URL / detail / custom field",ui->editing.detail,false,128);
        if(ui->editing.kind==Kind::Custom)for(unsigned i=0;i<3;++i){input(4+2*i,"Custom field name",ui->editing.fields[i].name,false,32);input(5+2*i,"Custom field value",ui->editing.fields[i].value,!revealed,128);}
        if(ui->editing.kind==Kind::Wifi){
            if(editing_existing&&ui->reference[0])label((std::string("Reference: ")+ui->reference).c_str());else if(editing_existing)label("Reference: unavailable (legacy duplicate SSID)");else label("Reference: auto-generated from SSID");
        }else input(10,"Reference (optional: tool-feature-item)",ui->reference,false,reference_size-1);
        checkbox=lv_checkbox_create(screen);lv_checkbox_set_text(checkbox,"Preferred WiFi network");
        if(ui->editing.preferred)lv_obj_add_state(checkbox,LV_STATE_CHECKED);
        if(ui->editing.kind!=Kind::Key)button(revealed?"Hide secret":"Reveal secret",[](lv_event_t*){if(drop)ui->editing.kind=(lv_dropdown_get_selected(drop)==6?Kind::Key:Kind(lv_dropdown_get_selected(drop)));if(read_form()){revealed=!revealed;lv_textarea_set_password_mode(fields[2],!revealed);for(unsigned i=0;i<3;++i)if(fields[5+2*i])lv_textarea_set_password_mode(fields[5+2*i],!revealed);}else show_error("Field too long.");});
        button("Save record",[](lv_event_t*){
            if(drop)ui->editing.kind=(lv_dropdown_get_selected(drop)==6?Kind::Key:Kind(lv_dropdown_get_selected(drop)));if(!read_form()){show_error("Field too long.");return;}
            auto* j=request(editing_existing?Op::Update:Op::Add);if(!j)return;
            j->record=ui->editing;strcpy(j->reference,ui->reference);strcpy(j->id,selected);j->grants=ui->grants;
            if(!editing_existing&&ui->editing.kind==Kind::Wifi)strcpy(j->grants.refs[0],"WiFi");
            submit(j);
        });
        if(editing_existing){
            button("Permitted tools",[](lv_event_t*){go(Page::Grants);});
            if(ui->editing.kind==Kind::Key){
                label("Random key managed by Vault. Grant the dataset's tool first. Protection applies to the next save. GPS backup is managed in GPS Details.");
                for(unsigned i=0;i<unsigned(secure_storage::Dataset::Count);++i){
                    auto title=std::string("Protect: ")+secure_storage::label(secure_storage::Dataset(i));
                    label((std::string(secure_storage::label(secure_storage::Dataset(i)))+": "+secure_storage::policy_status(secure_storage::Dataset(i))).c_str());
                    button(title.c_str(),[](lv_event_t* e){auto* j=request(Op::Protect);if(j){j->arg[0]=char(reinterpret_cast<uintptr_t>(lv_event_get_user_data(e)));strcpy(j->id,selected);submit(j);}},i);
                }
                label("Do not delete this key while files use it.");
            }
            if(ui->editing.kind==Kind::File)button("Export plaintext copy",[](lv_event_t*){go(Page::Export);});
            button("Delete record",[](lv_event_t*){go(Page::Delete);});
        }
    }else if(page==Page::Protection){
        label("Data Protection Manager");
        label("For each protected dataset, use an Encryption Key record and grant the listed tool in Permitted tools. Titles are suggestions; one key may protect several datasets.");
        if(!ui->protection_keys_loaded)label("Could not load key titles. Refresh to try again.");
        button("Refresh key list",[](lv_event_t*){fetch_protection();});
        for(unsigned i=0;i<unsigned(secure_storage::Dataset::Count);++i){
            const auto dataset=secure_storage::Dataset(i);
            secure_storage::ProtectionInfo info;
            const bool available=secure_storage::protection_info(dataset,info);
            const char* policy=info.status;
            auto title=std::string(dataset==secure_storage::Dataset::GpsDatabase?"Disable encryption: ":"Cancel: ")+secure_storage::label(dataset);
            auto detail=std::string(secure_storage::label(dataset))+": "+policy+"\nKey: ";
            if(!available)detail+="Policy unavailable";
            else if(!info.key[0])detail+=std::string("Not assigned\nSuggested title: ")+secure_storage::label(dataset)+" key";
            else if(!ui->protection_keys_loaded)detail+="Assigned (title unavailable)";
            else{
                const Entry* found=nullptr;
                for(size_t k=0;k<ui->count;++k)if(ui->entries[k].kind==Kind::Key&&!strcmp(ui->entries[k].id,info.key)){found=&ui->entries[k];break;}
                if(found){detail+=found->title;if(found->reference[0])detail+=std::string("\nReference: ")+found->reference;}
                else detail+="Assigned key missing from Vault";
            }
            if(const auto* tool=secure_storage::protection_tool(dataset)){
                detail+=std::string("\nPermit: ")+tool->reference;
                if(strcmp(tool->label,tool->reference))detail+=std::string(" (")+tool->label+")";
            }
            if(dataset==secure_storage::Dataset::NfcProfiles)detail+="\nFor legacy emulation: tool:nfc/emulator";
            label(detail.c_str());
            if(dataset==secure_storage::Dataset::GpsDatabase){if(strcmp(policy,"Encrypted"))continue;}
            else if(strcmp(policy,"Protect on next save"))continue;
            button(title.c_str(),[](lv_event_t* e){auto* j=request(Op::Unprotect);if(j){j->arg[0]=char(reinterpret_cast<uintptr_t>(lv_event_get_user_data(e)));submit(j);}},i);
        }
    }else if(page==Page::Grants){
        label("Only these tools may access this record in Permitted Lock.");
        for(unsigned g=0;g<max_grants;++g)if(ui->grants.refs[g][0])button((std::string("Remove: ")+ui->grants.refs[g]).c_str(),[](lv_event_t* e){unsigned g=reinterpret_cast<uintptr_t>(lv_event_get_user_data(e));if(g<max_grants){ui->grants.refs[g][0]=0;render();}},g);
        std::string opts;
        for(unsigned i=0;i<TOOL_CATALOG_COUNT;++i){if(i)opts+='\n';opts+=tool_catalog_entry(i)->reference;}
        if(ui->editing.kind==Kind::Api){opts+='\n';opts+=sdk_https_grant;opts+='\n';opts+=addon_download_grant;}
        drop=lv_dropdown_create(screen);lv_obj_set_width(drop,350);lv_dropdown_set_options(drop,opts.c_str());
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
    button("Return to Vault",[](lv_event_t*){scrub();go(Page::Home);});
    bool has_input=false;for(auto* f:fields)if(f)has_input=true;
    if(has_input){keyboard=watch_keyboard_create(screen,(page==Page::Setup||page==Page::Unlock||page==Page::Restore||page==Page::ChangePassphrase)?KeyboardProfile::Passphrase:KeyboardProfile::Standard);
        lv_obj_add_event_cb(keyboard,[](lv_event_t*){watch_keyboard_hide(keyboard);touch();},LV_EVENT_READY,nullptr);
        lv_obj_add_event_cb(keyboard,[](lv_event_t*){watch_keyboard_hide(keyboard);touch();},LV_EVENT_CANCEL,nullptr);}
}
void tick(lv_timer_t*){
    if(vault_screen_is_active()&&mirror_status){const auto* s=record_mirror::vault_store().status();if(strcmp(lv_label_get_text(mirror_status),s))lv_label_set_text(mirror_status,s);}
    // A lock requested elsewhere (e.g. Panel) must immediately scrub the
    // visible record list/editor rather than waiting for another local action.
    if(vault_screen_is_active()&&!job&&rendered_state==State::Unlocked&&state()!=State::Unlocked){
        open_records_after_unlock=false;scrub();page=Page::Home;message="Vault locked.";render();
    }
    if(vault_screen_is_active()&&!job&&state()==State::Unlocked&&lv_tick_get()-last_action>=idle_ms){auto_lock();scrub();page=Page::Home;message="Vault idle timeout.";render();}
    if(job&&job->done.load(std::memory_order_acquire)){
        Job* j=job;job=nullptr;
        if(vault_screen_is_active()&&!power_screen_off()&&!power_screen_locked()){
            message=j->op==Op::ChangePassphrase&&j->result==Result::Ok?"Master passphrase changed.":text(j->result);
            if(j->result==Result::Ok&&state()==State::Unlocked&&j->epoch==session_epoch()){
                if((j->op==Op::List||j->op==Op::Read)&&!ensure_ui()){scrub();page=Page::Home;message="Not enough PSRAM for Vault.";release(j);render();return;}
                if(j->op==Op::List){ui->count=j->count;memcpy(ui->entries,j->entries,ui->count*sizeof(Entry));if(page==Page::Protection)ui->protection_keys_loaded=true;else page=Page::List;}
                else if(j->op==Op::Read){ui->editing=j->record;strcpy(ui->reference,j->reference);ui->grants=j->grants;strcpy(selected,j->id);editing_existing=true;revealed=false;page=Page::Edit;}
                else if(j->op==Op::Unlock&&open_records_after_unlock){
                    open_records_after_unlock=false;release(j);touch();fetch_list();return;
                }else if(j->op==Op::Unprotect&&page==Page::Protection){message="Protection updated.";}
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
bool vault_screen_back(){if(!vault_screen_is_active())return false;if(page!=Page::Home&&!job){open_records_after_unlock=false;scrub();go(Page::Home);return true;}tools_screen_show();return true;}
void vault_screen_stop(){auto_lock();if(vault_screen_is_active()){scrub();tools_screen_show();}}
void vault_screen_power_hidden(){if(vault_screen_is_active()){open_records_after_unlock=false;scrub();page=Page::Home;message.clear();render();}}

