#include "screen_owner.h"
#include "nfc_reader_manager.h"
#include "nfc_polling.h"
#include "nfc_ndef.h"
#include "nfc_profiles.h"
#include "nfc_saved_screen.h"
#include "vault_manager.h"
#include "storage_manager.h"
#include "memory_manager.h"
#include "power_manager.h"
#include "pin_lock_screen.h"
#include <new>
#include <stdio.h>
#include <initializer_list>
#include "radio_manager.h"
#include "radio_control.h"
#include "tool_policy.h"
#include "keyboard_manager.h"
#include "spi_bus_manager.h"
#include "i2c_bus_manager.h"
#include "nfc_write_screen.h"
#include <LilyGoLib.h>
#include <string.h>

// Defined in nfc_screen.cpp
void nfc_screen_show();

static lv_obj_t *wr_screen;
enum class DraftSource : uint8_t { None, Saved, Reader };
static DraftSource source=DraftSource::None;
static uint32_t saved_epoch=0,saved_media=0;
static lv_obj_t *type_dd;
static lv_obj_t *prefix_dd;     // URL only
static lv_obj_t *lang_ta;       // Text only
static lv_obj_t *value_ta;
static lv_obj_t *write_btn;
static lv_obj_t *write_btn_label;
static lv_obj_t *status_label;
static lv_obj_t *keyboard;
static lv_obj_t *format_btn,*format_label,*field_label;

enum WrState { WR_IDLE, WR_DISCOVERING, WR_CONFIRM, WR_RESELECT, WR_FORMAT_CHECK };
static WrState  s_wr_state    = WR_IDLE;
static bool     s_card_ready  = false;
static bool     hidden_cancel = false;
static uint32_t write_started;
static constexpr uint32_t write_window_ms=NFC_WRITE_MS;
static bool stale_saved();
static bool write_expired(){return uint32_t(millis()-write_started)>=write_window_ms ||
    (nfc_reader_owner()==NfcOwner::Writer&&!nfc_manager_remaining_ms(NfcOwner::Writer,millis()));}

// Only allocated during an explicit operation. Both buffers are PSRAM-only.
struct WriteSession {
    uint8_t encoded[nfc_ndef::MaxMessage], scratch[nfc_ndef::MaxMessage];
    size_t length;
    uint32_t previous_length, area;
    unsigned checked;
    int technology, previous_state;
    uint8_t uid[10], uid_length;
    bool format, confirmed;
    uint8_t* previous;
};
static WriteSession* session=nullptr;
static_assert(sizeof(WriteSession)<=1200,"Writer transient memory budget");
static constexpr uint8_t URI_PREFIX[]={4,3,2,1,0};

static void set_status(const char *text, lv_color_t color)
{
    lv_label_set_text(status_label, text);
    lv_obj_set_style_text_color(status_label, color, LV_PART_MAIN);
}

static void on_rfal_notify(rfalNfcState st)
{
    if (st == RFAL_NFC_STATE_ACTIVATED)
        s_card_ready = true;
}

static bool start_discovery()
{
    return nfc_begin_poll(NfcOwner::Writer,!session->format,on_rfal_notify);
}

