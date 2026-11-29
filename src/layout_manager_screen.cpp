#include "layout_manager_screen.h"
#include "layout_config.h"
#include "layout_remote.h"
#include "settings_screen.h"
#include "tools_screen.h"
#include "keyboard_manager.h"
#include <cstring>

void main_loop_request_lvgl_priority(int cycles);
namespace {
lv_obj_t* screen=nullptr;
lv_obj_t* layout_section=nullptr;
bool from_settings=false;
lv_obj_t* layout_message=nullptr;
lv_obj_t* layout_init_button=nullptr;
lv_obj_t* url_editor=nullptr;
lv_obj_t* url_field=nullptr;
lv_obj_t* url_keyboard=nullptr;
lv_obj_t* url_error=nullptr;
lv_obj_t* url_indicator=nullptr;
lv_obj_t* layout_buttons[8]{};
unsigned layout_button_count=0;
enum class LayoutAction { Import, Export, ExportDefault, Restore, Initialize, EditUrl, Download, DownloadApply };
LayoutAction confirm_action=LayoutAction::Import;
bool confirm_pending=false;
uint32_t confirm_at=0;
void layout_refresh_status(const char* detail=nullptr){
    const auto state=layout_status();
    const char* source=state.source==LayoutSource::Internal?"Internal custom":
        state.source==LayoutSource::Backup?"Internal backup":"Firmware default";
    lv_label_set_text_fmt(layout_message,"%s%s%s%s",source,
        state.flash_ready?"":" | Storage unavailable",
        detail?"\n":"",detail?detail:"");
    if(state.flash_ready)lv_obj_add_flag(layout_init_button,LV_OBJ_FLAG_HIDDEN);
    else lv_obj_clear_flag(layout_init_button,LV_OBJ_FLAG_HIDDEN);
    for(unsigned i=0;i<layout_button_count;i++){
        if(layout_remote_busy())lv_obj_add_state(layout_buttons[i],LV_STATE_DISABLED);
        else lv_obj_clear_state(layout_buttons[i],LV_STATE_DISABLED);
    }
    lv_label_set_text(url_indicator,*layout_remote_url()?
        (strncmp(layout_remote_url(),"https://",8)==0?"HTTPS source saved":"HTTP source saved (unencrypted)"):"No source URL saved");
}
void layout_action_cb(lv_event_t* e){
    const auto action=static_cast<LayoutAction>(reinterpret_cast<uintptr_t>(lv_event_get_user_data(e)));
    if(layout_remote_busy())return;
    if(action==LayoutAction::EditUrl){
        confirm_pending=false;
        lv_textarea_set_text(url_field,layout_remote_url());
        lv_label_set_text(url_error,"HTTPS recommended. HTTP is unencrypted.");
        lv_obj_clear_flag(url_editor,LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(url_editor);
        watch_keyboard_show(url_keyboard,url_field);
        return;
    }
    if(action==LayoutAction::Download||action==LayoutAction::DownloadApply){
        confirm_pending=false;
        layout_remote_start(action==LayoutAction::DownloadApply);
        layout_refresh_status(layout_remote_message());
        return;
    }
    if(action==LayoutAction::Restore||action==LayoutAction::Initialize){
        const uint32_t now=lv_tick_get();
        if(!confirm_pending||confirm_action!=action||uint32_t(now-confirm_at)>15000){
            confirm_pending=true;confirm_action=action;confirm_at=now;
            layout_refresh_status(action==LayoutAction::Restore?
                "Tap Restore again to remove custom layout.":"Tap Initialize again to format internal FAT. All internal FAT files may be erased.");
            return;
        }
    }
    confirm_pending=false;
    LayoutResult result=LayoutResult::WriteFailed;
    const char* success=nullptr;
    switch(action){
        case LayoutAction::Import:result=layout_import_sd();success="Imported and applied";break;
        case LayoutAction::Export:result=layout_export_sd(false);success="Exported /Settings/layout.txt";break;
        case LayoutAction::ExportDefault:result=layout_export_sd(true);success="Exported layout_default.txt";break;
        case LayoutAction::Restore:result=layout_restore_defaults();success="Default restored and applied";break;
        case LayoutAction::Initialize:
            result=layout_initialize_flash()?LayoutResult::Ok:LayoutResult::FlashUnavailable;
            success="Internal storage ready";break;
        default:return;
    }
    layout_refresh_status(result==LayoutResult::Ok?success:layout_result_message(result));
}
lv_obj_t* layout_button(const char* name,int y,LayoutAction action){
    auto* button=lv_button_create(layout_section);
    lv_obj_set_size(button,330,42);
    lv_obj_align(button,LV_ALIGN_TOP_MID,0,y);
    lv_obj_set_style_radius(button,8,0);
    lv_obj_set_style_bg_color(button,lv_color_hex(0x174035),0);
    auto* label=lv_label_create(button);lv_label_set_text(label,name);
    lv_obj_set_style_text_font(label,&lv_font_montserrat_16,0);
    lv_obj_center(label);
    lv_obj_add_event_cb(button,layout_action_cb,LV_EVENT_CLICKED,
        reinterpret_cast<void*>(static_cast<uintptr_t>(action)));
    layout_buttons[layout_button_count++]=button;
    return button;
}
void url_save_cb(lv_event_t*){
    const char* text=lv_textarea_get_text(url_field);
    if(*text&&!layout_remote_valid_url(text)){
        lv_label_set_text(url_error,"Enter a valid HTTP or HTTPS URL.");return;
    }
    if(!layout_remote_set_url(text)){
        lv_label_set_text(url_error,"Unable to save URL.");return;
    }
    watch_keyboard_hide(url_keyboard);
    lv_obj_add_flag(url_editor,LV_OBJ_FLAG_HIDDEN);
    layout_refresh_status("Source URL saved");
}
void url_cancel_cb(lv_event_t*){
    watch_keyboard_hide(url_keyboard);
    lv_obj_add_flag(url_editor,LV_OBJ_FLAG_HIDDEN);
}
void create_url_editor(){
    // Modal belongs to this tool, never the global top layer.
    url_editor=lv_obj_create(screen);
    lv_obj_set_size(url_editor,410,502);
    lv_obj_add_flag(url_editor,LV_OBJ_FLAG_FLOATING);
    lv_obj_clear_flag(url_editor,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_align(url_editor,LV_ALIGN_TOP_MID,0,0);
    lv_obj_set_style_bg_color(url_editor,lv_color_hex(0x101a18),0);
    lv_obj_set_style_pad_all(url_editor,6,0);
    auto* title=lv_label_create(url_editor);lv_label_set_text(title,"Layout Source URL");
    lv_obj_set_style_text_font(title,&lv_font_montserrat_20,0);
    lv_obj_align(title,LV_ALIGN_TOP_MID,0,8);
    url_field=lv_textarea_create(url_editor);
    lv_obj_set_size(url_field,380,80);
    lv_obj_align(url_field,LV_ALIGN_TOP_MID,0,42);
    lv_textarea_set_max_length(url_field,LAYOUT_URL_MAX);
    lv_textarea_set_placeholder_text(url_field,"https://server/layout.txt");
    url_error=lv_label_create(url_editor);
    lv_obj_set_width(url_error,380);
    lv_label_set_long_mode(url_error,LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_font(url_error,&lv_font_montserrat_14,0);
    lv_obj_align(url_error,LV_ALIGN_TOP_MID,0,130);
    for(int i=0;i<2;i++){
        auto* btn=lv_button_create(url_editor);lv_obj_set_size(btn,170,40);
        lv_obj_align(btn,LV_ALIGN_TOP_MID,i?95:-95,175);
        auto* label=lv_label_create(btn);lv_label_set_text(label,i?"Cancel":"Save URL");lv_obj_center(label);
        lv_obj_add_event_cb(btn,i?url_cancel_cb:url_save_cb,LV_EVENT_CLICKED,nullptr);
    }
    url_keyboard=watch_keyboard_create(url_editor);
    lv_obj_add_event_cb(url_keyboard,url_save_cb,LV_EVENT_READY,nullptr);
    lv_obj_add_event_cb(url_keyboard,url_cancel_cb,LV_EVENT_CANCEL,nullptr);
    lv_obj_add_flag(url_editor,LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_event_cb(screen,[](lv_event_t*){url_cancel_cb(nullptr);confirm_pending=false;},LV_EVENT_SCREEN_UNLOADED,nullptr);
}
void show(bool settings){
    if(!screen)layout_manager_screen_create();
    from_settings=settings;
    confirm_pending=false;
    layout_refresh_status(layout_remote_result()==LayoutRemoteResult::Idle?nullptr:layout_remote_message());
    lv_obj_scroll_to_y(layout_section,0,LV_ANIM_OFF);
    main_loop_request_lvgl_priority(12);
    lv_screen_load(screen);
}
}
void layout_manager_screen_create(){
    if(screen)return;
    screen=lv_obj_create(nullptr);
    lv_obj_set_style_bg_color(screen,lv_color_black(),0);
    lv_obj_clear_flag(screen,LV_OBJ_FLAG_SCROLLABLE);
    auto* title=lv_label_create(screen);
    lv_label_set_text(title,"LAYOUT MANAGER");
    lv_obj_set_style_text_font(title,&lv_font_montserrat_20,0);
    lv_obj_set_style_text_color(title,lv_color_hex(0x00cc88),0);
    lv_obj_align(title,LV_ALIGN_TOP_MID,0,24);
    layout_message=lv_label_create(screen);
    lv_obj_set_width(layout_message,345);
    lv_obj_set_style_text_font(layout_message,&lv_font_montserrat_14,0);
    lv_obj_set_style_text_color(layout_message,lv_color_white(),0);
    lv_obj_set_style_text_align(layout_message,LV_TEXT_ALIGN_CENTER,0);
    lv_label_set_long_mode(layout_message,LV_LABEL_LONG_WRAP);
    lv_obj_align(layout_message,LV_ALIGN_TOP_MID,0,56);
    // Fixed status area (including confirmation text) and Back button;
    // scroll only the actions, so they remain usable on the watch display.
    layout_section=lv_obj_create(screen);
    lv_obj_set_size(layout_section,360,300);
    lv_obj_align(layout_section,LV_ALIGN_TOP_MID,0,128);
    lv_obj_set_style_bg_color(layout_section,lv_color_hex(0x101a18),0);
    lv_obj_set_style_border_color(layout_section,lv_color_hex(0x225548),0);
    lv_obj_set_style_pad_all(layout_section,6,0);
    lv_obj_add_flag(layout_section,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(layout_section,LV_DIR_VER);
    lv_obj_set_scrollbar_mode(layout_section,LV_SCROLLBAR_MODE_AUTO);
    layout_button("Import layout from SD",0,LayoutAction::Import);
    layout_button("Export current layout to SD",50,LayoutAction::Export);
    layout_button("Export default layout to SD",100,LayoutAction::ExportDefault);
    layout_button("Restore default layout",150,LayoutAction::Restore);
    layout_button("Layout Source URL",200,LayoutAction::EditUrl);
    url_indicator=lv_label_create(layout_section);
    lv_obj_set_style_text_font(url_indicator,&lv_font_montserrat_14,0);
    lv_obj_align(url_indicator,LV_ALIGN_TOP_MID,0,246);
    layout_button("Download layout to SD",270,LayoutAction::Download);
    layout_button("Download & Apply Layout",320,LayoutAction::DownloadApply);
    layout_init_button=layout_button("Initialize internal storage",370,LayoutAction::Initialize);
    auto* back=lv_button_create(screen);
    lv_obj_set_size(back,142,42);lv_obj_align(back,LV_ALIGN_BOTTOM_MID,0,-24);
    auto* text=lv_label_create(back);lv_label_set_text(text,"Back");lv_obj_center(text);
    lv_obj_add_event_cb(back,[](lv_event_t*){layout_manager_screen_back();},LV_EVENT_CLICKED,nullptr);
    lv_obj_add_event_cb(screen,[](lv_event_t* e){
        auto* input=lv_event_get_indev(e);
        if(input&&lv_indev_get_gesture_dir(input)==LV_DIR_RIGHT)layout_manager_screen_back();
    },LV_EVENT_GESTURE,nullptr);
    layout_refresh_status();
    create_url_editor();
}
void layout_manager_screen_show(){show(false);}
void layout_manager_screen_show_from_settings(){show(true);}
bool layout_manager_screen_is_active(){return screen&&lv_screen_active()==screen;}
bool layout_manager_screen_back(){
    if(!layout_manager_screen_is_active())return false;
    if(!lv_obj_has_flag(url_editor,LV_OBJ_FLAG_HIDDEN)){url_cancel_cb(nullptr);return true;}
    confirm_pending=false;
    if(from_settings)settings_screen_show();else tools_screen_show();
    return true;
}
void layout_manager_screen_tick(){
#ifdef TWATCH_SIMULATOR
    layout_remote_sim_pump();
#endif
    if(layout_remote_poll()&&screen)layout_refresh_status(layout_remote_message());
}
