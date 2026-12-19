#include "screen_owner.h"
#include "shortcut_registry.h"
#include "tools_screen.h"
#include "spi_bus_manager.h"
#include "nfc_screen.h"
#include "nfc_write_screen.h"
#include "nfc_reader_manager.h"
#include "radio_control_ui.h"
#include "power_manager.h"
#include "pin_lock_screen.h"
#include "nfc_memory_screen.h"
#include "nfc_profiles.h"
#include "nfc_saved_screen.h"
#include "memory_manager.h"
#include "storage_manager.h"
#include "vault_manager.h"
#include <new>
#include "mifare_screen.h"
#include "tool_policy.h"
void tools_screen_show();
#include <LilyGoLib.h>

static lv_obj_t *nfc_screen;
static lv_obj_t *toggle_sw,*reader_title;
static lv_obj_t *status_label;
static lv_obj_t *read_btn;
static lv_obj_t *read_btn_label;
static lv_obj_t *write_btn;
static lv_obj_t *write_btn_label;
static lv_obj_t *data_panel;
static lv_obj_t *data_label;

static bool nfc_powered = false;
static bool from_tools = false;
static bool child_from_reader=false;
static NfcRequest read_request = 0;
static lv_obj_t *info_btn, *memory_btn;
static lv_obj_t *save_result_btn,*write_result_btn;
static NfcProfile* draft=nullptr;
static uint32_t draft_epoch=0,draft_media=0;
static bool draft_valid(){return draft&&draft_epoch==vault::session_epoch()&&draft_media==storage_stats().media_generation&&
    !power_screen_off()&&!power_screen_locked()&&!pin_lock_active()&&tool_policy_enabled("tool:nfc/reader");}
static void clear_draft(){
    if(draft){encryption::clear(draft,sizeof(*draft));tw_memory::release(MemoryOwner::NFC,draft,sizeof(*draft));draft=nullptr;}
    if(save_result_btn)lv_obj_add_flag(save_result_btn,LV_OBJ_FLAG_HIDDEN);
    if(write_result_btn)lv_obj_add_flag(write_result_btn,LV_OBJ_FLAG_HIDDEN);
}
static void clear_view(){clear_draft();if(data_label&&*lv_label_get_text(data_label))lv_label_set_text(data_label,"");}
static void cancel_read() {
    if (read_request) {
        nfc_reader_cancel(read_request);
        NfcReadResult discarded;
        nfc_reader_take(read_request, discarded);
        read_request=0;
    }
}
static void set_read_btn_scanning(bool scanning)
{
    if (scanning) {
        lv_obj_set_style_bg_color(read_btn, lv_color_make(0xCC, 0x22, 0x22), LV_PART_MAIN | LV_STATE_DEFAULT);
        lv_obj_set_style_text_color(read_btn_label, lv_color_white(), LV_PART_MAIN);
        lv_label_set_text(read_btn_label, "Stop");
    } else {
        lv_color_t bg  = lv_color_make(0x00, 0x88, 0x44);
        lv_color_t txt = lv_color_white();
        lv_obj_set_style_bg_color(read_btn, bg, LV_PART_MAIN | LV_STATE_DEFAULT);
        lv_obj_set_style_text_color(read_btn_label, txt, LV_PART_MAIN);
        lv_label_set_text(read_btn_label, "Read");
    }
}

