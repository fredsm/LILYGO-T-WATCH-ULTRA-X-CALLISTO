#include "screen_owner.h"
#include "config_backup.h"
#include "firmware_version.h"
#include "settings_screen.h"
#include "date_time_screen.h"
#include "timezone.h"
#include "pin_lock_screen.h"
#include "usb_sd.h"
#include "power_manager.h"
#include "motion_wake.h"
#include <LilyGoLib.h>
#include <SD.h>
#include <Preferences.h>
#include "storage_text.h"
#include <time.h>
#include <cstring>

// Defined in main.cpp
void main_loop_request_lvgl_priority(int cycles);
void clock_screen_set_analog_face(bool analog);
void clock_screen_set_12h(bool use_12h);
void clock_screen_set_dim_timeout(uint32_t ms);
void clock_screen_set_dim_brightness(uint8_t level);
void clock_screen_set_show_day(bool show);
void clock_screen_set_show_date(bool show);
void clock_screen_set_show_ampm(bool show);
void clock_screen_set_show_secs(bool show);
void clock_screen_set_vibrate(bool enabled);
static lv_obj_t *settings_screen;
static lv_obj_t *brightness_slider;
static lv_obj_t *brightness_val_label;
static int32_t   s_brightness = DEVICE_MAX_BRIGHTNESS_LEVEL;
static lv_obj_t *face_switch;
static lv_obj_t *face_val_label;
static lv_obj_t *hour_format_row;
static lv_obj_t *hour_format_switch;
static lv_obj_t *hour_format_val_label;
static lv_obj_t *dim_dropdown;
static lv_obj_t *screenoff_dropdown;
static lv_obj_t *autolock_dropdown;
static lv_obj_t *cpu_dropdown;
static lv_obj_t *cpu_lbl;
static lv_obj_t *dim_brightness_slider;
static lv_obj_t *dim_brightness_val_label;
static int32_t   s_dim_brightness = DEVICE_MAX_BRIGHTNESS_LEVEL / 4;
static lv_obj_t *ampm_row;
static lv_obj_t *ampm_switch;
static lv_obj_t *secs_row;
static lv_obj_t *secs_switch;
static lv_obj_t *show_day_switch;
static lv_obj_t *show_date_switch;
static lv_obj_t *vibrate_switch;
static lv_obj_t *motion_wake_switch;
static lv_obj_t *motion_wake_val_label;
// Screenshot long-press toggle — bottom of the settings list. Disabled
// (greyed + forced off) whenever SD isn't mounted, since there's nowhere
// to write the capture without a card.
static lv_obj_t *screenshot_row;
static lv_obj_t *screenshot_switch;
static lv_obj_t *screenshot_val_label;
static lv_obj_t *screenshot_hint;

// Suppresses settings_save_to_sd() during settings_screen_load() so applying
// loaded values via lv_obj_add_state / lv_dropdown_set_selected — which fire
// LV_EVENT_VALUE_CHANGED — doesn't redundantly rewrite the file we just read.
static bool g_loading = false;

// ---- Shiftable-row registry ------------------------------------------------
//
// Every absolutely-positioned object that sits BELOW the three face-specific
// rows (12h format / AM-PM / Show seconds) gets registered here with its
// base (digital-mode) Y. When the user flips the face toggle to analog, all
// three rows disappear and apply_layout() shifts each registered row up
// by 3 × 48 = 144 px so the rows below close the gap rather than leaving
// blank space. Toggling back to digital re-applies the base Y.
#define FACE_HIDDEN_SHIFT  (3 * 48)
#define MAX_SHIFTABLE      40

struct ShiftableRow { lv_obj_t *obj; int base_x; int base_y; };
static ShiftableRow s_shiftable[MAX_SHIFTABLE];
static int          s_shiftable_count = 0;

// Most rows are LV_ALIGN_TOP_MID with x=0; the helper defaults to that.
static void register_shiftable(lv_obj_t *obj, int base_y)
{
    if (s_shiftable_count < MAX_SHIFTABLE)
        s_shiftable[s_shiftable_count++] = { obj, 0, base_y };
}

static lv_obj_t* power_details=nullptr;
static const uint32_t delays[]={1,5,15,30,60};
static const char* const power_keys[]={"powersave","save_minutes","save_poll","save_cpu","save_wifi","save_ble","save_nfc","save_gps","save_lora_rx"};
static constexpr int power_count=sizeof(power_keys)/sizeof(power_keys[0]);
static lv_obj_t* power_controls[power_count]={};
static int power_index(const char* key){
    for(int i=0;i<power_count;++i)if(!strcmp(power_keys[i],key))return i;
    return -1;
}
static uint32_t power_value(int i){
    const auto opt=power_options();
    const uint32_t values[]={power_save_enabled(),opt.minutes,opt.polling,opt.adaptive_cpu,opt.wifi,opt.bluetooth,opt.nfc,opt.gps,opt.lora_rx};
    return values[i];
}

