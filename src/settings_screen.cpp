#ifdef TWATCH_ADDON_SDK
#include "manager_screen.h"
#include "platform_hooks.h"
#endif
#include "keyboard_manager.h"
#include "settings_screen.h"
#include "layout_config.h"
#include "layout_remote.h"
#include "usb_sd.h"
#include "power_manager.h"
#include <LilyGoLib.h>
#include <SD.h>
#include "storage_text.h"
#include <time.h>

// Defined in main.cpp
void main_loop_request_lvgl_priority(int cycles);
void clock_screen_set_analog_face(bool analog);
void clock_screen_set_12h(bool use_12h);
void clock_screen_set_matrix(bool enabled);
void clock_screen_set_dim_timeout(uint32_t ms);
void clock_screen_set_dim_brightness(uint8_t level);
void clock_screen_set_show_day(bool show);
void clock_screen_set_show_date(bool show);
void clock_screen_set_show_ampm(bool show);
void clock_screen_set_show_secs(bool show);
void clock_screen_set_vibrate(bool enabled);
void clock_screen_set_motion_wake(bool enabled);
void clock_screen_set_manual_override(bool on);
void clock_screen_apply_manual_time(int year, int mon, int day, int hour, int min);
void clock_screen_get_local_time(struct tm *out);

// Manual-time roller range: years selectable in the date picker.
#define MANUAL_YEAR_BASE  2020
#define MANUAL_YEAR_COUNT 41   // 2020 … 2060

static lv_obj_t *settings_screen;
static lv_obj_t *brightness_slider;
static lv_obj_t *brightness_val_label;
static int32_t   s_brightness = DEVICE_MAX_BRIGHTNESS_LEVEL;
static lv_obj_t *face_switch;
static lv_obj_t *face_val_label;
static lv_obj_t *hour_format_row;
static lv_obj_t *hour_format_switch;
static lv_obj_t *hour_format_val_label;
static lv_obj_t *matrix_switch;
static lv_obj_t *matrix_val_label;
static lv_obj_t *dim_dropdown;
static lv_obj_t *screenoff_dropdown;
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
static lv_obj_t *manual_time_switch;
static lv_obj_t *manual_time_val_label;
// Screenshot long-press toggle — bottom of the settings list. Disabled
// (greyed + forced off) whenever SD isn't mounted, since there's nowhere
// to write the capture without a card.
static lv_obj_t *screenshot_row;
static lv_obj_t *screenshot_switch;
static lv_obj_t *screenshot_val_label;
static lv_obj_t *screenshot_hint;
static lv_obj_t *year_roller;
static lv_obj_t *month_roller;
static lv_obj_t *day_roller;
static lv_obj_t *hour_roller;
static lv_obj_t *minute_roller;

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
// Manual-time-only content (hint + 5 rollers + SET TIME button) spans
// y=996..y=1202 in design coords. When the Manual Time switch is off the
// rows below — the screenshot section separator + toggle + hint — close
// the gap by shifting up this much, leaving a normal row-to-row gap below
// manual_row (the switch row itself stays visible at y=948).
#define MANUAL_HIDDEN_SHIFT (230)
// First Y offset that belongs to the manual-time editor (the hint line).
// register_shiftable entries with base_y >= this also pick up the
// MANUAL_HIDDEN_SHIFT when the switch is off.
#define MANUAL_SECTION_TOP  (996)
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

// Variant for objects that were aligned with a non-zero X offset (e.g.
// the manual-time rollers, each pinned to its own column). Preserves the
// X across the Y shift so they don't snap to centre on a reflow.
static void register_shiftable_xy(lv_obj_t *obj, int base_x, int base_y)
{
    if (s_shiftable_count < MAX_SHIFTABLE)
        s_shiftable[s_shiftable_count++] = { obj, base_x, base_y };
}

// ---- Manual-time-only registry --------------------------------------------
//
// The manual-time hint line, five rollers + their headers, and the SET TIME
// button only make sense when the manual-time switch is on — they're the
// editor for the override value. apply_layout() shows or hides them as a
// group based on the switch state, and additionally shifts the rows below
// up by MANUAL_HIDDEN_SHIFT so no empty space is left behind.
#define MAX_MANUAL_TIME_OBJS 16
static lv_obj_t *s_manual_objs[MAX_MANUAL_TIME_OBJS];
static int       s_manual_count = 0;

static void register_manual_obj(lv_obj_t *obj)
{
    if (s_manual_count < MAX_MANUAL_TIME_OBJS)
        s_manual_objs[s_manual_count++] = obj;
}

