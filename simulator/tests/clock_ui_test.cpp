#include "../../src/sim/clock.hpp"
#include "../../src/sim/screens.hpp"
#include "../../src/settings_screen.h"
#include "../../src/weather.h"
#include <array>
#include <cstdio>
#include <cstring>
#include <ctime>
extern void clock_screen_show();
extern "C" const lv_font_t lv_font_montserrat_clock_96;
extern void clock_screen_set_analog_face(bool);
extern void clock_screen_set_12h(bool);
extern void clock_screen_set_show_ampm(bool);
extern void clock_screen_set_show_secs(bool);
extern void clock_screen_set_show_day(bool);
extern void clock_screen_set_show_date(bool);
extern void clock_screen_get_local_time(struct tm*);
extern bool clock_screen_uses_12h();
namespace {
std::array<uint16_t,410*32> buffer{};
unsigned frames=0;
void flush(lv_display_t* d,const lv_area_t*,uint8_t*){++frames;lv_display_flush_ready(d);}
bool label_contains(lv_obj_t* obj,const char* text){
 if(lv_obj_check_type(obj,&lv_label_class) && std::strstr(lv_label_get_text(obj),text))return true;
 for(unsigned i=0;i<lv_obj_get_child_count(obj);++i)if(label_contains(lv_obj_get_child(obj,i),text))return true;
 return false;
}
bool visible_label(lv_obj_t* obj,const char* text){
 if(lv_obj_has_flag(obj,LV_OBJ_FLAG_HIDDEN))return false;
 if(lv_obj_check_type(obj,&lv_label_class)&&!std::strcmp(lv_label_get_text(obj),text))return true;
 for(unsigned i=0;i<lv_obj_get_child_count(obj);++i)if(visible_label(lv_obj_get_child(obj,i),text))return true;
 return false;
}
void pump(){for(int i=0;i<60;++i){lv_tick_inc(20);sim::tick();lv_timer_handler();}}
}
int main(){
 lv_init();auto* d=lv_display_create(410,502);
 lv_display_set_color_format(d,LV_COLOR_FORMAT_RGB565);
 lv_display_set_buffers(d,buffer.data(),nullptr,sizeof(buffer),LV_DISPLAY_RENDER_MODE_PARTIAL);
 lv_display_set_flush_cb(d,flush);
 auto* home=sim::create_clock();sim::initialize_screens(home);pump();
 if(lv_screen_active()!=home || !frames || !label_contains(home,"75%") || label_contains(home,"DEF CON") || !label_contains(home,"weather"))return 1;
 if(lv_obj_get_width(home)!=410 || lv_obj_get_height(home)!=502)return 2;
 lv_obj_t* art=nullptr;
 for(unsigned i=0;i<lv_obj_get_child_count(home);++i){
    auto* child=lv_obj_get_child(home,i);
    if(lv_obj_get_width(child)==200&&lv_obj_get_height(child)==200&&lv_obj_get_child_count(child)>20){art=child;break;}
 }
 if(!art||lv_obj_has_flag(art,LV_OBJ_FLAG_HIDDEN))return 8;
 lv_obj_t* weather=nullptr;
 for(unsigned i=0;i<lv_obj_get_child_count(home);++i){
    auto* child=lv_obj_get_child(home,i);
    if(lv_obj_get_width(child)==350&&lv_obj_get_height(child)==76&&label_contains(child,"weather")){weather=child;break;}
 }
 if(!weather||weather_get().valid||!lv_obj_has_flag(weather,LV_OBJ_FLAG_CLICKABLE)||!label_contains(weather,"Read: --"))return 14;
 lv_obj_send_event(weather,LV_EVENT_PRESSED,nullptr);
 lv_obj_send_event(weather,LV_EVENT_GESTURE,nullptr);
 lv_obj_send_event(weather,LV_EVENT_SHORT_CLICKED,nullptr);pump();
 if(weather_get().valid)return 15;
 lv_obj_send_event(weather,LV_EVENT_PRESSED,nullptr);
 lv_obj_send_event(weather,LV_EVENT_SHORT_CLICKED,nullptr);pump();
 if(!weather_get().valid||!label_contains(weather,"Rain (+1)")||
    !label_contains(weather,"22C (15C/27C) H 55% 1013hPa P 20%")||!label_contains(weather,"Read: just now")||label_contains(weather,"GPS seeking"))return 16;
 // Check the LVGL font width including refresh icon (worst case negative temperature).
 auto* reading=lv_obj_get_child(weather,0);
 const auto* font=lv_obj_get_style_text_font(reading,LV_PART_MAIN);
 const char* worst=LV_SYMBOL_REFRESH " -100C (-100C/-100C) H 100% 1100hPa P 100%";
 lv_point_t size{};lv_text_get_size(&size,lv_label_get_text(reading),font,0,0,LV_COORD_MAX,LV_TEXT_FLAG_NONE);
 if(size.x>lv_obj_get_width(reading)||font!=&lv_font_montserrat_16)return 17;
 lv_text_get_size(&size,worst,&lv_font_montserrat_14,0,0,LV_COORD_MAX,LV_TEXT_FLAG_NONE);
 if(size.x>lv_obj_get_width(reading))return 18;
 auto* outlook=lv_obj_get_child(weather,1);
 lv_text_get_size(&size,lv_label_get_text(outlook),lv_obj_get_style_text_font(outlook,LV_PART_MAIN),0,0,LV_COORD_MAX,LV_TEXT_FLAG_NONE);
 if(size.x>lv_obj_get_width(outlook))return 19;
 // Period is a separate smaller label; the digit group is centered with
 // or without seconds and never contains the AM/PM text itself.
 clock_screen_set_12h(true);clock_screen_set_show_ampm(true);clock_screen_set_show_secs(true);pump();
 lv_obj_t* digits=nullptr;lv_obj_t* period=nullptr;
 for(unsigned i=0;i<lv_obj_get_child_count(home);++i){auto* child=lv_obj_get_child(home,i);
    if(lv_obj_check_type(child,&lv_spangroup_class))digits=child;
    if(lv_obj_check_type(child,&lv_label_class)&&(!strcmp(lv_label_get_text(child),"AM")||!strcmp(lv_label_get_text(child),"PM")))period=child;
 }
 if(!digits||!period||lv_obj_has_flag(period,LV_OBJ_FLAG_HIDDEN)||lv_obj_get_style_text_font(period,LV_PART_MAIN)!=&lv_font_montserrat_24)return 20;
 const char* rest=lv_span_get_text(lv_spangroup_get_child(digits,2));
 if(strstr(rest,"AM")||strstr(rest,"PM")||lv_spangroup_get_align(digits)!=LV_TEXT_ALIGN_CENTER)return 21;
 lv_area_t digit_bounds,period_bounds;lv_obj_get_coords(digits,&digit_bounds);lv_obj_get_coords(period,&period_bounds);
 if(digit_bounds.x1+digit_bounds.x2!=409||period_bounds.x1<=205||period_bounds.x2>=410)return 22;
 clock_screen_set_show_ampm(false);pump();if(!lv_obj_has_flag(period,LV_OBJ_FLAG_HIDDEN))return 23;
 clock_screen_set_show_ampm(true);clock_screen_set_show_secs(false);pump();
 if(lv_obj_has_flag(period,LV_OBJ_FLAG_HIDDEN)||strlen(lv_span_get_text(lv_spangroup_get_child(digits,2)))!=2)return 24;
 lv_point_t old_ref{},new_ref{};
 lv_text_get_size(&old_ref,"00:00 PM",&lv_font_montserrat_clock_96,0,0,LV_COORD_MAX,LV_TEXT_FLAG_NONE);
 lv_text_get_size(&new_ref,"00:00",&lv_font_montserrat_clock_96,0,0,LV_COORD_MAX,LV_TEXT_FLAG_NONE);
 const int old_scale=LV_SCALE_NONE*((410-32)*74/100)/old_ref.x;
 const int enlarged=lv_obj_get_style_transform_scale_x(digits,LV_PART_MAIN);
 if(enlarged<=old_scale||new_ref.x*enlarged/LV_SCALE_NONE+2*(8+44)>410-32)return 25;
 clock_screen_set_show_secs(true);
 struct tm now{};clock_screen_get_local_time(&now);
 char both[64],day[32],date[32];
 std::strftime(both,sizeof(both),"%A, %b %d, %Y",&now);
 std::strftime(day,sizeof(day),"%A",&now);
 std::strftime(date,sizeof(date),"%B %d, %Y",&now);
 if(!visible_label(home,both))return 10;
 clock_screen_set_show_date(false);pump();
 if(!visible_label(home,day)||visible_label(home,both))return 11;
 clock_screen_set_show_day(false);pump();
 if(visible_label(home,day)||visible_label(home,both))return 12;
 clock_screen_set_show_date(true);pump();
 if(!visible_label(home,date))return 13;
 clock_screen_set_show_day(true);pump();
 clock_screen_set_12h(false);pump();if(clock_screen_uses_12h()||!lv_obj_has_flag(period,LV_OBJ_FLAG_HIDDEN))return 3;
 clock_screen_set_analog_face(true);pump();if(!clock_screen_uses_12h()||!lv_obj_has_flag(art,LV_OBJ_FLAG_HIDDEN)||!lv_obj_has_flag(weather,LV_OBJ_FLAG_HIDDEN)||!lv_obj_has_flag(period,LV_OBJ_FLAG_HIDDEN)||!visible_label(home,both))return 4;
 clock_screen_set_analog_face(false);clock_screen_set_12h(true);pump();
 if(lv_obj_has_flag(art,LV_OBJ_FLAG_HIDDEN)||lv_obj_has_flag(weather,LV_OBJ_FLAG_HIDDEN)||label_contains(home,"DEF CON"))return 9;
 settings_screen_show();pump();if(lv_screen_active()==home)return 5;
 clock_screen_show();pump();if(lv_screen_active()!=home)return 6;
 if(sim::create_clock()!=home)return 7;
 lv_deinit();std::puts("Original clock rendered, switched faces and returned home");return 0;
}
