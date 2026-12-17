#include "alarm.h"
#include "alarm_screen.h"
#include "timer_screen.h"
#include "screen_owner.h"
#ifdef TWATCH_ADDON_SDK
#include "platform_hooks.h"
#endif
#include "pin_lock_screen.h"
#include "webpanel.h"
#include <atomic>
#include "api_client.h"
#include "watch_display_geometry.h"
#include "power_manager.h"
#include "battery_leaf.h"
#include "settings_screen.h"
#include "status_cache.h"
#include <Preferences.h>
#include <cstring>
#include <cstdio>
#include <ctime>
#ifdef TWATCH_SIMULATOR
#include <cstdint>
#else
#include <esp_random.h>
#include <mbedtls/md.h>
#include <mbedtls/pkcs5.h>
#endif

void clock_screen_show();
void clock_screen_get_local_time(struct tm* out);
bool clock_screen_uses_12h();
void main_loop_request_lvgl_priority(int cycles);

namespace {
constexpr char DEFAULT_PIN[] = "5566";
constexpr unsigned PIN_LENGTH=4;
constexpr unsigned SALT_BYTES=16, HASH_BYTES=32, RECORD_LENGTH=(SALT_BYTES+HASH_BYTES)*2;
constexpr char RECORD_KEY[]="pin_v1";
char credential[RECORD_LENGTH+1]={};
bool configured=false;

// Real devices use salted PBKDF2-HMAC-SHA256. Simulator Preferences is
// process-local mock storage, so its verifier is deliberately a mock (not
// a cryptographic security boundary and never copied to a physical watch).
void wipe(void* data,size_t n){
    volatile unsigned char* p=static_cast<volatile unsigned char*>(data);
    while(n--)*p++=0;
}
bool derive(const char* pin,const unsigned char* salt,unsigned char* hash){
#ifdef TWATCH_SIMULATOR
    uint32_t state=2166136261u;
    for(unsigned i=0;i<SALT_BYTES;++i)state=(state^salt[i])*16777619u;
    for(unsigned i=0;i<PIN_LENGTH;++i)state=(state^static_cast<unsigned char>(pin[i]))*16777619u;
    for(unsigned i=0;i<HASH_BYTES;++i){state=state*1664525u+1013904223u;hash[i]=state>>24;}
    return true;
#else
    mbedtls_md_context_t ctx;
    mbedtls_md_init(&ctx);
    const auto* info=mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
    bool ok=info&&mbedtls_md_setup(&ctx,info,1)==0&&
        mbedtls_pkcs5_pbkdf2_hmac(&ctx,reinterpret_cast<const unsigned char*>(pin),PIN_LENGTH,
            salt,SALT_BYTES,4096,HASH_BYTES,hash)==0;
    mbedtls_md_free(&ctx);
    return ok;
#endif
}
void random_salt(unsigned char* salt){
#ifdef TWATCH_SIMULATOR
    static uint32_t counter=1;
    uint32_t state=++counter^lv_tick_get();
    for(unsigned i=0;i<SALT_BYTES;++i){state=state*1664525u+1013904223u;salt[i]=state>>24;}
#else
    esp_fill_random(salt,SALT_BYTES);
#endif
}
char hex_digit(unsigned n){return "0123456789abcdef"[n&15];}
int hex_value(char c){return c>='0'&&c<='9'?c-'0':c>='a'&&c<='f'?c-'a'+10:-1;}
void to_hex(const unsigned char* bytes,unsigned n,char* text){
    for(unsigned i=0;i<n;++i){text[2*i]=hex_digit(bytes[i]>>4);text[2*i+1]=hex_digit(bytes[i]);}
}
bool from_hex(const char* text,unsigned n,unsigned char* bytes){
    for(unsigned i=0;i<n;++i){int hi=hex_value(text[2*i]),lo=hex_value(text[2*i+1]);if(hi<0||lo<0)return false;bytes[i]=static_cast<unsigned char>(hi*16+lo);}
    return true;
}
bool verify_pin(const char* pin){
    if(!configured)return std::strcmp(pin,DEFAULT_PIN)==0;
    if(std::strlen(credential)!=RECORD_LENGTH)return false;
    unsigned char salt[SALT_BYTES],expected[HASH_BYTES],actual[HASH_BYTES]={};
    if(!from_hex(credential,SALT_BYTES,salt)||!from_hex(credential+2*SALT_BYTES,HASH_BYTES,expected))return false;
    bool ok=derive(pin,salt,actual);
    unsigned diff=0;
    for(unsigned i=0;i<HASH_BYTES;++i)diff|=actual[i]^expected[i];
    wipe(actual,sizeof(actual));
    return ok&&diff==0;
}
bool save_pin(const char* pin){
    unsigned char salt[SALT_BYTES],hash[HASH_BYTES]={};
    char record[RECORD_LENGTH+1]={};
    random_salt(salt);
    if(!derive(pin,salt,hash)){wipe(hash,sizeof(hash));return false;}
    to_hex(salt,SALT_BYTES,record);to_hex(hash,HASH_BYTES,record+2*SALT_BYTES);wipe(hash,sizeof(hash));
    Preferences prefs;
    if(!prefs.begin("watchlock",false))return false;
    bool ok=prefs.putString(RECORD_KEY,record)==RECORD_LENGTH;
    prefs.end();
    if(ok){std::memcpy(credential,record,sizeof(credential));configured=true;webpanel_stop();}
    return ok;
}
constexpr uint32_t GREEN = 0x00ff80;
lv_obj_t *home = nullptr, *indicator = nullptr, *shield = nullptr;
lv_obj_t *unlock_screen = nullptr, *dots = nullptr, *message = nullptr, *unlock_time = nullptr;
lv_obj_t *unlock_battery_fill=nullptr,*unlock_battery_label=nullptr,*unlock_battery_nub=nullptr;
battery_leaf::Indicator unlock_leaf;
int unlock_battery_pct=-2;
bool unlock_battery_charging=false;
uint32_t unlock_time_at=0;
std::atomic<bool> active{false}; // HTTPS login also checks the lock.
char entered[PIN_LENGTH+1] = {};
unsigned length = 0;

void icon_color(lv_obj_t* icon, lv_color_t color) {
    lv_obj_set_style_border_color(lv_obj_get_child(icon, 0), color, 0);
    lv_obj_set_style_bg_color(lv_obj_get_child(icon, 1), color, 0);
}

void persist(bool value) {
    Preferences prefs;
    if (prefs.begin("watchlock", false)) {
        prefs.putBool("locked", value);
        prefs.end();
    }
}

void update_home() {
    if (!home) return;
    icon_color(indicator, lv_color_hex(active ? GREEN : 0x333333));
    if (active) {
        lv_obj_clear_flag(shield, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(shield);
    } else {
        lv_obj_add_flag(shield, LV_OBJ_FLAG_HIDDEN);
    }
}

void render_dots(lv_obj_t* target,unsigned count) {
    char masked[] = "  O  O  O  O  ";
    // Never display the digit itself, even briefly.
    for (unsigned i = 0; i < count; ++i) masked[2 + i * 3] = '*';
    lv_label_set_text(target, masked);
}

void update_dots(){render_dots(dots,length);}

void clear_entry() {
    wipe(entered,sizeof(entered));
    length = 0;
    if (dots) update_dots();
    if (message) {
        lv_label_set_text(message, "");
        lv_obj_set_style_text_color(message, lv_color_hex(0x9baab8), 0);
    }
}

void digit_pressed(lv_event_t* event) {
    if (!active || lv_screen_active() != unlock_screen) return;
    auto* button = static_cast<lv_obj_t*>(lv_event_get_target(event));
    const char* text = lv_label_get_text(lv_obj_get_child(button, 0));
    if (text[0] == 'C') { clear_entry(); return; }
    if (std::strcmp(text, LV_SYMBOL_BACKSPACE) == 0) {
        if (length) entered[--length] = '\0';
        update_dots();
        return;
    }
    if (length >= PIN_LENGTH || text[0] < '0' || text[0] > '9') return;
    if (!length) clear_entry();
    entered[length++] = text[0];
    update_dots();
    if (length != PIN_LENGTH) return;

    if (verify_pin(entered)) {
        persist(false);
        active = false;
        clear_entry();
        update_home();
        // The successful fourth click is consumed by this screen.
        if(alarm_is_ringing())alarm_screen_show_ringing();
        else if(timer_expired())timer_screen_show();
        else clock_screen_show();
    } else {
        clear_entry();
        lv_label_set_text(message, "Incorrect PIN - try again");
        lv_obj_set_style_text_color(message, lv_color_hex(0xff6666), 0);
    }
}

// Same 60 x 20 body, terminal, palette and bottom offset as the watch face.
void build_unlock_battery(lv_obj_t* screen){
    auto* container=lv_obj_create(screen);
    lv_obj_set_size(container,70,20);
    lv_obj_set_style_bg_opa(container,LV_OPA_TRANSP,0);
    lv_obj_set_style_border_width(container,0,0);
    lv_obj_set_style_pad_all(container,0,0);
    lv_obj_clear_flag(container,static_cast<lv_obj_flag_t>(LV_OBJ_FLAG_SCROLLABLE|LV_OBJ_FLAG_CLICKABLE));
    lv_obj_align(container,LV_ALIGN_BOTTOM_MID,0,-10);
    auto* body=lv_obj_create(container);
    lv_obj_set_pos(body,0,0);lv_obj_set_size(body,60,20);
    lv_obj_set_style_bg_color(body,lv_color_black(),0);
    lv_obj_set_style_bg_opa(body,LV_OPA_COVER,0);
    lv_obj_set_style_border_color(body,lv_color_white(),0);
    lv_obj_set_style_border_width(body,2,0);
    lv_obj_set_style_radius(body,4,0);
    lv_obj_set_style_pad_all(body,0,0);
    lv_obj_clear_flag(body,static_cast<lv_obj_flag_t>(LV_OBJ_FLAG_SCROLLABLE|LV_OBJ_FLAG_CLICKABLE));
    unlock_battery_fill=lv_obj_create(body);
    lv_obj_set_pos(unlock_battery_fill,0,0);lv_obj_set_size(unlock_battery_fill,0,16);
    lv_obj_set_style_bg_opa(unlock_battery_fill,LV_OPA_COVER,0);
    lv_obj_set_style_border_width(unlock_battery_fill,0,0);
    lv_obj_set_style_radius(unlock_battery_fill,2,0);
    lv_obj_set_style_pad_all(unlock_battery_fill,0,0);
    lv_obj_clear_flag(unlock_battery_fill,static_cast<lv_obj_flag_t>(LV_OBJ_FLAG_SCROLLABLE|LV_OBJ_FLAG_CLICKABLE));
    unlock_battery_label=lv_label_create(body);
    lv_obj_set_style_text_color(unlock_battery_label,lv_color_white(),0);
    lv_obj_set_style_text_font(unlock_battery_label,&lv_font_montserrat_14,0);
    lv_label_set_text(unlock_battery_label,"--");
    lv_obj_center(unlock_battery_label);
    unlock_battery_nub=lv_obj_create(container);
    lv_obj_set_pos(unlock_battery_nub,60,5);lv_obj_set_size(unlock_battery_nub,10,10);
    lv_obj_set_style_bg_color(unlock_battery_nub,lv_color_white(),0);
    lv_obj_set_style_bg_opa(unlock_battery_nub,LV_OPA_COVER,0);
    lv_obj_set_style_border_width(unlock_battery_nub,0,0);
    lv_obj_set_style_radius(unlock_battery_nub,2,0);
    lv_obj_set_style_pad_all(unlock_battery_nub,0,0);
    lv_obj_clear_flag(unlock_battery_nub,static_cast<lv_obj_flag_t>(LV_OBJ_FLAG_SCROLLABLE|LV_OBJ_FLAG_CLICKABLE));
    unlock_leaf.build(container,body,unlock_battery_nub);
}
void refresh_unlock_battery(){
    unlock_leaf.refresh();
    if(!unlock_battery_label)return;
    const auto cached=status_cache_snapshot();
    const int pct=cached.battery_valid?(cached.battery_percent<0?0:cached.battery_percent>100?100:cached.battery_percent):-1;
    const bool charging=cached.battery_valid&&cached.charging;
    if(pct==unlock_battery_pct&&charging==unlock_battery_charging)return;
    unlock_battery_pct=pct;unlock_battery_charging=charging;
    const auto color=lv_color_hex(pct>=51?0x116611:pct>=35?0x997700:pct>=15?0x992222:0x550000);
    lv_obj_set_width(unlock_battery_fill,pct<0?0:pct*56/100);
    lv_obj_set_style_bg_color(unlock_battery_fill,color,0);
    lv_obj_set_style_bg_color(unlock_battery_nub,pct<0?lv_color_white():color,0);
    if(pct<0)lv_label_set_text(unlock_battery_label,"--");
    else if(charging)lv_label_set_text_fmt(unlock_battery_label,"%d%% " LV_SYMBOL_CHARGE,pct);
    else lv_label_set_text_fmt(unlock_battery_label,"%d%%",pct);
}

lv_obj_t* build_pin_keypad(const char* heading,lv_obj_t*& mask,lv_obj_t*& prompt,lv_event_cb_t on_digit,lv_obj_t** title_out=nullptr) {
    auto* previous_display = lv_display_get_default();
    lv_display_set_default(lv_obj_get_display(home));
    auto* screen = lv_obj_create(nullptr);
    lv_display_set_default(previous_display);
    lv_obj_clear_flag(screen, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(screen, lv_color_hex(0x080e17), 0);
    lv_obj_set_style_pad_all(screen, 0, 0);
    lv_obj_set_style_border_width(screen, 0, 0);
    lv_obj_set_style_text_color(screen, lv_color_white(), 0);
    const bool unlocking=on_digit==digit_pressed;
    auto* icon = pin_lock_icon_create(screen, lv_color_hex(GREEN), 30);
    lv_obj_align(icon, LV_ALIGN_TOP_MID, unlocking?-118:0, unlocking?74:18);
    if(unlocking){
        unlock_time=lv_label_create(screen);
        lv_obj_set_style_text_font(unlock_time,&lv_font_montserrat_48,0);
        lv_obj_set_style_text_color(unlock_time,lv_color_white(),0);
        lv_obj_align(unlock_time,LV_ALIGN_TOP_MID,0,14);
    }
    auto* title = lv_label_create(screen);
    lv_label_set_text(title,heading);if(title_out)*title_out=title;
    lv_obj_set_style_text_font(title, &lv_font_montserrat_20, 0);
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, unlocking?77:56);
    mask = lv_label_create(screen);
    lv_obj_set_style_text_font(mask, &lv_font_montserrat_28, 0);
    lv_obj_set_style_text_color(mask, lv_color_hex(GREEN), 0);
    lv_obj_align(mask, LV_ALIGN_TOP_MID, 0, unlocking?108:92);
    prompt = lv_label_create(screen);
    lv_obj_set_style_text_font(prompt, &lv_font_montserrat_16, 0);
    lv_obj_align(prompt, LV_ALIGN_TOP_MID, 0, unlocking?144:135);

    const char* keys[] = {"1","2","3","4","5","6","7","8","9","Clear","0",LV_SYMBOL_BACKSPACE};
    for (unsigned i = 0; i < 12; ++i) {
        auto* button = lv_button_create(screen);
        lv_obj_set_size(button, 110, 67);
        lv_obj_set_pos(button, 30 + (i % 3) * 120, 166 + (i / 3) * 77);
        lv_obj_set_style_radius(button, 14, 0);
        lv_obj_set_style_bg_color(button, lv_color_hex(0x172331), 0);
        lv_obj_set_style_bg_color(button, lv_color_hex(0x125348), LV_STATE_PRESSED);
        lv_obj_set_style_border_width(button, 1, 0);
        lv_obj_set_style_border_color(button, lv_color_hex(0x344657), 0);
        auto* label = lv_label_create(button);
        lv_label_set_text(label, keys[i]);
        lv_obj_set_style_text_font(label, i == 9 ? &lv_font_montserrat_16 : &lv_font_montserrat_28, 0);
        lv_obj_center(label);
        lv_obj_clear_flag(label, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(button, on_digit, LV_EVENT_CLICKED, nullptr);
    }
    if(unlocking)build_unlock_battery(screen);
    return screen;
}

// Separate entry state: viewing PIN settings never changes lock state.
enum class PinStage { Current, New, Confirm, Saved, Idle };
lv_obj_t *pin_screen=nullptr,*pin_dots=nullptr,*pin_prompt=nullptr;
PinStage stage=PinStage::Idle;
void (*pin_settings_return)()=nullptr;
char pending[PIN_LENGTH+1]={},candidate[PIN_LENGTH+1]={};
unsigned pending_length=0;
void reset_pin_flow(){
    wipe(pending,sizeof(pending));wipe(candidate,sizeof(candidate));pending_length=0;stage=PinStage::Idle;
}
void pin_prompt_text(const char* text,bool error=false){
    lv_label_set_text(pin_prompt,text);
    lv_obj_set_style_text_color(pin_prompt,lv_color_hex(error?0xff6666:0x9baab8),0);
}
const char* stage_text(){
    switch(stage){
        case PinStage::Current:return "Enter current PIN";
        case PinStage::New:return "Enter new 4-digit PIN";
        case PinStage::Confirm:return "Confirm new PIN";
        case PinStage::Saved:return "PIN saved - press Back";
        default:return "";
    }
}
void reset_pending(){
    wipe(pending,sizeof(pending));pending_length=0;render_dots(pin_dots,0);
}
void pin_digit_pressed(lv_event_t* event){
    if(active||lv_screen_active()!=pin_screen||stage==PinStage::Idle||stage==PinStage::Saved)return;
    auto* button=static_cast<lv_obj_t*>(lv_event_get_target(event));
    const char* text=lv_label_get_text(lv_obj_get_child(button,0));
    if(text[0]=='C'){reset_pending();pin_prompt_text(stage_text());return;}
    if(std::strcmp(text,LV_SYMBOL_BACKSPACE)==0){
        if(pending_length)pending[--pending_length]=0;
        render_dots(pin_dots,pending_length);return;
    }
    if(pending_length>=PIN_LENGTH||text[0]<'0'||text[0]>'9')return;
    if(!pending_length)pin_prompt_text(stage_text());
    pending[pending_length++]=text[0];render_dots(pin_dots,pending_length);
    if(pending_length!=PIN_LENGTH)return;
    if(stage==PinStage::Current){
        bool ok=verify_pin(pending);reset_pending();
        if(ok){stage=PinStage::New;pin_prompt_text(stage_text());}
        else pin_prompt_text("Incorrect current PIN",true);
        return;
    }
    if(stage==PinStage::New){
        std::memcpy(candidate,pending,sizeof(candidate));reset_pending();
        stage=PinStage::Confirm;pin_prompt_text(stage_text());return;
    }
    const bool match=std::strcmp(pending,candidate)==0;
    const bool saved=match&&save_pin(candidate);
    reset_pending();wipe(candidate,sizeof(candidate));
    stage=saved?PinStage::Saved:PinStage::New;
    if(saved){
        pin_prompt_text(stage_text());
        // Keep the success message visible and make the keypad inactive.
        for(unsigned i=0;i<lv_obj_get_child_count(pin_screen);++i){
            auto* child=lv_obj_get_child(pin_screen,i);
            if(lv_obj_check_type(child,&lv_button_class))lv_obj_add_state(child,LV_STATE_DISABLED);
        }
    }else pin_prompt_text(match?"Save failed - enter new PIN":"PINs differ - enter new PIN",true);
}

lv_obj_t *challenge_screen=nullptr,*challenge_dots=nullptr,*challenge_prompt=nullptr,*challenge_title=nullptr;
void (*challenge_done)(bool)=nullptr;
char challenge_pin[PIN_LENGTH+1]{};
unsigned challenge_length=0,challenge_failures=0;
uint32_t challenge_blocked_at=0;
void challenge_clear(){
    wipe(challenge_pin,sizeof(challenge_pin));challenge_length=0;
    if(challenge_dots)render_dots(challenge_dots,0);
}
void challenge_finish(bool ok){
    auto done=challenge_done;challenge_done=nullptr;challenge_clear();
    if(done)done(ok);
}
void challenge_digit(lv_event_t* event){
    if(active||!challenge_done||lv_screen_active()!=challenge_screen||power_screen_off())return;
    if(challenge_failures>=5&&uint32_t(lv_tick_get()-challenge_blocked_at)<30000){
        lv_label_set_text(challenge_prompt,"Wait 30 seconds");return;
    }
    if(challenge_failures>=5)challenge_failures=0;
    auto* button=static_cast<lv_obj_t*>(lv_event_get_target(event));
    const char* text=lv_label_get_text(lv_obj_get_child(button,0));
    if(text[0]=='C'){challenge_clear();return;}
    if(std::strcmp(text,LV_SYMBOL_BACKSPACE)==0){
        if(challenge_length)challenge_pin[--challenge_length]=0;
        render_dots(challenge_dots,challenge_length);return;
    }
    if(challenge_length>=PIN_LENGTH||text[0]<'0'||text[0]>'9')return;
    challenge_pin[challenge_length++]=text[0];render_dots(challenge_dots,challenge_length);
    if(challenge_length!=PIN_LENGTH)return;
    bool ok=verify_pin(challenge_pin);challenge_clear();
    if(ok){challenge_failures=0;challenge_finish(true);}
    else{++challenge_failures;challenge_blocked_at=lv_tick_get();lv_label_set_text(challenge_prompt,challenge_failures>=5?"Wait 30 seconds":"Incorrect PIN - try again");}
}
void refresh_unlock_time(bool force=false){
    if(!unlock_time)return;
    const uint32_t now=lv_tick_get();
    if(!force && uint32_t(now-unlock_time_at)<1000)return;
    unlock_time_at=now;
    refresh_unlock_battery();
    struct tm local{};
    clock_screen_get_local_time(&local);
    char value[24]={};
    if(!std::strftime(value,sizeof(value),clock_screen_uses_12h()?"%I:%M %p":"%H:%M",&local))return;
    if(std::strcmp(lv_label_get_text(unlock_time),value))lv_label_set_text(unlock_time,value);
}
void show_keypad() {
    if (!active || power_screen_off() || power_shutting_down() || power_is_asleep()) return;
    if (lv_screen_active() == unlock_screen) return;
    if(!unlock_screen)unlock_screen=build_pin_keypad("UNLOCK WATCH",dots,message,digit_pressed);
    clear_entry();
    refresh_unlock_time(true);
    main_loop_request_lvgl_priority(8);
    screen_owner_set(unlock_screen,"","Lock");lv_screen_load(unlock_screen);
}
}

lv_obj_t* pin_lock_icon_create(lv_obj_t* parent, lv_color_t color, int size) {
    auto* icon = lv_obj_create(parent);
    lv_obj_remove_style_all(icon);
    lv_obj_set_size(icon, size, size);
    lv_obj_clear_flag(icon, static_cast<lv_obj_flag_t>(LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE));
    auto* shackle = lv_obj_create(icon);
    lv_obj_remove_style_all(shackle);
    lv_obj_set_size(shackle, size * 3 / 5, size * 3 / 5);
    lv_obj_set_style_radius(shackle, size / 4, 0);
    lv_obj_set_style_border_width(shackle, size >= 26 ? 3 : 2, 0);
    lv_obj_set_style_border_color(shackle, color, 0);
    lv_obj_align(shackle, LV_ALIGN_TOP_MID, 0, 0);
    lv_obj_clear_flag(shackle, static_cast<lv_obj_flag_t>(LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE));
    auto* body = lv_obj_create(icon);
    lv_obj_remove_style_all(body);
    lv_obj_set_size(body, size * 4 / 5, size * 3 / 5);
    lv_obj_set_style_bg_opa(body, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(body, color, 0);
    lv_obj_set_style_radius(body, size / 8, 0);
    lv_obj_align(body, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_obj_clear_flag(body, static_cast<lv_obj_flag_t>(LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE));
    return icon;
}

void pin_lock_init(lv_obj_t* clock) {
    if (home) return;
    home = clock;
    indicator = pin_lock_icon_create(home, lv_color_hex(0x333333), WATCH_LOCK_SIZE);
    // Reserve a dedicated slot beside the GPS satellite counter. A 20px
    // indicator here stays fully inside the conservative 90px corner mask.
    lv_obj_align(indicator, LV_ALIGN_TOP_RIGHT, -WATCH_LOCK_RIGHT_INSET, WATCH_LOCK_TOP_INSET);

    // A transparent, non-bubbling target covers the clock without changing its
    // appearance. Interact on press, then wait for release so it cannot type.
    shield = lv_obj_create(home);
    lv_obj_remove_style_all(shield);
    lv_obj_set_size(shield, lv_pct(100), lv_pct(100));
    lv_obj_center(shield);
    lv_obj_clear_flag(shield, static_cast<lv_obj_flag_t>(LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_GESTURE_BUBBLE | LV_OBJ_FLAG_EVENT_BUBBLE));
    lv_obj_add_flag(shield, LV_OBJ_FLAG_CLICKABLE);
    auto open = [](lv_event_t* e) {
        if (!active || lv_screen_active() != home) return;
        auto* input = lv_event_get_indev(e);
        if (input) lv_indev_wait_release(input);
        show_keypad();
    };
    lv_obj_add_event_cb(shield, open, LV_EVENT_PRESSED, nullptr);
    // Also catch presses on the clock's own padding, if any.
    lv_obj_add_event_cb(home, open, LV_EVENT_PRESSED, nullptr);

    pin_lock_restore();
}

void pin_lock_restore() {
    active = false;
    configured=false;wipe(credential,sizeof(credential));reset_pin_flow();
    Preferences prefs;
    if (prefs.begin("watchlock", true)) {
        active = prefs.getBool("locked", false);
        auto saved=prefs.getString(RECORD_KEY,"");
        configured=saved.length()!=0;
        // Malformed nonempty records fail closed rather than using the default PIN.
        if(saved.length()==RECORD_LENGTH)std::memcpy(credential,saved.c_str(),RECORD_LENGTH);
        prefs.end();
    }
    clear_entry();
    update_home();
}

void pin_lock_activate() {
    if (!home || active) return;
    active = true;
    webpanel_pair_revoke();api_client_stop();
#ifdef TWATCH_ADDON_SDK
    addon_sdk_power_hidden(true);
#endif
    persist(true);
    clear_entry();
    update_home();
    // When auto-locking a sleeping display, do not force a synchronous
    // clock redraw against the paused QSPI pipeline. Wake invalidates it.
    if (power_screen_off()) lv_screen_load(home);
    else clock_screen_show();
}
bool pin_lock_active() { return active; }
bool pin_lock_unlock_screen_active() { return active && unlock_screen && lv_screen_active() == unlock_screen; }
void pin_lock_show_unlock(){show_keypad();}
bool pin_lock_handle_back() {
    if (!active) return false;
    if(pin_lock_unlock_screen_active()){
        clear_entry();
        clock_screen_show();
    }else show_keypad();
    return true;
}
void pin_lock_on_screenoff() {
    if(pin_settings_is_active())pin_settings_back();
    pin_challenge_back();
    if (!active || !home) return;
    clear_entry();
    if (lv_screen_active() != home) lv_screen_load(home);
}
void pin_lock_enforce() {
    if (!active || !home) return;
    if (pin_lock_unlock_screen_active() && !power_screen_off())refresh_unlock_time();
    if (lv_screen_active() != home && lv_screen_active() != unlock_screen) {
        clear_entry();
        lv_screen_load(home);
    }
}

bool pin_settings_configured(){return configured;}
bool pin_settings_is_active(){return pin_screen&&lv_screen_active()==pin_screen;}
void pin_settings_show(){pin_settings_show_from(nullptr);}
void pin_settings_show_from(void (*return_to)()){
    if(active||!home||power_screen_off()||power_shutting_down()||power_is_asleep())return;
    if(!pin_screen){
        pin_screen=build_pin_keypad("WATCH PIN",pin_dots,pin_prompt,pin_digit_pressed);
        lv_obj_add_event_cb(pin_screen,[](lv_event_t*){reset_pin_flow();},LV_EVENT_SCREEN_UNLOADED,nullptr);
    }
    pin_settings_return=return_to;
    reset_pin_flow();
    stage=configured?PinStage::Current:PinStage::New;
    reset_pending();pin_prompt_text(stage_text());
    for(unsigned i=0;i<lv_obj_get_child_count(pin_screen);++i){
        auto* child=lv_obj_get_child(pin_screen,i);
        if(lv_obj_check_type(child,&lv_button_class))lv_obj_clear_state(child,LV_STATE_DISABLED);
    }
    main_loop_request_lvgl_priority(8);
    auto owner=screen_owner_get(lv_screen_active());screen_owner_set(pin_screen,owner.tool,"PIN Settings");lv_screen_load(pin_screen);
}
bool pin_settings_back(){
    if(!pin_settings_is_active())return false;
    auto done=pin_settings_return;pin_settings_return=nullptr;
    reset_pin_flow();if(done)done();else settings_screen_show();return true;
}


bool pin_challenge_show(const char* heading,void (*complete)(bool)){
    if(active||!configured||!home||!complete||power_screen_off()||power_screen_locked()||power_is_asleep()||challenge_done)return false;
    if(!challenge_screen){
        challenge_screen=build_pin_keypad(heading,challenge_dots,challenge_prompt,challenge_digit,&challenge_title);
        lv_obj_add_event_cb(challenge_screen,[](lv_event_t*){challenge_done=nullptr;challenge_clear();},LV_EVENT_SCREEN_UNLOADED,nullptr);
    }
    lv_label_set_text(challenge_title,heading);
    challenge_clear();challenge_done=complete;
    lv_label_set_text(challenge_prompt,"Enter watch PIN");
    auto owner=screen_owner_get(lv_screen_active());screen_owner_set(challenge_screen,owner.tool,"PIN Challenge");lv_screen_load(challenge_screen);return true;
}
bool pin_challenge_back(){
    if(!challenge_done||lv_screen_active()!=challenge_screen)return false;
    challenge_finish(false);return true;
}

bool pin_challenge_is_active(){return challenge_done&&lv_screen_active()==challenge_screen;}
