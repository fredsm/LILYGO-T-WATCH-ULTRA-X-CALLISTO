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
#include <cstdlib>
#include <cstring>
#include <new>

namespace {
lv_obj_t *screen=nullptr,*editor=nullptr,*field=nullptr,*keyboard=nullptr,*error=nullptr;
lv_timer_t* poll_timer=nullptr;
std::string directory="/",selected,message,operation_message;
uint32_t listing_generation=0,confirm_generation=0,requested_generation=0;
unsigned page=0;
bool selected_dir=false,waiting=false,loaded=false,awaiting_remount=false;
enum class Mode { Dashboard, Browse, Create, Entry, ConfirmDelete, ConfirmFormat, Rename, NewFile, NewFolder, Health, Maintenance };
Mode mode=Mode::Dashboard,editor_parent=Mode::Browse;
// Bounded snapshot of the displayed page. Panel maintenance can replace the
// shared worker result without changing a rendered entry's name or type.
struct ListedEntry {const char* name;uint64_t size;bool directory;};
ListedEntry* listing=nullptr;
unsigned listing_count=0;
bool listing_more=false;
lv_obj_t* content=nullptr;
SdAction action=SdAction::List;
std::string requested_path="/";
unsigned requested_page=0;
void render();
void request_list(std::string path,unsigned p);
lv_obj_t* label(const char* text,uint32_t color=0xe0e8eb){
    auto* l=lv_label_create(content?content:screen);lv_obj_set_width(l,350);lv_label_set_long_mode(l,LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_color(l,lv_color_hex(color),0);lv_obj_set_style_text_font(l,&lv_font_montserrat_16,0);
    lv_label_set_text(l,text);return l;
}
lv_obj_t* button(const char* text,lv_event_cb_t cb,uintptr_t data=0,uint32_t color=0x174035,
                 lv_obj_t* host=nullptr,int width=350,int height=48){
    auto* b=lv_button_create(host?host:content?content:screen);lv_obj_set_size(b,width,height);lv_obj_set_style_radius(b,8,0);
    lv_obj_set_style_bg_color(b,lv_color_hex(color),0);lv_obj_set_style_pad_all(b,0,0);
    auto* l=lv_label_create(b);lv_obj_set_width(l,width-16);lv_label_set_long_mode(l,LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_align(l,LV_TEXT_ALIGN_CENTER,0);lv_obj_set_style_text_color(l,lv_color_white(),0);lv_obj_set_style_text_font(l,&lv_font_montserrat_16,0);lv_label_set_text(l,text);lv_obj_center(l);
    lv_obj_add_event_cb(b,cb,LV_EVENT_CLICKED,reinterpret_cast<void*>(data));return b;
}
lv_obj_t* row(lv_obj_t* host,int height){
    auto* r=lv_obj_create(host);lv_obj_remove_style_all(r);lv_obj_set_size(r,350,height);
    lv_obj_clear_flag(r,LV_OBJ_FLAG_SCROLLABLE);lv_obj_set_flex_flow(r,LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(r,6,0);lv_obj_set_flex_align(r,LV_FLEX_ALIGN_CENTER,LV_FLEX_ALIGN_CENTER,LV_FLEX_ALIGN_CENTER);
    return r;
}
void clear_listing(){
    loaded=false;listing_more=false;listing_count=0;free(listing);listing=nullptr;
}
bool snapshot_listing(const SdView& view){
    clear_listing();
    const unsigned count=view.entries.size();
    if(count>SD_MANAGER_PAGE_SIZE)return false;
    size_t bytes=count*sizeof(ListedEntry);
    for(const auto& e:view.entries){
        // FAT long names have at most 255 UTF-16 code units. Reserve a
        // bounded UTF-8 name budget without truncating an actionable path.
        if(e.name.size()>1020)return false;
        bytes+=e.name.size()+1;
    }
    if(count){
        listing=static_cast<ListedEntry*>(storage_allocate(bytes));
        if(!listing)return false;
        auto* text=reinterpret_cast<char*>(listing+count);
        for(unsigned i=0;i<count;++i){
            const auto& e=view.entries[i];memcpy(text,e.name.c_str(),e.name.size()+1);
            new (&listing[i]) ListedEntry{text,e.size,e.directory};text+=e.name.size()+1;
        }
    }
    listing_count=count;listing_more=view.more;loaded=true;return true;
}
void navigate(Mode m){mode=m;message.clear();selected.clear();render();}
std::string parent(const std::string& path){auto i=path.find_last_of('/');return i==0?"/":path.substr(0,i);}
std::string join(const std::string& path,const std::string& name){return path=="/"?path+name:path+"/"+name;}
void start(SdAction a,const std::string& path="/",const std::string& name="",unsigned p=0,uint32_t generation=UINT32_MAX){
    if(a==SdAction::Initialize) CALLISTO_LOG(ToolId::Sd, Info, InitWatch);
    if(sd_manager_busy()){
        if(a==SdAction::Initialize) CALLISTO_LOG(ToolId::Sd, Warning, InitBusy);
        message="SD Manager busy. Retry after maintenance finishes.";render();return;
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
    mode=Mode::Browse;selected.clear();message.clear();
    directory=path;page=p;clear_listing();
    start(SdAction::List,path,"",p);
}
void editor_close(){
    if(!editor)return;
    watch_keyboard_hide(keyboard);lv_obj_del(editor);editor=nullptr;field=nullptr;keyboard=nullptr;error=nullptr;
}
void open_editor(Mode m){
    editor_parent=mode;mode=m;
    lv_obj_scroll_to_y(screen,0,LV_ANIM_OFF);
    editor=lv_obj_create(screen);lv_obj_remove_style_all(editor);lv_obj_set_size(editor,410,502);
    lv_obj_set_style_bg_color(editor,lv_color_hex(0x08131a),0);lv_obj_set_style_bg_opa(editor,LV_OPA_COVER,0);
    lv_obj_add_flag(editor,LV_OBJ_FLAG_FLOATING);lv_obj_clear_flag(editor,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_align(editor,LV_ALIGN_TOP_MID,0,-32);lv_obj_move_foreground(editor);
    auto* title=lv_label_create(editor);lv_label_set_text(title,m==Mode::Rename?"Rename":m==Mode::NewFile?"Create empty file":"Create folder");
    lv_obj_set_style_text_color(title,lv_color_white(),0);lv_obj_align(title,LV_ALIGN_TOP_MID,0,25);
    field=lv_textarea_create(editor);lv_obj_set_size(field,350,50);lv_obj_align(field,LV_ALIGN_TOP_MID,0,62);
    lv_textarea_set_one_line(field,true);lv_textarea_set_max_length(field,96);
    lv_textarea_set_placeholder_text(field,m==Mode::NewFolder?"Folder name":"Name (include extension)");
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
    lv_obj_add_event_cb(keyboard,[](lv_event_t*){editor_close();mode=editor_parent;render();},LV_EVENT_CANCEL,nullptr);
    watch_keyboard_show(keyboard,field);
}
void render(){
    if(!screen)return;
    editor_close();content=nullptr;lv_obj_clean(screen);lv_obj_scroll_to_y(screen,0,LV_ANIM_OFF);
    const bool browser=mode==Mode::Browse;
    if(browser)lv_obj_clear_flag(screen,LV_OBJ_FLAG_SCROLLABLE);
    else lv_obj_add_flag(screen,LV_OBJ_FLAG_SCROLLABLE);
    const char* title_text=mode==Mode::Dashboard?"SD MANAGER":browser?"FILES":
        mode==Mode::Maintenance?"CARD MAINTENANCE":mode==Mode::Health?"STORAGE HEALTH":
        mode==Mode::Create?"CREATE":mode==Mode::Entry?(selected_dir?"FOLDER ACTIONS":"FILE ACTIONS"):
        mode==Mode::ConfirmFormat?"FORMAT SD CARD":mode==Mode::ConfirmDelete?"DELETE":"FILES";
    auto* title=label(title_text,0x00cc88);lv_obj_set_style_text_font(title,&lv_font_montserrat_20,0);lv_obj_set_style_text_align(title,LV_TEXT_ALIGN_CENTER,0);
    auto st=storage_stats();const auto usage=storage_usage();
    const bool ready=st.media&&st.accepting&&!st.usb_owned&&!storage_recovery_blocked();
    const bool valid=ready&&loaded&&listing_generation==st.media_generation;
    char info[256];
    const auto state=storage_state_name(st.state);
    const bool detached=st.state==StorageState::Ejected,ejecting=st.state==StorageState::Ejecting;
    const bool recovery=storage_recovery_blocked();
    if(mode==Mode::Dashboard||mode==Mode::Maintenance||mode==Mode::Health){
        auto* status=label(state,ready?0x65ffb4:0xffcc66);lv_obj_set_style_text_align(status,LV_TEXT_ALIGN_CENTER,0);
        if(mode!=Mode::Maintenance&&st.media&&!st.usb_owned&&usage.valid){
            snprintf(info,sizeof(info),"%.2f GB capacity",double(usage.total)/1e9);
            auto* capacity=label(info,0x65caff);lv_obj_set_style_text_align(capacity,LV_TEXT_ALIGN_CENTER,0);
            auto* bar=lv_bar_create(screen);lv_obj_set_size(bar,330,12);
            lv_bar_set_range(bar,0,100);lv_bar_set_value(bar,usage.total?int(100.0*double(usage.used<=usage.total?usage.used:usage.total)/double(usage.total)):0,LV_ANIM_OFF);
            lv_obj_set_style_bg_color(bar,lv_color_hex(0x203246),LV_PART_MAIN);
            lv_obj_set_style_bg_color(bar,lv_color_hex(0x00cc88),LV_PART_INDICATOR);
            snprintf(info,sizeof(info),"%.2f GB used | %.2f GB free",double(usage.used)/1e9,double(usage.total>=usage.used?usage.total-usage.used:0)/1e9);
            auto* detail=label(info);lv_obj_set_style_text_align(detail,LV_TEXT_ALIGN_CENTER,0);
        }else if(mode!=Mode::Maintenance&&ready&&!usage.valid)label(usage.pending?"Measuring card usage...":"Capacity not measured.");
    }
    if(ejecting)label("Preparing to eject. Do not remove the card.",0xffcc66);
    else if(detached)label("Filesystem detached. You may remove the card.",0x65ffb4);
    else if(recovery)label(storage_recovery_reason(),0xffaa66);
    else if(st.usb_owned&&mode!=Mode::Dashboard&&message.empty())label("USB drive mounted. Unmount before browsing or changing files.",0xffcc66);
    if(!message.empty()){
        auto* status=label(message.c_str());
        if(browser){lv_obj_set_style_text_font(status,&lv_font_montserrat_14,0);lv_obj_set_style_max_height(status,55,0);lv_label_set_long_mode(status,LV_LABEL_LONG_DOT);}
    }
    if(waiting){label("Please wait. Do not remove the card.",0xffcc66);return;}
    if(mode==Mode::Dashboard){
        button("File Browser",[](lv_event_t*){request_list("/",0);},0,0x174035,nullptr,350,60);
        button(st.usb_owned?"USB SD (mounted)":"USB SD",[](lv_event_t*){usb_sd_screen_show();},0,0x174035,nullptr,350,60);
        button("Card maintenance",[](lv_event_t*){navigate(Mode::Maintenance);},0,0x174035,nullptr,350,60);
        return;
    }
    if(mode==Mode::ConfirmFormat){
        if(!ready||confirm_generation!=st.media_generation){label("Card changed or unavailable. Return to maintenance.",0xff7777);}
        else{
            label("ERASE ALL SD CARD DATA?\nThis formats the mounted microSD as FAT32 and creates T-Watch folders. Back up the card first. Stop SD-writing tools.",0xff7777);
            button("ERASE SD CARD",[](lv_event_t*){mode=Mode::Maintenance;start(SdAction::Format,"/","",0,confirm_generation);},0,0x8b2525);
        }
        button("Cancel",[](lv_event_t*){navigate(Mode::Maintenance);});return;
    }
    if(mode==Mode::ConfirmDelete){
        if(valid){
            label(("Permanently delete "+selected+"? Only files and empty folders can be deleted.").c_str(),0xff7777);
            button("Confirm delete",[](lv_event_t*){mode=Mode::Browse;start(SdAction::Delete,selected,"",0,listing_generation);},0,0x8b2525);
        }
        button("Cancel",[](lv_event_t*){mode=Mode::Entry;render();});return;
    }
    if(mode==Mode::Entry){
        label(selected.c_str(),0x65ffb4);
        if(valid){
            if(selected_dir)button("Open folder",[](lv_event_t*){request_list(selected,0);});
            else button("Encrypt / decrypt copy",[](lv_event_t*){encryption_screen_show_file(selected.c_str(),listing_generation);});
            button("Rename",[](lv_event_t*){open_editor(Mode::Rename);});
            button("Delete",[](lv_event_t*){mode=Mode::ConfirmDelete;render();},0,0x703030);
        }
        button("Return to folder",[](lv_event_t*){navigate(Mode::Browse);});return;
    }
    if(mode==Mode::Create){
        label(("Folder: "+directory).c_str(),0x65ffb4);
        if(valid){
            button("Create empty file",[](lv_event_t*){open_editor(Mode::NewFile);});
            button("Create folder",[](lv_event_t*){open_editor(Mode::NewFolder);});
        }
        button("Cancel",[](lv_event_t*){navigate(Mode::Browse);});return;
    }
    if(mode==Mode::Maintenance){
        button("Storage health",[](lv_event_t*){navigate(Mode::Health);});
        if(recovery){
            label("Automatic mounting is paused to prevent a reboot loop. Check the card, then retry once. No format is performed.");
            button("Retry SD mount",[](lv_event_t*){message=storage_recovery_request_retry()?"Single mount attempt requested. If it fails, recovery stays enabled.":"Retry unavailable.";render();});
        }else if(detached){
            button("Mount / Remount SD Card",[](lv_event_t*){message=storage_request_mount()?"Mount requested. Insert the card and wait.":"Mount unavailable; retry.";render();});
        }else if(ready){
            button("Initialize T-Watch folders",[](lv_event_t*){start(SdAction::Initialize);});
            button("Safely Eject SD Card",[](lv_event_t*){storage_release_image_cache();message=storage_request_eject()?"Eject requested. Wait for confirmation.":"Card busy or unavailable. Pause transfers, stop SD-writing tools and unmount USB first.";render();});
            button("Format SD card (FAT32)",[](lv_event_t*){confirm_generation=storage_stats().media_generation;mode=Mode::ConfirmFormat;render();},0,0x703030);
        }else if(!st.media&&!st.usb_owned&&!ejecting)label("Insert an SD card and wait for mounting.");
        button("Return to SD Manager",[](lv_event_t*){navigate(Mode::Dashboard);});return;
    }
    if(mode==Mode::Health){
        if(ready){
            button("Run read/write test",[](lv_event_t*){start(SdAction::Check);});
            button("Run 1 MiB performance benchmark",[](lv_event_t*){start(SdAction::Benchmark);});
            button("Refresh usage / status",[](lv_event_t*){message=storage_request_usage()?"Usage refresh requested.":"Usage refresh unavailable.";render();});
        }
        label("Read/write test uses a temporary file; does not measure card wear.");
        snprintf(info,sizeof(info),"Storage worker: %s\nQueued: %u | Open handles: %u\nCompleted: %lu\nFailed: %lu | Rejected: %lu\nCancelled: %lu\nMax job time: %lu ms",
            st.worker?"ready":"unavailable",st.pending,st.local_users,(unsigned long)st.completed,(unsigned long)st.failed,(unsigned long)st.rejected,(unsigned long)st.cancelled,(unsigned long)st.max_job_ms);
        label(info);
        const auto flash=record_mirror::flash_usage();
        if(flash.total){snprintf(info,sizeof(info),"Internal flash (last measured): %.2f / %.2f MiB",double(flash.used)/1048576,double(flash.total)/1048576);label(info,0x65caff);}
        button("Return to maintenance",[](lv_event_t*){navigate(Mode::Maintenance);});return;
    }
    // Browser: fixed path and action row, independently scrolling entries.
    // Page controls are only needed when a folder exceeds the bounded listing.
    auto* path=label(("Folder: "+directory).c_str(),0x65ffb4);
    lv_obj_set_height(path,38);lv_label_set_long_mode(path,LV_LABEL_LONG_DOT);
    auto* toolbar=row(screen,46);
    button(directory=="/"?LV_SYMBOL_LEFT " SD Manager":LV_SYMBOL_UP " Parent folder",[](lv_event_t*){
        if(directory=="/"){clear_listing();navigate(Mode::Dashboard);}else request_list(parent(directory),0);
    },0,0x203246,toolbar,161,46);
    if(valid)button(LV_SYMBOL_PLUS " New",[](lv_event_t*){navigate(Mode::Create);},0,0x174035,toolbar,87,46);
    button(LV_SYMBOL_REFRESH,[](lv_event_t*){request_list(directory,page);},0,0x203246,toolbar,80,46);
    auto* list=lv_obj_create(screen);lv_obj_remove_style_all(list);lv_obj_set_width(list,350);
    lv_obj_set_height(list,0);lv_obj_set_flex_grow(list,1);lv_obj_set_flex_flow(list,LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(list,6,0);lv_obj_set_scroll_dir(list,LV_DIR_VER);
    lv_obj_add_flag(list,LV_OBJ_FLAG_SCROLLABLE);lv_obj_set_scrollbar_mode(list,LV_SCROLLBAR_MODE_AUTO);
    lv_obj_clear_flag(list,LV_OBJ_FLAG_SCROLL_CHAIN_VER);
    content=list;
    if(valid){
        if(!listing_count)label("No files or folders.");
        for(unsigned i=0;i<listing_count;++i){
            const auto& e=listing[i];auto* r=row(list,48);
            std::string text=e.name;if(!e.directory)text+=" ("+std::to_string(e.size)+" B)";
            auto* entry=button(text.c_str(),[](lv_event_t* ev){
                unsigned i=static_cast<unsigned>(reinterpret_cast<uintptr_t>(lv_event_get_user_data(ev)));
                if(!loaded||listing_generation!=storage_stats().media_generation||!storage_stats().accepting||i>=listing_count)return;
                const auto& item=listing[i];selected_dir=item.directory;selected=join(directory,item.name);
                if(selected_dir)request_list(selected,0);else{mode=Mode::Entry;render();}
            },i,0x203246,r,286,48);
            auto* name=lv_obj_get_child(entry,0);lv_obj_set_width(name,232);
            lv_obj_set_style_text_align(name,LV_TEXT_ALIGN_LEFT,0);lv_obj_align(name,LV_ALIGN_LEFT_MID,31,0);
            auto* icon=lv_label_create(entry);lv_label_set_text(icon,e.directory?LV_SYMBOL_DIRECTORY:LV_SYMBOL_FILE);
            lv_obj_set_style_text_font(icon,&lv_font_montserrat_16,0);lv_obj_set_style_text_color(icon,lv_color_hex(0x65caff),0);lv_obj_align(icon,LV_ALIGN_LEFT_MID,3,0);
            button("...",[](lv_event_t* ev){
                unsigned i=static_cast<unsigned>(reinterpret_cast<uintptr_t>(lv_event_get_user_data(ev)));
                if(!loaded||listing_generation!=storage_stats().media_generation||!storage_stats().accepting||i>=listing_count)return;
                const auto& item=listing[i];selected=join(directory,item.name);selected_dir=item.directory;mode=Mode::Entry;render();
            },i,0x174035,r,58,48);
        }
    }else label("Refresh to list files.");
    content=nullptr;
    if(valid&&(page||listing_more)){
        auto* pagination=row(list,40);
        auto* prev=button(LV_SYMBOL_LEFT,[](lv_event_t*){if(page)request_list(directory,page-1);},0,0x203246,pagination,78,40);
        auto* number=lv_label_create(pagination);lv_obj_set_width(number,150);lv_label_set_text_fmt(number,"Page %u",page+1);
        lv_obj_set_style_text_align(number,LV_TEXT_ALIGN_CENTER,0);lv_obj_set_style_text_color(number,lv_color_white(),0);
        auto* next=button(LV_SYMBOL_RIGHT,[](lv_event_t*){if(listing_more)request_list(directory,page+1);},0,0x203246,pagination,78,40);
        if(!page)lv_obj_add_state(prev,LV_STATE_DISABLED);
        if(!listing_more)lv_obj_add_state(next,LV_STATE_DISABLED);
    }
}
void tick(lv_timer_t*){
    static StorageState previous=StorageState::NotMounted;
    const auto st=storage_stats();
    const bool lifecycle_changed=st.state!=previous;previous=st.state;
    static bool was_usage_pending=false;
    const bool usage_pending=storage_usage().pending;
    const bool usage_finished=was_usage_pending&&!usage_pending;was_usage_pending=usage_pending;
    const bool active=sd_manager_screen_is_active();
    if(!waiting||!sd_manager_poll()){
        if(active&&!waiting&&!editor){
            const bool card_changed=loaded&&listing_generation!=st.media_generation;
            if(card_changed){
                clear_listing();selected.clear();
                if(mode==Mode::Entry||mode==Mode::Create||mode==Mode::ConfirmDelete)mode=Mode::Browse;
                message="Card changed. Refresh folder.";
            }
            if(mode==Mode::Browse&&st.accepting&&(awaiting_remount||lifecycle_changed)){
                awaiting_remount=false;request_list(directory,page);return;
            }
            if(card_changed||lifecycle_changed||(usage_finished&&(mode==Mode::Health||mode==Mode::Dashboard)))render();
        }
        return;
    }
    waiting=false;
    const auto& view=sd_manager_view();message=view.message;
    if(action==SdAction::List){
        if(view.success&&requested_generation==st.media_generation&&mode==Mode::Browse){
            directory=requested_path;page=requested_page;listing_generation=requested_generation;
            if(snapshot_listing(view))message.clear();else message="Not enough memory to display this folder. Refresh to retry.";
        }else clear_listing();
        if(!operation_message.empty()){message=loaded?operation_message:operation_message+"\n"+message;operation_message.clear();}
    }else if(action==SdAction::Check||action==SdAction::Benchmark||action==SdAction::Initialize||action==SdAction::Format){
        clear_listing();
        if(action==SdAction::Format){directory="/";page=0;}
        // Stay on the initiating maintenance/health page (or dashboard if the user backed out).
    }else{
        clear_listing();
        if(active&&mode==Mode::Browse){operation_message=message;request_list(directory,page);return;}
    }
    // Never load a screen from a background completion.
    if(active)render();
}
}
void sd_manager_screen_create(){
    if(screen)return;
    screen=owned_screen_create("SD Manager","sd manager");lv_obj_set_style_bg_color(screen,lv_color_black(),0);
    lv_obj_set_style_pad_all(screen,0,0);lv_obj_set_style_pad_top(screen,32,0);lv_obj_set_style_pad_bottom(screen,43,0);
    lv_obj_set_style_pad_row(screen,10,0);lv_obj_set_scroll_dir(screen,LV_DIR_VER);
    lv_obj_set_scrollbar_mode(screen,LV_SCROLLBAR_MODE_AUTO);lv_obj_set_flex_flow(screen,LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(screen,LV_FLEX_ALIGN_START,LV_FLEX_ALIGN_CENTER,LV_FLEX_ALIGN_CENTER);
    lv_obj_add_event_cb(screen,[](lv_event_t*){editor_close();clear_listing();},LV_EVENT_SCREEN_UNLOADED,nullptr);
    poll_timer=lv_timer_create(tick,100,nullptr);
}
void sd_manager_screen_show(){
    if(!tool_policy_enabled("SD Manager"))return;
    sd_manager_screen_create();mode=Mode::Dashboard;selected.clear();clear_listing();
    if(!waiting){message.clear();operation_message.clear();}
    lv_screen_load(screen);
    if(storage_stats().accepting&&!storage_usage().valid&&!storage_usage().pending)storage_request_usage();
    render();
}
// Return from file encryption without resetting the current directory.
void sd_manager_screen_resume_files(){
    if(!tool_policy_enabled("SD Manager"))return;
    sd_manager_screen_create();lv_screen_load(screen);
    if(waiting){mode=Mode::Browse;render();return;}
    request_list(directory,page);
}
bool sd_manager_screen_is_active(){return screen&&lv_screen_active()==screen;}
bool sd_manager_screen_back(){
    if(!sd_manager_screen_is_active())return false;
    if(editor){editor_close();mode=editor_parent;render();return true;}
    if(waiting){
        if(mode!=Mode::Dashboard){mode=Mode::Dashboard;render();return true;}
        tools_screen_show();return true;
    }
    switch(mode){
        case Mode::Dashboard:tools_screen_show();break;
        case Mode::Browse:
            if(directory!="/")request_list(parent(directory),0);
            else{clear_listing();navigate(Mode::Dashboard);}
            break;
        case Mode::ConfirmDelete:mode=Mode::Entry;render();break;
        case Mode::ConfirmFormat:case Mode::Health:navigate(Mode::Maintenance);break;
        case Mode::Maintenance:navigate(Mode::Dashboard);break;
        default:navigate(Mode::Browse);break;
    }
    return true;
}
void sd_manager_screen_stop(){
    usb_sd_stop();
    if(sd_manager_screen_is_active()||usb_sd_screen_is_active()){
        editor_close();clear_listing();mode=Mode::Dashboard;tools_screen_show();
    }
}