// Single layout pass that owns both shifts: the face shift (analog hides
// hour_format / ampm / show_secs rows above) and the manual-time shift
// (off hides the editor controls below). Reads the live switch states so
// callers don't have to pass them in. Hidden rows still get a position,
// just one that's off-screen above their normal slot — harmless because
// they're invisible.
static void apply_layout()
{
    bool analog    = lv_obj_has_state(face_switch,        LV_STATE_CHECKED);
    bool manual_on = lv_obj_has_state(manual_time_switch, LV_STATE_CHECKED);

    if (analog) {
        lv_obj_add_flag(hour_format_row, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(ampm_row,        LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(secs_row,        LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_clear_flag(hour_format_row, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(ampm_row,        LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(secs_row,        LV_OBJ_FLAG_HIDDEN);
    }

    for (int i = 0; i < s_manual_count; i++) {
        if (manual_on) lv_obj_clear_flag(s_manual_objs[i], LV_OBJ_FLAG_HIDDEN);
        else           lv_obj_add_flag  (s_manual_objs[i], LV_OBJ_FLAG_HIDDEN);
    }

    int face_offset = analog ? -FACE_HIDDEN_SHIFT : 0;
    for (int i = 0; i < s_shiftable_count; i++) {
        int base_y = s_shiftable[i].base_y;
        int offset = face_offset;
        if (!manual_on && base_y >= MANUAL_SECTION_TOP)
            offset -= MANUAL_HIDDEN_SHIFT;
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

static void on_matrix_changed(lv_event_t *e)
{
    bool on = lv_obj_has_state(matrix_switch, LV_STATE_CHECKED);
    lv_label_set_text(matrix_val_label, on ? "On" : "Off");
    clock_screen_set_matrix(on);
    settings_save_to_sd();
}

static const uint32_t DIM_TIMEOUT_MS[] = { 0, 5000, 30000, 60000, 300000 };

static void on_dim_timeout_changed(lv_event_t *e)
{
    uint32_t idx = lv_dropdown_get_selected(dim_dropdown);
    clock_screen_set_dim_timeout(DIM_TIMEOUT_MS[idx]);
    settings_save_to_sd();
}

static const uint32_t SCREENOFF_TIMEOUT_MS[] = {0, 60000, 3000000};

static void on_screenoff_timeout_changed(lv_event_t *)
{
    uint32_t idx = lv_dropdown_get_selected(screenoff_dropdown);
    if (idx >= 3) idx = 1;
    power_set_screenoff_timeout(SCREENOFF_TIMEOUT_MS[idx], millis());
    settings_save_to_sd();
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

// Builds a newline-joined option string for a numeric roller, e.g. lo=0 hi=23
// width=2 → "00\n01\n…\n23". The roller copies the string, so a temp buffer is
// fine.
static void build_num_opts(char *buf, size_t bufsz, int lo, int hi, int width)
{
    size_t pos = 0;
    buf[0] = '\0';
    for (int v = lo; v <= hi && pos < bufsz; v++) {
        int n = snprintf(buf + pos, bufsz - pos, "%0*d", width, v);
        if (n < 0) break;
        pos += (size_t)n;
        if (v < hi && pos < bufsz - 1) buf[pos++] = '\n';
    }
    buf[pos < bufsz ? pos : bufsz - 1] = '\0';
}

// Number of days in a given month, accounting for leap years.
static int days_in_month(int month, int year)
{
    static const int dim[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    if (month < 1 || month > 12) return 31;
    if (month == 2) {
        bool leap = (year % 4 == 0 && year % 100 != 0) || (year % 400 == 0);
        return leap ? 29 : 28;
    }
    return dim[month - 1];
}

// Creates a header label + roller pair as children of settings_screen, both
// horizontally centred at x_off. Returns the roller. Both children are
// registered as shiftable so the analog-face reflow moves them as a unit.
static lv_obj_t *make_time_roller(const char *header, const char *opts,
                                  lv_coord_t x_off, lv_coord_t y, lv_coord_t w)
{
    lv_obj_t *hl = lv_label_create(settings_screen);
    lv_obj_set_style_text_color(hl, lv_color_make(0x00, 0xAA, 0x00), LV_PART_MAIN);
    lv_obj_set_style_text_font(hl, &lv_font_montserrat_16, LV_PART_MAIN);
    lv_label_set_text(hl, header);
    lv_obj_align(hl, LV_ALIGN_TOP_MID, x_off, y);
    register_shiftable_xy(hl, x_off, y);
    register_manual_obj(hl);

    lv_obj_t *r = lv_roller_create(settings_screen);
    lv_roller_set_options(r, opts, LV_ROLLER_MODE_NORMAL);
    lv_roller_set_visible_row_count(r, 3);
    lv_obj_set_width(r, w);
    lv_obj_set_style_bg_color(r, lv_color_black(), LV_PART_MAIN);
    lv_obj_set_style_text_color(r, lv_color_make(0x00, 0xFF, 0x00), LV_PART_MAIN);
    lv_obj_set_style_text_font(r, &lv_font_montserrat_20, LV_PART_MAIN);
    lv_obj_set_style_border_color(r, lv_color_make(0x00, 0x55, 0x00), LV_PART_MAIN);
    lv_obj_set_style_border_width(r, 1, LV_PART_MAIN);
    lv_obj_set_style_bg_color(r, lv_color_make(0x00, 0x55, 0x33), LV_PART_SELECTED);
    lv_obj_set_style_text_color(r, lv_color_make(0x00, 0xFF, 0x00), LV_PART_SELECTED);
    lv_obj_align(r, LV_ALIGN_TOP_MID, x_off, y + 22);
    register_shiftable_xy(r, x_off, y + 22);
    register_manual_obj(r);
    return r;
}

static void on_manual_time_changed(lv_event_t *e)
{
    bool on = lv_obj_has_state(manual_time_switch, LV_STATE_CHECKED);
    lv_label_set_text(manual_time_val_label, on ? "On" : "Off");
    clock_screen_set_manual_override(on);
    // Hide the editor controls + collapse the gap so the screenshot
    // section below sits flush against the manual-time switch.
    apply_layout();
    settings_save_to_sd();
}

// SET TIME: write the rollers to the RTC and switch the watch into manual mode.
static void on_set_time_clicked(lv_event_t *e)
{
    int year   = MANUAL_YEAR_BASE + (int)lv_roller_get_selected(year_roller);
    int month  = 1 + (int)lv_roller_get_selected(month_roller);
    int day    = 1 + (int)lv_roller_get_selected(day_roller);
    int hour   =     (int)lv_roller_get_selected(hour_roller);
    int minute =     (int)lv_roller_get_selected(minute_roller);

    // Clamp the day to the selected month so e.g. "Feb 31" can't be written.
    int dim = days_in_month(month, year);
    if (day > dim) day = dim;

    clock_screen_apply_manual_time(year, month, day, hour, minute);

    // Setting the time by hand switches the watch into manual mode.
    lv_obj_add_state(manual_time_switch, LV_STATE_CHECKED);
    lv_label_set_text(manual_time_val_label, "On");
    settings_save_to_sd();
}

namespace {
lv_obj_t* layout_section=nullptr;
lv_obj_t* layout_message=nullptr;
lv_obj_t* layout_init_button=nullptr;
#ifdef TWATCH_ADDON_SDK
lv_obj_t* addon_manager_button=nullptr;
#endif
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
    #ifdef TWATCH_ADDON_SDK
    const bool enabled=addon_sdk_enabled();
    if(enabled)lv_obj_clear_flag(addon_manager_button,LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(addon_manager_button,LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_height(layout_section,enabled?614:(state.flash_ready?510:562));
#else
    lv_obj_set_height(layout_section,state.flash_ready?510:562);
#endif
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
    lv_obj_set_size(button,350,42);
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
    // On-screen modal belongs to Settings, never the global top layer.
    url_editor=lv_obj_create(settings_screen);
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
    lv_obj_add_event_cb(settings_screen,[](lv_event_t*){lv_obj_add_flag(url_editor,LV_OBJ_FLAG_HIDDEN);},LV_EVENT_SCREEN_UNLOADED,nullptr);
}
void create_layout_manager(){
    layout_section=lv_obj_create(settings_screen);
    lv_obj_set_size(layout_section,380,562);
    lv_obj_set_style_bg_color(layout_section,lv_color_hex(0x101a18),0);
    lv_obj_set_style_border_color(layout_section,lv_color_hex(0x225548),0);
    lv_obj_set_style_pad_all(layout_section,6,0);
    lv_obj_clear_flag(layout_section,LV_OBJ_FLAG_SCROLLABLE);
    register_shiftable(layout_section,1360);
    auto* title=lv_label_create(layout_section);
    lv_label_set_text(title,"Layout Manager");
    lv_obj_set_style_text_font(title,&lv_font_montserrat_20,0);
    lv_obj_set_style_text_color(title,lv_color_hex(0x00cc88),0);
    lv_obj_align(title,LV_ALIGN_TOP_MID,0,2);
    layout_message=lv_label_create(layout_section);
    lv_obj_set_width(layout_message,345);
    lv_obj_set_style_text_font(layout_message,&lv_font_montserrat_14,0);
    lv_obj_set_style_text_color(layout_message,lv_color_white(),0);
    lv_obj_set_style_text_align(layout_message,LV_TEXT_ALIGN_CENTER,0);
    lv_label_set_long_mode(layout_message,LV_LABEL_LONG_WRAP);
    lv_obj_align(layout_message,LV_ALIGN_TOP_MID,0,34);
    layout_button("Import layout from SD",102,LayoutAction::Import);
    layout_button("Export current layout to SD",154,LayoutAction::Export);
    layout_button("Export default layout to SD",206,LayoutAction::ExportDefault);
    layout_button("Restore default layout",258,LayoutAction::Restore);
    layout_button("Layout Source URL",310,LayoutAction::EditUrl);
    url_indicator=lv_label_create(layout_section);
    lv_obj_set_style_text_font(url_indicator,&lv_font_montserrat_14,0);
    lv_obj_align(url_indicator,LV_ALIGN_TOP_MID,0,354);
    layout_button("Download layout to SD",378,LayoutAction::Download);
    layout_button("Download & Apply Layout",430,LayoutAction::DownloadApply);
    layout_init_button=layout_button("Initialize internal storage",482,LayoutAction::Initialize);
#ifdef TWATCH_ADDON_SDK
    auto* addons=addon_manager_button=lv_button_create(layout_section);lv_obj_set_size(addons,330,44);
    lv_obj_align(addons,LV_ALIGN_TOP_MID,0,534);
    auto* l=lv_label_create(addons);lv_label_set_text(l,"Add-on Manager");lv_obj_center(l);
    lv_obj_add_event_cb(addons,[](lv_event_t*){addon_manager_screen_show(true);},LV_EVENT_CLICKED,nullptr);
#endif
    layout_refresh_status();
    create_url_editor();
}
}
void settings_screen_create()
{
    settings_screen = lv_obj_create(NULL);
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

    // Matrix background row — always visible, independent of watch face
    lv_obj_t *matrix_row = lv_obj_create(settings_screen);
    lv_obj_set_size(matrix_row, 380, 40);
    lv_obj_set_style_bg_opa(matrix_row, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(matrix_row, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(matrix_row, 0, LV_PART_MAIN);
    lv_obj_clear_flag(matrix_row, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_align(matrix_row, LV_ALIGN_TOP_MID, 0, 424);
    register_shiftable(matrix_row, 424);

    lv_obj_t *mx_lbl = lv_label_create(matrix_row);
    lv_obj_set_style_text_color(mx_lbl, lv_color_make(0x00, 0xAA, 0x00), LV_PART_MAIN);
    lv_obj_set_style_text_font(mx_lbl, &lv_font_montserrat_20, LV_PART_MAIN);
    lv_label_set_text(mx_lbl, "Matrix BG");
    lv_obj_align(mx_lbl, LV_ALIGN_LEFT_MID, 0, 0);

    matrix_val_label = lv_label_create(matrix_row);
    lv_obj_set_style_text_color(matrix_val_label, lv_color_make(0x00, 0xAA, 0x00), LV_PART_MAIN);
    lv_obj_set_style_text_font(matrix_val_label, &lv_font_montserrat_20, LV_PART_MAIN);
    lv_label_set_text(matrix_val_label, "Off");
    lv_obj_align(matrix_val_label, LV_ALIGN_RIGHT_MID, -80, 0);

    matrix_switch = lv_switch_create(matrix_row);
    lv_obj_set_size(matrix_switch, 70, 34);
    lv_obj_set_style_bg_color(matrix_switch, lv_color_make(0x00, 0x44, 0x00), LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_bg_color(matrix_switch, lv_color_make(0x00, 0xCC, 0x66), LV_PART_MAIN | LV_STATE_CHECKED);
    lv_obj_add_event_cb(matrix_switch, on_matrix_changed, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_align(matrix_switch, LV_ALIGN_RIGHT_MID, 0, 0);

    // Show Day row
    lv_obj_t *show_day_row = lv_obj_create(settings_screen);
    lv_obj_set_size(show_day_row, 380, 40);
    lv_obj_set_style_bg_opa(show_day_row, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(show_day_row, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(show_day_row, 0, LV_PART_MAIN);
    lv_obj_clear_flag(show_day_row, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_align(show_day_row, LV_ALIGN_TOP_MID, 0, 472);
    register_shiftable(show_day_row, 472);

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
    lv_obj_align(show_date_row, LV_ALIGN_TOP_MID, 0, 520);
    register_shiftable(show_date_row, 520);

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
    lv_obj_align(vibrate_row, LV_ALIGN_TOP_MID, 0, 568);
    register_shiftable(vibrate_row, 568);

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
    lv_obj_align(sep2, LV_ALIGN_TOP_MID, 0, 616);
    register_shiftable(sep2, 616);

    // Dim Timer row: label on left, dropdown on right
    lv_obj_t *dim_row = lv_obj_create(settings_screen);
    lv_obj_set_size(dim_row, 380, 40);
    lv_obj_set_style_bg_opa(dim_row, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(dim_row, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(dim_row, 0, LV_PART_MAIN);
    lv_obj_clear_flag(dim_row, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_align(dim_row, LV_ALIGN_TOP_MID, 0, 626);
    register_shiftable(dim_row, 626);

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
    lv_obj_align(dbr_row, LV_ALIGN_TOP_MID, 0, 678);
    register_shiftable(dbr_row, 678);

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
    lv_obj_align(dim_brightness_slider, LV_ALIGN_TOP_MID, 0, 720);
    register_shiftable(dim_brightness_slider, 720);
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

    // ScreenOff Timer row: label on left, dropdown on right
    lv_obj_t *screenoff_row = lv_obj_create(settings_screen);
    lv_obj_set_size(screenoff_row, 380, 40);
    lv_obj_set_style_bg_opa(screenoff_row, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(screenoff_row, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(screenoff_row, 0, LV_PART_MAIN);
    lv_obj_clear_flag(screenoff_row, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_align(screenoff_row, LV_ALIGN_TOP_MID, 0, 778);
    register_shiftable(screenoff_row, 778);

    lv_obj_t *screenoff_lbl = lv_label_create(screenoff_row);
    lv_obj_set_style_text_color(screenoff_lbl, lv_color_make(0x00, 0xAA, 0x00), LV_PART_MAIN);
    lv_obj_set_style_text_font(screenoff_lbl, &lv_font_montserrat_20, LV_PART_MAIN);
    lv_label_set_text(screenoff_lbl, "ScreenOff Timer");
    lv_obj_align(screenoff_lbl, LV_ALIGN_LEFT_MID, 0, 0);

    screenoff_dropdown = lv_dropdown_create(screenoff_row);
    lv_dropdown_set_options(screenoff_dropdown, "Off\n60 secs\n3000 secs");
    lv_dropdown_set_selected(screenoff_dropdown, 1);
    lv_obj_set_size(screenoff_dropdown, 185, 34);
    lv_obj_set_style_text_font(screenoff_dropdown, &lv_font_montserrat_16, LV_PART_MAIN);
    lv_obj_set_style_bg_color(screenoff_dropdown, lv_color_black(), LV_PART_MAIN);
    lv_obj_set_style_text_color(screenoff_dropdown, lv_color_make(0x00, 0xFF, 0x00), LV_PART_MAIN);
    lv_obj_set_style_border_color(screenoff_dropdown, lv_color_make(0x00, 0x55, 0x00), LV_PART_MAIN);
    lv_obj_set_style_border_width(screenoff_dropdown, 1, LV_PART_MAIN);
    // Style the drop-down list
    lv_obj_t *screenoff_list = lv_dropdown_get_list(screenoff_dropdown);
    lv_obj_set_style_bg_color(screenoff_list, lv_color_black(), LV_PART_MAIN);
    lv_obj_set_style_text_color(screenoff_list, lv_color_make(0x00, 0xFF, 0x00), LV_PART_MAIN);
    lv_obj_set_style_text_font(screenoff_list, &lv_font_montserrat_16, LV_PART_MAIN);
    lv_obj_set_style_border_color(screenoff_list, lv_color_make(0x00, 0x55, 0x00), LV_PART_MAIN);
    lv_obj_add_event_cb(screenoff_dropdown, on_screenoff_timeout_changed, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_align(screenoff_dropdown, LV_ALIGN_RIGHT_MID, 0, 0);

    // CPU Frequency row: label on left, dropdown on right
    lv_obj_t *cpu_row = lv_obj_create(settings_screen);
    lv_obj_set_size(cpu_row, 380, 40);
    lv_obj_set_style_bg_opa(cpu_row, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(cpu_row, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(cpu_row, 0, LV_PART_MAIN);
    lv_obj_clear_flag(cpu_row, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_align(cpu_row, LV_ALIGN_TOP_MID, 0, 826);
    register_shiftable(cpu_row, 826);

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

    // Motion-wake row — sits between the Dimmed slider and the Manual Time
    // section. When on, any wrist movement detected by the BHI260AP resets
    // the dim timer (same effect as a tap or button press).
    lv_obj_t *motion_row = lv_obj_create(settings_screen);
    lv_obj_set_size(motion_row, 380, 40);
    lv_obj_set_style_bg_opa(motion_row, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(motion_row, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(motion_row, 0, LV_PART_MAIN);
    lv_obj_clear_flag(motion_row, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_align(motion_row, LV_ALIGN_TOP_MID, 0, 874);
    register_shiftable(motion_row, 874);

    lv_obj_t *motion_lbl = lv_label_create(motion_row);
    lv_obj_set_style_text_color(motion_lbl, lv_color_make(0x00, 0xAA, 0x00), LV_PART_MAIN);
    lv_obj_set_style_text_font(motion_lbl, &lv_font_montserrat_20, LV_PART_MAIN);
    lv_label_set_text(motion_lbl, "Motion brightens screen");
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

    // ---- Manual Time section ------------------------------------------------
    // Lets the user set the clock by hand; doing so overrides the automatic
    // GPS time sync until the override switch is turned back off.

    // Separator
    lv_obj_t *sep3 = lv_obj_create(settings_screen);
    lv_obj_set_size(sep3, 380, 1);
    lv_obj_set_style_bg_color(sep3, lv_color_black(), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(sep3, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(sep3, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(sep3, 0, LV_PART_MAIN);
    lv_obj_align(sep3, LV_ALIGN_TOP_MID, 0, 934);
    register_shiftable(sep3, 934);

    // Manual Time row: label left, state label + override toggle right
    lv_obj_t *manual_row = lv_obj_create(settings_screen);
    lv_obj_set_size(manual_row, 380, 40);
    lv_obj_set_style_bg_opa(manual_row, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(manual_row, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(manual_row, 0, LV_PART_MAIN);
    lv_obj_clear_flag(manual_row, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_align(manual_row, LV_ALIGN_TOP_MID, 0, 948);
    register_shiftable(manual_row, 948);

    lv_obj_t *manual_lbl = lv_label_create(manual_row);
    lv_obj_set_style_text_color(manual_lbl, lv_color_make(0x00, 0xAA, 0x00), LV_PART_MAIN);
    lv_obj_set_style_text_font(manual_lbl, &lv_font_montserrat_20, LV_PART_MAIN);
    lv_label_set_text(manual_lbl, "Manual Time");
    lv_obj_align(manual_lbl, LV_ALIGN_LEFT_MID, 0, 0);

    manual_time_val_label = lv_label_create(manual_row);
    lv_obj_set_style_text_color(manual_time_val_label, lv_color_make(0x00, 0xAA, 0x00), LV_PART_MAIN);
    lv_obj_set_style_text_font(manual_time_val_label, &lv_font_montserrat_20, LV_PART_MAIN);
    lv_label_set_text(manual_time_val_label, "Off");
    lv_obj_align(manual_time_val_label, LV_ALIGN_RIGHT_MID, -80, 0);

    manual_time_switch = lv_switch_create(manual_row);
    lv_obj_set_size(manual_time_switch, 70, 34);
    lv_obj_set_style_bg_color(manual_time_switch, lv_color_make(0x00, 0x44, 0x00), LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_bg_color(manual_time_switch, lv_color_make(0x00, 0xCC, 0x66), LV_PART_MAIN | LV_STATE_CHECKED);
    // default off — automatic GPS time sync stays in control until a manual set
    lv_obj_add_event_cb(manual_time_switch, on_manual_time_changed, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_align(manual_time_switch, LV_ALIGN_RIGHT_MID, 0, 0);

    // Instruction line
    lv_obj_t *manual_hint = lv_label_create(settings_screen);
    lv_obj_set_style_text_color(manual_hint, lv_color_make(0x00, 0x77, 0x00), LV_PART_MAIN);
    lv_obj_set_style_text_font(manual_hint, &lv_font_montserrat_16, LV_PART_MAIN);
    lv_label_set_text(manual_hint, "Set the date & time below, then press SET");
    lv_obj_align(manual_hint, LV_ALIGN_TOP_MID, 0, 996);
    register_shiftable(manual_hint, 996);
    register_manual_obj(manual_hint);

    // Date / time rollers — Year, Month, Day, Hour, Minute.
    // Buffer sized for the largest list: 41 years × "YYYY\n" ≈ 205 bytes.
    char opts[256];
    build_num_opts(opts, sizeof(opts), MANUAL_YEAR_BASE,
                   MANUAL_YEAR_BASE + MANUAL_YEAR_COUNT - 1, 4);
    year_roller   = make_time_roller("Year",  opts, -148, 1020, 84);
    build_num_opts(opts, sizeof(opts), 1, 12, 2);
    month_roller  = make_time_roller("Month", opts,  -64, 1020, 64);
    build_num_opts(opts, sizeof(opts), 1, 31, 2);
    day_roller    = make_time_roller("Day",   opts,   10, 1020, 64);
    build_num_opts(opts, sizeof(opts), 0, 23, 2);
    hour_roller   = make_time_roller("Hour",  opts,   84, 1020, 64);
    build_num_opts(opts, sizeof(opts), 0, 59, 2);
    minute_roller = make_time_roller("Min",   opts,  158, 1020, 64);

    // SET TIME button
    lv_obj_t *set_btn = lv_obj_create(settings_screen);
    lv_obj_set_size(set_btn, 200, 52);
    lv_obj_set_style_radius(set_btn, 8, LV_PART_MAIN);
    lv_obj_set_style_bg_color(set_btn, lv_color_make(0x00, 0xAA, 0x44), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(set_btn, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(set_btn, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(set_btn, 0, LV_PART_MAIN);
    lv_obj_clear_flag(set_btn, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(set_btn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_align(set_btn, LV_ALIGN_TOP_MID, 0, 1150);
    register_shiftable(set_btn, 1150);
    register_manual_obj(set_btn);

    lv_obj_t *set_lbl = lv_label_create(set_btn);
    lv_label_set_text(set_lbl, "SET TIME");
    // White: this button's bg is a solid green fill, so green text would
    // vanish on it.
    lv_obj_set_style_text_color(set_lbl, lv_color_white(), LV_PART_MAIN);
    lv_obj_set_style_text_font(set_lbl, &lv_font_montserrat_20, LV_PART_MAIN);
    lv_obj_center(set_lbl);
    lv_obj_add_event_cb(set_btn, on_set_time_clicked, LV_EVENT_CLICKED, NULL);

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
    lv_obj_align(sep_ss, LV_ALIGN_TOP_MID, 0, 1226);
    register_shiftable(sep_ss, 1226);

    screenshot_row = lv_obj_create(settings_screen);
    lv_obj_set_size(screenshot_row, 380, 40);
    lv_obj_set_style_bg_opa(screenshot_row, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(screenshot_row, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(screenshot_row, 0, LV_PART_MAIN);
    lv_obj_clear_flag(screenshot_row, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_align(screenshot_row, LV_ALIGN_TOP_MID, 0, 1240);
    register_shiftable(screenshot_row, 1240);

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
    lv_obj_align(screenshot_hint, LV_ALIGN_TOP_MID, 0, 1286);
    register_shiftable(screenshot_hint, 1286);

    // Reflect the current SD state in the row's interactability + checked
    // state. Boot order matters here — instance.isCardReady() may flip
    // later, but settings_screen_apply_sd_state() is also called from
    // main.cpp on every SD-state edge so the row stays in sync.
    create_layout_manager();
    // Collapse hidden face/manual editor rows after all rows are registered.
    apply_layout();
    settings_screen_apply_sd_state();
}

bool settings_screen_is_active()
{
    return lv_screen_active() == settings_screen;
}

void settings_screen_show()
{
    main_loop_request_lvgl_priority(12);
    refresh_cpu_selection();
    confirm_pending=false;
    layout_refresh_status(layout_remote_result()==LayoutRemoteResult::Idle?nullptr:layout_remote_message());
    // Refresh percentage label to match current slider position
    int pct = (int)s_brightness * 100 / (int)DEVICE_MAX_BRIGHTNESS_LEVEL;
    lv_label_set_text_fmt(brightness_val_label, "%d%%", pct);

    // Pre-fill the manual-time rollers with the current local time so the user
    // adjusts from "now" rather than from an arbitrary default.
    struct tm now;
    clock_screen_get_local_time(&now);
    int yr_idx  = now.tm_year + 1900 - MANUAL_YEAR_BASE;
    if (yr_idx < 0)                     yr_idx = 0;
    if (yr_idx > MANUAL_YEAR_COUNT - 1) yr_idx = MANUAL_YEAR_COUNT - 1;
    int day_idx = now.tm_mday - 1;
    if (day_idx < 0)  day_idx = 0;
    if (day_idx > 30) day_idx = 30;
    lv_roller_set_selected(year_roller,   (uint32_t)yr_idx,        LV_ANIM_OFF);
    lv_roller_set_selected(month_roller,  (uint32_t)now.tm_mon,    LV_ANIM_OFF);
    lv_roller_set_selected(day_roller,    (uint32_t)day_idx,       LV_ANIM_OFF);
    lv_roller_set_selected(hour_roller,   (uint32_t)now.tm_hour,   LV_ANIM_OFF);
    lv_roller_set_selected(minute_roller, (uint32_t)now.tm_min,    LV_ANIM_OFF);

    lv_scr_load(settings_screen);
}

// Rewrite /Settings/settings.txt with the current widget states. Called from
// every on_*_changed callback. No-op if no SD is mounted or if a load is in
// progress (so applying loaded values doesn't write the file we just read).
static void settings_save_to_sd()
{
    if (g_loading) return;
    if (!storage_stats().accepting) return;
    if (usb_sd_is_running()) return;   // host owns the SD card while mounted


    StorageText f;

    f.printf("brightness=%d\n",      (int)s_brightness);
    f.printf("analog_face=%d\n",     lv_obj_has_state(face_switch,        LV_STATE_CHECKED) ? 1 : 0);
    f.printf("format_12h=%d\n",      lv_obj_has_state(hour_format_switch, LV_STATE_CHECKED) ? 1 : 0);
    f.printf("show_ampm=%d\n",       lv_obj_has_state(ampm_switch,        LV_STATE_CHECKED) ? 1 : 0);
    f.printf("show_secs=%d\n",       lv_obj_has_state(secs_switch,        LV_STATE_CHECKED) ? 1 : 0);
    f.printf("matrix=%d\n",          lv_obj_has_state(matrix_switch,      LV_STATE_CHECKED) ? 1 : 0);
    f.printf("show_day=%d\n",        lv_obj_has_state(show_day_switch,    LV_STATE_CHECKED) ? 1 : 0);
    f.printf("show_date=%d\n",       lv_obj_has_state(show_date_switch,   LV_STATE_CHECKED) ? 1 : 0);
    f.printf("vibrate=%d\n",         lv_obj_has_state(vibrate_switch,     LV_STATE_CHECKED) ? 1 : 0);
    f.printf("dim_timeout_idx=%lu\n",(unsigned long)lv_dropdown_get_selected(dim_dropdown));
    f.printf("screenoff_timeout_idx=%lu\n",(unsigned long)lv_dropdown_get_selected(screenoff_dropdown));
    f.printf("dim_brightness=%d\n",  (int)s_dim_brightness);
    f.printf("motion_wake=%d\n",     lv_obj_has_state(motion_wake_switch, LV_STATE_CHECKED) ? 1 : 0);
    f.printf("manual_time=%d\n",     lv_obj_has_state(manual_time_switch, LV_STATE_CHECKED) ? 1 : 0);
    f.printf("screenshot=%d\n",      lv_obj_has_state(screenshot_switch,  LV_STATE_CHECKED) ? 1 : 0);
    f.commit(SETTINGS_PATH, StorageMode::Replace);
}

// Helpers for the load() switch/dropdown application
static void apply_switch(lv_obj_t *sw, bool checked)
{
    if (checked) lv_obj_add_state(sw, LV_STATE_CHECKED);
    else         lv_obj_clear_state(sw, LV_STATE_CHECKED);
}

void settings_screen_load()
{
    StorageAccess sd_access;
    if (!sd_access) { return; }
    if (!instance.isCardReady()) return;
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
        } else if (key == "matrix") {
            apply_switch(matrix_switch, b);
            lv_label_set_text(matrix_val_label, b ? "On" : "Off");
            clock_screen_set_matrix(b);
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
        } else if (key == "screenoff_timeout_idx") {
            uint32_t idx = (uint32_t)v;
            if (idx >= 3) idx = 1;
            lv_dropdown_set_selected(screenoff_dropdown, idx);
            power_set_screenoff_timeout(SCREENOFF_TIMEOUT_MS[idx], millis());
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
            apply_switch(manual_time_switch, b);
            lv_label_set_text(manual_time_val_label, b ? "On" : "Off");
            clock_screen_set_manual_override(b);
            // Match the editor visibility + screenshot-section position
            // to the loaded switch state.
            apply_layout();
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
    g_loading = false;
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

    bool sd_usable = storage_stats().accepting && instance.isCardReady();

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

#if defined(TWATCH_ADDON_SDK) && defined(TWATCH_SIMULATOR)
void settings_addon_sdk_visibility_changed(){
    if(layout_section)layout_refresh_status(layout_remote_result()==LayoutRemoteResult::Idle?nullptr:layout_remote_message());
}
#endif
void settings_layout_remote_tick(){
#ifdef TWATCH_SIMULATOR
    layout_remote_sim_pump();
#endif
    if(layout_remote_poll()&&layout_section)layout_refresh_status(layout_remote_message());
}