// Reflect the selected record type: URL shows the prefix dropdown,
// Text shows the language-code field.
static void update_type_fields()
{
    int sel = lv_dropdown_get_selected(type_dd);
    lv_label_set_text(field_label,sel==0?"Language":sel==1?"Prefix":"");
    static const char* hints[]={"Text","example.com","Phone number","Email address","Number or URI query","Latitude,longitude"};
    if(sel>=0&&sel<6)lv_textarea_set_placeholder_text(value_ta,hints[sel]);
    if (sel == 1) {                         // URL
        lv_obj_clear_flag(prefix_dd, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(lang_ta, LV_OBJ_FLAG_HIDDEN);
    } else if (sel != 0) {                  // Phone — no prefix dropdown, no lang field
        lv_obj_add_flag(prefix_dd, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(lang_ta, LV_OBJ_FLAG_HIDDEN);
    } else {                                // Text
        lv_obj_add_flag(prefix_dd, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(lang_ta, LV_OBJ_FLAG_HIDDEN);
    }
}

static void on_type_changed(lv_event_t *e)
{
    update_type_fields();
    // If value_ta is already focused, switch the keyboard mode to match the new type
    if (!lv_obj_has_flag(keyboard, LV_OBJ_FLAG_HIDDEN) &&
        lv_keyboard_get_textarea(keyboard) == value_ta) {
        bool phone = (lv_dropdown_get_selected(type_dd) == 2);
        lv_keyboard_set_mode(keyboard, phone ? LV_KEYBOARD_MODE_NUMBER : LV_KEYBOARD_MODE_TEXT_LOWER);
    }
}

static void show_keyboard(lv_obj_t *ta)
{
    bool phone_value = (ta == value_ta) && (lv_dropdown_get_selected(type_dd) == 2);
    lv_keyboard_set_mode(keyboard, phone_value ? LV_KEYBOARD_MODE_NUMBER : LV_KEYBOARD_MODE_TEXT_LOWER);
    watch_keyboard_show(keyboard, ta);
}

static void hide_keyboard()
{
    watch_keyboard_hide(keyboard);
}

static void on_ta_event(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    lv_obj_t *ta = (lv_obj_t *)lv_event_get_target(e);
    if (code == LV_EVENT_FOCUSED)        show_keyboard(ta);
    else if (code == LV_EVENT_DEFOCUSED) hide_keyboard();
}

static void on_kb_event(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_READY || code == LV_EVENT_CANCEL) {
        lv_obj_t *ta = lv_keyboard_get_textarea(keyboard);
        if (ta) lv_obj_clear_state(ta, LV_STATE_FOCUSED);
        hide_keyboard();
    }
}

static void stop_writing(NfcReadStatus outcome=NfcReadStatus::Cancelled)
{
    if(s_wr_state!=WR_IDLE&&(!spi_bus_ui_ready(SpiClient::Nfc)||!i2c_bus_ready(0x34))){
        // LVGL callbacks may cancel while SD/LoRa or the PMU bus is busy.
        // Retain the session/lease until the worker can tear down safely.
        hidden_cancel=true;
        return;
    }
    hidden_cancel=false;
    if(s_wr_state!=WR_IDLE){
        nfc_note_operation(session&&session->format?NfcOperation::Format:NfcOperation::Write,outcome,millis()-write_started);
        s_wr_state=WR_IDLE;
        s_card_ready=false;
        for(auto* field:{type_dd,prefix_dd,lang_ta,value_ta})lv_obj_remove_state(field,LV_STATE_DISABLED);
        nfc_reader_release(NfcOwner::Writer);
        lv_label_set_text(write_btn_label,"Write");
        lv_label_set_text(format_label,"Format");
        lv_obj_clear_flag(format_btn,LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_style_bg_color(write_btn,lv_color_make(0,0xCC,0x66),LV_PART_MAIN);
    }
    if(session){
        if(session->previous){
            memset(session->previous,0,session->previous_length);
            tw_memory::release(MemoryOwner::NFC,session->previous,session->previous_length);
        }
        memset(session,0,sizeof(*session));
        tw_memory::release(MemoryOwner::NFC,session,sizeof(*session));
        session=nullptr;
    }
}
static void done(const char* message,bool success=false,NfcReadStatus failure=NfcReadStatus::Error){
    stop_writing(success?NfcReadStatus::Ok:failure);
    set_status(message,success?lv_color_make(0,0xCC,0x66):lv_color_make(0xCC,0x44,0x44));
}
static bool encode_fields(){
    const unsigned type=lv_dropdown_get_selected(type_dd);
    const char* value=lv_textarea_get_text(value_ta);
    const size_t len=strlen(value);
    const char* lang=lv_textarea_get_text(lang_ta);
    if(!*lang)lang="en";
    size_t n=0;
    auto* p=session->scratch;
    uint8_t kind=type==0?'T':'U';
    if(type==0){
        const size_t l=strlen(lang);
        if(l>5)return false;
        for(size_t i=0;i<l;++i)if(!((lang[i]>='a'&&lang[i]<='z')||(lang[i]>='A'&&lang[i]<='Z')||lang[i]=='-'))return false;
        p[n++]=uint8_t(l);memcpy(p+n,lang,l);n+=l;
    }else{
        const unsigned idx=lv_dropdown_get_selected(prefix_dd);
        if(type==1&&idx>=sizeof(URI_PREFIX))return false;
        p[n++]=type==1?URI_PREFIX[idx]:type==2?5:type==3?6:0;
        const char* literal=type==4?"sms:":type==5?"geo:":"";
        const size_t l=strlen(literal);memcpy(p+n,literal,l);n+=l;
    }
    if(!len||len>sizeof(session->scratch)-n)return false;
    memcpy(p+n,value,len);n+=len;
    const bool ok=nfc_ndef::append(session->encoded,sizeof(session->encoded),session->length,
        {1,{&kind,1},{},{p,n}},true,true);
    memset(p,0,sizeof(session->scratch));
    return ok;
}
static bool allowed(){
    return !hidden_cancel&&!write_expired()&&!radio_control_nfc_saving()&&!power_screen_off()&&!power_screen_locked()&&!pin_lock_active()&&
        nfc_write_screen_is_active()&&radio_mode_allows(RadioKind::Nfc)&&
        nfc_reader_owner()==NfcOwner::Writer&&tool_policy_enabled("tool:nfc/reader")&&tool_policy_enabled("tool:nfc/writer");
}
static void confirm(const char* message){
    // Turn the RF field off while the user decides; retain the exclusive lease.
    if(NFCReader.rfalNfcDeactivate(false)!=ST_ERR_NONE){done("Could not pause discovery");return;}
    s_wr_state=WR_CONFIRM;
    lv_label_set_text(write_btn_label,session->format?"Initialize":"Replace");
    lv_label_set_text(format_label,"Cancel");
    lv_obj_clear_flag(format_btn,LV_OBJ_FLAG_HIDDEN);
    set_status(message,lv_color_make(0xFF,0xCC,0));
}
static bool same_tag(rfalNfcDevice* dev){
    return dev&&dev->nfcidLen==session->uid_length&&int(dev->type)==session->technology&&
        memcmp(dev->nfcid,session->uid,session->uid_length)==0;
}
static bool blank_cc(rfalNfcDevice* dev,unsigned& area){
    uint8_t block[16];uint16_t got=0;
    if(dev->type!=RFAL_NFC_LISTEN_TYPE_NFCA||dev->dev.nfca.selRes.sak!=0||
       NFCReader.rfalT2TPollerRead(0,block,sizeof(block),&got)!=ST_ERR_NONE||got!=16)return false;
    area=unsigned(block[14])*8;
    return block[10]==0&&block[11]==0&&block[12]==0xE1&&block[13]==0x10&&block[15]==0&&area>=16&&area<=1008;
}
static void write_to_card(rfalNfcDevice* dev){
    NdefClass ndef(&NFCReader);
    ndefInfo info={};
    if(ndef.ndefPollerContextInitialization(dev)!=ST_ERR_NONE||
       ndef.ndefPollerNdefDetect(&info)!=ST_ERR_NONE){done("No writable NDEF format; no changes");return;}
    if(info.state!=NDEF_STATE_READWRITE&&info.state!=NDEF_STATE_INITIALIZED){done("Tag read-only or access unknown");return;}
    if(ndef.ndefPollerCheckAvailableSpace(uint32_t(session->length))!=ST_ERR_NONE){
        char msg[96];snprintf(msg,sizeof(msg),"Needs %u bytes; tag available %lu bytes",unsigned(session->length),(unsigned long)info.areaAvalableSpaceLen);
        done(msg);return;
    }
    if(session->confirmed){
        if(session->previous_length!=info.messageLen||session->previous_state!=int(info.state)||session->area!=info.areaLen){
            done("Tag contents or access changed; no write");return;
        }
        uint32_t actual=0;
        if(!allowed()||!session->previous||
           ndef.ndefPollerReadRawMessage(session->scratch,sizeof(session->scratch),&actual)!=ST_ERR_NONE||
           actual!=session->previous_length||memcmp(session->previous,session->scratch,actual)!=0){
            done("Tag contents or access changed; no write");return;
        }
    }else if(info.messageLen){
        session->previous_length=info.messageLen;session->previous_state=int(info.state);session->area=info.areaLen;
        // Match exact original contents, not only UID and length. Allocate
        // just the old message in PSRAM, only during replacement.
        if(info.messageLen>sizeof(session->scratch)){done("Existing NDEF exceeds safe replacement limit");return;}
        session->previous=static_cast<uint8_t*>(tw_memory::allocate(MemoryOwner::NFC,info.messageLen));
        if(!session->previous){done("NFC memory unavailable");return;}
        uint32_t actual=0;
        if(!allowed()||ndef.ndefPollerReadRawMessage(session->previous,info.messageLen,&actual)!=ST_ERR_NONE||
           actual!=info.messageLen){done("Cannot verify existing contents; no write");return;}
        char msg[110];snprintf(msg,sizeof(msg),"Replace existing %lu bytes with %u bytes? Keep the same tag nearby.",(unsigned long)info.messageLen,unsigned(session->length));
        confirm(msg);return;
    }
    if(!allowed()){done("Cancelled or timed out",false,write_expired()?NfcReadStatus::Timeout:NfcReadStatus::Cancelled);return;}
    if(ndef.ndefPollerWriteRawMessage(session->encoded,uint32_t(session->length))!=ST_ERR_NONE){
        done("Write failed; tag result uncertain. Read tag.");return;
    }
    uint32_t actual=0;ndefInfo after={};
    if(ndef.ndefPollerContextInitialization(dev)!=ST_ERR_NONE||
       ndef.ndefPollerNdefDetect(&after)!=ST_ERR_NONE||after.messageLen!=session->length||
       ndef.ndefPollerReadRawMessage(session->scratch,sizeof(session->scratch),&actual)!=ST_ERR_NONE||
       actual!=session->length||memcmp(session->scratch,session->encoded,actual)!=0){
        done("Written; verification failed. Read tag.");return;
    }
    done("Written successfully (verified)",true);
}
static void format_step(){
    rfalNfcDevice* dev=nullptr;
    if(NFCReader.rfalNfcGetActiveDevice(&dev)!=ST_ERR_NONE||!same_tag(dev)){done("Tag changed or removed");return;}
    // Check the ENTIRE advertised user area, four small reads per UI pass.
    for(unsigned i=0;i<4&&session->checked<session->area;++i){
        if(!allowed()){done("Cancelled or timed out",false,write_expired()?NfcReadStatus::Timeout:NfcReadStatus::Cancelled);return;}
        unsigned offset=session->checked;
        if(offset+16>session->area)offset=session->area-16;
        uint8_t block[16];uint16_t got=0;
        if(NFCReader.rfalT2TPollerRead(4+offset/4,block,sizeof(block),&got)!=ST_ERR_NONE||got!=16){done("Blank check failed; no changes");return;}
        for(auto byte:block)if(byte){done("Tag is not blank; format refused");return;}
        session->checked=offset+16;
    }
    if(session->checked<session->area)return;
    if(!session->confirmed){confirm("Blank Type 2 tag found. Initialize empty NDEF?");return;}
    unsigned area=0;
    if(!allowed()||!blank_cc(dev,area)||area!=session->area){done("Tag changed or timed out; no changes");return;}
    NdefClass ndef(&NFCReader);
    if(ndef.ndefPollerContextInitialization(dev)!=ST_ERR_NONE){done("Unsupported format target");return;}
    if(!allowed()){done("Cancelled or timed out",false,write_expired()?NfcReadStatus::Timeout:NfcReadStatus::Cancelled);return;}
    if(ndef.ndefPollerTagFormat(nullptr,0)!=ST_ERR_NONE){done("Format failed; tag result uncertain");return;}
    ndefInfo info={};
    if(ndef.ndefPollerContextInitialization(dev)!=ST_ERR_NONE||
       ndef.ndefPollerNdefDetect(&info)!=ST_ERR_NONE||info.messageLen!=0||
       (info.state!=NDEF_STATE_INITIALIZED&&info.state!=NDEF_STATE_READWRITE)){
        done("Formatted; verification failed");return;
    }
    done("Formatted successfully (verified)",true);
}
static void activated(){
    rfalNfcDevice* dev=nullptr;
    if(NFCReader.rfalNfcGetActiveDevice(&dev)!=ST_ERR_NONE||!dev||!dev->nfcidLen||dev->nfcidLen>sizeof(session->uid)){
        done("No active tag");return;
    }
    if(session->confirmed){
        if(!same_tag(dev)){done("Different tag; no changes");return;}
    }else{
        session->technology=int(dev->type);session->uid_length=dev->nfcidLen;
        memcpy(session->uid,dev->nfcid,dev->nfcidLen);
    }
    if(session->format){
        unsigned area=0;
        if(!blank_cc(dev,area)||(session->confirmed&&area!=session->area)){done("Format requires blank unlocked Type 2 with valid CC");return;}
        session->area=area;session->checked=0;s_wr_state=WR_FORMAT_CHECK;return;
    }
    if((dev->type!=RFAL_NFC_LISTEN_TYPE_NFCA&&dev->type!=RFAL_NFC_LISTEN_TYPE_NFCB&&
        dev->type!=RFAL_NFC_LISTEN_TYPE_NFCF&&dev->type!=RFAL_NFC_LISTEN_TYPE_NFCV)||
       (dev->type==RFAL_NFC_LISTEN_TYPE_NFCA&&nfc_classic_sak(dev->dev.nfca.selRes.sak))){
        done("Unsupported tag for NDEF writing");return;
    }
    write_to_card(dev);
}
static void begin(bool format){
    if(stale_saved()||power_screen_off()||power_screen_locked()||pin_lock_active()){lv_textarea_set_text(value_ta,"");done("Access changed; reopen Writer");return;}
    if(!format&&!*lv_textarea_get_text(value_ta)){done("Enter a value first");return;}
    auto* mem=tw_memory::allocate(MemoryOwner::NFC,sizeof(WriteSession));
    if(!mem){done("NFC memory unavailable");return;}
    session=new(mem) WriteSession{};
    session->format=format;
    if(!format&&!encode_fields()){done("Invalid or oversized record");return;}
    if(!tool_policy_enabled("tool:nfc/reader")||!tool_policy_enabled("tool:nfc/writer")||!nfc_reader_acquire(NfcOwner::Writer,NFC_WRITE_MS)){
        done("NFC unavailable or busy");return;
    }
    hide_keyboard();
    for(auto* field:{type_dd,prefix_dd,lang_ta,value_ta})lv_obj_add_state(field,LV_STATE_DISABLED);
    s_card_ready=false;s_wr_state=WR_DISCOVERING;write_started=millis();
    lv_label_set_text(write_btn_label,"Cancel");
    lv_obj_add_flag(format_btn,LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_style_bg_color(write_btn,lv_color_make(0xCC,0x33,0x33),LV_PART_MAIN);
    set_status(format?"Tap your blank Type 2 tag within 60 seconds":"Tap a tag within 60 seconds",lv_color_make(0xFF,0xCC,0));
    if(!start_discovery())done("Discovery failed");
}
static void on_write_btn(lv_event_t*){
    if(s_wr_state==WR_IDLE){begin(false);return;}
    if(s_wr_state==WR_CONFIRM){
        // Re-discover and match identity before any mutation. No silent retries.
        session->confirmed=true;s_wr_state=WR_RESELECT;s_card_ready=false;
        lv_label_set_text(write_btn_label,"Cancel");lv_obj_add_flag(format_btn,LV_OBJ_FLAG_HIDDEN);
        set_status("Checking same tag...",lv_color_make(0xFF,0xCC,0));return;
    }
    done("Cancelled",false,NfcReadStatus::Cancelled);
}
static void on_format_btn(lv_event_t*){
    if(s_wr_state==WR_IDLE)begin(true);else done("Cancelled",false,NfcReadStatus::Cancelled);
}

static lv_obj_t *make_label(const char *text, int y)
{
    lv_obj_t *lbl = lv_label_create(wr_screen);
    lv_obj_set_style_text_color(lbl, lv_color_make(0x00, 0xAA, 0x00), LV_PART_MAIN);
    lv_obj_set_style_text_font(lbl, &lv_font_montserrat_20, LV_PART_MAIN);
    lv_label_set_text(lbl, text);
    lv_obj_align(lbl, LV_ALIGN_TOP_MID, -150, y);
    return lbl;
}

static void style_dropdown(lv_obj_t *dd)
{
    lv_obj_set_style_text_font(dd, &lv_font_montserrat_16, LV_PART_MAIN);
    lv_obj_set_style_bg_color(dd, lv_color_black(), LV_PART_MAIN);
    lv_obj_set_style_text_color(dd, lv_color_make(0x00, 0xFF, 0x00), LV_PART_MAIN);
    lv_obj_set_style_border_color(dd, lv_color_make(0x00, 0x55, 0x00), LV_PART_MAIN);
    lv_obj_set_style_border_width(dd, 1, LV_PART_MAIN);
    lv_obj_t *list = lv_dropdown_get_list(dd);
    lv_obj_set_style_bg_color(list, lv_color_black(), LV_PART_MAIN);
    lv_obj_set_style_text_color(list, lv_color_make(0x00, 0xFF, 0x00), LV_PART_MAIN);
    lv_obj_set_style_text_font(list, &lv_font_montserrat_16, LV_PART_MAIN);
}

static void style_textarea(lv_obj_t *ta)
{
    lv_obj_set_style_text_font(ta, &lv_font_montserrat_20, LV_PART_MAIN);
    lv_obj_set_style_bg_color(ta, lv_color_black(), LV_PART_MAIN);
    lv_obj_set_style_text_color(ta, lv_color_make(0x00, 0xFF, 0x00), LV_PART_MAIN);
    lv_obj_set_style_border_color(ta, lv_color_make(0x00, 0x44, 0x00), LV_PART_MAIN);
    lv_obj_set_style_border_width(ta, 1, LV_PART_MAIN);
}

void nfc_write_screen_create()
{
    if (wr_screen) return;
    wr_screen = owned_screen_create("tool:nfc/writer","nfc write");
    lv_obj_add_event_cb(wr_screen,[](lv_event_t*){nfc_write_screen_stop();lv_textarea_set_text(value_ta,"");},LV_EVENT_SCREEN_UNLOADED,nullptr);
    lv_obj_set_style_bg_color(wr_screen, lv_color_black(), LV_PART_MAIN);
    lv_obj_set_style_border_width(wr_screen, 0, LV_PART_MAIN);

    lv_obj_t *title = lv_label_create(wr_screen);
    lv_obj_set_style_text_color(title, lv_color_make(0x00, 0xFF, 0x00), LV_PART_MAIN);
    lv_obj_set_style_text_font(title, &lv_font_montserrat_28, LV_PART_MAIN);
    lv_label_set_text(title, "NFC WRITE");
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 8);

    // Record type
    make_label("Type", 58);
    type_dd = lv_dropdown_create(wr_screen);
    lv_dropdown_set_options(type_dd, "Text\nURL\nPhone\nEmail\nSMS\nLocation");
    lv_obj_set_size(type_dd, 210, 38);
    lv_obj_align(type_dd, LV_ALIGN_TOP_MID, 70, 54);
    style_dropdown(type_dd);
    lv_obj_add_event_cb(type_dd, on_type_changed, LV_EVENT_VALUE_CHANGED, NULL);

    // URL prefix (URL type only)
    field_label=make_label("Language", 108);
    prefix_dd = lv_dropdown_create(wr_screen);
    lv_dropdown_set_options(prefix_dd,
        "https://\nhttp://\nhttps://www.\nhttp://www.\n(none)");
    lv_obj_set_size(prefix_dd, 210, 38);
    lv_obj_align(prefix_dd, LV_ALIGN_TOP_MID, 70, 104);
    style_dropdown(prefix_dd);

    // Language code (Text type only) — shares the row with the prefix
    lang_ta = lv_textarea_create(wr_screen);
    lv_textarea_set_one_line(lang_ta, true);
    lv_textarea_set_max_length(lang_ta, 5);
    lv_textarea_set_text(lang_ta, "en");
    lv_obj_set_size(lang_ta, 210, 44);
    lv_obj_align(lang_ta, LV_ALIGN_TOP_MID, 70, 104);
    style_textarea(lang_ta);
    lv_obj_add_event_cb(lang_ta, on_ta_event, LV_EVENT_FOCUSED, NULL);
    lv_obj_add_event_cb(lang_ta, on_ta_event, LV_EVENT_DEFOCUSED, NULL);

    // Value
    make_label("Value", 156);
    value_ta = lv_textarea_create(wr_screen);
    lv_textarea_set_one_line(value_ta, false);
    lv_textarea_set_max_length(value_ta, 240);
    lv_obj_set_size(value_ta, 380, 48);
    lv_obj_align(value_ta, LV_ALIGN_TOP_MID, 0, 184);
    style_textarea(value_ta);
    lv_obj_add_event_cb(value_ta, on_ta_event, LV_EVENT_FOCUSED, NULL);
    lv_obj_add_event_cb(value_ta, on_ta_event, LV_EVENT_DEFOCUSED, NULL);

    // Green Write button
    write_btn = lv_obj_create(wr_screen);
    lv_obj_set_size(write_btn, 164, 52);
    lv_obj_align(write_btn, LV_ALIGN_TOP_MID, -88, 244);
    lv_obj_set_style_radius(write_btn, 8, LV_PART_MAIN);
    lv_obj_set_style_bg_color(write_btn, lv_color_make(0x00, 0xCC, 0x66), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(write_btn, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(write_btn, 0, LV_PART_MAIN);
    lv_obj_clear_flag(write_btn, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(write_btn, on_write_btn, LV_EVENT_CLICKED, NULL);

    write_btn_label = lv_label_create(write_btn);
    lv_obj_set_style_text_font(write_btn_label, &lv_font_montserrat_20, LV_PART_MAIN);
    // White: this button's bg toggles green ("Write") / red ("Cancel"), so
    // the label must stay readable against both, not just the theme green.
    lv_obj_set_style_text_color(write_btn_label, lv_color_white(), LV_PART_MAIN);
    lv_label_set_text(write_btn_label, "Write");
    lv_obj_center(write_btn_label);

    format_btn=lv_obj_create(wr_screen);
    lv_obj_set_size(format_btn,164,52);
    lv_obj_align(format_btn,LV_ALIGN_TOP_MID,88,244);
    lv_obj_set_style_bg_color(format_btn,lv_color_make(0x44,0x44,0x44),0);
    lv_obj_clear_flag(format_btn,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(format_btn,on_format_btn,LV_EVENT_CLICKED,nullptr);
    format_label=lv_label_create(format_btn);
    lv_label_set_text(format_label,"Format");
    lv_obj_set_style_text_color(format_label,lv_color_white(),0);
    lv_obj_center(format_label);

    // Status feedback
    status_label = lv_label_create(wr_screen);
    lv_obj_set_style_text_font(status_label, &lv_font_montserrat_16, LV_PART_MAIN);
    lv_obj_set_style_text_color(status_label, lv_color_make(0x00, 0xAA, 0x00), LV_PART_MAIN);
    lv_obj_set_width(status_label, 390);
    lv_obj_set_style_text_align(status_label, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
    lv_label_set_text(status_label, "Boot button to return");
    lv_obj_align(status_label, LV_ALIGN_BOTTOM_MID, 0, -12);

    // On-screen keyboard — hidden until a field is focused
    keyboard = watch_keyboard_create(wr_screen);
    lv_obj_add_event_cb(keyboard, on_kb_event, LV_EVENT_READY, NULL);
    lv_obj_add_event_cb(keyboard, on_kb_event, LV_EVENT_CANCEL, NULL);

    update_type_fields();
}

void nfc_write_screen_show()
{
    if((!tool_policy_enabled("tool:nfc/reader")||!tool_policy_enabled("tool:nfc/writer")))return;
    if (!wr_screen) nfc_write_screen_create();
    source=DraftSource::None;stop_writing();lv_textarea_set_text(value_ta,"");lv_textarea_set_text(lang_ta,"en");
    lv_label_set_text(write_btn_label, "Write");
    lv_obj_set_style_bg_color(write_btn, lv_color_make(0x00, 0xCC, 0x66), LV_PART_MAIN);
    set_status("Boot button to return", lv_color_make(0xAA, 0xAA, 0xAA));
    hide_keyboard();
    update_type_fields();
    lv_scr_load(wr_screen);
}

bool nfc_write_screen_is_active()
{
    return lv_screen_active() == wr_screen;
}

static bool stale_saved(){return source!=DraftSource::None&&(saved_epoch!=vault::session_epoch()||saved_media!=storage_stats().media_generation||power_screen_off()||power_screen_locked()||pin_lock_active()||!tool_policy_enabled(source==DraftSource::Saved?"tool:nfc/saved":"tool:nfc/reader"));}
bool nfc_write_screen_worker_ready() { return s_wr_state != WR_IDLE || (source!=DraftSource::None&&nfc_write_screen_is_active()&&stale_saved()&&*lv_textarea_get_text(value_ta)); }
void nfc_write_screen_worker()
{
    if(s_wr_state!=WR_IDLE&&(!spi_bus_ui_ready(SpiClient::Nfc)||!i2c_bus_ready(0x34)))return;
    if(stale_saved()&&nfc_write_screen_is_active()){stop_writing();lv_textarea_set_text(value_ta,"");set_status("Saved content cleared; access changed",lv_color_make(0xCC,0x44,0x44));return;}
    if (s_wr_state == WR_IDLE) return;
    if(!allowed()){done(write_expired()?"Write timed out":"Cancelled",false,write_expired()?NfcReadStatus::Timeout:NfcReadStatus::Cancelled);return;}
    if(s_wr_state==WR_RESELECT){
        s_wr_state=WR_DISCOVERING;
        if(!start_discovery()){done("Discovery failed");return;}
    }
    if(s_wr_state==WR_CONFIRM)return;
    NFCReader.rfalNfcWorker();
    if(s_wr_state==WR_FORMAT_CHECK){format_step();return;}
    if(s_card_ready){s_card_ready=false;activated();}

}

void nfc_write_screen_stop(NfcReadStatus reason){
    if(s_wr_state==WR_IDLE)return;
    stop_writing(reason);
    set_status(reason==NfcReadStatus::Timeout?"Write timed out":"Cancelled",lv_color_make(0xAA,0xAA,0xAA));
}
void nfc_write_screen_hidden(){
    // Clear the editor immediately, but defer RFAL cleanup while a different
    // SPI consumer owns the bus. A subsequent wake cannot replay this write.
    if(s_wr_state!=WR_IDLE){hidden_cancel=true;if(spi_bus_ui_ready(SpiClient::Nfc))nfc_write_screen_stop();}
    if(value_ta)lv_textarea_set_text(value_ta,"");
}


bool nfc_write_screen_prefill(const NfcProfile& p,bool from_reader){
    if(!nfc_profile_valid(p)||(!from_reader&&!tool_policy_enabled("tool:nfc/saved"))||!tool_policy_enabled("tool:nfc/writer")||!tool_policy_enabled("tool:nfc/reader")||power_screen_off()||power_screen_locked()||pin_lock_active())return false;
    nfc_write_screen_show();source=from_reader?DraftSource::Reader:DraftSource::Saved;saved_epoch=vault::session_epoch();saved_media=storage_stats().media_generation;
    lv_dropdown_set_selected(type_dd,p.kind==NfcPayloadKind::Uri?1:0);
    lv_dropdown_set_selected(prefix_dd,4);lv_textarea_set_text(value_ta,p.payload);update_type_fields();
    return true;
}
bool nfc_write_screen_return_saved(){
    if(source!=DraftSource::Saved)return false;lv_textarea_set_text(value_ta,"");source=DraftSource::None;if(!tool_policy_enabled("tool:nfc/saved"))return false;nfc_saved_screen_resume();return true;
}