static void apply_layout()
{
    bool analog    = lv_obj_has_state(face_switch,        LV_STATE_CHECKED);

    if (analog) {
        lv_obj_add_flag(hour_format_row, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(ampm_row,        LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(secs_row,        LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_clear_flag(hour_format_row, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(ampm_row,        LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(secs_row,        LV_OBJ_FLAG_HIDDEN);
    }

    int face_offset = analog ? -FACE_HIDDEN_SHIFT : 0;
    for (int i = 0; i < s_shiftable_count; i++) {
        int base_y = s_shiftable[i].base_y;
        int offset = face_offset;
        if (base_y >= 778) offset += 48; // independent auto-lock row before CPU
        if (base_y >= 900) offset += 30; // compact Smart Power Save row
        if (base_y >= 1178) offset -= 224; // removed manual-time editor
        lv_obj_align(s_shiftable[i].obj, LV_ALIGN_TOP_MID,
                     s_shiftable[i].base_x, base_y + offset);
    }
}

static const char *SETTINGS_PATH = "/Settings/settings.txt";

// Forward declaration so the change callbacks can call it
static void settings_save_to_sd();

static void on_face_changed(lv_event_t *e)
{
    bool analog = lv_obj_has_state(face_switch, LV_STATE_CHECKED);
    lv_label_set_text(face_val_label, analog ? "Analog" : "Digital");
    clock_screen_set_analog_face(analog);
    // 12h / AM-PM / Show-seconds rows are only relevant on the digital
    // face. apply_layout hides them AND closes the resulting gap by
    // shifting every row below up by 144 px.
    apply_layout();
    settings_save_to_sd();
}

static void on_hour_format_changed(lv_event_t *e)
{
    bool use_12h = lv_obj_has_state(hour_format_switch, LV_STATE_CHECKED);
    lv_label_set_text(hour_format_val_label, use_12h ? "12h" : "24h");
    clock_screen_set_12h(use_12h);
    settings_save_to_sd();
}

static const uint32_t DIM_TIMEOUT_MS[] = { 0, 5000, 30000, 60000, 300000 };

static void on_dim_timeout_changed(lv_event_t *e)
{
    uint32_t idx = lv_dropdown_get_selected(dim_dropdown);
    clock_screen_set_dim_timeout(DIM_TIMEOUT_MS[idx]);
    settings_save_to_sd();
}

static const uint32_t SCREENOFF_TIMEOUT_MS[] = {60000, 300000, 0};
static const uint32_t AUTOLOCK_TIMEOUT_MS[] = {300000, 3600000, 0};

static uint32_t idle_index(uint32_t ms,const uint32_t* values) {
    for(uint32_t i=0;i<3;++i)if(ms==values[i])return i;
    return 0;
}
static lv_obj_t *save_switch=nullptr, *save_value=nullptr, *save_hint=nullptr;
static void refresh_power_save(){
    if(!save_switch)return;
    const bool enabled=power_save_enabled();
    if(enabled)lv_obj_add_state(save_switch,LV_STATE_CHECKED);
    else lv_obj_clear_state(save_switch,LV_STATE_CHECKED);
    lv_label_set_text_static(save_value,enabled?"On":"Off");
    if(!save_hint)return;
    for(int i=1;i<power_count;++i){
        auto* control=power_controls[i];
        if(!control)continue;
        if(i==1){
            for(unsigned j=0;j<sizeof(delays)/sizeof(delays[0]);++j)if(delays[j]==power_value(i))lv_dropdown_set_selected(control,j);
        }else if(power_value(i))lv_obj_add_state(control,LV_STATE_CHECKED);
        else lv_obj_clear_state(control,LV_STATE_CHECKED);
    }
    if(enabled){
        const unsigned minutes=power_options().minutes;
        if(power_get_screenoff_timeout())
            lv_label_set_text_fmt(save_hint,"Saves power after %u idle minute%s",minutes,minutes==1?"":"s");
        else lv_label_set_text_fmt(save_hint,"Screen off in %u min, even on Never",minutes);
        return;
    }
    lv_label_set_text_static(save_hint,"Awake even with the screen off");
}
static bool save_power_option(int i,uint32_t value){
    if(i==1 ? !PowerOptions::valid(value) : value>1)return false;
    Preferences prefs;
    bool saved=false;
    if(prefs.begin("watchidle",false)){
        saved=prefs.putUInt(power_keys[i],value)==sizeof(uint32_t);
        prefs.end();
    }
    if(saved){
        auto opt=power_options();
        switch(i){
            case 0:power_set_save_enabled(value!=0);break;
            case 1:opt.minutes=value;break;
            case 2:opt.polling=value;break;
            case 3:opt.adaptive_cpu=value;break;
            case 4:opt.wifi=value;break;
            case 5:opt.bluetooth=value;break;
            case 6:opt.nfc=value;break;
            case 7:opt.gps=value;break;
            case 8:opt.lora_rx=value;break;
        }
        if(i)power_set_options(opt);
    }
    refresh_power_save();
    if(!saved){
        if(i && save_hint)lv_label_set_text_static(save_hint,"Could not save this change. Try again.");
        else if(save_value)lv_label_set_text_static(save_value,"Err");
    }
    return saved;
}
static void on_power_save_changed(lv_event_t* event){
    if(g_loading)return;
    auto* widget=lv_event_get_target_obj(event);
    for(int i=0;i<power_count;++i)if(widget==power_controls[i]){
        save_power_option(i,i==1?delays[lv_dropdown_get_selected(widget)]:lv_obj_has_state(widget,LV_STATE_CHECKED));
        return;
    }
}
static lv_obj_t* power_text(const char* text,bool heading=false){
    auto* label=lv_label_create(power_details);
    lv_obj_set_width(label,356);
    lv_obj_set_style_text_font(label,heading?&lv_font_montserrat_20:&lv_font_montserrat_16,0);
    lv_obj_set_style_text_color(label,lv_color_hex(heading?0x68caff:0xc3d1dc),0);
    lv_label_set_text_static(label,text);
    return label;
}
static lv_obj_t* power_row(lv_obj_t* parent){
    auto* row=lv_obj_create(parent);
    lv_obj_set_size(row,380,50);
    lv_obj_set_style_bg_opa(row,LV_OPA_TRANSP,0);
    lv_obj_set_style_border_width(row,0,0);
    lv_obj_set_style_pad_all(row,0,0);
    lv_obj_clear_flag(row,LV_OBJ_FLAG_SCROLLABLE);
    return row;
}
bool settings_power_back(){
    if(!power_details || lv_screen_active()!=power_details)return false;
    if(lv_dropdown_is_open(power_controls[1]))lv_dropdown_close(power_controls[1]);
    else settings_screen_show();
    return true;
}
static void create_power_details(){
    power_details=owned_screen_create("Settings","smart power save");
    lv_obj_set_style_bg_color(power_details,lv_color_black(),0);
    lv_obj_set_style_pad_all(power_details,0,0);
    lv_obj_set_style_pad_top(power_details,48,0);
    lv_obj_set_style_pad_bottom(power_details,74,0);
    lv_obj_set_style_pad_row(power_details,10,0);
    lv_obj_set_scroll_dir(power_details,LV_DIR_VER);
    lv_obj_set_flex_flow(power_details,LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(power_details,LV_FLEX_ALIGN_START,LV_FLEX_ALIGN_CENTER,LV_FLEX_ALIGN_CENTER);
    auto* header=power_row(power_details);
    auto* back=lv_button_create(header);
    lv_obj_set_size(back,78,44);
    lv_obj_align(back,LV_ALIGN_LEFT_MID,18,0);
    auto* caption=lv_label_create(back);
    lv_obj_set_style_text_font(caption,&lv_font_montserrat_16,0);
    lv_label_set_text_static(caption,"Back");
    lv_obj_center(caption);
    lv_obj_add_event_cb(back,[](lv_event_t*){settings_power_back();},LV_EVENT_CLICKED,nullptr);
    auto* title=lv_label_create(header);
    lv_obj_set_style_text_font(title,&lv_font_montserrat_20,0);
    lv_obj_set_style_text_color(title,lv_color_hex(0x00dd77),0);
    lv_label_set_text_static(title,"Smart Power Save Mode");
    lv_obj_align(title,LV_ALIGN_LEFT_MID,108,0);
    save_hint=power_text("");
    lv_obj_set_style_text_color(save_hint,lv_color_hex(0x68caff),0);
    const char* labels[]={"","Start after","Reduce idle polling","Adaptive CPU","Wi-Fi power saving","Bluetooth power saving","NFC power saving","GPS power saving","LoRa RX sleep (beta)"};
    for(int i=1;i<power_count;++i){
        if(i==4)power_text("Radio settings",true);
        auto* row=power_row(power_details);
        auto* label=lv_label_create(row);
        lv_label_set_text_static(label,labels[i]);
        lv_obj_set_style_text_font(label,&lv_font_montserrat_18,0);
        lv_obj_set_style_text_color(label,lv_color_white(),0);
        lv_obj_align(label,LV_ALIGN_LEFT_MID,12,0);
        auto* widget=power_controls[i]=i==1?lv_dropdown_create(row):lv_switch_create(row);
        if(i==1)lv_dropdown_set_options(widget,"1 min\n5 min\n15 min\n30 min\n60 min");
        lv_obj_set_size(widget,i==1?132:70,i==1?44:36);
        lv_obj_align(widget,LV_ALIGN_RIGHT_MID,-12,0);
        lv_obj_add_event_cb(widget,on_power_save_changed,LV_EVENT_VALUE_CHANGED,nullptr);
    }
    power_text("How it works",true);
    power_text("The idle delay turns off the screen even when Screen Off is set to Never. An earlier screen timer still applies. Auto Lock runs separately.");
    power_text("Reduce idle polling checks for activity less often. The CPU sleeps when safe. Alarms and timers can wake it. Panel and USB SD pause savings.");
    power_text("In active Smart Power, Motion Wake shows the watch face for 5 seconds. Touch or press a button to leave Smart Power.");
    power_text("Adaptive CPU temporarily scales a fixed clock from 80 to 240 MHz while saving. Wake restores your selection. Auto already scales.");
    power_text("Wi-Fi stays connected. When idle, it can use maximum modem sleep and retry lost connections less often. Tools wake it on demand. It waits 5 seconds after use before saving again.");
    power_text("Idle Mouse advertises less often. Active connections and scans keep their timing. Slower Bluetooth polling also requires Reduce idle polling. GPS tracking and LoRa reception continue.");
    power_text("LoRa RX sleep is experimental. Meshtastic can listen while the CPU sleeps. Turn off announcements, telemetry and position sharing to use it.");
    power_text("Idle GPS pauses after 2 minutes stationary or 5 minutes without a fix. Active tools keep GPS. Touch or press a button to restore it.");
    power_text("Idle NFC powers off during Smart Power, even in On mode. A waiting read can resume on wake. Writes wait up to 60 seconds for a tag.");
    power_text("Deep Sleep is manual. Hold Power for 3 seconds and release, or use Deep Sleep in Settings. Alarms cannot wake the watch from Deep Sleep.");
}
static void create_power_save_row(){
    auto* row=power_row(settings_screen);
    register_shiftable(row,874);
    auto* title=lv_label_create(row);
    lv_label_set_text_static(title,"Smart Power");
    lv_obj_set_style_text_font(title,&lv_font_montserrat_20,0);
    lv_obj_set_style_text_color(title,lv_color_hex(0x00aa00),0);
    lv_obj_align(title,LV_ALIGN_LEFT_MID,0,0);
    power_controls[0]=save_switch=lv_switch_create(row);
    lv_obj_set_size(save_switch,70,34);
    lv_obj_set_style_bg_color(save_switch,lv_color_hex(0x004400),LV_PART_MAIN);
    lv_obj_set_style_bg_color(save_switch,lv_color_hex(0x00cc66),LV_PART_INDICATOR|LV_STATE_CHECKED);
    lv_obj_align(save_switch,LV_ALIGN_RIGHT_MID,-80,0);
    save_value=lv_label_create(row);
    lv_obj_set_style_text_font(save_value,&lv_font_montserrat_20,0);
    lv_obj_set_style_text_color(save_value,lv_color_hex(0x00cc66),0);
    lv_obj_align(save_value,LV_ALIGN_RIGHT_MID,-160,0);
    auto* show=lv_button_create(row);
    lv_obj_set_size(show,70,44);
    lv_obj_align(show,LV_ALIGN_RIGHT_MID,0,0);
    auto* caption=lv_label_create(show);
    lv_obj_set_style_text_font(caption,&lv_font_montserrat_20,0);
    lv_obj_set_style_pad_all(show,0,0);
    lv_label_set_text_static(caption,"Show");
    lv_obj_center(caption);
    lv_obj_add_event_cb(show,[](lv_event_t*){
        if(!power_details)create_power_details();
        refresh_power_save();
        lv_obj_scroll_to_y(power_details,0,LV_ANIM_OFF);
        lv_screen_load(power_details);
    },LV_EVENT_CLICKED,nullptr);
    refresh_power_save();
    lv_obj_add_event_cb(save_switch,on_power_save_changed,LV_EVENT_VALUE_CHANGED,nullptr);
}
static void refresh_idle_dropdowns(){
    refresh_power_save();
    lv_dropdown_set_selected(screenoff_dropdown,idle_index(power_get_screenoff_timeout(),SCREENOFF_TIMEOUT_MS));
    lv_dropdown_set_selected(autolock_dropdown,idle_index(power_get_autolock_timeout(),AUTOLOCK_TIMEOUT_MS));
}
static void save_idle_preference(const char* key,uint32_t ms){
    Preferences p;
    if(p.begin("watchidle",false)){p.putUInt(key,ms);p.end();}
}
bool settings_set_idle_timeout(bool autolock,uint32_t ms){
    const auto* values=autolock?AUTOLOCK_TIMEOUT_MS:SCREENOFF_TIMEOUT_MS;
    if(ms!=values[0]&&ms!=values[1]&&ms!=values[2])return false;
    Preferences p;if(!p.begin("watchidle",false))return false;
    bool ok=p.putUInt(autolock?"autolock":"screenoff",ms)==sizeof(uint32_t);p.end();if(!ok)return false;
    if(autolock)power_set_autolock_timeout(ms,millis());else power_set_screenoff_timeout(ms,millis());
    if(screenoff_dropdown&&autolock_dropdown)refresh_idle_dropdowns();settings_save_to_sd();return true;
}
static void on_screenoff_timeout_changed(lv_event_t *) {
    uint32_t idx=lv_dropdown_get_selected(screenoff_dropdown);
    if(idx>=3)idx=0;
    power_set_screenoff_timeout(SCREENOFF_TIMEOUT_MS[idx],millis());
    refresh_power_save();
    if(!g_loading)save_idle_preference("screenoff",SCREENOFF_TIMEOUT_MS[idx]);
    settings_save_to_sd();
}
static void on_autolock_timeout_changed(lv_event_t *) {
    uint32_t idx=lv_dropdown_get_selected(autolock_dropdown);
    if(idx>=3)idx=0;
    power_set_autolock_timeout(AUTOLOCK_TIMEOUT_MS[idx],millis());
    if(!g_loading)save_idle_preference("autolock",AUTOLOCK_TIMEOUT_MS[idx]);
    settings_save_to_sd();
}
static bool valid_idle(uint32_t ms,const uint32_t* values){
    return ms==values[0]||ms==values[1]||ms==values[2];
}
static lv_obj_t* idle_row(const char* name,const char* options,int y,lv_event_cb_t cb){
    auto* row=lv_obj_create(settings_screen);
    lv_obj_set_size(row,380,40);
    lv_obj_set_style_bg_opa(row,LV_OPA_TRANSP,0);
    lv_obj_set_style_border_width(row,0,0);
    lv_obj_set_style_pad_all(row,0,0);
    lv_obj_clear_flag(row,LV_OBJ_FLAG_SCROLLABLE);
    register_shiftable(row,y);
    auto* label=lv_label_create(row);
    lv_label_set_text(label,name);
    lv_obj_set_style_text_color(label,lv_color_hex(0x00aa00),0);
    lv_obj_set_style_text_font(label,&lv_font_montserrat_20,0);
    lv_obj_align(label,LV_ALIGN_LEFT_MID,0,0);
    auto* dropdown=lv_dropdown_create(row);
    lv_dropdown_set_options(dropdown,options);
    lv_obj_set_size(dropdown,140,34);
    lv_obj_set_style_text_font(dropdown,&lv_font_montserrat_16,0);
    lv_obj_set_style_bg_color(dropdown,lv_color_black(),0);
    lv_obj_set_style_text_color(dropdown,lv_color_hex(0x00ff00),0);
    lv_obj_set_style_border_color(dropdown,lv_color_hex(0x005500),0);
    lv_obj_set_style_border_width(dropdown,1,0);
    auto* list=lv_dropdown_get_list(dropdown);
    lv_obj_set_style_bg_color(list,lv_color_black(),0);
    lv_obj_set_style_text_color(list,lv_color_hex(0x00ff00),0);
    lv_obj_set_style_text_font(list,&lv_font_montserrat_16,0);
    lv_obj_set_style_border_color(list,lv_color_hex(0x005500),0);
    lv_obj_align(dropdown,LV_ALIGN_RIGHT_MID,0,0);
    lv_obj_add_event_cb(dropdown,cb,LV_EVENT_VALUE_CHANGED,nullptr);
    return dropdown;
}

static const uint32_t CPU_FREQUENCIES[] = {80, 160, 240, CPU_AUTO};
static void refresh_cpu_selection()
{
    const uint32_t mhz = getPreferredCpuFrequency();
    uint32_t idx = mhz == CPU_AUTO ? 3 : mhz == 80 ? 0 : mhz == 160 ? 1 : 2;
    lv_dropdown_set_selected(cpu_dropdown, idx);
    lv_label_set_text(cpu_lbl, "CPU Frequency");
    lv_obj_set_style_text_color(cpu_lbl, lv_color_hex(0x00aa00), LV_PART_MAIN);
}
static void on_cpu_frequency_changed(lv_event_t *)
{
    uint32_t idx = lv_dropdown_get_selected(cpu_dropdown);
    if (idx >= 4 || !setCpuFrequencyPreference(CPU_FREQUENCIES[idx])) {
        refresh_cpu_selection();
        lv_label_set_text(cpu_lbl, "CPU change failed");
        lv_obj_set_style_text_color(cpu_lbl, lv_color_hex(0xff6666), LV_PART_MAIN);
    } else {
        refresh_cpu_selection();
    }
}

static void on_dim_brightness_changed(lv_event_t *e)
{
    s_dim_brightness = lv_slider_get_value(dim_brightness_slider);
    clock_screen_set_dim_brightness((uint8_t)s_dim_brightness);
    int pct = (int)s_dim_brightness * 100 / (int)DEVICE_MAX_BRIGHTNESS_LEVEL;
    lv_label_set_text_fmt(dim_brightness_val_label, "%d%%", pct);
    // No save here — a drag fires VALUE_CHANGED on every pixel.
    // The save runs once on LV_EVENT_RELEASED via on_slider_released.
}

// Slider drags fire VALUE_CHANGED many times per drag. Hooking the save into
// LV_EVENT_RELEASED instead means we write the SD once when the user lifts
// their finger. Taps on the track also fire RELEASED, so single-tap changes
// still persist.
static void on_slider_released(lv_event_t *e)
{
    settings_save_to_sd();
}

static void on_ampm_changed(lv_event_t *e)
{
    clock_screen_set_show_ampm(lv_obj_has_state(ampm_switch, LV_STATE_CHECKED));
    settings_save_to_sd();
}

static void on_secs_changed(lv_event_t *e)
{
    clock_screen_set_show_secs(lv_obj_has_state(secs_switch, LV_STATE_CHECKED));
    settings_save_to_sd();
}

static void on_vibrate_changed(lv_event_t *e)
{
    clock_screen_set_vibrate(lv_obj_has_state(vibrate_switch, LV_STATE_CHECKED));
    settings_save_to_sd();
}

static void on_motion_wake_changed(lv_event_t *e)
{
    bool on = lv_obj_has_state(motion_wake_switch, LV_STATE_CHECKED);
    lv_label_set_text(motion_wake_val_label, on ? "On" : "Off");
    clock_screen_set_motion_wake(on);
    settings_save_to_sd();
}

static void on_screenshot_changed(lv_event_t *)
{
    bool on = lv_obj_has_state(screenshot_switch, LV_STATE_CHECKED);
    lv_label_set_text(screenshot_val_label, on ? "On" : "Off");
    settings_save_to_sd();
}

static void on_show_day_changed(lv_event_t *e)
{
    clock_screen_set_show_day(lv_obj_has_state(show_day_switch, LV_STATE_CHECKED));
    settings_save_to_sd();
}

static void on_show_date_changed(lv_event_t *e)
{
    clock_screen_set_show_date(lv_obj_has_state(show_date_switch, LV_STATE_CHECKED));
    settings_save_to_sd();
}

static void on_brightness_changed(lv_event_t *e)
{
    s_brightness = lv_slider_get_value(brightness_slider);
    instance.setBrightness((uint8_t)s_brightness);
    int pct = (int)s_brightness * 100 / (int)DEVICE_MAX_BRIGHTNESS_LEVEL;
    lv_label_set_text_fmt(brightness_val_label, "%d%%", pct);
    // Save deferred to LV_EVENT_RELEASED — see on_slider_released.
}

namespace {
lv_obj_t* pin_action_label=nullptr;
lv_obj_t* manager_row(const char* name,int y,lv_event_cb_t launch){
    auto* row=lv_obj_create(settings_screen);
    lv_obj_set_size(row,380,52);
    lv_obj_set_style_bg_opa(row,LV_OPA_TRANSP,0);
    lv_obj_set_style_border_width(row,0,0);
    lv_obj_set_style_pad_all(row,0,0);
    lv_obj_clear_flag(row,LV_OBJ_FLAG_SCROLLABLE);
    register_shiftable(row,y);
    auto* label=lv_label_create(row);
    lv_label_set_text(label,name);
    lv_obj_set_style_text_font(label,&lv_font_montserrat_20,0);
    lv_obj_set_style_text_color(label,lv_color_hex(0x00aa00),0);
    lv_obj_align(label,LV_ALIGN_LEFT_MID,0,0);
    auto* button=lv_button_create(row);
    lv_obj_set_size(button,134,48);lv_obj_align(button,LV_ALIGN_RIGHT_MID,0,0);
    auto* text=lv_label_create(button);lv_label_set_text(text,"Open");
    lv_obj_set_style_text_font(text,&lv_font_montserrat_18,0);lv_obj_center(text);
    lv_obj_add_event_cb(button,launch,LV_EVENT_CLICKED,nullptr);
    return row;
}
void refresh_pin_action(){
    if(pin_action_label)lv_label_set_text(pin_action_label,pin_settings_configured()?"Change PIN":"Set PIN");
}
lv_obj_t* restart_label=nullptr;
lv_obj_t* bootloader_label=nullptr;
lv_obj_t* sleep_label=nullptr;
lv_timer_t* power_confirmation=nullptr;
ShutdownTarget pending_target=ShutdownTarget::Sleep;
void clear_power_confirmation(){
    if(power_confirmation){lv_timer_delete(power_confirmation);power_confirmation=nullptr;}
    if(restart_label)lv_label_set_text(restart_label,"Restart");
    if(bootloader_label)lv_label_set_text(bootloader_label,"Enter");
    if(sleep_label)lv_label_set_text(sleep_label,"Sleep");
}
void confirm_power_action(ShutdownTarget target){
    if(power_confirmation && pending_target==target){
        clear_power_confirmation();
        power_request_shutdown(target);
        if(target==ShutdownTarget::Bootloader)settings_bootloader_status("Waiting");
        return;
    }
    clear_power_confirmation();
    pending_target=target;
    power_confirmation=lv_timer_create([](lv_timer_t*){
        power_confirmation=nullptr;
        clear_power_confirmation();
    },5000,nullptr);
    if(!power_confirmation)return;
    lv_timer_set_repeat_count(power_confirmation,1);
    auto* label=target==ShutdownTarget::Sleep?sleep_label:
                target==ShutdownTarget::Restart?restart_label:bootloader_label;
    lv_label_set_text(label,"Confirm");
}
void create_manager_rows(){
    auto* pin_row=manager_row("Watch PIN",1312,[](lv_event_t*){pin_settings_show();});
    pin_action_label=lv_obj_get_child(lv_obj_get_child(pin_row,1),0);
    auto* restart_row=manager_row("Restart Watch",1368,[](lv_event_t*){confirm_power_action(ShutdownTarget::Restart);});
    restart_label=lv_obj_get_child(lv_obj_get_child(restart_row,1),0);
    auto* bootloader_row=manager_row("USB Bootloader",1424,[](lv_event_t*){confirm_power_action(ShutdownTarget::Bootloader);});
    bootloader_label=lv_obj_get_child(lv_obj_get_child(bootloader_row,1),0);
    manager_row("Backup & Restore",1480,[](lv_event_t*){config_backup_screen_show();});
    auto* sleep_row=manager_row("Deep Sleep",1536,[](lv_event_t*){confirm_power_action(ShutdownTarget::Sleep);});
    sleep_label=lv_obj_get_child(lv_obj_get_child(sleep_row,1),0);
    auto* version=lv_label_create(settings_screen);lv_label_set_text(version,"Firmware " TWATCH_FW_VERSION " (" TWATCH_FW_EDITION ")");
    lv_obj_set_style_text_color(version,lv_color_hex(0x9baab8),0);register_shiftable(version,1596);
    clear_power_confirmation();
    lv_obj_add_event_cb(settings_screen,[](lv_event_t*){clear_power_confirmation();},LV_EVENT_SCREEN_UNLOADED,nullptr);
    refresh_pin_action();
}
}
void settings_bootloader_status(const char* text){
    if(bootloader_label)lv_label_set_text(bootloader_label,text);
}
void settings_screen_create()
{
    settings_screen = owned_screen_create("Settings","settings");
    lv_obj_set_style_bg_color(settings_screen, lv_color_black(), LV_PART_MAIN);
    lv_obj_set_style_border_width(settings_screen, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_bottom(settings_screen, 80, LV_PART_MAIN);
    lv_obj_set_scroll_dir(settings_screen, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(settings_screen, LV_SCROLLBAR_MODE_AUTO);

    // Title
    lv_obj_t *title = lv_label_create(settings_screen);
    lv_obj_set_style_text_color(title, lv_color_make(0x00, 0xFF, 0x00), LV_PART_MAIN);
    lv_obj_set_style_text_font(title, &lv_font_montserrat_48, LV_PART_MAIN);
    lv_label_set_text(title, "SETTINGS");
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 5);

    // Row: "Brightness" label on the left, percentage on the right
    lv_obj_t *row = lv_obj_create(settings_screen);
    lv_obj_set_size(row, 380, 30);
    lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(row, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(row, 0, LV_PART_MAIN);
    lv_obj_clear_flag(row, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_align(row, LV_ALIGN_TOP_MID, 0, 110);

    lv_obj_t *lbl = lv_label_create(row);
    lv_obj_set_style_text_color(lbl, lv_color_make(0x00, 0xAA, 0x00), LV_PART_MAIN);
    lv_obj_set_style_text_font(lbl, &lv_font_montserrat_20, LV_PART_MAIN);
    lv_label_set_text(lbl, "Brightness");
    lv_obj_align(lbl, LV_ALIGN_LEFT_MID, 0, 0);

    brightness_val_label = lv_label_create(row);
    lv_obj_set_style_text_color(brightness_val_label, lv_color_make(0x00, 0xFF, 0x00), LV_PART_MAIN);
    lv_obj_set_style_text_font(brightness_val_label, &lv_font_montserrat_20, LV_PART_MAIN);
    lv_label_set_text(brightness_val_label, "100%");
    lv_obj_align(brightness_val_label, LV_ALIGN_RIGHT_MID, 0, 0);

    // Horizontal brightness slider
    brightness_slider = lv_slider_create(settings_screen);
    lv_obj_set_size(brightness_slider, 320, 50);
    lv_obj_align(brightness_slider, LV_ALIGN_TOP_MID, 0, 155);
    lv_slider_set_range(brightness_slider, 1, DEVICE_MAX_BRIGHTNESS_LEVEL);
    lv_slider_set_value(brightness_slider, s_brightness, LV_ANIM_OFF);

    // Track styling
    lv_obj_set_style_bg_color(brightness_slider, lv_color_black(), LV_PART_MAIN);
    lv_obj_set_style_radius(brightness_slider, 8, LV_PART_MAIN);
    lv_obj_set_style_border_width(brightness_slider, 0, LV_PART_MAIN);

    // Filled (indicator) portion
    lv_obj_set_style_bg_color(brightness_slider, lv_color_make(0x00, 0xFF, 0x00), LV_PART_INDICATOR);
    lv_obj_set_style_radius(brightness_slider, 8, LV_PART_INDICATOR);

    // Knob: large enough for comfortable touch
    lv_obj_set_style_bg_color(brightness_slider, lv_color_make(0x00, 0xFF, 0x00), LV_PART_KNOB);
    lv_obj_set_style_radius(brightness_slider, LV_RADIUS_CIRCLE, LV_PART_KNOB);
    lv_obj_set_style_pad_all(brightness_slider, 10, LV_PART_KNOB);
    lv_obj_set_style_border_width(brightness_slider, 0, LV_PART_KNOB);

    lv_obj_add_event_cb(brightness_slider, on_brightness_changed, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_add_event_cb(brightness_slider, on_slider_released,    LV_EVENT_RELEASED,      NULL);

    // Separator
    lv_obj_t *sep = lv_obj_create(settings_screen);
    lv_obj_set_size(sep, 380, 1);
    lv_obj_set_style_bg_color(sep, lv_color_black(), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(sep, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(sep, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(sep, 0, LV_PART_MAIN);
    lv_obj_align(sep, LV_ALIGN_TOP_MID, 0, 222);

    // Watch Face row: label left, state label + toggle right
    lv_obj_t *face_row = lv_obj_create(settings_screen);
    lv_obj_set_size(face_row, 380, 40);
    lv_obj_set_style_bg_opa(face_row, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(face_row, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(face_row, 0, LV_PART_MAIN);
    lv_obj_clear_flag(face_row, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_align(face_row, LV_ALIGN_TOP_MID, 0, 232);

    lv_obj_t *face_lbl = lv_label_create(face_row);
    lv_obj_set_style_text_color(face_lbl, lv_color_make(0x00, 0xAA, 0x00), LV_PART_MAIN);
    lv_obj_set_style_text_font(face_lbl, &lv_font_montserrat_20, LV_PART_MAIN);
    lv_label_set_text(face_lbl, "Watch Face");
    lv_obj_align(face_lbl, LV_ALIGN_LEFT_MID, 0, 0);

    face_val_label = lv_label_create(face_row);
    lv_obj_set_style_text_color(face_val_label, lv_color_make(0x00, 0xAA, 0x00), LV_PART_MAIN);
    lv_obj_set_style_text_font(face_val_label, &lv_font_montserrat_20, LV_PART_MAIN);
    lv_label_set_text(face_val_label, "Digital");
    lv_obj_align(face_val_label, LV_ALIGN_RIGHT_MID, -80, 0);

    face_switch = lv_switch_create(face_row);
    lv_obj_set_size(face_switch, 70, 34);
    lv_obj_set_style_bg_color(face_switch, lv_color_make(0x00, 0x44, 0x00), LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_bg_color(face_switch, lv_color_make(0x00, 0xCC, 0x66), LV_PART_MAIN | LV_STATE_CHECKED);
    lv_obj_add_event_cb(face_switch, on_face_changed, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_align(face_switch, LV_ALIGN_RIGHT_MID, 0, 0);

    // Time format row — visible only when Digital face is active
    hour_format_row = lv_obj_create(settings_screen);
    lv_obj_set_size(hour_format_row, 380, 40);
    lv_obj_set_style_bg_opa(hour_format_row, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(hour_format_row, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(hour_format_row, 0, LV_PART_MAIN);
    lv_obj_clear_flag(hour_format_row, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_align(hour_format_row, LV_ALIGN_TOP_MID, 0, 280);

    lv_obj_t *hf_lbl = lv_label_create(hour_format_row);
    lv_obj_set_style_text_color(hf_lbl, lv_color_make(0x00, 0xAA, 0x00), LV_PART_MAIN);
    lv_obj_set_style_text_font(hf_lbl, &lv_font_montserrat_20, LV_PART_MAIN);
    lv_label_set_text(hf_lbl, "Time Format");
    lv_obj_align(hf_lbl, LV_ALIGN_LEFT_MID, 0, 0);

    hour_format_val_label = lv_label_create(hour_format_row);
    lv_obj_set_style_text_color(hour_format_val_label, lv_color_make(0x00, 0xAA, 0x00), LV_PART_MAIN);
    lv_obj_set_style_text_font(hour_format_val_label, &lv_font_montserrat_20, LV_PART_MAIN);
    lv_label_set_text(hour_format_val_label, "12h");
    lv_obj_align(hour_format_val_label, LV_ALIGN_RIGHT_MID, -80, 0);

    hour_format_switch = lv_switch_create(hour_format_row);
    lv_obj_set_size(hour_format_switch, 70, 34);
    lv_obj_set_style_bg_color(hour_format_switch, lv_color_make(0x00, 0x44, 0x00), LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_bg_color(hour_format_switch, lv_color_make(0x00, 0xCC, 0x66), LV_PART_MAIN | LV_STATE_CHECKED);
    lv_obj_add_state(hour_format_switch, LV_STATE_CHECKED);  // default 12h
    lv_obj_add_event_cb(hour_format_switch, on_hour_format_changed, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_align(hour_format_switch, LV_ALIGN_RIGHT_MID, 0, 0);

    // Display AM/PM row — visible only when Digital face is active
    ampm_row = lv_obj_create(settings_screen);
    lv_obj_set_size(ampm_row, 380, 40);
    lv_obj_set_style_bg_opa(ampm_row, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(ampm_row, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(ampm_row, 0, LV_PART_MAIN);
    lv_obj_clear_flag(ampm_row, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_align(ampm_row, LV_ALIGN_TOP_MID, 0, 328);

    lv_obj_t *ampm_lbl = lv_label_create(ampm_row);
    lv_obj_set_style_text_color(ampm_lbl, lv_color_make(0x00, 0xAA, 0x00), LV_PART_MAIN);
    lv_obj_set_style_text_font(ampm_lbl, &lv_font_montserrat_20, LV_PART_MAIN);
    lv_label_set_text(ampm_lbl, "Display AM/PM");
    lv_obj_align(ampm_lbl, LV_ALIGN_LEFT_MID, 0, 0);

    ampm_switch = lv_switch_create(ampm_row);
    lv_obj_set_size(ampm_switch, 70, 34);
    lv_obj_set_style_bg_color(ampm_switch, lv_color_make(0x00, 0x44, 0x00), LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_bg_color(ampm_switch, lv_color_make(0x00, 0xCC, 0x66), LV_PART_MAIN | LV_STATE_CHECKED);
    lv_obj_add_state(ampm_switch, LV_STATE_CHECKED);  // default on
    lv_obj_add_event_cb(ampm_switch, on_ampm_changed, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_align(ampm_switch, LV_ALIGN_RIGHT_MID, 0, 0);

    // Display Seconds row — visible only when Digital face is active
    secs_row = lv_obj_create(settings_screen);
    lv_obj_set_size(secs_row, 380, 40);
    lv_obj_set_style_bg_opa(secs_row, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(secs_row, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(secs_row, 0, LV_PART_MAIN);
    lv_obj_clear_flag(secs_row, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_align(secs_row, LV_ALIGN_TOP_MID, 0, 376);

    lv_obj_t *secs_lbl = lv_label_create(secs_row);
    lv_obj_set_style_text_color(secs_lbl, lv_color_make(0x00, 0xAA, 0x00), LV_PART_MAIN);
    lv_obj_set_style_text_font(secs_lbl, &lv_font_montserrat_20, LV_PART_MAIN);
    lv_label_set_text(secs_lbl, "Display Seconds");
    lv_obj_align(secs_lbl, LV_ALIGN_LEFT_MID, 0, 0);

    secs_switch = lv_switch_create(secs_row);
    lv_obj_set_size(secs_switch, 70, 34);
    lv_obj_set_style_bg_color(secs_switch, lv_color_make(0x00, 0x44, 0x00), LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_bg_color(secs_switch, lv_color_make(0x00, 0xCC, 0x66), LV_PART_MAIN | LV_STATE_CHECKED);
    lv_obj_add_state(secs_switch, LV_STATE_CHECKED);  // default on
    lv_obj_add_event_cb(secs_switch, on_secs_changed, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_align(secs_switch, LV_ALIGN_RIGHT_MID, 0, 0);

    // Show Day row
    lv_obj_t *show_day_row = lv_obj_create(settings_screen);
    lv_obj_set_size(show_day_row, 380, 40);
    lv_obj_set_style_bg_opa(show_day_row, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(show_day_row, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(show_day_row, 0, LV_PART_MAIN);
    lv_obj_clear_flag(show_day_row, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_align(show_day_row, LV_ALIGN_TOP_MID, 0, 424);
    register_shiftable(show_day_row, 424);

    lv_obj_t *show_day_lbl = lv_label_create(show_day_row);
    lv_obj_set_style_text_color(show_day_lbl, lv_color_make(0x00, 0xAA, 0x00), LV_PART_MAIN);
    lv_obj_set_style_text_font(show_day_lbl, &lv_font_montserrat_20, LV_PART_MAIN);
    lv_label_set_text(show_day_lbl, "Show Day");
    lv_obj_align(show_day_lbl, LV_ALIGN_LEFT_MID, 0, 0);

    show_day_switch = lv_switch_create(show_day_row);
    lv_obj_set_size(show_day_switch, 70, 34);
    lv_obj_set_style_bg_color(show_day_switch, lv_color_make(0x00, 0x44, 0x00), LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_bg_color(show_day_switch, lv_color_make(0x00, 0xCC, 0x66), LV_PART_MAIN | LV_STATE_CHECKED);
    lv_obj_add_state(show_day_switch, LV_STATE_CHECKED);  // default on
    lv_obj_add_event_cb(show_day_switch, on_show_day_changed, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_align(show_day_switch, LV_ALIGN_RIGHT_MID, 0, 0);

    // Show Date row
    lv_obj_t *show_date_row = lv_obj_create(settings_screen);
    lv_obj_set_size(show_date_row, 380, 40);
    lv_obj_set_style_bg_opa(show_date_row, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(show_date_row, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(show_date_row, 0, LV_PART_MAIN);
    lv_obj_clear_flag(show_date_row, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_align(show_date_row, LV_ALIGN_TOP_MID, 0, 472);
    register_shiftable(show_date_row, 472);

    lv_obj_t *show_date_lbl = lv_label_create(show_date_row);
    lv_obj_set_style_text_color(show_date_lbl, lv_color_make(0x00, 0xAA, 0x00), LV_PART_MAIN);
    lv_obj_set_style_text_font(show_date_lbl, &lv_font_montserrat_20, LV_PART_MAIN);
    lv_label_set_text(show_date_lbl, "Show Date");
    lv_obj_align(show_date_lbl, LV_ALIGN_LEFT_MID, 0, 0);

    show_date_switch = lv_switch_create(show_date_row);
    lv_obj_set_size(show_date_switch, 70, 34);
    lv_obj_set_style_bg_color(show_date_switch, lv_color_make(0x00, 0x44, 0x00), LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_bg_color(show_date_switch, lv_color_make(0x00, 0xCC, 0x66), LV_PART_MAIN | LV_STATE_CHECKED);
    lv_obj_add_state(show_date_switch, LV_STATE_CHECKED);  // default on
    lv_obj_add_event_cb(show_date_switch, on_show_date_changed, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_align(show_date_switch, LV_ALIGN_RIGHT_MID, 0, 0);

    // Vibrate row
    lv_obj_t *vibrate_row = lv_obj_create(settings_screen);
    lv_obj_set_size(vibrate_row, 380, 40);
    lv_obj_set_style_bg_opa(vibrate_row, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(vibrate_row, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(vibrate_row, 0, LV_PART_MAIN);
    lv_obj_clear_flag(vibrate_row, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_align(vibrate_row, LV_ALIGN_TOP_MID, 0, 520);
    register_shiftable(vibrate_row, 520);

    lv_obj_t *vibrate_lbl = lv_label_create(vibrate_row);
    lv_obj_set_style_text_color(vibrate_lbl, lv_color_make(0x00, 0xAA, 0x00), LV_PART_MAIN);
    lv_obj_set_style_text_font(vibrate_lbl, &lv_font_montserrat_20, LV_PART_MAIN);
    lv_label_set_text(vibrate_lbl, "Vibrate");
    lv_obj_align(vibrate_lbl, LV_ALIGN_LEFT_MID, 0, 0);

    vibrate_switch = lv_switch_create(vibrate_row);
    lv_obj_set_size(vibrate_switch, 70, 34);
    lv_obj_set_style_bg_color(vibrate_switch, lv_color_make(0x00, 0x44, 0x00), LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_bg_color(vibrate_switch, lv_color_make(0x00, 0xCC, 0x66), LV_PART_MAIN | LV_STATE_CHECKED);
    // default off — do not add LV_STATE_CHECKED
    lv_obj_add_event_cb(vibrate_switch, on_vibrate_changed, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_align(vibrate_switch, LV_ALIGN_RIGHT_MID, 0, 0);

    // Separator before dim timer section
    lv_obj_t *sep2 = lv_obj_create(settings_screen);
    lv_obj_set_size(sep2, 380, 1);
    lv_obj_set_style_bg_color(sep2, lv_color_black(), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(sep2, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(sep2, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(sep2, 0, LV_PART_MAIN);
    lv_obj_align(sep2, LV_ALIGN_TOP_MID, 0, 568);
    register_shiftable(sep2, 568);

    // Dim Timer row: label on left, dropdown on right
    lv_obj_t *dim_row = lv_obj_create(settings_screen);
    lv_obj_set_size(dim_row, 380, 40);
    lv_obj_set_style_bg_opa(dim_row, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(dim_row, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(dim_row, 0, LV_PART_MAIN);
    lv_obj_clear_flag(dim_row, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_align(dim_row, LV_ALIGN_TOP_MID, 0, 578);
    register_shiftable(dim_row, 578);

    lv_obj_t *dim_lbl = lv_label_create(dim_row);
    lv_obj_set_style_text_color(dim_lbl, lv_color_make(0x00, 0xAA, 0x00), LV_PART_MAIN);
    lv_obj_set_style_text_font(dim_lbl, &lv_font_montserrat_20, LV_PART_MAIN);
    lv_label_set_text(dim_lbl, "Dim Timer");
    lv_obj_align(dim_lbl, LV_ALIGN_LEFT_MID, 0, 0);

    dim_dropdown = lv_dropdown_create(dim_row);
    lv_dropdown_set_options(dim_dropdown, "OFF\n5 Seconds\n30 Seconds\n1 Minute\n5 Minutes");
    lv_dropdown_set_selected(dim_dropdown, 0);
    lv_obj_set_size(dim_dropdown, 185, 34);
    lv_obj_set_style_text_font(dim_dropdown, &lv_font_montserrat_16, LV_PART_MAIN);
    lv_obj_set_style_bg_color(dim_dropdown, lv_color_black(), LV_PART_MAIN);
    lv_obj_set_style_text_color(dim_dropdown, lv_color_make(0x00, 0xFF, 0x00), LV_PART_MAIN);
    lv_obj_set_style_border_color(dim_dropdown, lv_color_make(0x00, 0x55, 0x00), LV_PART_MAIN);
    lv_obj_set_style_border_width(dim_dropdown, 1, LV_PART_MAIN);
    // Style the drop-down list
    lv_obj_t *dd_list = lv_dropdown_get_list(dim_dropdown);
    lv_obj_set_style_bg_color(dd_list, lv_color_black(), LV_PART_MAIN);
    lv_obj_set_style_text_color(dd_list, lv_color_make(0x00, 0xFF, 0x00), LV_PART_MAIN);
    lv_obj_set_style_text_font(dd_list, &lv_font_montserrat_16, LV_PART_MAIN);
    lv_obj_set_style_border_color(dd_list, lv_color_make(0x00, 0x55, 0x00), LV_PART_MAIN);
    lv_obj_add_event_cb(dim_dropdown, on_dim_timeout_changed, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_align(dim_dropdown, LV_ALIGN_RIGHT_MID, 0, 0);

    // Dimmed Brightness row: label on left, percentage on right
    lv_obj_t *dbr_row = lv_obj_create(settings_screen);
    lv_obj_set_size(dbr_row, 380, 30);
    lv_obj_set_style_bg_opa(dbr_row, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(dbr_row, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(dbr_row, 0, LV_PART_MAIN);
    lv_obj_clear_flag(dbr_row, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_align(dbr_row, LV_ALIGN_TOP_MID, 0, 630);
    register_shiftable(dbr_row, 630);

    lv_obj_t *dbr_lbl = lv_label_create(dbr_row);
    lv_obj_set_style_text_color(dbr_lbl, lv_color_make(0x00, 0xAA, 0x00), LV_PART_MAIN);
    lv_obj_set_style_text_font(dbr_lbl, &lv_font_montserrat_20, LV_PART_MAIN);
    lv_label_set_text(dbr_lbl, "Dimmed");
    lv_obj_align(dbr_lbl, LV_ALIGN_LEFT_MID, 0, 0);

    dim_brightness_val_label = lv_label_create(dbr_row);
    lv_obj_set_style_text_color(dim_brightness_val_label, lv_color_make(0x00, 0xFF, 0x00), LV_PART_MAIN);
    lv_obj_set_style_text_font(dim_brightness_val_label, &lv_font_montserrat_20, LV_PART_MAIN);
    int init_pct = (int)s_dim_brightness * 100 / (int)DEVICE_MAX_BRIGHTNESS_LEVEL;
    lv_label_set_text_fmt(dim_brightness_val_label, "%d%%", init_pct);
    lv_obj_align(dim_brightness_val_label, LV_ALIGN_RIGHT_MID, 0, 0);

    // Dimmed Brightness slider
    dim_brightness_slider = lv_slider_create(settings_screen);
    lv_obj_set_size(dim_brightness_slider, 320, 50);
    lv_obj_align(dim_brightness_slider, LV_ALIGN_TOP_MID, 0, 672);
    register_shiftable(dim_brightness_slider, 672);
    lv_slider_set_range(dim_brightness_slider, 1, DEVICE_MAX_BRIGHTNESS_LEVEL);
    lv_slider_set_value(dim_brightness_slider, s_dim_brightness, LV_ANIM_OFF);

    lv_obj_set_style_bg_color(dim_brightness_slider, lv_color_black(), LV_PART_MAIN);
    lv_obj_set_style_radius(dim_brightness_slider, 8, LV_PART_MAIN);
    lv_obj_set_style_border_width(dim_brightness_slider, 0, LV_PART_MAIN);
    lv_obj_set_style_bg_color(dim_brightness_slider, lv_color_make(0x00, 0xFF, 0x00), LV_PART_INDICATOR);
    lv_obj_set_style_radius(dim_brightness_slider, 8, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(dim_brightness_slider, lv_color_make(0x00, 0xFF, 0x00), LV_PART_KNOB);
    lv_obj_set_style_radius(dim_brightness_slider, LV_RADIUS_CIRCLE, LV_PART_KNOB);
    lv_obj_set_style_pad_all(dim_brightness_slider, 10, LV_PART_KNOB);
    lv_obj_set_style_border_width(dim_brightness_slider, 0, LV_PART_KNOB);

    lv_obj_add_event_cb(dim_brightness_slider, on_dim_brightness_changed, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_add_event_cb(dim_brightness_slider, on_slider_released,         LV_EVENT_RELEASED,      NULL);

    screenoff_dropdown=idle_row("Screen Off","60 secs\n300 secs\nNever",730,on_screenoff_timeout_changed);
    autolock_dropdown=idle_row("Auto Lock","300 secs\n3600 secs\nNever",777,on_autolock_timeout_changed);
    refresh_idle_dropdowns();

    // CPU Frequency row: label on left, dropdown on right
    lv_obj_t *cpu_row = lv_obj_create(settings_screen);
    lv_obj_set_size(cpu_row, 380, 40);
    lv_obj_set_style_bg_opa(cpu_row, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(cpu_row, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(cpu_row, 0, LV_PART_MAIN);
    lv_obj_clear_flag(cpu_row, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_align(cpu_row, LV_ALIGN_TOP_MID, 0, 778);
    register_shiftable(cpu_row, 778);

    cpu_lbl = lv_label_create(cpu_row);
    lv_obj_set_style_text_color(cpu_lbl, lv_color_make(0x00, 0xAA, 0x00), LV_PART_MAIN);
    lv_obj_set_style_text_font(cpu_lbl, &lv_font_montserrat_20, LV_PART_MAIN);
    lv_label_set_text(cpu_lbl, "CPU Frequency");
    lv_obj_align(cpu_lbl, LV_ALIGN_LEFT_MID, 0, 0);

    cpu_dropdown = lv_dropdown_create(cpu_row);
    lv_dropdown_set_options(cpu_dropdown, "80 MHz\n160 MHz\n240 MHz\nAuto");
    lv_dropdown_set_selected(cpu_dropdown, 2);
    lv_obj_set_size(cpu_dropdown, 185, 34);
    lv_obj_set_style_text_font(cpu_dropdown, &lv_font_montserrat_16, LV_PART_MAIN);
    lv_obj_set_style_bg_color(cpu_dropdown, lv_color_black(), LV_PART_MAIN);
    lv_obj_set_style_text_color(cpu_dropdown, lv_color_make(0x00, 0xFF, 0x00), LV_PART_MAIN);
    lv_obj_set_style_border_color(cpu_dropdown, lv_color_make(0x00, 0x55, 0x00), LV_PART_MAIN);
    lv_obj_set_style_border_width(cpu_dropdown, 1, LV_PART_MAIN);
    // Style the drop-down list
    lv_obj_t *cpu_list = lv_dropdown_get_list(cpu_dropdown);
    lv_obj_set_style_bg_color(cpu_list, lv_color_black(), LV_PART_MAIN);
    lv_obj_set_style_text_color(cpu_list, lv_color_make(0x00, 0xFF, 0x00), LV_PART_MAIN);
    lv_obj_set_style_text_font(cpu_list, &lv_font_montserrat_16, LV_PART_MAIN);
    lv_obj_set_style_border_color(cpu_list, lv_color_make(0x00, 0x55, 0x00), LV_PART_MAIN);
    lv_obj_add_event_cb(cpu_dropdown, on_cpu_frequency_changed, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_align(cpu_dropdown, LV_ALIGN_RIGHT_MID, 0, 0);

    // Retain the motion_wake key for existing watches.
    lv_obj_t *motion_row = lv_obj_create(settings_screen);
    lv_obj_set_size(motion_row, 380, 40);
    lv_obj_set_style_bg_opa(motion_row, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(motion_row, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(motion_row, 0, LV_PART_MAIN);
    lv_obj_clear_flag(motion_row, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_align(motion_row, LV_ALIGN_TOP_MID, 0, 826);
    register_shiftable(motion_row, 826);

    lv_obj_t *motion_lbl = lv_label_create(motion_row);
    lv_obj_set_style_text_color(motion_lbl, lv_color_make(0x00, 0xAA, 0x00), LV_PART_MAIN);
    lv_obj_set_style_text_font(motion_lbl, &lv_font_montserrat_20, LV_PART_MAIN);
    lv_label_set_text(motion_lbl, "Motion Wake");
    lv_obj_align(motion_lbl, LV_ALIGN_LEFT_MID, 0, 0);

    motion_wake_val_label = lv_label_create(motion_row);
    lv_obj_set_style_text_color(motion_wake_val_label, lv_color_make(0x00, 0xAA, 0x00), LV_PART_MAIN);
    lv_obj_set_style_text_font(motion_wake_val_label, &lv_font_montserrat_20, LV_PART_MAIN);
    lv_label_set_text(motion_wake_val_label, "On");
    lv_obj_align(motion_wake_val_label, LV_ALIGN_RIGHT_MID, -80, 0);

    motion_wake_switch = lv_switch_create(motion_row);
    lv_obj_set_size(motion_wake_switch, 70, 34);
    lv_obj_set_style_bg_color(motion_wake_switch, lv_color_make(0x00, 0x44, 0x00), LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_bg_color(motion_wake_switch, lv_color_make(0x00, 0xCC, 0x66), LV_PART_MAIN | LV_STATE_CHECKED);
    // Default ON so wrist-raise brightens out of the box — matches the
    // smartwatch behaviour most users expect.
    lv_obj_add_state(motion_wake_switch, LV_STATE_CHECKED);
    lv_obj_add_event_cb(motion_wake_switch, on_motion_wake_changed, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_align(motion_wake_switch, LV_ALIGN_RIGHT_MID, 0, 0);

    create_power_save_row();
    // Date & Time is a system tool, also reachable from Tools.
    manager_row("Date & Time",900,[](lv_event_t*){date_time_screen_show_from_settings();});

    // ---- Screenshot section -------------------------------------------------
    // Long-press anywhere captures the active screen to /Screenshots on SD.
    // The toggle is greyed and forced off whenever the card isn't mounted —
    // settings_screen_apply_sd_state() does that bookkeeping, called both
    // here at boot and from main.cpp whenever the SD state changes.

    // Separator
    lv_obj_t *sep_ss = lv_obj_create(settings_screen);
    lv_obj_set_size(sep_ss, 380, 1);
    lv_obj_set_style_bg_color(sep_ss, lv_color_black(), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(sep_ss, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(sep_ss, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(sep_ss, 0, LV_PART_MAIN);
    lv_obj_align(sep_ss, LV_ALIGN_TOP_MID, 0, 1178);
    register_shiftable(sep_ss, 1178);

    screenshot_row = lv_obj_create(settings_screen);
    lv_obj_set_size(screenshot_row, 380, 40);
    lv_obj_set_style_bg_opa(screenshot_row, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(screenshot_row, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(screenshot_row, 0, LV_PART_MAIN);
    lv_obj_clear_flag(screenshot_row, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_align(screenshot_row, LV_ALIGN_TOP_MID, 0, 1192);
    register_shiftable(screenshot_row, 1192);

    lv_obj_t *ss_lbl = lv_label_create(screenshot_row);
    lv_obj_set_style_text_color(ss_lbl, lv_color_make(0x00, 0xAA, 0x00), LV_PART_MAIN);
    lv_obj_set_style_text_font(ss_lbl, &lv_font_montserrat_20, LV_PART_MAIN);
    lv_label_set_text(ss_lbl, "Screenshot long press");
    lv_obj_align(ss_lbl, LV_ALIGN_LEFT_MID, 0, 0);

    screenshot_val_label = lv_label_create(screenshot_row);
    lv_obj_set_style_text_color(screenshot_val_label, lv_color_make(0x00, 0xAA, 0x00), LV_PART_MAIN);
    lv_obj_set_style_text_font(screenshot_val_label, &lv_font_montserrat_20, LV_PART_MAIN);
    lv_label_set_text(screenshot_val_label, "Off");
    lv_obj_align(screenshot_val_label, LV_ALIGN_RIGHT_MID, -80, 0);

    screenshot_switch = lv_switch_create(screenshot_row);
    lv_obj_set_size(screenshot_switch, 70, 34);
    lv_obj_set_style_bg_color(screenshot_switch, lv_color_make(0x00, 0x44, 0x00), LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_bg_color(screenshot_switch, lv_color_make(0x00, 0xCC, 0x66), LV_PART_MAIN | LV_STATE_CHECKED);
    lv_obj_add_event_cb(screenshot_switch, on_screenshot_changed, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_align(screenshot_switch, LV_ALIGN_RIGHT_MID, 0, 0);

    // Hint — explains the 3 s threshold + where the files land.
    screenshot_hint = lv_label_create(settings_screen);
    lv_obj_set_style_text_color(screenshot_hint, lv_color_make(0x00, 0x66, 0x00), LV_PART_MAIN);
    lv_obj_set_style_text_font(screenshot_hint, &lv_font_montserrat_14, LV_PART_MAIN);
    lv_obj_set_style_text_align(screenshot_hint, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
    lv_obj_set_width(screenshot_hint, 360);
    lv_label_set_long_mode(screenshot_hint, LV_LABEL_LONG_WRAP);
    lv_label_set_text(screenshot_hint,
        "Hold any point for 3 seconds to save a screenshot to "
        "/Screenshots on the SD card. Requires a mounted SD.");
    lv_obj_align(screenshot_hint, LV_ALIGN_TOP_MID, 0, 1238);
    register_shiftable(screenshot_hint, 1238);

    // Reflect the current SD state in the row's interactability + checked
    // state. Boot order matters here — instance.isCardReady() may flip
    // later, but settings_screen_apply_sd_state() is also called from
    // main.cpp on every SD-state edge so the row stays in sync.
    create_manager_rows();
    // Collapse hidden face rows after all rows are registered.
    apply_layout();
    settings_screen_apply_sd_state();
}

bool settings_screen_is_active()
{
    return lv_screen_active()==settings_screen || (power_details && lv_screen_active()==power_details);
}

void settings_screen_show()
{
    main_loop_request_lvgl_priority(12);
    refresh_cpu_selection();
    refresh_idle_dropdowns();
    refresh_pin_action();
    // Refresh percentage label to match current slider position
    int pct = (int)s_brightness * 100 / (int)DEVICE_MAX_BRIGHTNESS_LEVEL;
    lv_label_set_text_fmt(brightness_val_label, "%d%%", pct);

    lv_scr_load(settings_screen);
}

// Rewrite /Settings/settings.txt with the current widget states. Called from
// every on_*_changed callback. No-op if no SD is mounted or if a load is in
// progress (so applying loaded values doesn't write the file we just read).
static void settings_text(StorageText& f){
    f.printf("brightness=%d\n",      (int)s_brightness);
    f.printf("analog_face=%d\n",     lv_obj_has_state(face_switch,        LV_STATE_CHECKED) ? 1 : 0);
    f.printf("format_12h=%d\n",      lv_obj_has_state(hour_format_switch, LV_STATE_CHECKED) ? 1 : 0);
    f.printf("show_ampm=%d\n",       lv_obj_has_state(ampm_switch,        LV_STATE_CHECKED) ? 1 : 0);
    f.printf("show_secs=%d\n",       lv_obj_has_state(secs_switch,        LV_STATE_CHECKED) ? 1 : 0);
    f.printf("show_day=%d\n",        lv_obj_has_state(show_day_switch,    LV_STATE_CHECKED) ? 1 : 0);
    f.printf("show_date=%d\n",       lv_obj_has_state(show_date_switch,   LV_STATE_CHECKED) ? 1 : 0);
    f.printf("vibrate=%d\n",         lv_obj_has_state(vibrate_switch,     LV_STATE_CHECKED) ? 1 : 0);
    f.printf("dim_timeout_idx=%lu\n",(unsigned long)lv_dropdown_get_selected(dim_dropdown));
    f.printf("screenoff_idle_secs=%lu\n",(unsigned long)(power_get_screenoff_timeout()/1000));
    f.printf("autolock_idle_secs=%lu\n",(unsigned long)(power_get_autolock_timeout()/1000));
    f.printf("dim_brightness=%d\n",  (int)s_dim_brightness);
    f.printf("motion_wake=%d\n",     lv_obj_has_state(motion_wake_switch, LV_STATE_CHECKED) ? 1 : 0);
    f.printf("screenshot=%d\n",      lv_obj_has_state(screenshot_switch,  LV_STATE_CHECKED) ? 1 : 0);
}
// A small internal fallback for presentation settings, not a second SD
// owner. Keep PIN, Vault, radio, screenshot and power/security policies in
// their existing storage paths. SD remains authoritative when readable.
struct UiFallback {
    uint32_t version,flags,brightness,dim_brightness,dim_index;
};
static UiFallback ui_fallback_value(){
    uint32_t flags=0;
    lv_obj_t* const switches[]={face_switch,hour_format_switch,ampm_switch,secs_switch,show_day_switch,show_date_switch,vibrate_switch};
    for(unsigned i=0;i<sizeof(switches)/sizeof(*switches);++i)
        if(lv_obj_has_state(switches[i],LV_STATE_CHECKED))flags|=1u<<i;
    return {1,flags,uint32_t(s_brightness),uint32_t(s_dim_brightness),lv_dropdown_get_selected(dim_dropdown)};
}
static void save_ui_fallback(){
    if(!settings_screen)return;
    auto next=ui_fallback_value();
    Preferences pref;if(!pref.begin("watch-ui",false))return;
    UiFallback before{};
    if(pref.getBytesLength("fallback")!=sizeof(before)||pref.getBytes("fallback",&before,sizeof(before))!=sizeof(before)||memcmp(&before,&next,sizeof(next))){
        pref.putBytes("fallback",&next,sizeof(next));
    }
    pref.end();
}
static void settings_save_to_sd()
{
    if(g_loading)return;
    save_ui_fallback();
    if(!storage_stats().accepting||usb_sd_is_running())return;
    StorageText f;settings_text(f);f.commit(SETTINGS_PATH,StorageMode::Replace);
}
void settings_backup_begin(){g_loading=true;}
bool settings_backup_end(){
    g_loading=false;
    StorageText f;settings_text(f);
    if(!f.data()||!f.size())return false;
    StorageAccess lease;if(!lease)return false;
    const char* tmp="/Settings/settings.restore.tmp";
    const char* bak="/Settings/settings.restore.bak";
    // Never overwrite a previous recovery file after an interrupted publish.
    if(SD.exists(bak))return false;
    SD.remove(tmp);auto file=SD.open(tmp,FILE_WRITE);
    if(!file)return false;
    bool ok=file.write(reinterpret_cast<const uint8_t*>(f.data()),f.size())==f.size();file.flush();file.close();
    if(!ok){SD.remove(tmp);return false;}
    bool had=SD.exists(SETTINGS_PATH);
    if(had&&!SD.rename(SETTINGS_PATH,bak)){SD.remove(tmp);return false;}
    if(!SD.rename(tmp,SETTINGS_PATH)){if(had)SD.rename(bak,SETTINGS_PATH);SD.remove(tmp);return false;}
    if(had)SD.remove(bak);save_ui_fallback();return true;
}

// Helpers for the load() switch/dropdown application
static void apply_switch(lv_obj_t *sw, bool checked)
{
    if (checked) lv_obj_add_state(sw, LV_STATE_CHECKED);
    else         lv_obj_clear_state(sw, LV_STATE_CHECKED);
}

static void restore_ui_fallback(){
    Preferences pref;UiFallback data{};
    if(!pref.begin("watch-ui",true))return;
    const bool valid=pref.getBytesLength("fallback")==sizeof(data)&&pref.getBytes("fallback",&data,sizeof(data))==sizeof(data);
    pref.end();
    if(!valid||data.version!=1||data.flags>127||!data.brightness||data.brightness>DEVICE_MAX_BRIGHTNESS_LEVEL||
        !data.dim_brightness||data.dim_brightness>DEVICE_MAX_BRIGHTNESS_LEVEL||
        data.dim_index>=sizeof(DIM_TIMEOUT_MS)/sizeof(*DIM_TIMEOUT_MS))return;
    // Apply via the same UI callbacks without triggering writes.
    const bool was_loading=g_loading;g_loading=true;
    lv_obj_t* const switches[]={face_switch,hour_format_switch,ampm_switch,secs_switch,show_day_switch,show_date_switch,vibrate_switch};
    const lv_event_cb_t changes[]={on_face_changed,on_hour_format_changed,on_ampm_changed,on_secs_changed,on_show_day_changed,on_show_date_changed,on_vibrate_changed};
    for(unsigned i=0;i<sizeof(switches)/sizeof(*switches);++i){apply_switch(switches[i],(data.flags&(1u<<i))!=0);changes[i](nullptr);}
    lv_slider_set_value(brightness_slider,data.brightness,LV_ANIM_OFF);on_brightness_changed(nullptr);
    lv_slider_set_value(dim_brightness_slider,data.dim_brightness,LV_ANIM_OFF);on_dim_brightness_changed(nullptr);
    lv_dropdown_set_selected(dim_dropdown,data.dim_index);on_dim_timeout_changed(nullptr);
    g_loading=was_loading;
}
void settings_screen_load()
{
    // Power/security preferences live in internal NVS even without an SD card.
    // SD settings are a migration/backup fallback when no saved NVS value exists.
    uint32_t saved_off=UINT32_MAX,saved_lock=UINT32_MAX;
    Preferences p;
    if(p.begin("watchidle",true)){
        power_set_save_enabled(p.getUInt("powersave",0)==1);
        PowerOptions opt;
        const auto minutes=p.getUInt("save_minutes",15);
        if(PowerOptions::valid(minutes))opt.minutes=minutes;
        opt.adaptive_cpu=p.getUInt("save_cpu",0)==1;
        opt.polling=p.getUInt("save_poll",1)==1;
        opt.wifi=p.getUInt("save_wifi",1)==1;
        opt.bluetooth=p.getUInt("save_ble",1)==1;
        opt.nfc=p.getUInt("save_nfc",1)==1;
        opt.gps=p.getUInt("save_gps",1)==1;
        opt.lora_rx=p.getUInt("save_lora_rx",0)==1;
        power_set_options(opt);
        saved_off=p.getUInt("screenoff",UINT32_MAX);
        saved_lock=p.getUInt("autolock",UINT32_MAX);
        p.end();
    }
    const bool have_off=valid_idle(saved_off,SCREENOFF_TIMEOUT_MS);
    const bool have_lock=valid_idle(saved_lock,AUTOLOCK_TIMEOUT_MS);
    power_set_screenoff_timeout(have_off?saved_off:POWER_DEFAULT_SCREENOFF_MS,millis());
    power_set_autolock_timeout(have_lock?saved_lock:POWER_DEFAULT_AUTOLOCK_MS,millis());
    refresh_idle_dropdowns();
    restore_ui_fallback();
    StorageAccess sd_access;
    if (!sd_access||!instance.isCardReady()) return;
    // Recover the previous complete settings file if power was interrupted
    // between the two atomic directory renames during restore.
    if(!SD.exists(SETTINGS_PATH)&&SD.exists("/Settings/settings.restore.bak"))SD.rename("/Settings/settings.restore.bak",SETTINGS_PATH);
    if (!SD.exists(SETTINGS_PATH)) return;

    File f = SD.open(SETTINGS_PATH, FILE_READ);
    if (!f) return;

    g_loading = true;

    while (f.available()) {
        String line = f.readStringUntil('\n');
        line.trim();
        int eq = line.indexOf('=');
        if (eq <= 0) continue;
        String key = line.substring(0, eq);
        long   v   = line.substring(eq + 1).toInt();
        bool   b   = (v != 0);

        if (key == "brightness") {
            if (v < 1) v = 1;
            if (v > DEVICE_MAX_BRIGHTNESS_LEVEL) v = DEVICE_MAX_BRIGHTNESS_LEVEL;
            s_brightness = (int32_t)v;
            lv_slider_set_value(brightness_slider, v, LV_ANIM_OFF);
            instance.setBrightness((uint8_t)v);
            int pct = (int)v * 100 / (int)DEVICE_MAX_BRIGHTNESS_LEVEL;
            lv_label_set_text_fmt(brightness_val_label, "%d%%", pct);
        } else if (key == "analog_face") {
            apply_switch(face_switch, b);
            lv_label_set_text(face_val_label, b ? "Analog" : "Digital");
            // Honour the saved face state both for the clock and for the
            // settings-screen layout reflow.
            apply_layout();
            clock_screen_set_analog_face(b);
        } else if (key == "format_12h") {
            apply_switch(hour_format_switch, b);
            lv_label_set_text(hour_format_val_label, b ? "12h" : "24h");
            clock_screen_set_12h(b);
        } else if (key == "show_ampm") {
            apply_switch(ampm_switch, b);
            clock_screen_set_show_ampm(b);
        } else if (key == "show_secs") {
            apply_switch(secs_switch, b);
            clock_screen_set_show_secs(b);
        } else if (key == "show_day") {
            apply_switch(show_day_switch, b);
            clock_screen_set_show_day(b);
        } else if (key == "show_date") {
            apply_switch(show_date_switch, b);
            clock_screen_set_show_date(b);
        } else if (key == "vibrate") {
            apply_switch(vibrate_switch, b);
            clock_screen_set_vibrate(b);
        } else if (key == "dim_timeout_idx") {
            uint32_t idx = (uint32_t)v;
            if (idx >= (sizeof(DIM_TIMEOUT_MS)/sizeof(DIM_TIMEOUT_MS[0]))) idx = 0;
            lv_dropdown_set_selected(dim_dropdown, idx);
            clock_screen_set_dim_timeout(DIM_TIMEOUT_MS[idx]);
        } else if (key == "screenoff_timeout_idx" && !have_off) {
            // Legacy choices: Off, 60 s, 3000 s. Map the retired long choice to 300 s.
            power_set_screenoff_timeout(v==0?0:v==2?300000:POWER_DEFAULT_SCREENOFF_MS,millis());
        } else if (key == "screenoff_idle_secs" && !have_off) {
            if(v==0||v==60||v==300)power_set_screenoff_timeout(uint32_t(v)*1000,millis());
        } else if (key == "autolock_idle_secs" && !have_lock) {
            if(v==0||v==300||v==3600)power_set_autolock_timeout(uint32_t(v)*1000,millis());
        } else if (key == "dim_brightness") {
            if (v < 1) v = 1;
            if (v > DEVICE_MAX_BRIGHTNESS_LEVEL) v = DEVICE_MAX_BRIGHTNESS_LEVEL;
            s_dim_brightness = (int32_t)v;
            lv_slider_set_value(dim_brightness_slider, v, LV_ANIM_OFF);
            clock_screen_set_dim_brightness((uint8_t)v);
            int pct = (int)v * 100 / (int)DEVICE_MAX_BRIGHTNESS_LEVEL;
            lv_label_set_text_fmt(dim_brightness_val_label, "%d%%", pct);
        } else if (key == "motion_wake") {
            apply_switch(motion_wake_switch, b);
            lv_label_set_text(motion_wake_val_label, b ? "On" : "Off");
            clock_screen_set_motion_wake(b);
        } else if (key == "manual_time") {
            timezone_legacy_manual(b); // one-time migration only
        } else if (key == "screenshot") {
            apply_switch(screenshot_switch, b);
            lv_label_set_text(screenshot_val_label, b ? "On" : "Off");
        }
    }
    // Re-evaluate SD-aware state once loading is done — a persisted
    // "screenshot=1" gets immediately forced back off if the card is
    // unavailable at load time, so the UI never claims it's on when the
    // capture would silently fail.
    settings_screen_apply_sd_state();

    f.close();
    refresh_idle_dropdowns();
    g_loading = false;
    save_ui_fallback();
}

// ---- Screenshot toggle: public API ----------------------------------------

bool settings_get_screenshot_long_press()
{
    if (!screenshot_switch) return false;
    if (!lv_obj_has_state(screenshot_switch, LV_STATE_CHECKED)) return false;
    // Belt-and-braces — apply_sd_state should already have cleared the
    // switch when the card vanished, but never claim the feature is on
    // if we can't actually write a file right now.
    if (usb_sd_is_running() || !instance.isCardReady()) return false;
    return true;
}

void settings_screen_apply_sd_state()
{
    if (!screenshot_switch) return;

    const auto state = storage_stats();
    bool sd_usable = (state.accepting || (state.maintenance_busy && state.media && !state.usb_owned)) && instance.isCardReady();

    if (sd_usable) {
        // Re-enable interaction; don't touch the checked state — the user
        // (or settings load) owns that.
        lv_obj_clear_state(screenshot_switch, LV_STATE_DISABLED);
        lv_obj_clear_flag(screenshot_row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_text_color(screenshot_val_label,
            lv_color_make(0x00, 0xAA, 0x00), LV_PART_MAIN);
    } else {
        // Force the toggle off and grey it — set g_loading around the
        // visual change so the value-changed callback doesn't write the
        // forced-off state back to the SD file (and overwrite the user's
        // saved preference when the card eventually comes back).
        bool was_loading = g_loading;
        g_loading = true;
        if (lv_obj_has_state(screenshot_switch, LV_STATE_CHECKED))
            lv_obj_clear_state(screenshot_switch, LV_STATE_CHECKED);
        lv_label_set_text(screenshot_val_label, "Off");
        g_loading = was_loading;

        lv_obj_add_state(screenshot_switch, LV_STATE_DISABLED);
        lv_obj_set_style_text_color(screenshot_val_label,
            lv_color_make(0x00, 0x55, 0x00), LV_PART_MAIN);
    }
}

int settings_get_brightness(){return s_brightness;}
void settings_set_brightness(int level){
    if (!brightness_slider) return;
    if (level < 1) level = 1;
    if (level > DEVICE_MAX_BRIGHTNESS_LEVEL) level = DEVICE_MAX_BRIGHTNESS_LEVEL;
    lv_slider_set_value(brightness_slider, level, LV_ANIM_OFF);
    on_brightness_changed(nullptr);
    settings_save_to_sd();
}

// Panel reuses the watch widgets and their existing persistence callbacks.
namespace {
struct PanelSetting {const char* key;lv_obj_t* widget;lv_event_cb_t change;};
bool switch_pref(const char* key,PanelSetting& out){
    const PanelSetting entries[]={
        {"analog_face",face_switch,on_face_changed},{"format_12h",hour_format_switch,on_hour_format_changed},
        {"show_ampm",ampm_switch,on_ampm_changed},{"show_secs",secs_switch,on_secs_changed},
        {"show_day",show_day_switch,on_show_day_changed},
        {"show_date",show_date_switch,on_show_date_changed},{"vibrate",vibrate_switch,on_vibrate_changed},
        {"motion_wake",motion_wake_switch,on_motion_wake_changed},{"screenshot",screenshot_switch,on_screenshot_changed}
    };
    for(auto& p:entries)if(!strcmp(p.key,key)){out=p;return p.widget!=nullptr;}return false;
}
}
bool settings_panel_get(const char* key,uint32_t& value){
    const int i=power_index(key);
    if(i>=0){value=power_value(i);return true;}
    PanelSetting p;if(switch_pref(key,p)){value=lv_obj_has_state(p.widget,LV_STATE_CHECKED);return true;}
    if(!settings_screen)return false;
    if(!strcmp(key,"dim_timeout")){value=DIM_TIMEOUT_MS[lv_dropdown_get_selected(dim_dropdown)];return true;}
    if(!strcmp(key,"dim_brightness")){value=s_dim_brightness;return true;}
    if(!strcmp(key,"cpu_preference")){value=getPreferredCpuFrequency();return true;}
    return false;
}
bool settings_panel_set(const char* key,uint32_t value){
    const int i=power_index(key);
    if(i>=0)return save_power_option(i,value);
    PanelSetting p;if(switch_pref(key,p)){
        if(value>1||(value&&lv_obj_has_state(p.widget,LV_STATE_DISABLED)))return false;
        apply_switch(p.widget,value!=0);p.change(nullptr);return true;
    }
    if(!settings_screen)return false;
    if(!strcmp(key,"dim_timeout"))for(unsigned i=0;i<sizeof(DIM_TIMEOUT_MS)/sizeof(*DIM_TIMEOUT_MS);++i)if(value==DIM_TIMEOUT_MS[i]){
        lv_dropdown_set_selected(dim_dropdown,i);on_dim_timeout_changed(nullptr);return true;
    }
    if(!strcmp(key,"dim_brightness")&&value>0&&value<=DEVICE_MAX_BRIGHTNESS_LEVEL){lv_slider_set_value(dim_brightness_slider,value,LV_ANIM_OFF);on_dim_brightness_changed(nullptr);settings_save_to_sd();return true;}
    if(!strcmp(key,"cpu_preference")&&(value==0||value==80||value==160||value==240)){bool ok=setCpuFrequencyPreference(value);refresh_cpu_selection();return ok;}
    return false;
}
