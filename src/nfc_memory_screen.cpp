#include "screen_owner.h"
#include "nfc_memory_screen.h"
#include "memory_manager.h"
#include <new>
#include "nfc_reader_manager.h"
#include "nfc_screen.h"
#include "tool_policy.h"
#include "storage_manager.h"
#include "secure_storage.h"
#include <lvgl.h>
#include <LilyGoLib.h>
#include <SD.h>
#include <string>
#include <stdio.h>
#include <string.h>

namespace {
lv_obj_t *screen,*status,*data;
NfcRequest pending=0;
unsigned target=0;
bool showing_saved=false;uint32_t saved_epoch=0;
NfcReadResult* slots=nullptr;
constexpr size_t capture_bytes=2*sizeof(NfcReadResult);
bool ensure_captures(){
    if(slots)return true;
    slots=static_cast<NfcReadResult*>(tw_memory::allocate(MemoryOwner::NFC,capture_bytes));
    if(!slots)return false;
    for(unsigned i=0;i<2;++i)new(slots+i) NfcReadResult{};
    return true;
}
void clear_captures(){if(slots){memset(static_cast<void*>(slots),0,capture_bytes);tw_memory::release(MemoryOwner::NFC,slots,capture_bytes);slots=nullptr;}}
bool valid[2]={false,false};
void show_memory(unsigned slot) {
    if(!tool_policy_enabled("tool:nfc/reader")||!tool_policy_enabled("tool:nfc/memory"))return;
    showing_saved=false;
    target=slot;
    if(!valid[slot]){lv_label_set_text(data,"No capture");return;}
    auto& r=slots[slot];
    std::string text=slot?"AFTER\n":"BEFORE\n";
    char line[64];
    for(unsigned i=0;i<r.memory_length;i+=4){
        snprintf(line,sizeof(line),"Page %u: %02X %02X %02X %02X\n",4+i/4,r.memory[i],r.memory[i+1],r.memory[i+2],r.memory[i+3]);
        text+=line;
    }
    lv_label_set_text(data,text.c_str());
}
void compare() {
    if(!tool_policy_enabled("tool:nfc/reader")||!tool_policy_enabled("tool:nfc/memory"))return;
    showing_saved=false;
    if(!valid[0]||!valid[1]){lv_label_set_text(data,"Capture BEFORE and AFTER");return;}
    auto& a=slots[0];auto& b=slots[1];
    if(a.uid_length!=b.uid_length||memcmp(a.uid,b.uid,a.uid_length)||a.memory_length!=b.memory_length){
        lv_label_set_text(data,"Different tag or size; comparison refused");return;
    }
    std::string text;char line[100];unsigned changed=0;
    for(unsigned i=0;i<a.memory_length;i+=4)if(memcmp(a.memory+i,b.memory+i,4)){
        ++changed;snprintf(line,sizeof(line),"Page %u: %02X %02X %02X %02X -> %02X %02X %02X %02X\n",4+i/4,a.memory[i],a.memory[i+1],a.memory[i+2],a.memory[i+3],b.memory[i],b.memory[i+1],b.memory[i+2],b.memory[i+3]);text+=line;
    }
    snprintf(line,sizeof(line),"%u changed pages\n",changed);text=std::string(line)+text;lv_label_set_text(data,text.c_str());
}
void capture(unsigned slot){
    if(!tool_policy_enabled("tool:nfc/reader")||!tool_policy_enabled("tool:nfc/memory"))return;
    if(pending){nfc_memory_screen_stop();lv_label_set_text(status,"Cancelled");return;}
    if(!ensure_captures()){lv_label_set_text(status,"Not enough PSRAM");return;}
    pending=nfc_reader_request(NfcReadMode::Type2Memory);
    if(!pending){lv_label_set_text(status,"NFC unavailable or busy");return;}
    target=slot;valid[slot]=false;lv_label_set_text(status,"Tap your Type 2 tag (10s)");
}
void save() {
    if(!tool_policy_enabled("tool:nfc/reader")||!tool_policy_enabled("tool:nfc/memory"))return;
    if(pending||!valid[target]){lv_label_set_text(status,"Capture a tag first");return;}
    auto& r=slots[target];
    // Explicit local save only; never automatically persist tag contents.
    auto dataset=target?secure_storage::Dataset::NfcAfter:secure_storage::Dataset::NfcBefore;
    std::string text="Type 2 user memory\n";char line[64];
    for(unsigned i=0;i<r.memory_length;i+=4){
        snprintf(line,sizeof(line),"Page %u: %02X %02X %02X %02X\n",4+i/4,r.memory[i],r.memory[i+1],r.memory[i+2],r.memory[i+3]);text+=line;
    }
    auto rc=secure_storage::write(dataset,text.data(),text.size());
    if(!text.empty())encryption::clear(&text[0],text.size());
    lv_label_set_text(status,rc==vault::Result::Ok?"Saved (SD Manager)":vault::text(rc));
}
void show_saved() {
    if(!tool_policy_enabled("tool:nfc/reader")||!tool_policy_enabled("tool:nfc/memory"))return;
    if(pending){lv_label_set_text(status,"Finish capture first");return;}
    std::string text;
    for(unsigned i=0;i<2;++i){
        text+=i?"\nAFTER (saved)\n":"BEFORE (saved)\n";
        std::string content;
        auto rc=secure_storage::read(i?secure_storage::Dataset::NfcAfter:secure_storage::Dataset::NfcBefore,content);
        if(rc==vault::Result::Ok)text+=content;
        else if(rc==vault::Result::Missing)text+="No capture\n";
        else{text+=vault::text(rc);text+='\n';}
        if(!content.empty())encryption::clear(&content[0],content.size());
    }
    showing_saved=true;saved_epoch=vault::session_epoch();
    lv_label_set_text(data,text.c_str());if(!text.empty())encryption::clear(&text[0],text.size());lv_label_set_text(status,"Saved captures (read-only)");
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
    button("Saved Captures",-94,211,[](lv_event_t*){show_saved();});button("Clear RAM",94,211,[](lv_event_t*){nfc_memory_screen_stop();valid[0]=valid[1]=false;clear_captures();lv_label_set_text(data,"Cleared");});
    status=lv_label_create(screen);lv_obj_align(status,LV_ALIGN_TOP_MID,0,263);
    auto* panel=lv_obj_create(screen);lv_obj_set_size(panel,400,174);lv_obj_align(panel,LV_ALIGN_TOP_MID,0,294);lv_obj_set_scroll_dir(panel,LV_DIR_VER);
    data=lv_label_create(panel);lv_obj_set_width(data,lv_pct(100));lv_label_set_long_mode(data,LV_LABEL_LONG_WRAP);lv_label_set_text(data,"Capture your own Type 2 tag.");
    lv_obj_add_event_cb(screen,[](lv_event_t*){nfc_memory_screen_stop();showing_saved=false;lv_label_set_text(data,"Capture your own Type 2 tag.");},LV_EVENT_SCREEN_UNLOADED,nullptr);
}
void nfc_memory_screen_show(){if((!tool_policy_enabled("tool:nfc/reader")||!tool_policy_enabled("tool:nfc/memory")))return;nfc_memory_screen_create();lv_label_set_text(status,"Read-only user memory");lv_scr_load(screen);}
bool nfc_memory_screen_is_active(){return lv_screen_active()==screen;}
void nfc_memory_screen_stop(){
    if(pending){nfc_reader_cancel(pending);NfcReadResult discard;nfc_reader_take(pending,discard);pending=0;}
    if(!tool_policy_enabled("tool:nfc/memory")||!tool_policy_enabled("tool:nfc/reader")){
        valid[0]=valid[1]=false;showing_saved=false;clear_captures();if(data)lv_label_set_text(data,"Tool disabled");
    }
}
bool nfc_memory_screen_worker_ready() { return pending || (showing_saved && saved_epoch != vault::session_epoch()); }
void nfc_memory_screen_worker(){
    if(showing_saved&&saved_epoch!=vault::session_epoch()){showing_saved=false;lv_label_set_text(data,"Saved view cleared; reopen to authorize.");}
    if(!pending)return;
    if(!nfc_memory_screen_is_active()){nfc_memory_screen_stop();return;}
    if(nfc_reader_status(pending)==NfcReadStatus::Pending)return;
    NfcReadResult r;bool ok=nfc_reader_take(pending,r);pending=0;
    if(!ok||r.status!=NfcReadStatus::Ok){lv_label_set_text(status,"Capture failed / unsupported / timeout");return;}
    slots[target]=r;valid[target]=true;lv_label_set_text(status,"Captured (RAM only)");show_memory(target);
}
