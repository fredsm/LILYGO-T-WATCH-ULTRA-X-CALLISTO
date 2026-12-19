#include "screen_owner.h"
#include "nfc_memory_screen.h"
#include "memory_manager.h"
#include <new>
#include "nfc_reader_manager.h"
#include "nfc_screen.h"
#include "tool_policy.h"
#include "storage_manager.h"
#include "secure_storage.h"
#include "nfc_snapshot.h"
#include "nfc_profiles.h"
#include "keyboard_manager.h"
#include "power_manager.h"
#include <lvgl.h>
#include <LilyGoLib.h>
#include <SD.h>
#include <string>
#include <algorithm>
#include <stdio.h>
#include <string.h>

namespace {
lv_obj_t *screen,*status,*data,*archive_panel,*archive_name,*archive_list,*archive_status,*keyboard;
unsigned page=0,list_page=0;bool ascii=false,comparing=false;uint32_t capture_epoch=0,capture_media=0;
NfcRequest pending=0;
unsigned target=0;
bool showing_saved=false;uint32_t saved_epoch=0,saved_media=0;
NfcReadResult* slots=nullptr;
constexpr size_t capture_bytes=2*sizeof(NfcReadResult);
void clear_captures();
bool valid[2]={false,false};
bool current_capture();
bool ensure_captures(){
    if(slots&&current_capture())return true;
    if(slots){clear_captures();valid[0]=valid[1]=false;}
    if(power_screen_off()||power_screen_locked()||!tool_policy_enabled("tool:nfc/memory")||!tool_policy_enabled("tool:nfc/reader"))return false;
    capture_epoch=vault::session_epoch();capture_media=storage_stats().media_generation;
    slots=static_cast<NfcReadResult*>(tw_memory::allocate(MemoryOwner::NFC,capture_bytes));
    if(!slots)return false;
    for(unsigned i=0;i<2;++i)new(slots+i) NfcReadResult{};
    return true;
}
void clear_captures(){if(slots){memset(static_cast<void*>(slots),0,capture_bytes);tw_memory::release(MemoryOwner::NFC,slots,capture_bytes);slots=nullptr;}}
bool current_capture(){return slots&&capture_epoch==vault::session_epoch()&&capture_media==storage_stats().media_generation&&
    !power_screen_off()&&!power_screen_locked()&&tool_policy_enabled("tool:nfc/memory")&&tool_policy_enabled("tool:nfc/reader");}
void render(){
    if(!current_capture()||!valid[target]){lv_label_set_text(data,"No capture");return;}
    auto& r=slots[target];const unsigned unit=r.memory_unit,total=r.memory_length/unit;
    if(comparing&&(!valid[0]||!valid[1]||!nfc_snapshot::comparable(slots[0],slots[1]))){
        lv_label_set_text(data,"Different tag, technology or layout; comparison refused");return;
    }
    unsigned changed=0;if(comparing)for(unsigned i=0;i<total;++i)changed+=memcmp(slots[0].memory+i*unit,slots[1].memory+i*unit,unit)!=0;
    char title[112];if(comparing)snprintf(title,sizeof(title),"%u changed %s | %u-%u/%u\n",changed,r.technology==NfcTechnology::A?"pages":"blocks",page*8+1,std::min(total,(page+1)*8),total);
    else snprintf(title,sizeof(title),"%s | %s | %u bytes | %u-%u/%u\n",target?"AFTER":"BEFORE",nfc_technology_name(r.technology),r.memory_length,page*8+1,std::min(total,(page+1)*8),total);
    std::string text=title;
    for(unsigned i=page*8;i<total&&i<(page+1)*8;++i){
        char line[32];snprintf(line,sizeof(line),"%s %u: ",r.technology==NfcTechnology::A?"Page":"Block",r.memory_first+i);text+=line;
        auto append_unit=[&](const uint8_t* p){for(unsigned j=0;j<unit;++j){if(ascii)text+=p[j]>=32&&p[j]<127?char(p[j]):'.';else{snprintf(line,sizeof(line),"%02X ",p[j]);text+=line;}}};
        if(comparing){append_unit(slots[0].memory+i*unit);text+=" -> ";append_unit(slots[1].memory+i*unit);}
        else append_unit(r.memory+i*unit);
        text+='\n';
    }
    lv_label_set_text(data,text.c_str());if(!text.empty())encryption::clear(&text[0],text.size());
}
void show_memory(unsigned slot){
    showing_saved=false;comparing=false;target=slot;page=0;render();
}
void compare(){
    showing_saved=false;
    if(!valid[0]||!valid[1]){lv_label_set_text(data,"Capture BEFORE and AFTER");return;}
    comparing=true;target=1;page=0;render();
}
void capture(unsigned slot){
    if(!tool_policy_enabled("tool:nfc/reader")||!tool_policy_enabled("tool:nfc/memory"))return;
    if(pending){nfc_memory_screen_stop();lv_label_set_text(status,"Cancelled");return;}
    if(!ensure_captures()){lv_label_set_text(status,"Not enough PSRAM");return;}
    pending=nfc_reader_request(NfcReadMode::Memory);
    if(!pending){if(!valid[0]&&!valid[1])clear_captures();lv_label_set_text(status,"NFC unavailable or busy");return;}
    target=slot;valid[slot]=false;lv_label_set_text(status,"Tap Type 2 / Type 5 (10s)");
}
void save() {
    if(!tool_policy_enabled("tool:nfc/reader")||!tool_policy_enabled("tool:nfc/memory"))return;
    if(pending||!current_capture()||!valid[target]){lv_label_set_text(status,"Capture a tag first");return;}
    auto& r=slots[target];
    // Explicit local save only; never automatically persist tag contents.
    auto dataset=target?secure_storage::Dataset::NfcAfter:secure_storage::Dataset::NfcBefore;
    std::string text=r.technology==NfcTechnology::A?"Type 2 user memory\n":"Type 5 readable memory\n";char line[64];
    for(unsigned i=0;i<r.memory_length;i+=r.memory_unit){
        snprintf(line,sizeof(line),"%s %u: ",r.technology==NfcTechnology::A?"Page":"Block",r.memory_first+i/r.memory_unit);text+=line;
        for(unsigned j=0;j<r.memory_unit;++j){snprintf(line,sizeof(line),"%02X ",r.memory[i+j]);text+=line;}text+='\n';
    }
    auto rc=secure_storage::write(dataset,text.data(),text.size());
    if(!text.empty())encryption::clear(&text[0],text.size());
    lv_label_set_text(status,rc==vault::Result::Ok?"Saved (SD Manager)":vault::text(rc));
}
void show_saved() {
    if(!tool_policy_enabled("tool:nfc/reader")||!tool_policy_enabled("tool:nfc/memory"))return;
    if(pending){lv_label_set_text(status,"Finish capture first");return;}
    std::string text=target?"AFTER (saved)\n":"BEFORE (saved)\n",content;
    auto rc=secure_storage::read(target?secure_storage::Dataset::NfcAfter:secure_storage::Dataset::NfcBefore,content);
    if(rc==vault::Result::Ok){text.append(content,0,1500);if(content.size()>1500)text+="\nPreview only; use named snapshots for full view";}
    else text+=rc==vault::Result::Missing?"No capture":vault::text(rc);
    if(!content.empty())encryption::clear(&content[0],content.size());
    showing_saved=true;saved_epoch=vault::session_epoch();saved_media=storage_stats().media_generation;
    lv_label_set_text(data,text.c_str());if(!text.empty())encryption::clear(&text[0],text.size());lv_label_set_text(status,"Saved captures (read-only)");
}
bool snapshot_path(char (&path)[96],bool report=false){
    const char* name=lv_textarea_get_text(archive_name);
    if(!nfc_library::valid_name(name))return false;
    if(report)snprintf(path,sizeof(path),"/nfc/exports/%s.diff",name);
    else snprintf(path,sizeof(path),"/nfc/snapshots/%s/%s.nfs",target?"after":"before",name);
    return true;
}
secure_storage::Dataset capture_dataset(){return target?secure_storage::Dataset::NfcAfter:secure_storage::Dataset::NfcBefore;}
void archive_message(const char* msg){lv_label_set_text(archive_status,msg);}
void named_save(){
    char path[96];if(pending||!current_capture()||!valid[target]||!snapshot_path(path)){archive_message("Capture and enter a name");return;}
    {StorageAccess access;if(!access||SD.exists(path)){archive_message("Storage unavailable or name exists");return;}}
    auto* buf=static_cast<uint8_t*>(tw_memory::allocate(MemoryOwner::NFC,nfc_snapshot::MaxBytes));if(!buf){archive_message("Not enough PSRAM");return;}
    size_t n=nfc_snapshot::encode(slots[target],buf,nfc_snapshot::MaxBytes);
    auto rc=n?secure_storage::write_nfc_file(capture_dataset(),path,buf,n):vault::Result::Invalid;
    encryption::clear(buf,nfc_snapshot::MaxBytes);tw_memory::release(MemoryOwner::NFC,buf,nfc_snapshot::MaxBytes);archive_message(vault::text(rc));
}
void named_load(){
    char path[96];if(pending||!snapshot_path(path)){archive_message("Enter a snapshot name");return;}
    std::string raw;auto rc=secure_storage::read_nfc_file(capture_dataset(),path,raw);
    if(rc==vault::Result::Ok&&ensure_captures()){
        valid[target]=nfc_snapshot::decode(reinterpret_cast<const uint8_t*>(raw.data()),raw.size(),slots[target]);
        archive_message(valid[target]?"Loaded; close archive to view":"Invalid snapshot");show_memory(target);
    }else archive_message(rc==vault::Result::Ok?"Not enough PSRAM":vault::text(rc));
    if(!raw.empty())encryption::clear(&raw[0],raw.size());
}
void named_list(){
    unsigned skip=list_page*8,n=0;std::string text;
    const char* root=target?"/nfc/snapshots/after":"/nfc/snapshots/before";
    StorageAccess access;if(!access){archive_message("SD unavailable");return;}
    auto visit=[&](const char* name,bool dir){
        size_t len=strlen(name);if(dir||len<=4||len>28||strcmp(name+len-4,".nfs"))return true;
        if(skip){--skip;return true;}if(n==8)return false;
        text.append(name,len-4);text+='\n';++n;return true;
    };
    storage_visit_directory(root,[](const char* name,bool d,void* v){return (*static_cast<decltype(visit)*>(v))(name,d);},&visit);
    lv_label_set_text(archive_list,text.empty()?"No snapshots on this page":text.c_str());
}
void save_report(){
    char path[96];if(!snapshot_path(path,true)||!current_capture()||!valid[0]||!valid[1]||!nfc_snapshot::comparable(slots[0],slots[1])){archive_message("Two matching captures and name required");return;}
    if(!secure_storage::nfc_comparison_policy_compatible()){archive_message("Before/After protection policies differ");return;}
    {StorageAccess access;if(!access||SD.exists(path)){archive_message("Storage unavailable or name exists");return;}}
    constexpr size_t cap=8192;auto* text=static_cast<char*>(tw_memory::allocate(MemoryOwner::NFC,cap));if(!text){archive_message("Not enough PSRAM");return;}
    unsigned changed=0;auto& a=slots[0];auto& b=slots[1];size_t used=snprintf(text,cap,"CALLISTO-NFC-DIFF1\n%s | unit %u bytes\n",nfc_technology_name(a.technology),a.memory_unit);
    bool ok=true;
    for(unsigned i=0;i<a.memory_length;i+=a.memory_unit){
        if(!memcmp(a.memory+i,b.memory+i,a.memory_unit))continue;++changed;
        if(used+16+4*a.memory_unit>=cap){ok=false;break;}
        used+=snprintf(text+used,cap-used,"%u:",a.memory_first+i/a.memory_unit);
        for(unsigned j=0;j<a.memory_unit;++j)used+=snprintf(text+used,cap-used,"%02X",a.memory[i+j]);
        used+=snprintf(text+used,cap-used," -> ");
        for(unsigned j=0;j<a.memory_unit;++j)used+=snprintf(text+used,cap-used,"%02X",b.memory[i+j]);
        text[used++]='\n';
    }
    if(ok&&used+32<cap){used+=snprintf(text+used,cap-used,"%u changed units\n",changed);ok=secure_storage::write_nfc_file(secure_storage::Dataset::NfcAfter,path,text,used)==vault::Result::Ok;}else ok=false;
    encryption::clear(text,cap);tw_memory::release(MemoryOwner::NFC,text,cap);archive_message(ok?"Comparison saved":"Comparison not saved");
}
void archive_close(){watch_keyboard_hide(keyboard);lv_obj_add_flag(archive_panel,LV_OBJ_FLAG_HIDDEN);lv_textarea_set_text(archive_name,"");lv_label_set_text(archive_list,"");}
void archive_open(){if(pending)return;lv_obj_clear_flag(archive_panel,LV_OBJ_FLAG_HIDDEN);lv_obj_move_foreground(archive_panel);list_page=0;named_list();archive_message(target?"AFTER snapshots":"BEFORE snapshots");}
void archive_button(const char* label,int x,int y,lv_event_cb_t cb){
    auto* b=lv_button_create(archive_panel);lv_obj_set_size(b,155,42);lv_obj_align(b,LV_ALIGN_TOP_MID,x,y);
    auto* l=lv_label_create(b);lv_label_set_text(l,label);lv_obj_center(l);lv_obj_add_event_cb(b,cb,LV_EVENT_CLICKED,nullptr);
}
void button(const char* name,int x,int y,lv_event_cb_t cb){
    auto* b=lv_button_create(screen);lv_obj_set_size(b,174,46);lv_obj_align(b,LV_ALIGN_TOP_MID,x,y);lv_obj_add_event_cb(b,cb,LV_EVENT_CLICKED,nullptr);
    auto* l=lv_label_create(b);lv_label_set_text(l,name);lv_obj_center(l);
}
}
void nfc_memory_screen_create(){
    if(screen)return;
    screen=owned_screen_create("tool:nfc/memory","nfc memory");lv_obj_set_style_bg_color(screen,lv_color_black(),0);
    auto* title=lv_label_create(screen);lv_label_set_text(title,"NFC Memory");lv_obj_set_style_text_font(title,&lv_font_montserrat_28,0);lv_obj_align(title,LV_ALIGN_TOP_MID,0,10);
    button("BEFORE",-94,55,[](lv_event_t*){capture(0);});button("AFTER",94,55,[](lv_event_t*){capture(1);});
    button("View BEFORE",-94,107,[](lv_event_t*){if(!pending)show_memory(0);});button("View AFTER",94,107,[](lv_event_t*){if(!pending)show_memory(1);});
    button("Compare",-94,159,[](lv_event_t*){if(!pending)compare();});button("Save to SD",94,159,[](lv_event_t*){save();});
    button("Saved Captures",-94,211,[](lv_event_t*){show_saved();});button("Named snapshots",94,211,[](lv_event_t*){archive_open();});
    status=lv_label_create(screen);lv_obj_align(status,LV_ALIGN_TOP_MID,0,263);
    auto* panel=lv_obj_create(screen);lv_obj_set_size(panel,380,116);lv_obj_align(panel,LV_ALIGN_TOP_MID,0,294);lv_obj_set_scroll_dir(panel,LV_DIR_VER);
    data=lv_label_create(panel);lv_obj_set_width(data,lv_pct(100));lv_label_set_long_mode(data,LV_LABEL_LONG_WRAP);lv_label_set_text(data,"Capture your own Type 2 / Type 5 tag.");
    auto nav=[&](const char* text,int x,lv_event_cb_t cb){auto* b=lv_button_create(screen);lv_obj_set_size(b,112,42);lv_obj_align(b,LV_ALIGN_TOP_MID,x,416);auto* l=lv_label_create(b);lv_label_set_text(l,text);lv_obj_center(l);lv_obj_add_event_cb(b,cb,LV_EVENT_CLICKED,nullptr);};
    nav("Prev",-120,[](lv_event_t*){if(page)--page;render();});
    nav("Hex / ASCII",0,[](lv_event_t*){ascii=!ascii;render();});
    nav("Next",120,[](lv_event_t*){if(slots&&valid[target]&&(page+1)*8<slots[target].memory_length/slots[target].memory_unit)++page;render();});
    archive_panel=lv_obj_create(screen);lv_obj_set_size(archive_panel,390,470);lv_obj_center(archive_panel);lv_obj_set_style_bg_color(archive_panel,lv_color_black(),0);
    archive_name=lv_textarea_create(archive_panel);lv_obj_set_width(archive_name,320);lv_obj_align(archive_name,LV_ALIGN_TOP_MID,0,5);lv_textarea_set_one_line(archive_name,true);lv_textarea_set_max_length(archive_name,24);lv_textarea_set_placeholder_text(archive_name,"Snapshot name");
    archive_button("Save named",-80,55,[](lv_event_t*){named_save();named_list();});archive_button("Load named",80,55,[](lv_event_t*){named_load();});
    archive_button("Save diff",-80,103,[](lv_event_t*){save_report();});archive_button("Close",80,103,[](lv_event_t*){archive_close();});
    archive_button("Prev list",-80,151,[](lv_event_t*){if(list_page)--list_page;named_list();});archive_button("Next list",80,151,[](lv_event_t*){if(list_page<1024)++list_page;named_list();});
    archive_button("Clear RAM",-80,199,[](lv_event_t*){clear_captures();valid[0]=valid[1]=false;archive_message("RAM cleared");lv_label_set_text(data,"Cleared");});

    archive_status=lv_label_create(archive_panel);lv_obj_set_width(archive_status,330);lv_obj_align(archive_status,LV_ALIGN_TOP_MID,0,248);
    archive_list=lv_label_create(archive_panel);lv_obj_set_width(archive_list,330);lv_obj_align(archive_list,LV_ALIGN_TOP_MID,0,292);
    keyboard=watch_keyboard_create(screen,KeyboardProfile::Compact);
    lv_obj_add_event_cb(archive_name,[](lv_event_t*){watch_keyboard_show(keyboard,archive_name);},LV_EVENT_FOCUSED,nullptr);
    lv_obj_add_event_cb(keyboard,[](lv_event_t*){watch_keyboard_hide(keyboard);},LV_EVENT_READY,nullptr);
    lv_obj_add_event_cb(keyboard,[](lv_event_t*){watch_keyboard_hide(keyboard);},LV_EVENT_CANCEL,nullptr);
    lv_obj_add_flag(archive_panel,LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_event_cb(screen,[](lv_event_t*){nfc_memory_screen_stop();showing_saved=false;lv_label_set_text(data,"Capture your own Type 2 / Type 5 tag.");},LV_EVENT_SCREEN_UNLOADED,nullptr);
}
void nfc_memory_screen_show(){if((!tool_policy_enabled("tool:nfc/reader")||!tool_policy_enabled("tool:nfc/memory")))return;nfc_memory_screen_create();lv_label_set_text(status,"Read-only user memory");lv_scr_load(screen);}
bool nfc_memory_screen_is_active(){return lv_screen_active()==screen;}
bool nfc_memory_screen_back(){
    if(!nfc_memory_screen_is_active()||!archive_panel||lv_obj_has_flag(archive_panel,LV_OBJ_FLAG_HIDDEN))return false;
    archive_close();return true;
}
void nfc_memory_screen_stop(){
    if(pending){nfc_reader_cancel(pending);NfcReadResult discard;nfc_reader_take(pending,discard);pending=0;}
    valid[0]=valid[1]=false;showing_saved=false;clear_captures();
    if(data)lv_label_set_text(data,"Capture cleared");
    if(archive_panel)archive_close();
}
bool nfc_memory_screen_worker_ready() { return pending || (slots&&(capture_epoch!=vault::session_epoch()||capture_media!=storage_stats().media_generation||power_screen_off()||power_screen_locked())) || (showing_saved && (saved_epoch != vault::session_epoch()||saved_media!=storage_stats().media_generation||power_screen_off()||power_screen_locked())); }
void nfc_memory_screen_worker(){
    if((slots&&(capture_epoch!=vault::session_epoch()||capture_media!=storage_stats().media_generation||power_screen_off()||power_screen_locked()))||(showing_saved&&(saved_epoch!=vault::session_epoch()||saved_media!=storage_stats().media_generation||power_screen_off()||power_screen_locked()))){nfc_memory_screen_stop();return;}
    if(!pending)return;
    if(!nfc_memory_screen_is_active()){nfc_memory_screen_stop();return;}
    if(nfc_reader_status(pending)==NfcReadStatus::Pending)return;
    NfcReadResult r;bool ok=nfc_reader_take(pending,r);pending=0;
    if(!ok||!nfc_snapshot::valid(r)){lv_label_set_text(status,ok&&r.text[0]?r.text:"Capture failed / unsupported / timeout");if(!valid[0]&&!valid[1])clear_captures();return;}
    slots[target]=r;valid[target]=true;lv_label_set_text(status,r.text[0]?r.text:"Captured (RAM only)");show_memory(target);
}
