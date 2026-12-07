#include "../../src/sim/clock.hpp"
#include "../../src/sim/screens.hpp"
#include "../../src/settings_screen.h"
#include "../../src/weather.h"
#include <array>
#include <cstdio>
#include <cstring>
#include <ctime>
extern void clock_screen_show();
extern void clock_screen_set_analog_face(bool);
extern void clock_screen_set_12h(bool);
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
 if(!weather_get().valid||!label_contains(weather,"Rain likely tomorrow")||
    !label_contains(weather,"22C (15C/27C) H 55% 1013hPa P 20%")||!label_contains(weather,"Read: just now")||label_contains(weather,"GPS seeking"))return 16;
 // Check the LVGL font width including refresh icon (worst case negative temperature).
 auto* reading=lv_obj_get_child(weather,0);
 const auto* font=lv_obj_get_style_text_font(reading,LV_PART_MAIN);
 const char* worst=LV_SYMBOL_REFRESH " -100C (-100C/-100C) H 100% 1100hPa P 100%";
 lv_point_t size{};lv_text_get_size(&size,lv_label_get_text(reading),font,0,0,LV_COORD_MAX,LV_TEXT_FLAG_NONE);
 if(size.x>lv_obj_get_width(reading)||font!=&lv_font_montserrat_16)return 17;
 lv_text_get_size(&size,worst,&lv_font_montserrat_14,0,0,LV_COORD_MAX,LV_TEXT_FLAG_NONE);
 if(size.x>lv_obj_get_width(reading))return 18;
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
 clock_screen_set_12h(false);pump();if(clock_screen_uses_12h())return 3;
 clock_screen_set_analog_face(true);pump();if(!clock_screen_uses_12h()||!lv_obj_has_flag(art,LV_OBJ_FLAG_HIDDEN)||!lv_obj_has_flag(weather,LV_OBJ_FLAG_HIDDEN)||!visible_label(home,both))return 4;
 clock_screen_set_analog_face(false);clock_screen_set_12h(true);pump();
 if(lv_obj_has_flag(art,LV_OBJ_FLAG_HIDDEN)||lv_obj_has_flag(weather,LV_OBJ_FLAG_HIDDEN)||label_contains(home,"DEF CON"))return 9;
 settings_screen_show();pump();if(lv_screen_active()==home)return 5;
 clock_screen_show();pump();if(lv_screen_active()!=home)return 6;
 if(sim::create_clock()!=home)return 7;
 lv_deinit();std::puts("Original clock rendered, switched faces and returned home");return 0;
}
