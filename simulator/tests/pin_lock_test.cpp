#include "../../src/pin_lock_screen.h"
#include "../../src/gps_screen.h"
#include "../../src/sim/mock/hardware.hpp"
#include "../../src/watch_display_geometry.h"
#include "../../src/power_manager.h"
#include "../../src/status_cache.h"
#include "../../src/sim/clock.hpp"
#include "../../src/sim/screens.hpp"
#include "../../src/sim/startup.hpp"
#include "../../src/sim/pointer.hpp"
#include "../../src/quick_controls_screen.h"
#include "../../src/settings_screen.h"
#include "Preferences.h"
#include <array>
#include <cstdio>
#include <cstring>
#include <ctime>
void clock_screen_get_local_time(struct tm*);
bool clock_screen_uses_12h();
void clock_screen_set_12h(bool);

#define CHECK(expr) do { if (!(expr)) { std::fprintf(stderr, "failure line %d: %s\n", __LINE__, #expr); return 1; } } while (0)
namespace {
lv_indev_t* input;
lv_point_t point{};
bool down = false;
void pump() { for (int i=0; i<5; ++i) { lv_tick_inc(20); sim::tick(); lv_timer_handler(); } }
void sample(int x, int y, bool pressed) {
    point={x,y};down=pressed;lv_tick_inc(20);sim::dispatch_pointer(input,down);lv_timer_handler();
}
void tap(int x, int y) { sample(x,y,true);sample(x,y,false);pump(); }
lv_obj_t* find(lv_obj_t* root, const char* text) {
    if (lv_obj_check_type(root,&lv_label_class) && !std::strcmp(lv_label_get_text(root),text)) return root;
    for (unsigned i=0;i<lv_obj_get_child_count(root);++i)
        if (auto* found=find(lv_obj_get_child(root,i),text)) return found;
    return nullptr;
}
bool tap_key(const char* key) {
    auto* label=find(lv_screen_active(),key);
    if (!label) return false;
    lv_obj_update_layout(lv_screen_active());
    lv_area_t a;lv_obj_get_coords(lv_obj_get_parent(label),&a);
    tap((a.x1+a.x2)/2,(a.y1+a.y2)/2);
    return true;
}
bool enter_pin(const char* pin){
    char key[2]={0,0};
    for(unsigned i=0;i<4;++i){key[0]=pin[i];if(!tap_key(key))return false;}
    return true;
}
bool open_pin_settings(const char* action){
    settings_screen_show();pump();
    auto* label=find(lv_screen_active(),action);
    if(!label)return false;
    lv_obj_send_event(lv_obj_get_parent(label),LV_EVENT_CLICKED,nullptr);pump();
    return pin_settings_is_active();
}
lv_obj_t* current_time_label(){
    struct tm local{};
    clock_screen_get_local_time(&local);
    char time[24];
    std::strftime(time,sizeof(time),clock_screen_uses_12h()?"%I:%M %p":"%H:%M",&local);
    return find(lv_screen_active(),time);
}
bool shows_current_time(){return current_time_label()!=nullptr;}
bool large_time_fits(){
    auto* time=current_time_label();auto* title=find(lv_screen_active(),"UNLOCK WATCH");
    if(!time||!title||lv_obj_get_style_text_font(time,LV_PART_MAIN)!=&lv_font_montserrat_48)return false;
    lv_obj_update_layout(lv_screen_active());
    lv_area_t a,b;lv_obj_get_coords(time,&a);lv_obj_get_coords(title,&b);
    return a.y2<b.y1&&watch_display_contains(a.x1,a.y1)&&watch_display_contains(a.x2,a.y1)&&
        watch_display_contains(a.x1,a.y2)&&watch_display_contains(a.x2,a.y2);
}
bool persisted_lock() {
    Preferences p;p.begin("watchlock",true);bool result=p.getBool("locked",false);p.end();return result;
}
}
int main() {
    lv_init();
    auto* d=lv_display_create(410,502);
    static std::array<uint16_t,410*32> buf{};
    lv_display_set_color_format(d,LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(d,buf.data(),nullptr,sizeof(buf),LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(d,[](lv_display_t* disp,const lv_area_t*,uint8_t*){lv_display_flush_ready(disp);});
    input=lv_indev_create();lv_indev_set_type(input,LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(input,[](lv_indev_t*,lv_indev_data_t* data){data->point=point;data->state=down?LV_INDEV_STATE_PRESSED:LV_INDEV_STATE_RELEASED;});
    lv_indev_set_mode(input,LV_INDEV_MODE_EVENT);
    auto* home=sim::create_clock();sim::initialize_screens(home);power_init();pump();
    CHECK(!pin_lock_active());
    // The boot restoration path reads the saved lock even without an SD card.
    { Preferences p;p.begin("watchlock",false);p.putBool("locked",true);p.end(); }
    pin_lock_restore();CHECK(pin_lock_active());tap(205,250);
    CHECK(pin_lock_unlock_screen_active());
    CHECK(shows_current_time()&&large_time_fits());
    CHECK(!find(lv_screen_active(),"Enter 4-digit PIN"));
    // The bottom battery mirrors the cached watch-face state, including
    // charging, and does not overlap the keypad.
    sim::hardware.watch.set_battery(42);sim::hardware.watch.set_charging(true);
    status_cache_sample_battery();lv_tick_inc(1000);pin_lock_enforce();pump();
    auto* battery=find(lv_screen_active(),"42% " LV_SYMBOL_CHARGE);CHECK(battery);
    lv_obj_update_layout(lv_screen_active());
    lv_area_t battery_bounds,key_bounds;
    auto* battery_body=lv_obj_get_parent(battery);
    lv_obj_get_coords(lv_obj_get_parent(battery_body),&battery_bounds);
    lv_obj_get_coords(lv_obj_get_parent(find(lv_screen_active(),"0")),&key_bounds);
    CHECK(battery_bounds.y1>key_bounds.y2&&battery_bounds.y2<502);
    CHECK(watch_display_contains(battery_bounds.x1,battery_bounds.y2)&&watch_display_contains(battery_bounds.x2,battery_bounds.y2));
    CHECK(lv_color_to_u32(lv_obj_get_style_bg_color(lv_obj_get_child(battery_body,0),LV_PART_MAIN))==lv_color_to_u32(lv_color_hex(0x997700)));
    sim::hardware.watch.set_battery(75);sim::hardware.watch.set_charging(false);
    status_cache_sample_battery();lv_tick_inc(1000);pin_lock_enforce();pump();
    CHECK(find(lv_screen_active(),"75%"));
    auto* row=lv_obj_get_parent(battery_body);
    auto* leaf=lv_obj_get_child(row,2);
    CHECK(leaf && lv_obj_has_flag(leaf,LV_OBJ_FLAG_HIDDEN));
    power_set_save_enabled(true);
    lv_tick_inc(1000);pin_lock_enforce();pump();
    lv_obj_update_layout(lv_screen_active());
    CHECK(!lv_obj_has_flag(leaf,LV_OBJ_FLAG_HIDDEN) && !lv_obj_has_flag(leaf,LV_OBJ_FLAG_CLICKABLE));
    CHECK(lv_obj_get_width(row)==94 && lv_obj_get_x(battery_body)==24);
    CHECK(lv_obj_get_x(leaf)+lv_obj_get_width(leaf)<lv_obj_get_x(battery_body));
    lv_obj_get_coords(row,&battery_bounds);
    CHECK(battery_bounds.y1>key_bounds.y2 && watch_display_contains(battery_bounds.x1,battery_bounds.y2));
    screenoff();lightsleep();
    CHECK(power_screen_off()&&power_is_asleep()&&pin_lock_active());
    CHECK(power_motion_wake(lv_tick_get()));pump();
    CHECK(!power_is_asleep() && !power_screen_off() && pin_lock_active());
    CHECK(!pin_lock_unlock_screen_active() && lv_screen_active()==sim::create_clock());
    CHECK(power_lifecycle_stats().motion_glance);
    CHECK(power_back_button_down(lv_tick_get()));power_back_button_up(lv_tick_get());
    CHECK(pin_lock_active() && pin_lock_unlock_screen_active() && !power_lifecycle_stats().motion_glance);
    power_set_save_enabled(false);
    screenoff();lightsleep();
    CHECK(power_touch_wake(lv_tick_get()));pump();
    CHECK(!power_is_asleep()&&!power_screen_off()&&pin_lock_unlock_screen_active());
    CHECK(lv_obj_has_flag(leaf,LV_OBJ_FLAG_HIDDEN));
    CHECK(shows_current_time()&&find(lv_screen_active(),"  O  O  O  O  "));
    // Neither global edge can open an unauthenticated screen.
    sample(205,10,true);sample(205,110,true);sample(205,110,false);pump();
    CHECK(pin_lock_active()&&pin_lock_unlock_screen_active());
    sample(205,491,true);sample(205,391,true);sample(205,391,false);pump();
    CHECK(pin_lock_active()&&pin_lock_unlock_screen_active());
    CHECK(enter_pin("1234") && pin_lock_active());
    CHECK(enter_pin("5566"));
    CHECK(!pin_lock_active() && !persisted_lock() && lv_screen_active()==home);
    // Touch is a deliberate wake even before auto-lock. Test before GPS starts.
    screenoff();
    lightsleep();
    CHECK(power_is_asleep() && !pin_lock_active());
    const auto before_touch=power_lifecycle_stats();
    CHECK(power_touch_wake(lv_tick_get()));
    CHECK(!power_is_asleep() && !power_screen_off() && !pin_lock_active());
    CHECK(power_lifecycle_stats().last_wake==WakeReason::Touch);
    CHECK(power_lifecycle_stats().light_wakes==before_touch.light_wakes+1);
    CHECK(power_lifecycle_stats().motion_cpu_wakes==before_touch.motion_cpu_wakes);
    CHECK(!power_lifecycle_stats().motion_glance);
    quick_controls_screen_show();pump();
    CHECK(tap_key("Lock"));
    CHECK(pin_lock_active() && persisted_lock() && lv_screen_active()==home);
    CHECK(!power_screen_locked() && !power_screen_off());
    auto* indicator = lv_obj_get_child(home, lv_obj_get_child_count(home)-2);
    CHECK(lv_obj_get_child_count(indicator)==2);
    // All four corners of the full padlock, not just its center, must fit.
    lv_obj_update_layout(home);
    lv_area_t lock_bounds;lv_obj_get_coords(indicator,&lock_bounds);
    CHECK(lock_bounds.x1>WATCH_DISPLAY_WIDTH/2 && lock_bounds.y1<48);
    CHECK(WATCH_DISPLAY_WIDTH-1-lock_bounds.x2>=60);
    CHECK(watch_display_contains(lock_bounds.x1,lock_bounds.y1));
    CHECK(watch_display_contains(lock_bounds.x2,lock_bounds.y1));
    CHECK(watch_display_contains(lock_bounds.x1,lock_bounds.y2));
    CHECK(watch_display_contains(lock_bounds.x2,lock_bounds.y2));
    gps_screen_power_on();sim::hardware.satellites=24;sim::refresh_status_icons();
    lv_obj_update_layout(home);
    auto* gps=find(home,LV_SYMBOL_GPS " 24");CHECK(gps);
    lv_area_t gps_bounds;lv_obj_get_coords(gps,&gps_bounds);
    CHECK(gps_bounds.x2+WATCH_STATUS_GAP<lock_bounds.x1);
    CHECK(watch_display_contains(gps_bounds.x1,gps_bounds.y1));
    CHECK(watch_display_contains(gps_bounds.x2,gps_bounds.y1));


    auto* body=lv_obj_get_child(indicator,1);
    CHECK(lv_color_to_u32(lv_obj_get_style_bg_color(body,LV_PART_MAIN))==lv_color_to_u32(lv_color_hex(0x00ff80)));

    // The first touch is consumed, even at the first digit's coordinates.
    sample(85,200,true);
    CHECK(pin_lock_unlock_screen_active());
    sample(85,200,false);pump();
    CHECK(find(lv_screen_active(),"  O  O  O  O  "));
    CHECK(tap_key("9") && tap_key("8") && tap_key("7") && tap_key("6"));
    CHECK(pin_lock_active() && pin_lock_unlock_screen_active());
    CHECK(find(lv_screen_active(),"Incorrect PIN - try again"));
    CHECK(tap_key("1") && tap_key("2") && tap_key(LV_SYMBOL_BACKSPACE));
    CHECK(find(lv_screen_active(),"  *  O  O  O  "));
    CHECK(tap_key("Clear"));
    CHECK(find(lv_screen_active(),"  O  O  O  O  "));

    // Back toggles the protected watch face, discarding partial PINs.
    CHECK(tap_key("1") && tap_key("2"));
    CHECK(power_back_button_down(lv_tick_get()));power_back_button_up(lv_tick_get());pump();
    CHECK(pin_lock_active()&&lv_screen_active()==home&&persisted_lock());
    CHECK(power_back_button_down(lv_tick_get()));power_back_button_up(lv_tick_get());pump();
    CHECK(pin_lock_unlock_screen_active()&&shows_current_time());
    CHECK(find(lv_screen_active(),"  O  O  O  O  "));
    clock_screen_set_12h(false);lv_tick_inc(1100);pump();CHECK(shows_current_time()&&large_time_fits());
    clock_screen_set_12h(true);lv_tick_inc(1100);pump();CHECK(shows_current_time()&&large_time_fits());
    struct tm prior{};clock_screen_get_local_time(&prior);
    lv_tick_inc(61000);pump();CHECK(shows_current_time());
    struct tm later{};clock_screen_get_local_time(&later);
    CHECK(prior.tm_min!=later.tm_min);
    CHECK(power_back_button_down(lv_tick_get()));power_back_button_up(lv_tick_get());pump();
    tap(85,200);CHECK(pin_lock_unlock_screen_active());
    CHECK(find(lv_screen_active(),"  O  O  O  O  "));
    // Power blanks the keypad without authenticating, then wakes to it.
    CHECK(tap_key("1"));
    power_button_down(lv_tick_get());power_button_up(lv_tick_get());
    CHECK(!power_allow_click()&&power_screen_off()&&pin_lock_active());
    CHECK(power_touch_wake(lv_tick_get()));pump();
    CHECK(!power_screen_off()&&pin_lock_unlock_screen_active()&&shows_current_time());
    CHECK(find(lv_screen_active(),"  O  O  O  O  "));
    power_button_down(lv_tick_get());power_button_up(lv_tick_get());
    CHECK(!power_allow_click()&&power_screen_off());
    power_button_down(lv_tick_get());power_button_up(lv_tick_get());
    CHECK(!power_allow_click()&&!power_screen_off()&&pin_lock_unlock_screen_active());
    CHECK(shows_current_time());

    // If an incidental background transition occurs, lock enforcement restores home.
    settings_screen_show();pin_lock_enforce();CHECK(lv_screen_active()==home);
    tap(205,250);CHECK(pin_lock_unlock_screen_active());
    CHECK(tap_key("1") && tap_key("2"));
    screenoff();CHECK(pin_lock_active() && lv_screen_active()==home && power_screen_off());
    power_button_down(lv_tick_get());power_button_up(lv_tick_get());
    CHECK(!power_allow_click() && !power_screen_off() && pin_lock_unlock_screen_active());
    CHECK(find(lv_screen_active(),"  O  O  O  O  "));
    CHECK(enter_pin("5566"));
    CHECK(!pin_lock_active() && !persisted_lock() && lv_screen_active()==home);
    CHECK(lv_color_to_u32(lv_obj_get_style_bg_color(body,LV_PART_MAIN))==lv_color_to_u32(lv_color_hex(0x333333)));
    sim::power_button_click();pump();CHECK(lv_screen_active()!=home);

    // Short taps update display inactivity even when no held pointer is
    // visible at the outer loop. Older LVGL activity must not undo a Back press.
    power_set_screenoff_timeout(60000,10000);
    CHECK(power_note_display_activity(69990,10));
    CHECK(!power_note_display_activity(70000,100));
    power_tick(70000);CHECK(!power_screen_off()&&!pin_lock_active());
    power_tick(129979);CHECK(!power_screen_off());
    power_tick(129980);CHECK(power_screen_off()&&!pin_lock_active());
    CHECK(power_touch_wake(129981)&&!power_screen_off()&&!pin_lock_active());
    CHECK(!power_touch_wake(129982));
    screenoff();
    power_tick(134979);CHECK(!pin_lock_active());
    power_button_down(134979);power_button_up(134979);CHECK(!power_allow_click());
    CHECK(!pin_lock_active()&&!power_screen_off());
    // Active GPS blocks light sleep, but must not prevent PIN protection.
    gps_screen_power_on();
    CHECK(gps_screen_is_powered());
    power_tick(194979);CHECK(power_screen_off()&&!pin_lock_active());
    power_tick(434978);CHECK(!pin_lock_active());
    power_tick(434979);CHECK(power_screen_off()&&pin_lock_active()&&!power_is_asleep());
    CHECK(persisted_lock());
    CHECK(power_back_button_down(434980));power_back_button_up(434981);
    CHECK(pin_lock_unlock_screen_active());
    CHECK(enter_pin("5566")&&!pin_lock_active());
    // Never screen-off still allows PIN auto-lock on an illuminated watch.
    power_set_screenoff_timeout(0,440000);
    power_set_autolock_timeout(300000,440000);
    power_tick(739999);CHECK(!pin_lock_active()&&!power_screen_off());
    power_tick(740000);CHECK(pin_lock_active()&&!power_screen_off());
    tap(205,250);CHECK(enter_pin("5566")&&!pin_lock_active());
    // Never auto-lock does not disable screen-off.
    power_set_screenoff_timeout(60000,750000);
    power_set_autolock_timeout(0,750000);
    power_tick(810000);CHECK(power_screen_off());
    power_tick(1200000);CHECK(!pin_lock_active());
    CHECK(power_back_button_down(1200001));power_back_button_up(1200002);
    power_set_autolock_timeout(300000,1200002);
    // Lock survives simulated three-second shutdown and cold boot.
    pin_lock_activate();CHECK(persisted_lock());
    power_button_down(1210000);power_tick(1213000);power_button_up(1213000);power_tick(1213900);
    CHECK(power_is_asleep() && pin_lock_active());
    CHECK(!power_touch_wake(1213901)&&power_is_asleep());
    power_button_down(1216000);power_button_up(1216100);CHECK(power_is_asleep());
    power_button_down(1217000);power_tick(1220000);power_button_up(1220100);
    lv_tick_inc(1501);sim::tick_boot();pump();
    CHECK(!power_is_asleep() && pin_lock_active() && persisted_lock() && lv_screen_active()==home);
    tap(205,250);CHECK(pin_lock_unlock_screen_active());
    CHECK(enter_pin("5566"));
    CHECK(!pin_lock_active() && !persisted_lock() && lv_screen_active()==home);
    // First setup takes two matching entries; mismatches and cancellation
    // must not replace the existing default PIN.
    CHECK(open_pin_settings("Set PIN")&&find(lv_screen_active(),"Enter new 4-digit PIN"));
    CHECK(enter_pin("0732")&&find(lv_screen_active(),"Confirm new PIN"));
    CHECK(enter_pin("0733")&&find(lv_screen_active(),"PINs differ - enter new PIN"));
    CHECK(!pin_settings_configured());
    CHECK(enter_pin("0732")&&enter_pin("0732"));
    CHECK(pin_settings_configured()&&find(lv_screen_active(),"PIN saved - press Back"));
    sim::back_button_click();pump();CHECK(settings_screen_is_active());
    CHECK(find(lv_screen_active(),"Change PIN"));
    {Preferences p;CHECK(p.begin("watchlock",true));auto value=p.getString("pin_v1","");CHECK(value.length()==96);p.end();}
    pin_lock_restore();CHECK(pin_settings_configured());
    pin_lock_activate();tap(205,250);CHECK(pin_lock_unlock_screen_active());
    CHECK(enter_pin("5566")&&pin_lock_active());
    CHECK(enter_pin("0732")&&!pin_lock_active());

    // Changes require the current custom PIN. Leaving (or screen-off) drops
    // both current-PIN authorization and any unconfirmed new PIN.
    CHECK(open_pin_settings("Change PIN")&&find(lv_screen_active(),"Enter current PIN"));
    CHECK(enter_pin("5566")&&find(lv_screen_active(),"Incorrect current PIN"));
    CHECK(enter_pin("0732")&&find(lv_screen_active(),"Enter new 4-digit PIN"));
    CHECK(enter_pin("8675")&&find(lv_screen_active(),"Confirm new PIN"));
    sim::back_button_click();pump();CHECK(settings_screen_is_active());
    CHECK(open_pin_settings("Change PIN")&&find(lv_screen_active(),"Enter current PIN"));
    CHECK(enter_pin("0732")&&tap_key("8"));
    screenoff();CHECK(!pin_settings_is_active()&&power_screen_off());
    screenon();pump();
    CHECK(open_pin_settings("Change PIN")&&find(lv_screen_active(),"Enter current PIN"));
    CHECK(enter_pin("0732")&&enter_pin("8675")&&enter_pin("8676"));
    CHECK(find(lv_screen_active(),"PINs differ - enter new PIN"));
    CHECK(enter_pin("8675")&&enter_pin("8675")&&find(lv_screen_active(),"PIN saved - press Back"));
    sim::back_button_click();pump();CHECK(settings_screen_is_active());
    pin_lock_restore();pin_lock_activate();tap(205,250);
    CHECK(enter_pin("0732")&&pin_lock_active());
    CHECK(enter_pin("8675")&&!pin_lock_active()&&lv_screen_active()==home);
    return 0;
}