static void update_ui()
{
    nfc_powered=nfc_reader_powered();
    radio_mode_refresh(toggle_sw,RadioKind::Nfc);
    lv_label_set_text(status_label,radio_control_status(RadioKind::Nfc));

    lv_color_t bg  = lv_color_make(0x00, 0x88, 0x44);
    lv_color_t txt = lv_color_white();

    lv_obj_set_style_bg_color(write_btn, bg,  LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_text_color(write_btn_label, txt, LV_PART_MAIN);

    // Read button always reflects the live scan state so it stays correct
    // when re-entering the screen mid-scan
    set_read_btn_scanning(read_request != 0);
}

static void start_read(NfcReadMode mode) {
    if(!tool_policy_enabled("tool:nfc/reader"))return;
    if (read_request) {cancel_read(); update_ui(); return;}
    clear_view();read_request=nfc_reader_foreground(mode);
    lv_label_set_text(data_label,read_request?"Scanning...\nHold tag near watch":"NFC unavailable or busy");
    update_ui();
}
static void on_read_btn(lv_event_t *) {start_read(NfcReadMode::Ndef);}
static void on_write_btn(lv_event_t *) {cancel_read(); child_from_reader=true;nfc_write_screen_show();}
static void handoff(bool save){
    if(!draft_valid()){clear_view();return;}
    // The Reader unload callback owns and wipes the draft during navigation.
    NfcProfile p=*draft;
    child_from_reader=true;
    bool ok=save?nfc_saved_screen_prefill(p):nfc_write_screen_prefill(p,true);
    encryption::clear(&p,sizeof(p));
    if(!ok){child_from_reader=false;lv_label_set_text(data_label,"Destination tool unavailable");clear_draft();}
}
static lv_obj_t *make_btn(lv_obj_t *parent, const char *text, int x_ofs, int y_ofs,
                           lv_obj_t **out_label)
{
    lv_obj_t *btn = lv_obj_create(parent);
    lv_obj_set_size(btn, 160, 48);
    lv_obj_set_style_radius(btn, 8, LV_PART_MAIN);
    lv_obj_set_style_bg_color(btn, lv_color_make(0x00, 0x33, 0x00), LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(btn, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(btn, 0, LV_PART_MAIN);
    lv_obj_clear_flag(btn, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_align(btn, LV_ALIGN_TOP_MID, x_ofs, y_ofs);

    lv_obj_t *lbl = lv_label_create(btn);
    lv_obj_set_style_text_font(lbl, &lv_font_montserrat_16, LV_PART_MAIN);
    lv_obj_set_style_text_color(lbl, lv_color_white(), LV_PART_MAIN);
    lv_label_set_text(lbl, text);
    lv_obj_center(lbl);

    *out_label = lbl;
    return btn;
}

void nfc_screen_create()
{
    nfc_screen = owned_screen_create("NFC","nfc");
    extern void layout_radio_gesture(lv_event_t*);
    lv_obj_add_event_cb(nfc_screen,[](lv_event_t* e){if(!from_tools) layout_radio_gesture(e);},LV_EVENT_GESTURE,nullptr);
    lv_obj_set_style_bg_color(nfc_screen, lv_color_black(), LV_PART_MAIN);
    lv_obj_set_style_border_width(nfc_screen, 0, LV_PART_MAIN);

    // Title
    lv_obj_t *title = reader_title = lv_label_create(nfc_screen);
    lv_obj_set_style_text_color(title, lv_color_make(0x00, 0xFF, 0x00), LV_PART_MAIN);
    lv_obj_set_style_text_font(title, &lv_font_montserrat_36, LV_PART_MAIN);
    lv_label_set_text(title, "NFC");
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 20);

    toggle_sw=radio_mode_selector(nfc_screen,RadioKind::Nfc);
    lv_obj_set_size(toggle_sw,132,46);
    lv_obj_align(toggle_sw,LV_ALIGN_TOP_MID,-90,72);

    status_label=lv_label_create(nfc_screen);
    lv_obj_set_style_text_color(status_label,lv_color_make(0x00,0xAA,0x00),0);
    lv_obj_set_style_text_font(status_label,&lv_font_montserrat_14,0);
    lv_obj_set_width(status_label,190);
    lv_obj_set_style_text_align(status_label,LV_TEXT_ALIGN_CENTER,0);
    lv_obj_align(status_label,LV_ALIGN_TOP_MID,70,80);
    lv_obj_add_event_cb(toggle_sw,[](lv_event_t*){update_ui();},LV_EVENT_VALUE_CHANGED,nullptr);

    // Read / Write buttons — gray until NFC is on
    read_btn  = make_btn(nfc_screen, "Read",  -90, 132, &read_btn_label);
    write_btn = make_btn(nfc_screen, "Write", +90, 132, &write_btn_label);
    lv_obj_add_event_cb(read_btn,  on_read_btn,  LV_EVENT_CLICKED, NULL);
    lv_obj_add_event_cb(write_btn, on_write_btn, LV_EVENT_CLICKED, NULL);

    lv_obj_t* ignored;
    info_btn=make_btn(nfc_screen,"Card Info",-90,188,&ignored);
    memory_btn=make_btn(nfc_screen,"Memory",90,188,&ignored);
    lv_obj_add_event_cb(info_btn,[](lv_event_t*){start_read(NfcReadMode::CardInfo);},LV_EVENT_CLICKED,nullptr);
    lv_obj_add_event_cb(memory_btn,[](lv_event_t*){cancel_read();child_from_reader=true;nfc_memory_screen_show();},LV_EVENT_CLICKED,nullptr);
    lv_obj_add_event_cb(nfc_screen,[](lv_event_t*){cancel_read();clear_view();},LV_EVENT_SCREEN_UNLOAD_START,nullptr);
    // Scrollable data result panel
    data_panel = lv_obj_create(nfc_screen);
    lv_obj_set_size(data_panel, 350, 146);
    lv_obj_align(data_panel, LV_ALIGN_TOP_MID, 0, 244);
    lv_obj_set_style_bg_color(data_panel, lv_color_black(), LV_PART_MAIN);
    lv_obj_set_style_border_color(data_panel, lv_color_make(0x00, 0x33, 0x00), LV_PART_MAIN);
    lv_obj_set_style_border_width(data_panel, 1, LV_PART_MAIN);
    lv_obj_set_style_radius(data_panel, 6, LV_PART_MAIN);
    lv_obj_set_style_pad_all(data_panel, 8, LV_PART_MAIN);
    lv_obj_set_scroll_dir(data_panel, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(data_panel, LV_SCROLLBAR_MODE_AUTO);

    data_label = lv_label_create(data_panel);
    lv_obj_set_width(data_label, lv_pct(100));
    lv_obj_set_style_text_color(data_label, lv_color_make(0x00, 0xCC, 0x00), LV_PART_MAIN);
    lv_obj_set_style_text_font(data_label, &lv_font_montserrat_14, LV_PART_MAIN);
    lv_label_set_long_mode(data_label, LV_LABEL_LONG_WRAP);
    lv_label_set_text(data_label, "");
    save_result_btn=make_btn(nfc_screen,"Save tag",-90,396,&ignored);
    write_result_btn=make_btn(nfc_screen,"Write content",90,396,&ignored);
    lv_obj_add_event_cb(save_result_btn,[](lv_event_t*){handoff(true);},LV_EVENT_CLICKED,nullptr);
    lv_obj_add_event_cb(write_result_btn,[](lv_event_t*){handoff(false);},LV_EVENT_CLICKED,nullptr);
    clear_draft();

    // Navigation hint
    lv_obj_t *hint = lv_label_create(nfc_screen);
    lv_obj_set_style_text_color(hint, lv_color_make(0x00, 0x44, 0x00), LV_PART_MAIN);
    lv_obj_set_style_text_font(hint, &lv_font_montserrat_14, LV_PART_MAIN);
    lv_obj_set_style_text_align(hint, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
    lv_label_set_text(hint, "Boot button to return");
    lv_obj_align(hint, LV_ALIGN_BOTTOM_MID, 0, -26);

    update_ui();
}

static void show_current() {
    lv_label_set_text(reader_title,from_tools?"NFC Reader":"NFC");
    nfc_powered=nfc_reader_powered();
    bool enabled=tool_policy_enabled("tool:nfc/reader");
    lv_obj_t* actions[]={read_btn,write_btn,info_btn,memory_btn};
    for(auto* action:actions)if(action){
        if(enabled)lv_obj_clear_flag(action,LV_OBJ_FLAG_HIDDEN);else lv_obj_add_flag(action,LV_OBJ_FLAG_HIDDEN);
    }
    if(!tool_policy_enabled("tool:nfc/writer"))lv_obj_add_flag(write_btn,LV_OBJ_FLAG_HIDDEN);
    if(!tool_policy_enabled("tool:nfc/memory"))lv_obj_add_flag(memory_btn,LV_OBJ_FLAG_HIDDEN);
    update_ui(); lv_scr_load(nfc_screen);
}
void nfc_screen_show(){from_tools=false;child_from_reader=false;show_current();}
void nfc_tools_show(){if(tool_policy_enabled("tool:nfc/reader")){from_tools=true;child_from_reader=false;show_current();}}
void nfc_tools_return(){
    if(child_from_reader){child_from_reader=false;if(tool_policy_enabled("tool:nfc/reader")){show_current();return;}}
    if(!tool_folder_return("NFC"))tools_screen_show();
}
void nfc_tools_stop(){cancel_read();clear_view();if(read_btn)update_ui();}
void nfc_screen_clear_result(){clear_view();}
bool nfc_tools_back(){if(!from_tools||!nfc_screen_is_active())return false;cancel_read();if(!tool_folder_return("NFC"))tools_screen_show();return true;}
bool nfc_screen_is_active(){return lv_screen_active()==nfc_screen;}
bool nfc_screen_worker_ready() { return read_request || nfc_screen_is_active() || nfc_reader_tick_ready(); }
void nfc_screen_worker() {
    nfc_reader_tick(); // independent of current screen, including automation reads
    if(!nfc_screen_is_active()){cancel_read();return;}
    if(power_screen_off()||power_screen_locked()||pin_lock_active()||(draft&&!draft_valid()))clear_view();
    if(read_request && nfc_reader_paused() && !power_screen_off() && !power_screen_locked() && !pin_lock_active())
        nfc_reader_resume(read_request);
    bool power=nfc_reader_powered();
    if(power!=nfc_powered||lv_dropdown_get_selected(toggle_sw)!=static_cast<unsigned>(radio_mode(RadioKind::Nfc)))update_ui();
    if(!read_request||nfc_reader_status(read_request)==NfcReadStatus::Pending)return;
    NfcReadResult r;
    bool ok=nfc_reader_take(read_request,r);read_request=0;
    char buf[650]={};size_t n=0;
    if(ok&&r.uid_length){
        n=snprintf(buf,sizeof(buf),"%s | %s\nUID:",nfc_technology_name(r.technology),nfc_card_family(r));
        for(unsigned i=0;i<r.uid_length;i++)n+=snprintf(buf+n,sizeof(buf)-n," %02X",r.uid[i]);
        n+=snprintf(buf+n,sizeof(buf)-n,"\n");
        if(r.nfca)n+=snprintf(buf+n,sizeof(buf)-n,"SAK %02X ATQA %02X %02X\n",r.sak,r.atqa[0],r.atqa[1]);
        if(r.record_count)n+=snprintf(buf+n,sizeof(buf)-n,"Records: %u\n",unsigned(r.record_count));
        snprintf(buf+n,sizeof(buf)-n,"%s",r.text[0]?r.text:r.status==NfcReadStatus::Error?"NDEF read error":r.status==NfcReadStatus::Unsupported?"Unsupported content":"");
    }else snprintf(buf,sizeof(buf),"%s",ok&&r.status==NfcReadStatus::Timeout?"No tag (timeout)":"Read cancelled or failed");
    if(power_screen_off()||power_screen_locked()||pin_lock_active()){clear_view();update_ui();return;}
    clear_draft();
    NfcProfile p;strcpy(p.name,"Read tag");
    if(ok&&nfc_profile_from_read(r,p)){
        if(auto* mem=tw_memory::allocate(MemoryOwner::NFC,sizeof(p))){
            draft=new(mem) NfcProfile(p);draft_epoch=vault::session_epoch();draft_media=storage_stats().media_generation;
            if(tool_policy_enabled("tool:nfc/saved"))lv_obj_clear_flag(save_result_btn,LV_OBJ_FLAG_HIDDEN);
            if(tool_policy_enabled("tool:nfc/writer"))lv_obj_clear_flag(write_result_btn,LV_OBJ_FLAG_HIDDEN);
        }
    }
    encryption::clear(&p,sizeof(p));
    lv_label_set_text(data_label,buf);lv_obj_scroll_to_y(data_panel,0,LV_ANIM_OFF);update_ui();
}
void nfc_screen_set_powered(bool on) {
    if(!on)nfc_reader_stop_all();else nfc_reader_set_powered(true);
    if(toggle_sw)update_ui();
}

void nfc_tools_prepare(){from_tools=true;child_from_reader=false;}
