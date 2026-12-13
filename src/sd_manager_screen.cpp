#include "screen_owner.h"
#include "sd_manager_screen.h"
#include "encryption_screen.h"
#include "sd_manager.h"
#include "diagnostic_log.h"
#include "usb_sd_screen.h"
#include "usb_sd.h"
#include "storage_manager.h"
#include "record_mirror.h"
#include "tools_screen.h"
#include "tool_policy.h"
#include "keyboard_manager.h"
#include <lvgl.h>
#include <string>
#include <cstdio>

namespace {
lv_obj_t *screen=nullptr,*editor=nullptr,*field=nullptr,*keyboard=nullptr,*error=nullptr;
lv_timer_t* poll_timer=nullptr;
std::string directory="/",selected,message,operation_message;
uint32_t listing_generation=0,confirm_generation=0,requested_generation=0;
unsigned page=0;
bool selected_dir=false,waiting=false,loaded=false,awaiting_remount=false;
enum class Mode { Browse, Entry, ConfirmDelete, ConfirmFormat, Rename, NewFile, NewFolder, Health, Maintenance };
Mode mode=Mode::Browse;
SdAction action=SdAction::List;
std::string requested_path="/";
unsigned requested_page=0;
void render();
void request_list(std::string path,unsigned p);
lv_obj_t* label(const char* text,uint32_t color=0xe0e8eb){
    auto* l=lv_label_create(screen);lv_obj_set_width(l,350);lv_label_set_long_mode(l,LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_color(l,lv_color_hex(color),0);lv_obj_set_style_text_font(l,&lv_font_montserrat_16,0);
    lv_label_set_text(l,text);return l;
}
lv_obj_t* button(const char* text,lv_event_cb_t cb,uintptr_t data=0,uint32_t color=0x174035){
    auto* b=lv_button_create(screen);lv_obj_set_size(b,350,48);lv_obj_set_style_radius(b,8,0);
    lv_obj_set_style_bg_color(b,lv_color_hex(color),0);
    auto* l=lv_label_create(b);lv_obj_set_width(l,330);lv_label_set_long_mode(l,LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_align(l,LV_TEXT_ALIGN_CENTER,0);lv_obj_set_style_text_color(l,lv_color_white(),0);lv_obj_set_style_text_font(l,&lv_font_montserrat_16,0);lv_label_set_text(l,text);lv_obj_center(l);
    lv_obj_add_event_cb(b,cb,LV_EVENT_CLICKED,reinterpret_cast<void*>(data));return b;
}
std::string parent(const std::string& path){auto i=path.find_last_of('/');return i==0?"/":path.substr(0,i);}
std::string join(const std::string& path,const std::string& name){return path=="/"?path+name:path+"/"+name;}
void start(SdAction a,const std::string& path="/",const std::string& name="",unsigned p=0,uint32_t generation=UINT32_MAX){
    if(a==SdAction::Initialize) CALLISTO_LOG(ToolId::Sd, Info, InitWatch);
    if(sd_manager_busy()){
        if(a==SdAction::Initialize){
            CALLISTO_LOG(ToolId::Sd, Warning, InitBusy);
            message="SD Manager busy. Retry after maintenance finishes.";
            render();
        }
        return;
    }
    if(generation==UINT32_MAX)generation=storage_stats().media_generation;
    if(!sd_manager_start(a,path,name,p,generation)){
        const auto state=storage_stats();
        if(state.usb_owned||storage_needs_remount()){
            awaiting_remount=true;
            message=state.usb_owned?"USB drive is mounted. Open USB SD to unmount.":"Waiting for SD card to remount...";
        }
        else if(storage_recovery_blocked())message=storage_recovery_reason();
        else if(!state.media)message="No mounted SD card.";
        else if(!state.worker)message="Storage worker unavailable.";
        else if(generation!=state.media_generation)message=directory=="/"?"Card changed. Refresh folder.":"Card changed. Reopen the folder from its parent.";
        else if(a==SdAction::List)message="Cannot list folder. Retry or check the card.";
        else message="Operation unavailable. Wait for active SD operations to finish and retry.";
        if(!operation_message.empty()){message=operation_message+"\n"+message;operation_message.clear();}
        if(a==SdAction::List)loaded=false;
        render();return;
    }
    awaiting_remount=false;waiting=true;action=a;requested_path=path;requested_page=p;requested_generation=generation;
    message="Working...";render();
    if(poll_timer)lv_timer_ready(poll_timer);
}
void request_list(std::string path,unsigned p){
    mode=Mode::Browse;selected.clear();
    // Parent navigation is a UI action even while USB owns the card or a
    // directory listing fails. Don't trap the user in a subfolder with no
    // root-only USB/refresh controls.
    if(path!=directory){directory=path;page=p;loaded=false;}
    start(SdAction::List,path,"",p);
}
void editor_close(){
    if(!editor)return;
    watch_keyboard_hide(keyboard);lv_obj_del(editor);editor=nullptr;field=nullptr;keyboard=nullptr;error=nullptr;
}
void open_editor(Mode m){
    mode=m;
    lv_obj_scroll_to_y(screen,0,LV_ANIM_OFF);
    editor=lv_obj_create(screen);lv_obj_remove_style_all(editor);lv_obj_set_size(editor,410,502);
    lv_obj_set_style_bg_color(editor,lv_color_hex(0x08131a),0);lv_obj_set_style_bg_opa(editor,LV_OPA_COVER,0);
    lv_obj_add_flag(editor,LV_OBJ_FLAG_FLOATING);lv_obj_clear_flag(editor,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_align(editor,LV_ALIGN_TOP_MID,0,-32);lv_obj_move_foreground(editor);
    auto* title=lv_label_create(editor);lv_label_set_text(title,m==Mode::Rename?"Rename":m==Mode::NewFile?"Create empty file":"Create folder");
    lv_obj_set_style_text_color(title,lv_color_white(),0);lv_obj_align(title,LV_ALIGN_TOP_MID,0,25);
    field=lv_textarea_create(editor);lv_obj_set_size(field,350,50);lv_obj_align(field,LV_ALIGN_TOP_MID,0,62);
    lv_textarea_set_one_line(field,true);lv_textarea_set_max_length(field,96);
    lv_textarea_set_placeholder_text(field,"Name (include extension)");
    if(m==Mode::Rename)lv_textarea_set_text(field,selected.c_str()+selected.find_last_of('/')+1);
    error=lv_label_create(editor);lv_obj_set_width(error,350);lv_label_set_long_mode(error,LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_color(error,lv_color_hex(0xff8888),0);lv_label_set_text(error,"Use the keyboard checkmark to save.");
    lv_obj_align(error,LV_ALIGN_TOP_MID,0,118);
    keyboard=watch_keyboard_create(editor,KeyboardProfile::Standard);
    lv_obj_add_event_cb(keyboard,[](lv_event_t*){
        if(!editor)return;
        std::string name=lv_textarea_get_text(field);
        if(name.empty()){lv_label_set_text(error,"Name required.");return;}
        SdAction a=mode==Mode::Rename?SdAction::Rename:mode==Mode::NewFile?SdAction::CreateFile:SdAction::CreateFolder;
        std::string path=mode==Mode::Rename?selected:directory;
        if(!sd_manager_start(a,path,name,0,listing_generation)){lv_label_set_text(error,"Invalid name, card unavailable or busy.");return;}
        editor_close();waiting=true;action=a;requested_path=path;mode=Mode::Browse;message="Working...";render();
        if(poll_timer)lv_timer_ready(poll_timer);
    },LV_EVENT_READY,nullptr);
    lv_obj_add_event_cb(keyboard,[](lv_event_t*){editor_close();mode=selected.empty()?Mode::Browse:Mode::Entry;render();},LV_EVENT_CANCEL,nullptr);
    watch_keyboard_show(keyboard,field);
}
void render(){
    if(!screen)return;
    editor_close();lv_obj_clean(screen);lv_obj_scroll_to_y(screen,0,LV_ANIM_OFF);
    auto* title=label("SD MANAGER",0x00cc88);lv_obj_set_style_text_font(title,&lv_font_montserrat_20,0);lv_obj_set_style_text_align(title,LV_TEXT_ALIGN_CENTER,0);
    auto st=storage_stats();const auto& view=sd_manager_view();const auto usage=storage_usage();
    const char* state=storage_state_name(st.state);
    char info[160];snprintf(info,sizeof(info),"%s\n%.2f GB total | %.2f GB used | %.2f GB free",state,
        double(usage.total)/1e9,double(usage.used)/1e9,double(usage.total>=usage.used?usage.total-usage.used:0)/1e9);
    label(st.media&&!st.usb_owned&&usage.valid?info:state,0x65caff);
    auto flash=record_mirror::flash_usage();if(flash.total){snprintf(info,sizeof(info),"Internal flash (last measured): %.2f / %.2f MiB",double(flash.used)/1048576,double(flash.total)/1048576);label(info,0x65caff);}
    if(st.state==StorageState::Ejecting){label("Preparing to eject. Do not remove the card.",0xffcc66);return;}
    if(st.state==StorageState::Ejected){
        label("Filesystem detached. You may remove the card.",0x65ffb4);
        button("Mount / Remount SD Card",[](lv_event_t*){message=storage_request_mount()?"Mount requested. Insert the card and wait.":"Mount unavailable; retry.";render();});
        if(!message.empty())label(message.c_str());return;
    }
    if(storage_recovery_blocked()){
        label(storage_recovery_reason(),0xffaa66);
        label("Automatic mounting is paused to prevent a reboot loop. Check the card, then retry once. No format is performed.");
        button("Retry SD mount",[](lv_event_t*){
            if(storage_recovery_request_retry()){message="Single mount attempt requested. If it fails, recovery stays enabled.";awaiting_remount=true;}
            render();
        });
        if(!message.empty())label(message.c_str());
        return;
    }
    if(st.media&&!usage.valid&&!st.usb_owned)label(usage.pending?"Measuring card usage...":"Capacity not measured; refresh in Storage health.");
    if(!message.empty())label(message.c_str());
    if(waiting){label("Please wait. Do not remove the card.",0xffcc66);return;}
    if(mode==Mode::ConfirmFormat){
        label("ERASE ALL SD CARD DATA?\nThis formats the mounted microSD as FAT32 and creates T-Watch folders. Back up the card first. Stop SD-writing tools.",0xff7777);
        button("ERASE SD CARD",[](lv_event_t*){mode=Mode::Browse;start(SdAction::Format,"/","",0,confirm_generation);},0,0x8b2525);
        button("Cancel",[](lv_event_t*){mode=Mode::Maintenance;render();});return;
    }
    if(mode==Mode::ConfirmDelete){
        label(("Permanently delete "+selected+"? Only files and empty folders can be deleted.").c_str(),0xff7777);
        button("Confirm delete",[](lv_event_t*){mode=Mode::Browse;start(SdAction::Delete,selected,"",0,listing_generation);},0,0x8b2525);
        button("Cancel",[](lv_event_t*){mode=Mode::Entry;render();});return;
    }
    if(mode==Mode::Entry){
        label(selected.c_str(),0x65ffb4);
        if(selected_dir)button("Open folder",[](lv_event_t*){request_list(selected,0);});
        else button("Encrypt / decrypt copy",[](lv_event_t*){encryption_screen_show_file(selected.c_str(),listing_generation);});
        button("Rename",[](lv_event_t*){open_editor(Mode::Rename);});
        button("Delete",[](lv_event_t*){mode=Mode::ConfirmDelete;render();},0,0x703030);
        button("Return to folder",[](lv_event_t*){mode=Mode::Browse;selected.clear();render();});return;
    }
    if(mode==Mode::Maintenance){
        label("CARD MAINTENANCE",0x65ffb4);
        button("Safely Eject SD Card",[](lv_event_t*){storage_release_image_cache();message=storage_request_eject()?"Eject requested. Wait for confirmation.":"Card busy or unavailable. Pause transfers, stop SD-writing tools and unmount USB first.";render();});
        button("Initialize T-Watch folders",[](lv_event_t*){start(SdAction::Initialize);});
        button("Storage health",[](lv_event_t*){mode=Mode::Health;render();});
        button("Format SD card (FAT32)",[](lv_event_t*){confirm_generation=storage_stats().media_generation;mode=Mode::ConfirmFormat;render();},0,0x703030);
        button("Return to files",[](lv_event_t*){request_list(directory,page);});
        return;
    }
    if(mode==Mode::Health){
        char detail[256];snprintf(detail,sizeof(detail),"Storage worker: %s\nQueued: %u | Open handles: %u\nCompleted: %lu\nFailed: %lu | Rejected: %lu\nCancelled: %lu\nMax job time: %lu ms",
            st.worker?"ready":"unavailable",st.pending,st.local_users,(unsigned long)st.completed,(unsigned long)st.failed,(unsigned long)st.rejected,(unsigned long)st.cancelled,(unsigned long)st.max_job_ms);
        label(detail);label("Read/write test uses a temporary file; does not measure card wear.");
        button("Run read/write test",[](lv_event_t*){start(SdAction::Check);});
        button("Run 1 MiB performance benchmark",[](lv_event_t*){start(SdAction::Benchmark);});
        button("Refresh usage / status",[](lv_event_t*){message=storage_request_usage()?"Usage refresh requested.":"Usage refresh unavailable.";render();});
        button("Return to files",[](lv_event_t*){request_list(directory,page);});return;
    }
    label(("Folder: "+directory).c_str(),0x65ffb4);
    if(directory=="/"){
        button(st.usb_owned?"USB SD (mounted)":"USB SD (computer access)",[](lv_event_t*){usb_sd_screen_show();});
        button("Card maintenance",[](lv_event_t*){mode=Mode::Maintenance;render();});
        button("Refresh folder",[](lv_event_t*){request_list(directory,page);});
    }else{
        button("Parent folder",[](lv_event_t*){request_list(parent(directory),0);});
    }
    if(loaded&&listing_generation==st.media_generation&&st.accepting){
        button("Create empty file",[](lv_event_t*){open_editor(Mode::NewFile);});
        button("Create folder",[](lv_event_t*){open_editor(Mode::NewFolder);});
    }
    if(loaded&&listing_generation==st.media_generation&&st.accepting){
        const auto& entries=view.entries;
        if(entries.empty())label("No files or folders.");
        for(unsigned i=0;i<entries.size();++i){
            const auto& e=entries[i];std::string text=e.directory?"[DIR] ":"[FILE] ";text+=e.name;
            if(!e.directory)text+=" ("+std::to_string(e.size)+" B)";
            button(text.c_str(),[](lv_event_t* ev){
                unsigned i=static_cast<unsigned>(reinterpret_cast<uintptr_t>(lv_event_get_user_data(ev)));
                const auto& items=sd_manager_view().entries;if(i>=items.size())return;
                selected=join(directory,items[i].name);selected_dir=items[i].directory;mode=Mode::Entry;render();
            },i,0x203246);
        }
        if(page)button("Previous page",[](lv_event_t*){request_list(directory,page-1);});
        if(view.more)button("Next page",[](lv_event_t*){request_list(directory,page+1);});
    }
}
void tick(lv_timer_t*){
    static StorageState previous=StorageState::NotMounted;
    const auto lifecycle=storage_stats().state;const bool lifecycle_changed=lifecycle!=previous;previous=lifecycle;
    if(lifecycle_changed&&sd_manager_screen_is_active()&&!waiting&&!editor&&(lifecycle==StorageState::Ejecting||lifecycle==StorageState::Ejected||lifecycle==StorageState::Ready||lifecycle==StorageState::RecoveryBlocked)){loaded=false;message.clear();render();}
    static bool was_usage_pending=false;
    const bool usage_pending=storage_usage().pending;
    const bool usage_finished=was_usage_pending&&!usage_pending;was_usage_pending=usage_pending;
    if(!waiting||!sd_manager_poll()){
        if(sd_manager_screen_is_active()&&!waiting&&!editor){
            auto state=storage_stats();
            if(awaiting_remount&&mode==Mode::Browse&&state.accepting){
                awaiting_remount=false;request_list(directory,page);return;
            }
            if(usage_finished&&mode==Mode::Health){render();return;}
            if(loaded&&listing_generation!=state.media_generation){loaded=false;mode=Mode::Browse;message=directory=="/"?"Card changed. Refresh folder.":"Card changed. Reopen the folder from its parent.";render();}
        }
        return;
    }
    waiting=false;
    const auto& view=sd_manager_view();message=view.message;
    if(action==SdAction::List){
        if(view.success){directory=requested_path;page=requested_page;listing_generation=requested_generation;loaded=true;}else loaded=false;
        if(!operation_message.empty()){
            message=view.success?operation_message:operation_message+"\n"+message;
            operation_message.clear();
        }
    }else if(action==SdAction::Check||action==SdAction::Benchmark){mode=Mode::Health;loaded=false;}
    else{
        loaded=false;if(action==SdAction::Format){directory="/";page=0;}
        mode=Mode::Browse;
        if(sd_manager_screen_is_active()){
            operation_message=message;
            request_list(directory,0);return;
        }
    }
    // Never navigate from a background completion; only update the visible tool.
    if(sd_manager_screen_is_active())render();
}
}
void sd_manager_screen_create(){
    if(screen)return;
    screen=owned_screen_create("SD Manager","sd manager");lv_obj_set_style_bg_color(screen,lv_color_black(),0);
    lv_obj_set_style_pad_all(screen,0,0);lv_obj_set_style_pad_top(screen,32,0);lv_obj_set_style_pad_bottom(screen,64,0);
    lv_obj_set_style_pad_row(screen,10,0);lv_obj_set_scroll_dir(screen,LV_DIR_VER);
    lv_obj_set_scrollbar_mode(screen,LV_SCROLLBAR_MODE_AUTO);lv_obj_set_flex_flow(screen,LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(screen,LV_FLEX_ALIGN_START,LV_FLEX_ALIGN_CENTER,LV_FLEX_ALIGN_CENTER);
    lv_obj_add_event_cb(screen,[](lv_event_t*){editor_close();if(!waiting)mode=Mode::Browse;},LV_EVENT_SCREEN_UNLOADED,nullptr);
    poll_timer=lv_timer_create(tick,100,nullptr);
}
void sd_manager_screen_show(){
    if(!tool_policy_enabled("SD Manager"))return;
    sd_manager_screen_create();mode=Mode::Browse;lv_screen_load(screen);
    if(sd_manager_busy()){render();return;}
    waiting=false;operation_message.clear();
    const auto state=storage_stats();
    if(state.state==StorageState::Ejected||state.state==StorageState::Ejecting){loaded=false;message.clear();render();return;}
    awaiting_remount=state.usb_owned||storage_needs_remount()||storage_recovery_blocked();
    if(awaiting_remount){
        loaded=false;message=storage_recovery_blocked()?storage_recovery_reason():state.usb_owned?"USB drive mounted. Unmount before browsing.":"Waiting for SD card to remount...";
        render();return;
    }
    request_list(directory,page);
}
bool sd_manager_screen_is_active(){return screen&&lv_screen_active()==screen;}
bool sd_manager_screen_back(){
    if(!sd_manager_screen_is_active())return false;
    if(editor){editor_close();mode=selected.empty()?Mode::Browse:Mode::Entry;render();return true;}
    if(!waiting&&mode!=Mode::Browse){mode=Mode::Browse;render();return true;}
    if(!waiting&&directory!="/"){request_list(parent(directory),0);return true;}
    tools_screen_show();return true;
}
void sd_manager_screen_stop(){
    usb_sd_stop();
    if(sd_manager_screen_is_active()||usb_sd_screen_is_active()){
        editor_close();mode=Mode::Browse;tools_screen_show();
    }
}

