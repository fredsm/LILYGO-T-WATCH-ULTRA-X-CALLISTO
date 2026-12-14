#include "../../alarm.h"
#include "tool_policy.h"
#include "power_manager.h"
#include "pin_lock_screen.h"
#include "alarm_screen.h"
#include "status_cache.h"
#include <LilyGoLib.h>
void clock_screen_get_local_time(struct tm*);
namespace {uint32_t pending=0;int fired=-1;}
uint32_t alarm_snooze_deadline(){return pending;}
bool alarm_fired_today(int day){return fired==day;}
namespace { int hour=7,minute=0,snooze=5; bool enabled=false,configured=false,vibrate=true,audio=true,ringing=false; uint8_t volume=100; }
void alarm_init(){}
void alarm_tick(){
    if(!alarm_has_deadline() || ringing || power_is_asleep())return;
    if(pending){
        if(snooze_remaining(pending,millis()))return;
        pending=0;
    }else{
        struct tm t{};clock_screen_get_local_time(&t);
        if(!status_cache_snapshot().clock_valid || mktime(&t)==-1 ||
           t.tm_hour!=hour || t.tm_min!=minute || fired==t.tm_yday)return;
        fired=t.tm_yday;
    }
    ringing=true;
    power_alert_wake();
    if(!pin_lock_active())alarm_screen_show_ringing();
}
void alarm_policy_stop(){alarm_dismiss();}
int alarm_get_hour(){return hour;}
int alarm_get_minute(){return minute;}
bool alarm_is_enabled(){return enabled&&tool_policy_enabled("tool:time/alarm");}
void alarm_set(int h,int m,bool e){hour=h;minute=m;enabled=e;configured=true;pending=0;fired=-1;}
bool alarm_is_ringing(){return ringing;}
bool alarm_has_deadline(){return tool_policy_enabled("tool:time/alarm")&&(enabled || ringing || pending);}
void alarm_dismiss(){ringing=false;pending=0;}
void alarm_snooze(int minutes){
    ringing=false;pending=millis()+uint32_t(minutes)*60000u;
    if(!pending)pending=1;
}
void alarm_get_next_fire_time(int* h,int* m){*h=hour;*m=minute;}
bool alarm_is_configured(){return configured;}
bool alarm_get_vibrate(){return vibrate;}
void alarm_set_vibrate(bool v){vibrate=v;}
bool alarm_get_audio(){return audio;}
void alarm_set_audio(bool v){audio=v;}
uint8_t alarm_get_volume(){return volume;}
void alarm_set_volume(uint8_t v){volume=v;}
int alarm_get_snooze_minutes(){return snooze;}
void alarm_set_snooze_minutes(int v){snooze=v;}
void alarm_play_chime_loop(uint8_t){}
void alarm_stop_chime_loop(){}

void alarm_service_audio(){}
