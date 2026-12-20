#include "../../src/sim/clock.hpp"
#include "../../src/sim/screens.hpp"
#include "../../src/sim/pointer.hpp"
#include "../../src/sim/navigation.hpp"
#include "../../src/sim/mock/LilyGoLib.h"
#include "../../src/gps_screen.h"
#include "../../src/lora_screen.h"
#include "../../src/wifi_radio_screen.h"
#include "../../src/bluetooth_screen.h"
#include "../../src/settings_screen.h"
#include "../../src/bluetooth_manager.h"
#include "../../src/radio_control.h"
#include "../../src/gps_manager.h"
#include "../../src/power_manager.h"
#include "../../src/pin_lock_screen.h"
#include "../../src/subghz_manager.h"
#include "../../src/sim/mock/esp_bt.h"
#include "../../src/sim/mock/WiFi.h"
#include "../../src/pager.h"
#include "../../src/sim/mock/SD.h"
#include "../../src/wardriver_screen.h"
#include "../../src/wifi_audit_screen.h"
#include "../../src/meshtastic_screen.h"
#include "../../src/nodes_screen.h"
#include "../../src/send_message_screen.h"
#include "../../src/espnow_screen.h"
#include "../../src/map_screen.h"
#include "../../src/configuration_screen.h"
#include "../../src/nfc_screen.h"
#include "../../src/tools_screen.h"
#include "../../src/time_screen.h"
#include "../../src/stopwatch_screen.h"
#include "../../src/calendar_screen.h"
#include "../../src/timer_screen.h"
#include "../../src/alarm_screen.h"
#include "../../src/watch_display_geometry.h"
#include "../../src/status_cache.h"
#include "../../src/quick_controls_screen.h"
#include "../../src/layout_config.h"
#include "../../src/shortcut_registry.h"
#include <array>
#include <cstdio>
#include <cstring>
namespace {
std::array<uint16_t,410*32> buffer{};
lv_indev_t* input=nullptr;lv_point_t point{};bool pressed=false;
void flush(lv_display_t* d,const lv_area_t*,uint8_t*){lv_display_flush_ready(d);}
void read(lv_indev_t*,lv_indev_data_t* d){d->point=point;d->state=pressed?LV_INDEV_STATE_PRESSED:LV_INDEV_STATE_RELEASED;}
void pump(){for(int i=0;i<30;++i){lv_tick_inc(20);sim::tick();lv_timer_handler();}}
void sample(int x,int y,bool down){point={x,y};pressed=down;lv_tick_inc(20);sim::dispatch_pointer(input,pressed);lv_timer_handler();}
void swipe(int x,int y,int dx,int dy){
 sample(x,y,true);
 for(int i=1;i<=8;++i)sample(x+dx*i/8,y+dy*i/8,true);
 sample(x+dx,y+dy,false);pump();
}
lv_obj_t* label(lv_obj_t* parent,const char* text){
 if(lv_obj_check_type(parent,&lv_label_class)&&!std::strcmp(lv_label_get_text(parent),text))return parent;
 for(unsigned i=0;i<lv_obj_get_child_count(parent);++i)if(auto* result=label(lv_obj_get_child(parent,i),text))return result;
 return nullptr;
}
// Artwork may be a live vector canvas or its exact ARGB8888 snapshot.
lv_obj_t* tile_art(lv_obj_t* caption){
 if(!caption)return nullptr;
 auto* tile=lv_obj_get_parent(caption);
 lv_obj_update_layout(tile);
 if(lv_obj_get_child_count(tile)!=2)return nullptr;
 auto* first=lv_obj_get_child(tile,0);
 return first==caption?lv_obj_get_child(tile,1):first;
}
bool cached_art(lv_obj_t* art){
 if(!art||!lv_obj_check_type(art,&lv_image_class))return false;
 auto* src=static_cast<const lv_draw_buf_t*>(lv_image_get_src(art));
 return src&&(src->header.cf==LV_COLOR_FORMAT_ARGB8888||src->header.cf==LV_COLOR_FORMAT_RGB565)
       &&src->header.w==unsigned(lv_obj_get_width(art))&&src->header.h==unsigned(lv_obj_get_height(art));
}
bool analyzer_yellow(lv_obj_t* art){
 if(cached_art(art)){
  auto* src=static_cast<const lv_draw_buf_t*>(lv_image_get_src(art));
  for(unsigned y=0;y<src->header.h;++y)for(unsigned x=0;x<src->header.w;++x){
   if(src->header.cf==LV_COLOR_FORMAT_RGB565){
    auto* p=src->data+y*src->header.stride+x*2;
    const unsigned px=unsigned(p[0])|(unsigned(p[1])<<8);
    if((px>>11)>=30&&((px>>5)&63)>=47&&((px>>5)&63)<=55&&(px&31)<=1)return true;
   }else{
    auto* p=src->data+y*src->header.stride+x*4;
    if(p[0]<10&&p[1]>190&&p[1]<220&&p[2]>245&&p[3]>240)return true;
   }
  }
  return false;
 }
 return lv_obj_get_child_count(art)==8&&lv_color_to_u32(lv_obj_get_style_bg_color(lv_obj_get_child(art,4),LV_PART_MAIN))==lv_color_to_u32(lv_color_hex(0xFFCC00));
}
int artwork_bottom(lv_obj_t* art){
 lv_area_t a;lv_obj_get_coords(art,&a);
 if(!cached_art(art))return a.y2;
 auto* src=static_cast<const lv_draw_buf_t*>(lv_image_get_src(art));
 for(int y=src->header.h-1;y>=0;--y)for(unsigned x=0;x<src->header.w;++x){
  auto* p=src->data+y*src->header.stride+x*(src->header.cf==LV_COLOR_FORMAT_RGB565?2:4);
  if(src->header.cf==LV_COLOR_FORMAT_RGB565?(p[0]||p[1]):p[3]!=0)return a.y1+y;
 }
 return a.y1;
}
lv_obj_t* status_icon(lv_obj_t* obj,const char* name){
 const char* symbol=nullptr;
 if(!std::strcmp(name,"Wi-Fi"))symbol=LV_SYMBOL_WIFI;
 if(!std::strcmp(name,"Bluetooth"))symbol=LV_SYMBOL_BLUETOOTH;
 if(!std::strcmp(name,"GPS"))symbol=LV_SYMBOL_GPS;
 if(!std::strcmp(name,"SD"))symbol=LV_SYMBOL_SD_CARD;
 if(symbol && lv_obj_check_type(obj,&lv_label_class)
    && !std::strncmp(lv_label_get_text(obj),symbol,std::strlen(symbol)))return obj;
 if(!std::strcmp(name,"LoRa") && lv_obj_check_type(obj,&lv_arc_class)
    && lv_obj_get_width(obj)==22)return obj;
 if(!std::strcmp(name,"NFC") && lv_obj_check_type(obj,&lv_image_class)
    && lv_obj_get_width(obj)==26)return obj;
 for(unsigned i=0;i<lv_obj_get_child_count(obj);++i)
  if(auto* found=status_icon(lv_obj_get_child(obj,i),name))return found;
 return nullptr;
}
bool highlighted(lv_obj_t* home,const char* name,bool on){
 auto* icon=status_icon(home,name);if(!icon)return false;
 auto color=!std::strcmp(name,"LoRa")?lv_obj_get_style_arc_color(icon,LV_PART_INDICATOR)
     : !std::strcmp(name,"NFC")?lv_obj_get_style_image_recolor(icon,LV_PART_MAIN)
     : lv_obj_get_style_text_color(icon,LV_PART_MAIN);
 return lv_color_to_u32(color)==lv_color_to_u32(lv_color_hex(on?0x00ff80:0x333333));
}
bool compact_control(lv_obj_t* name,lv_obj_t* value){
 if(!name||!value)return false;
 auto* tile=lv_obj_get_parent(name);
 if(lv_obj_get_parent(value)!=tile)return false;
 lv_area_t t,v,n,g;
 lv_obj_get_coords(tile,&t);lv_obj_get_coords(value,&v);
 lv_obj_get_coords(name,&n);lv_obj_get_coords(lv_obj_get_child(tile,0),&g);
 return lv_obj_get_height(tile)==88 && v.x1>(t.x1+t.x2)/2 &&
    v.x2<t.x2 && v.y1>t.y1 && v.y2<(t.y1+t.y2)/2 &&
    (v.y2<g.y1||v.x1>g.x2) && n.y1>g.y2;
}
bool mode_control(lv_obj_t* tile,RadioMode mode,bool on){
 char text[32];std::snprintf(text,sizeof(text),"Mode: %s",radio_mode_name(mode));
 auto* m=label(tile,text);auto* v=label(tile,on?"ON":"OFF");
 if(!m||!v)return false;
 lv_obj_update_layout(tile);
 lv_area_t t,a,b,g;
 lv_obj_get_coords(tile,&t);lv_obj_get_coords(m,&a);lv_obj_get_coords(v,&b);
 lv_obj_get_coords(lv_obj_get_child(tile,0),&g);
 return lv_obj_get_style_text_font(m,LV_PART_MAIN)==&lv_font_montserrat_10 &&
        lv_obj_get_style_text_font(v,LV_PART_MAIN)==&lv_font_montserrat_14 &&
        a.x1>t.x1 && a.x1<(t.x1+t.x2)/2 && a.x2+3<b.x1 &&
        a.y1>t.y1 && a.y2<g.y1 && (b.y2<g.y1||b.x1>g.x2) && b.x2<t.x2;
}
bool safe_bounds(lv_obj_t* o){
 lv_area_t a;lv_obj_get_coords(o,&a);
 return watch_display_contains(a.x1,a.y1)&&watch_display_contains(a.x2,a.y1)&&
        watch_display_contains(a.x1,a.y2)&&watch_display_contains(a.x2,a.y2);
}
bool quick_footer(lv_obj_t* root,const char* battery_text){
 auto* notice=label(root,"Swipe up to close");
 auto* battery=label(root,battery_text);
 auto* settings=label(root,"Settings");
 if(!settings)settings=label(root,LV_SYMBOL_SETTINGS "  Settings");
 auto* lock=label(root,"Lock");
 if(!notice||!battery||!settings||!lock)return false;
 auto* row=lv_obj_get_parent(lv_obj_get_parent(battery));
 auto* settings_tile=lv_obj_get_parent(settings);
 auto* lock_tile=lv_obj_get_parent(lock);
 lv_obj_update_layout(root);
 lv_area_t n,b,s,l;
 lv_obj_get_coords(notice,&n);lv_obj_get_coords(row,&b);
 lv_obj_get_coords(settings_tile,&s);lv_obj_get_coords(lock_tile,&l);
 return safe_bounds(row)&&safe_bounds(notice)&&s.y2<n.y1&&l.y2<n.y1&&n.y2<b.y1&&
        b.x1+b.x2==WATCH_DISPLAY_WIDTH-1&&b.y2==WATCH_DISPLAY_HEIGHT-11&&
        lv_obj_get_height(settings_tile)==60&&lv_obj_get_height(lock_tile)==60&&
        !lv_obj_has_flag(row,LV_OBJ_FLAG_CLICKABLE);
}
bool radio_geometry(){
 auto* root=lv_screen_active();lv_obj_update_layout(root);bool found=false;
 for(unsigned i=0;i<lv_obj_get_child_count(root);++i){
  auto* o=lv_obj_get_child(root,i);
  if(lv_obj_has_flag(o,LV_OBJ_FLAG_HIDDEN))continue;
  if(lv_obj_check_type(o,&lv_dropdown_class)){
    if(std::strcmp(lv_dropdown_get_options(o),"Auto\nON\nOFF")||!safe_bounds(o))return false;found=true;
  }
  if(lv_obj_check_type(o,&lv_label_class)&&!safe_bounds(o))return false;
 }
 return found;
}
bool same_usage(const RecentToolsView& a,const RecentToolsView& b){
    if(a.recent_count!=b.recent_count||a.frequent_count!=b.frequent_count)return false;
    for(unsigned i=0;i<a.recent_count;++i)
        if(a.recent[i].id!=b.recent[i].id||a.recent[i].count!=b.recent[i].count)return false;
    for(unsigned i=0;i<a.frequent_count;++i)
        if(a.frequent[i].id!=b.frequent[i].id||a.frequent[i].count!=b.frequent[i].count)return false;
    return true;
}
bool check(bool condition,const char* name){
 std::printf("%s: %s\n",name,condition?"PASS":"FAIL");
 if(!condition){std::size_t count=0;const auto* entries=sim::screens(count);for(std::size_t i=0;i<count;++i)if(entries[i].active())std::printf("Active: %s\n",entries[i].name);}
 std::fflush(stdout);return condition;
}
}
int main(){
 lv_init();auto* d=lv_display_create(410,502);
 lv_display_set_color_format(d,LV_COLOR_FORMAT_RGB565);
 lv_display_set_buffers(d,buffer.data(),nullptr,sizeof(buffer),LV_DISPLAY_RENDER_MODE_PARTIAL);
 lv_display_set_flush_cb(d,flush);
 input=lv_indev_create();lv_indev_set_type(input,LV_INDEV_TYPE_POINTER);
 lv_indev_set_read_cb(input,read);lv_indev_set_scroll_limit(input,35);
 lv_indev_set_mode(input,LV_INDEV_MODE_EVENT);
 auto* home=sim::create_clock();sim::initialize_screens(home);pump();
 const auto before_home_navigation=recent_tools_view();
 for(int pass=0;pass<2;++pass){
  swipe(330,250,-240,0);if(!check(tool_shortcuts_active(),"clock left -> favorite tools"))return 1;
  lv_obj_update_layout(lv_screen_active());
  auto* favorite_audit=label(lv_screen_active(),"WiFi Audit");
  auto* favorite_art=tile_art(favorite_audit);
  if(!check(favorite_art&&(cached_art(favorite_art)||lv_obj_get_child_count(favorite_art)==8)&&lv_obj_get_width(favorite_art)<100,
            "favorite retains scaled analyzer artwork"))return 53;
  if(!check(analyzer_yellow(favorite_art),
            "favorite retains analyzer colors"))return 54;
  swipe(330,250,-240,0);if(!check(time_screen_is_active(),"favorites left -> Time"))return 1;
  swipe(55,12,300,0);if(!check(tool_shortcuts_active(),"Time right -> favorites"))return 2;
  swipe(80,250,240,0);if(!check(lv_screen_active()==home,"favorites right -> clock"))return 2;
  swipe(330,250,-240,0);swipe(330,250,-240,0);swipe(355,12,-300,0);
  if(!check(lv_screen_active()==home,"Time forward wraps to clock"))return 2;
  swipe(80,250,240,0);if(!check(meshtastic_screen_is_active(),"clock right -> mesh"))return 3;
  swipe(355,12,-300,0);if(!check(lv_screen_active()==home,"mesh left -> clock"))return 4;
  swipe(205,100,0,240);if(!check(sim::quick_controls_active(),"clock down -> quick controls"))return 5;
  // The footer stays below the unchanged buttons and updates without reopening.
  sim::hardware.watch.set_battery(42);sim::hardware.watch.set_charging(true);
  status_cache_sample_battery();pump();
  if(!check(quick_footer(lv_screen_active(),"42% " LV_SYMBOL_CHARGE),"quick controls charging battery and footer geometry"))return 78;
  sim::hardware.watch.set_battery(75);sim::hardware.watch.set_charging(false);
  status_cache_sample_battery();pump();
  if(!check(quick_footer(lv_screen_active(),"75%"),"quick controls live battery update"))return 79;
  const bool before_panel_wifi=wifi_radio_screen_is_powered();
  swipe(100,105,0,230);
  if(!check(sim::quick_controls_active()&&wifi_radio_screen_is_powered()==before_panel_wifi,"downward drag on quick controls neither closes nor toggles"))return 75;
  swipe(205,10,0,190);
  if(!check(sim::quick_controls_active(),"downward top-edge drag leaves open panel alone"))return 76;
  swipe(5,400,0,-300);if(!check(lv_screen_active()==home,"quick controls up -> clock"))return 6;
  swipe(205,330,0,-240);if(!check(tools_screen_is_active(),"clock up -> tools"))return 7;
  swipe(5,80,0,300);if(!check(tools_screen_is_active(),"Tools content down stays in Tools"))return 8;
  swipe(205,491,0,-160);if(!check(lv_screen_active()==home,"Tools bottom edge -> clock"))return 8;
 }
 if(!check(same_usage(before_home_navigation,recent_tools_view()),"Home swipe stacks never populate Recent or Most Opened"))return 111;
 swipe(205,330,0,-240);
 auto* grid=lv_obj_get_child(lv_screen_active(),1);
 if(!check(lv_obj_get_height(lv_obj_get_child(grid,0))==128,"compact tools tiles"))return 52;
 // Compaction must keep the original colored artwork, not generic symbols.
 auto* analyze_title=label(lv_screen_active(),"WiFi Audit");
 auto* analyzer_art=tile_art(analyze_title);
 if(!check(analyzer_art&&(cached_art(analyzer_art)||lv_obj_get_child_count(analyzer_art)==8),"original analyzer artwork retained"))return 53;
 auto* analyzer_bar=cached_art(analyzer_art)?analyzer_art:lv_obj_get_child(analyzer_art,4);
 if(!check(analyzer_yellow(analyzer_art),"analyzer retains multicolor bars"))return 54;
 lv_area_t art_bounds,label_bounds;lv_obj_get_coords(analyzer_bar,&art_bounds);lv_obj_get_coords(analyze_title,&label_bounds);
 if(!check(artwork_bottom(analyzer_bar)<label_bounds.y1,"analyzer fits above tile caption"))return 55;
 auto* drone_title=label(lv_screen_active(),"BLE Audit");
 auto* drone_art=tile_art(drone_title);
 if(!check(drone_art&&lv_obj_get_child_count(drone_art)==1&&lv_obj_check_type(lv_obj_get_child(drone_art,0),&lv_image_class),"original BLE Audit image retained"))return 56;

 swipe(205,400,0,-240);
 if(!check(tools_screen_is_active() && lv_obj_get_scroll_top(grid)>0,"tools inward swipe scrolls tiles"))return 12;
 sim::show_home();pump();
 swipe(205,330,0,-240);
 auto* wardriver=label(lv_screen_active(),"WiFi Audit");if(!check(wardriver!=nullptr,"WiFi Audit tile exists"))return 40;
 auto* wd_tile=lv_obj_get_parent(wardriver);lv_obj_scroll_to_view(wd_tile,LV_ANIM_OFF);pump();lv_area_t wd;lv_obj_get_coords(wd_tile,&wd);
 sample((wd.x1+wd.x2)/2,(wd.y1+wd.y2)/2,true);sample((wd.x1+wd.x2)/2,(wd.y1+wd.y2)/2,false);pump();
 if(!check(wifi_audit_screen_is_active(),"WiFi Audit tile touch opens hub"))return 41;
 auto* audit_before=lv_screen_active();
 swipe(205,400,0,-180);if(!check(lv_screen_active()==audit_before,"WiFi Audit content swipe cannot exit"))return 107;
 swipe(205,465,0,-160);if(!check(lv_screen_active()==audit_before,"old edge zone does not exit WiFi Audit"))return 108;
 sim::back_button_click();pump();if(!check(tools_screen_is_active(),"WiFi Audit Back returns Tools"))return 42;
 lv_obj_send_event(wd_tile,LV_EVENT_CLICKED,nullptr);pump();sim::back_button_click();pump();
 if(!check(tools_screen_is_active(),"WiFi Audit Back returns Tools"))return 43;
 auto* time=label(lv_screen_active(),"Time Tools");if(!check(time!=nullptr,"Time tile exists"))return 20;
 auto* tile=lv_obj_get_parent(time);
 auto* layout=label(lv_screen_active(),"Layout Manager");
 if(!check(layout&&lv_obj_get_index(lv_obj_get_parent(layout))==2,"Layout Manager follows Recent and Tools Manager"))return 21;
auto* manager=label(lv_screen_active(),"Tools Manager");
 auto* sd=label(lv_screen_active(),"SD Manager");
 auto* mem=label(lv_screen_active(),"Memory Details");
 auto* task=label(lv_screen_active(),"Task Manager");auto* diag=label(lv_screen_active(),"Diagnostics");auto* date=label(lv_screen_active(),"Date & Time");
 if(!check(task&&diag&&date,"Task Manager, Diagnostics and Date & Time exist"))return 21;
 if(!check(manager&&lv_obj_get_index(lv_obj_get_parent(manager))==1&&sd&&mem,"Tools, memory and SD Managers exist"))return 21;
#ifdef TWATCH_ADDON_SDK
 auto* addon=label(lv_screen_active(),"Add-on Manager");
 if(!check(addon&&lv_obj_get_index(lv_obj_get_parent(addon))==3&&lv_obj_get_index(lv_obj_get_parent(task))==4&&lv_obj_get_index(lv_obj_get_parent(diag))==5&&lv_obj_get_index(lv_obj_get_parent(mem))==6&&lv_obj_get_index(lv_obj_get_parent(sd))==7&&lv_obj_get_index(lv_obj_get_parent(date))==8&&lv_obj_get_index(tile)==9,"Managers precede Time"))return 21;
#else
 if(!check(lv_obj_get_index(lv_obj_get_parent(task))==3&&lv_obj_get_index(lv_obj_get_parent(diag))==4&&lv_obj_get_index(lv_obj_get_parent(mem))==5&&lv_obj_get_index(lv_obj_get_parent(sd))==6&&lv_obj_get_index(lv_obj_get_parent(date))==7&&lv_obj_get_index(tile)==8,"Managers precede Time"))return 21;
#endif
 const char* ordered[]={"Recent Tools","Tools Manager","Layout Manager",
#ifdef TWATCH_ADDON_SDK
 "Add-on Manager",
#endif
 "Task Manager","Diagnostics","Memory Details","SD Manager","Date & Time","Time Tools","Scanner","Analyze","Wardriver","WiFi","WiFi Audit","Bluetooth","BLE Audit","BLE Spoof","Mouse","LoRa Radio","Meshtastic","SX1262 Sub-GHz Radio","Pager","NFC","API Tools","ESP-NOW","GPS","Mic Rec","Assist","Vault","IDWallet","Panel"};
 for(unsigned i=0;i<sizeof(ordered)/sizeof(ordered[0]);++i){
    auto* l=label(lv_screen_active(),ordered[i]);
    if(!check(l&&lv_obj_get_index(lv_obj_get_parent(l))==i,ordered[i]))return 21;
 }
 lv_obj_send_event(lv_obj_get_parent(diag),LV_EVENT_CLICKED,nullptr);pump();
 if(!check(label(lv_screen_active(),"SYSTEM DIAGNOSTICS")!=nullptr,"Diagnostics opens independently"))return 21;
 sim::back_button_click();pump();if(!check(tools_screen_is_active(),"Diagnostics Back returns Tools"))return 21;
 lv_obj_send_event(lv_obj_get_parent(mem),LV_EVENT_CLICKED,nullptr);pump();
 if(!check(label(lv_screen_active(),"MEMORY DETAILS")!=nullptr,"Memory Details opens"))return 21;
 sim::back_button_click();pump();if(!check(tools_screen_is_active(),"Memory Details Back returns Tools"))return 21;
 lv_obj_scroll_to_view(tile,LV_ANIM_OFF);pump();lv_area_t t;lv_obj_get_coords(tile,&t);
 sample((t.x1+t.x2)/2,(t.y1+t.y2)/2,true);sample((t.x1+t.x2)/2,(t.y1+t.y2)/2,false);pump();
 if(!check(time_screen_is_active(),"tap Time tile"))return 22;
 swipe(5,80,0,300);if(!check(time_screen_is_active(),"Time content down stays in Time"))return 23;
 swipe(205,380,0,-140);if(!check(time_screen_is_active(),"Time content up stays in Time"))return 23;
 sim::back_button_click();pump();if(!check(tools_screen_is_active(),"Time Back returns to Tools"))return 23;
 time=label(lv_screen_active(),"Time Tools");lv_obj_send_event(lv_obj_get_parent(time),LV_EVENT_CLICKED,nullptr);pump();
 auto* text=label(lv_screen_active(),"Stopwatch");if(!check(text!=nullptr,"original time tile exists"))return 9;
 lv_obj_scroll_to_view(text,LV_ANIM_OFF);pump();lv_area_t area;lv_obj_get_coords(text,&area);
 int x=(area.x1+area.x2)/2,y=(area.y1+area.y2)/2;
 sample(x,y,true);sample(x,y,false);pump();
 if(!check(stopwatch_screen_is_active(),"tap original stopwatch tile"))return 10;
 sim::back_button_click();pump();if(!check(time_screen_is_active(),"Stopwatch Back returns Time Tools"))return 11;
 sim::back_button_click();pump();if(!check(tools_screen_is_active(),"Time Tools Back returns Tools"))return 11;
 for(const char* name:{"WiFi","Bluetooth","Meshtastic","Panel","Vault","Mouse","Pager","Mic Rec","Assist","ESP-NOW"}){
  auto* l=label(lv_screen_active(),name);if(!check(l!=nullptr,name))return 80;
  lv_obj_send_event(lv_obj_get_parent(l),LV_EVENT_CLICKED,nullptr);pump();
  if(!check(!tools_screen_is_active(),"Tool opens from catalog"))return 80;
  if(!std::strcmp(name,"ESP-NOW")){
    send_message_screen_show_espnow_to(0xFFFFFFFFu);pump();
    swipe(205,350,0,-140);if(!check(send_message_screen_is_active(),"ESP-NOW compose vertical swipe stays in compose"))return 109;
    sim::back_button_click();pump();if(!check(espnow_screen_is_active(),"ESP-NOW compose Back returns to ESP-NOW"))return 110;
  }
  sim::back_button_click();pump();if(!check(tools_screen_is_active(),"Tool Back returns Tools"))return 81;
 }
 // Actual tool launches populate history. Opening Recent Tools itself never counts.
 auto history=recent_tools_view();
 if(!check(history.recent_count==6&&history.frequent_count>0&&!strcmp(history.recent[0].reference,"ESP-NOW"),"recent launches ranked"))return 87;
 for(unsigned i=0;i<history.recent_count;++i)for(unsigned j=0;j<history.frequent_count;++j)
    if(!check(strcmp(history.recent[i].reference,history.frequent[j].reference)!=0,"recent/frequent disjoint"))return 87;
 auto* esp_root=label(lv_screen_active(),"ESP-NOW");
 auto* esp_art=tile_art(esp_root);
 if(!check(esp_art&&(cached_art(esp_art)||lv_obj_get_child_count(esp_art)>1),"original ESP-NOW artwork"))return 87;
 const auto esp_width=lv_obj_get_width(esp_art);
 auto* recent=label(lv_screen_active(),"Recent Tools");
 if(!check(recent&&lv_obj_get_index(lv_obj_get_parent(recent))==0,"Recent Tools pinned first"))return 87;
 lv_obj_send_event(lv_obj_get_parent(recent),LV_EVENT_CLICKED,nullptr);pump();
 if(!check(recent_tools_active()&&label(lv_screen_active(),"LAST OPENED")&&label(lv_screen_active(),"MOST OPENED"),"recent tool sections"))return 87;
 auto* recent_esp=label(lv_screen_active(),"ESP-NOW");
 if(!check(recent_esp&&lv_obj_get_width(lv_obj_get_parent(recent_esp))==112&&lv_obj_get_height(lv_obj_get_parent(recent_esp))==86,"compact three-column tile"))return 87;
 auto* recent_art=tile_art(recent_esp);
 if(!check(recent_art&&(cached_art(recent_art)||lv_obj_get_child_count(recent_art)>1)&&lv_obj_get_width(recent_art)==79&&lv_obj_get_width(recent_art)<esp_width,
           "recent uses enlarged native ESP-NOW artwork"))return 87;
 lv_obj_send_event(lv_obj_get_parent(recent_esp),LV_EVENT_CLICKED,nullptr);pump();
 if(!check(!recent_tools_active(),"recent tile opens tool"))return 87;
 sim::back_button_click();pump();if(!check(recent_tools_active(),"Back returns to Recent Tools"))return 87;
 auto updated=recent_tools_view();
 if(!check(updated.recent[0].count==history.recent[0].count+1,"recent reopen increments count"))return 87;
 sim::back_button_click();pump();if(!check(tools_screen_is_active(),"Recent Back returns Tools"))return 87;
 sim::show_home();pump();if(!check(lv_screen_active()==home,"home after nested screen"))return 11;
 sim::show_quick_controls();pump();
 struct Toggle {const char* name;bool (*on)();};
 const Toggle toggles[]={{"Wi-Fi",wifi_radio_screen_is_powered},{"Bluetooth",bluetooth_manager_powered},
     {"GPS",gps_screen_is_powered},{"LoRa",sx1262_powered},{"NFC",[](){return instance.pmu.isEnableDLDO1();}}};
 sim::show_home();pump();swipe(330,250,-240,0);swipe(330,250,-240,0);sim::back_button_click();pump();
 if(!check(tool_shortcuts_active(),"Time Back returns to favorite pages"))return 44;
 sim::back_button_click();pump();
 if(!check(lv_screen_active()==home,"favorites Back returns home"))return 44;
 // Favorites retain their launch page, including a direct child shortcut.
 const char* saved_favorites="Layout Manager, Time Tools, WiFi Audit, WiFi, Task Manager, Scanner, SD Manager, Pager";
 if(!check(layout_set_shortcuts("Layout Manager, Time Tools, WiFi, tool:time/stopwatch, tool:wifi-audit/networks")==LayoutResult::Ok,"configure shortcut origins"))return 82;
 if(!check(tool_shortcuts_show_first(),"open favorites"))return 82;
 for(const char* name:{"Layout Manager","WiFi","Stopwatch","WiFi Networks / LAN"}){
    auto* item=label(lv_screen_active(),name);if(!check(item!=nullptr,name))return 83;
    lv_obj_send_event(lv_obj_get_parent(item),LV_EVENT_CLICKED,nullptr);pump();
    if(!check(!tool_shortcuts_active(),"favorite opens tool"))return 83;
    sim::back_button_click();pump();
    if(!check(tool_shortcuts_active(),"favorite returns to shortcuts"))return 84;
 }
 auto* time_favorite=label(lv_screen_active(),"Time Tools");
 if(!check(time_favorite!=nullptr,"Time folder favorite"))return 85;
 lv_obj_send_event(lv_obj_get_parent(time_favorite),LV_EVENT_CLICKED,nullptr);pump();
 auto* nested_stopwatch=label(lv_screen_active(),"Stopwatch");
 if(!check(nested_stopwatch!=nullptr,"Stopwatch in Time folder"))return 85;
 lv_obj_send_event(lv_obj_get_parent(nested_stopwatch),LV_EVENT_CLICKED,nullptr);pump();
 sim::back_button_click();pump();if(!check(time_screen_is_active(),"nested child returns to parent"))return 85;
 sim::back_button_click();pump();if(!check(tool_shortcuts_active(),"favorite folder returns to shortcuts"))return 85;
 sim::back_button_hold();pump();if(!check(lv_screen_active()==home,"long Back from favorites returns home"))return 85;
 if(!check(layout_set_shortcuts(saved_favorites)==LayoutResult::Ok,"restore default favorites"))return 85;
 std::string previous_layout;
 if(!check(layout_active_text(previous_layout),"save layout before home route test"))return 86;
 const char* home_route="home.swipe_right = stopwatch\n";
 if(!check(layout_save_text(home_route,strlen(home_route))==LayoutResult::Ok,"configure direct home tool"))return 86;
 layout_open_home(HomeInput::SwipeRight);pump();
 if(!check(stopwatch_screen_is_active(),"home opens Stopwatch directly"))return 86;
 sim::back_button_click();pump();if(!check(lv_screen_active()==home,"direct home tool returns home"))return 86;
 if(!check(layout_save_text(previous_layout.c_str(),previous_layout.size())==LayoutResult::Ok,"restore layout"))return 86;
 // Use actual horizontal gestures to traverse both rolling chains.
 swipe(80,250,240,0);swipe(55,12,300,0);
 if(!check(nodes_screen_is_active(),"mesh forward to nodes"))return 45;
 swipe(55,12,300,0);if(!check(send_message_screen_is_active(),"nodes forward to messages"))return 46;
 swipe(55,12,300,0);
 if(!check(configuration_screen_is_active()&&!gps_manager_has_owner(GpsClient::Map),"messages directly to configuration"))return 47;
 swipe(355,12,-300,0);
 if(!check(send_message_screen_is_active(),"configuration directly to messages"))return 47;
 sim::power_button_click();pump();
 if(!check(configuration_screen_is_active(),"Power skips Maps"))return 47;
 sim::back_button_click();pump();
 if(!check(send_message_screen_is_active(),"Back skips Maps"))return 47;
 swipe(55,12,300,0);
 if(!check(configuration_screen_is_active(),"mesh configuration endpoint"))return 47;
 swipe(55,12,300,0);if(!check(lv_screen_active()==home,"mesh forward wraps home"))return 48;
 // Verify full forward/back physical button cycle, including the new first screen.
 const struct {bool (*active)();const char* name;} radio_chain[]={
     {wifi_radio_screen_is_active,"Wi-Fi"},{gps_screen_is_active,"GPS"},{lora_screen_is_active,"LoRa"},
     {bluetooth_screen_is_active,"Bluetooth"},{nfc_screen_is_active,"NFC"}};
 for(const auto& radio:radio_chain){sim::power_button_click();pump();if(!check(radio.active(),radio.name)||!check(radio_geometry(),"radio header fits curved display"))return 79;}
 for(int i=3;i>=0;--i){sim::back_button_click();pump();if(!check(radio_chain[i].active(),radio_chain[i].name))return 79;}
 sim::back_button_click();pump();if(!check(lv_screen_active()==home,"Back from Wi-Fi returns home"))return 79;
 for(const auto& radio:radio_chain){sim::power_button_click();pump();if(!check(radio.active(),radio.name))return 79;}
 sim::power_button_click();pump();if(!check(lv_screen_active()==home,"Power wraps NFC to home"))return 79;
 sim::power_button_click();pump();if(!check(wifi_radio_screen_is_active(),"Power opens Wi-Fi"))return 79;
 swipe(55,12,300,0);if(!check(gps_screen_is_active(),"radio right swipe Wi-Fi -> GPS"))return 79;
 swipe(55,12,300,0);if(!check(lora_screen_is_active(),"radio right swipe GPS -> LoRa"))return 49;
 swipe(355,12,-300,0);if(!check(gps_screen_is_active(),"radio left swipe LoRa -> GPS"))return 49;
 swipe(55,12,300,0);swipe(55,12,300,0);swipe(55,12,300,0);
 if(!check(nfc_screen_is_active(),"radio swipe to NFC"))return 50;
 swipe(55,12,300,0);if(!check(lv_screen_active()==home,"radio right swipe wraps home"))return 51;
 // A gesture that begins on a real control must neither toggle it nor
 // pass the remaining contact to the next screen. Test the same input path
 // as firmware (the simulator no longer cancels contacts separately).
 sim::power_button_click();pump();sim::power_button_click();pump();
 if(!check(gps_screen_is_active(),"GPS before control-origin swipe"))return 67;
 lv_obj_t* gps_switch=nullptr;
 for(unsigned i=0;i<lv_obj_get_child_count(lv_screen_active());++i){
  auto* child=lv_obj_get_child(lv_screen_active(),i);
  if(lv_obj_check_type(child,&lv_dropdown_class)){gps_switch=child;break;}
 }
 if(!check(gps_switch!=nullptr,"GPS mode selector exists"))return 68;
 lv_area_t gps_bounds;lv_obj_get_coords(gps_switch,&gps_bounds);
 const int gx=(gps_bounds.x1+gps_bounds.x2)/2,gy=(gps_bounds.y1+gps_bounds.y2)/2;
 const bool gps_before=gps_screen_is_powered(),lora_before=lora_screen_is_powered();
 const auto gps_mode_before=radio_mode(RadioKind::Gps);
 swipe(gx,gy,240,0);
 if(!check(lora_screen_is_active()&&gps_screen_is_powered()==gps_before&&lora_screen_is_powered()==lora_before&&radio_mode(RadioKind::Gps)==gps_mode_before,
           "swipe over GPS selector navigates once without changing radios"))return 69;
 swipe(355,12,-300,0);
 if(!check(gps_screen_is_active(),"swipe back to GPS"))return 70;
 lv_dropdown_set_selected(gps_switch,static_cast<unsigned>(RadioMode::On));lv_obj_send_event(gps_switch,LV_EVENT_VALUE_CHANGED,nullptr);pump();
 if(!check(gps_screen_is_powered()&&radio_mode(RadioKind::Gps)==RadioMode::On,"GPS selector sets On"))return 71;
 lv_dropdown_set_selected(gps_switch,static_cast<unsigned>(RadioMode::Auto));lv_obj_send_event(gps_switch,LV_EVENT_VALUE_CHANGED,nullptr);pump();
 if(!check(gps_screen_is_powered()&&!gps_manager_owners()&&gps_manager_cooldown_remaining()>0&&radio_mode(RadioKind::Gps)==RadioMode::Auto,"GPS selector restores Auto with idle retention"))return 72;
 if(!check(gps_manager_set_cooldown(0)&&!gps_screen_is_powered(),"GPS retention can be disabled"))return 72;
 if(!check(gps_manager_aiding_enabled()&&gps_manager_orbit_enabled(),"both GPS aids default on"))return 72;
 if(!check(gps_manager_set_orbit(false)&&!gps_manager_orbit_enabled()&&gps_manager_set_orbit(true)&&!gps_manager_powered()&&!gps_manager_owners(),"orbit preference alone does not start GPS"))return 72;
 if(!check(gps_manager_acquire(GpsClient::Manual),"owned GPS session for orbit test"))return 72;
 lv_tick_inc(1100);gps_manager_tick();
 if(!check(!strcmp(gps_manager_orbit_status(),"Simulator only"),"simulator never reports a receiver confirmation"))return 72;
 gps_manager_release(GpsClient::Manual);
 if(!check(!gps_manager_powered()&&gps_manager_orbit_enabled()&&!strcmp(gps_manager_orbit_status(),"Next GPS start"),"prediction does not retain GPS"))return 72;
 if(!check(gps_manager_set_orbit(false)&&!gps_manager_powered()&&!gps_manager_orbit_enabled(),"disable without waking receiver"))return 72;
 sim::show_home();pump();
 swipe(330,250,-240,0);
 auto* first_shortcut=label(lv_screen_active(),"Layout Manager");
 if(!check(first_shortcut!=nullptr,"shortcut tile for swipe test"))return 73;
 lv_area_t shortcut;lv_obj_get_coords(lv_obj_get_parent(first_shortcut),&shortcut);
 swipe((shortcut.x1+shortcut.x2)/2,(shortcut.y1+shortcut.y2)/2,240,0);
 if(!check(lv_screen_active()==home,"swiping on a favorite tile returns home without launching it"))return 74;
 // Global edge gestures are independent of content scroll boundaries.
 sim::power_button_click();pump();if(!check(wifi_radio_screen_is_active(),"power still advances from home"))return 57;
 swipe(205,10,0,160);if(!check(sim::quick_controls_active(),"top edge opens Quick Controls from a radio screen"))return 58;
 swipe(205,491,0,-160);if(!check(!sim::quick_controls_active()&&wifi_radio_screen_is_active(),"swipe restores Wi-Fi radio"))return 59;
 swipe(205,491,0,-160);if(!check(lv_screen_active()==home,"bottom edge leaves radio"))return 59;
 map_screen_show_gps();pump();
 if(!check(!map_screen_guidance_active(),"browsing is not active guidance"))return 59;
 auto* map_before=lv_screen_active();
 if(!check(map_screen_is_active()&&gps_manager_has_owner(GpsClient::Map),"Maps owns GPS before pull-down"))return 59;
 swipe(205,10,0,150);
 if(!check(sim::quick_controls_active()&&gps_manager_has_owner(GpsClient::Map),"pull-down preserves Maps GPS"))return 59;
 sim::hardware.watch.set_battery(19);status_cache_sample_battery();pump();
 if(!check(quick_footer(lv_display_get_layer_top(d),"19%")&&lv_screen_active()==map_before&&gps_manager_has_owner(GpsClient::Map),
           "overlay battery updates without leaving Maps"))return 80;
 sim::hardware.watch.set_battery(75);status_cache_sample_battery();pump();
 sim::back_button_click();pump();
 if(!check(!sim::quick_controls_active()&&lv_screen_active()==map_before&&gps_manager_has_owner(GpsClient::Map),"Back restores same map"))return 59;
 swipe(205,10,0,150);
 sample(205,491,true);sample(205,451,true);sample(205,331,true);sample(205,331,false);
 sim::tick();
 if(!check(!sim::quick_controls_active()&&lv_screen_active()==map_before&&gps_manager_has_owner(GpsClient::Map),
           "Swipe immediately restores the same Maps view and GPS lease"))return 104;
 pump();
 swipe(85,462,14,-75);
 if(!check(lv_screen_active()==map_before&&gps_manager_has_owner(GpsClient::Map),"Map drag in old bottom band stays in Maps"))return 106;
 swipe(85,482,14,-75);
 if(!check(lv_screen_active()==home&&!gps_manager_has_owner(GpsClient::Map),"off-centre bottom swipe exits Maps and releases GPS"))return 59;
 {
    const auto blank=power_get_screenoff_timeout(),lock=power_get_autolock_timeout();
    power_set_screenoff_timeout(1000,lv_tick_get());
    power_set_autolock_timeout(1500,lv_tick_get());
    map_screen_focus(25.0,50.0);pump();
    if(!check(map_screen_guidance_active(),"direct guidance holds display while acquiring"))return 59;
    lv_tick_inc(3000);power_tick(lv_tick_get());
    if(!check(!power_screen_off()&&!pin_lock_active()&&gps_manager_has_owner(GpsClient::Map),"guidance survives idle deadlines"))return 59;
    swipe(205,491,0,-160);
    if(!check(!map_screen_guidance_active()&&!gps_manager_has_owner(GpsClient::Map),"leaving guidance releases hold"))return 59;
    power_set_screenoff_timeout(blank,lv_tick_get());
    power_set_autolock_timeout(lock,lv_tick_get());
 }
 swipe(205,330,0,-240);if(!check(tools_screen_is_active(),"ordinary home up still opens Tools"))return 60;
 swipe(205,400,0,-160);if(!check(tools_screen_is_active(),"ordinary upward drag still scrolls Tools"))return 61;
 auto* scroll_grid=lv_obj_get_child(lv_screen_active(),1);
 // A control in the reserved strip must still accept a real tap, but a
 // short unfinished system swipe must not be converted into a click.
 unsigned edge_clicks=0;
 auto* probe=lv_button_create(lv_display_get_layer_top(d));
 lv_obj_set_size(probe,90,32);lv_obj_set_pos(probe,160,470);
 lv_obj_add_event_cb(probe,[](lv_event_t* e){++*static_cast<unsigned*>(lv_event_get_user_data(e));},LV_EVENT_CLICKED,&edge_clicks);
 lv_obj_update_layout(probe);
 sample(205,491,true);sample(205,491,false);pump();
 if(!check(edge_clicks==1,"edge tap remains usable"))return 103;
 sample(205,491,true);sample(205,475,true);sample(205,475,false);pump();
 if(!check(edge_clicks==1&&tools_screen_is_active(),"unfinished Home swipe is not a click"))return 104;
 lv_obj_delete(probe);
 sample(205,491,true);sample(235,488,true);
 lv_point_t delivered{};lv_indev_get_point(input,&delivered);
 if(!check(delivered.x==235&&delivered.y==488,"rejected sideways edge motion reaches the tool"))return 101;
 sample(235,488,false);pump();
 if(!check(tools_screen_is_active(),"rejected edge motion does not navigate Home"))return 102;
 // The tool sees no movement in the undecided interval or when Home captures.
 sample(205,491,true);
 const auto scroll_before=lv_obj_get_scroll_top(scroll_grid);
 sample(205,480,true);sample(205,470,true);
 lv_indev_get_point(input,&delivered);
 if(!check(delivered.x==205&&delivered.y==491&&lv_obj_get_scroll_top(scroll_grid)==scroll_before,
           "undecided bottom-edge motion does not move the tool"))return 62;
 sample(205,450,true);sample(205,331,true);lv_indev_get_point(input,&delivered);
 if(!check(delivered.x==205&&delivered.y==491&&lv_obj_get_scroll_top(scroll_grid)==scroll_before,
           "captured Home swipe never scrolls the tool"))return 105;
 sample(205,331,false);sim::tick();
 if(!check(lv_screen_active()==home,"bottom edge exits Tools even when scrolled"))return 62;
 swipe(205,10,0,160);if(!check(sim::quick_controls_active(),"top edge opens Quick Controls from home"))return 63;
 // A qualified swipe restores Home on the first navigation tick, without
 // a closing timer, animation, clipping layer or an additional input delay.
 auto* quick_root=lv_screen_active();
 auto* panel=lv_obj_get_parent(label(quick_root,"QUICK CONTROLS"));
 sample(205,491,true);for(int i=1;i<=8;++i)sample(205,491-20*i,true);sample(205,331,false);
 sim::tick();
 if(!check(lv_screen_active()==home&&!sim::quick_controls_active()&&lv_display_get_screen_prev(d)==nullptr&&
           lv_obj_get_parent(panel)==quick_root,"swipe dismisses Quick Controls immediately"))return 64;
 sim::show_quick_controls();pump();
 sim::back_button_click();
 if(!check(lv_screen_active()==home&&lv_display_get_screen_prev(d)==nullptr,
           "Back dismisses Quick Controls immediately"))return 77;
 pump();
 swipe(205,491,0,-160);if(!check(lv_screen_active()==home,"bottom edge on home remains home"))return 65;

 sim::show_quick_controls();pump();
 for(const auto& toggle:toggles){
  auto* name=label(lv_screen_active(),toggle.name);if(!name)return 24;
  auto* button=lv_obj_get_parent(name);
  if(!check(compact_control(name,label(button,toggle.on()?"ON":"OFF")),"radio status in upper-right of compact tile"))return 66;
  lv_area_t a;lv_obj_get_coords(button,&a);int x=(a.x1+a.x2)/2,y=(a.y1+a.y2)/2;
  auto kind=!strcmp(toggle.name,"Wi-Fi")?RadioKind::Wifi:!strcmp(toggle.name,"Bluetooth")?RadioKind::Bluetooth:
      !strcmp(toggle.name,"GPS")?RadioKind::Gps:!strcmp(toggle.name,"NFC")?RadioKind::Nfc:RadioKind::LoRa;
  if(!check(mode_control(button,radio_mode(kind),toggle.on()),"mode and radio status fit above icon"))return 78;
  for(int i=0;i<3;++i){
   auto prior=radio_mode(kind);sample(x,y,true);sample(x,y,false);pump();
   {
    auto mode=radio_control_next(prior);
    if(!check(radio_mode(kind)==mode&&mode_control(button,mode,toggle.on()), "mode selector cycles independently"))return 25;
    if(!check(toggle.on()==(mode==RadioMode::On),"physical radio follows mode when idle"))return 25;
   }
   if(!sim::quick_controls_active())return 25;
   sim::show_home();for(int j=0;j<4;++j)pump();
   if(!check(highlighted(home,toggle.name,toggle.on()),"home icon follows actual radio"))return 31;
   sim::show_quick_controls();pump();
  }
 }
 // Tools can acquire in Auto without changing the configured mode.
 WiFi.mode(WIFI_STA);pump();
 auto* wifi=label(lv_screen_active(),"Wi-Fi");
 if(!check(mode_control(lv_obj_get_parent(wifi),RadioMode::Auto,true),"Wi-Fi tool use reflected separately"))return 38;
 auto* wifi_tile=lv_obj_get_parent(wifi);
 if(!check(label(wifi_tile,"Not connected")!=nullptr,"powered station without connection"))return 38;
 WiFi.begin("Home WiFi");pump();
 auto* network=label(wifi_tile,"Home WiFi");
 if(!check(network!=nullptr,"connected SSID in Wi-Fi tile"))return 38;
 lv_area_t name_area,network_area,tile_area;
 lv_obj_get_coords(wifi,&name_area);lv_obj_get_coords(network,&network_area);lv_obj_get_coords(wifi_tile,&tile_area);
 if(!check(network_area.y1>name_area.y2 && network_area.y2<tile_area.y2 &&
           !lv_obj_has_flag(network,LV_OBJ_FLAG_CLICKABLE),"SSID fits below Wi-Fi and passes taps through"))return 38;
 WiFi.begin("WWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWW");pump();
 if(!check(std::strstr(lv_label_get_text(network),"...")!=nullptr,"long SSID ends with dots"))return 38;
 WiFi.disconnect();pump();
 if(!check(label(wifi_tile,"Not connected")!=nullptr,"disconnect clears old SSID"))return 38;
 lv_obj_send_event(lv_obj_get_parent(wifi),LV_EVENT_CLICKED,nullptr);pump();
 lv_obj_send_event(lv_obj_get_parent(wifi),LV_EVENT_CLICKED,nullptr);pump();
 if(!check(WiFi.current==WIFI_MODE_NULL&&radio_mode(RadioKind::Wifi)==RadioMode::Off,"Wi-Fi Off cuts active radio"))return 39;
 if(!check(!*lv_label_get_text(network),"radio off clears network line"))return 39;
 lv_obj_send_event(lv_obj_get_parent(wifi),LV_EVENT_CLICKED,nullptr);pump();
 ble_stack_acquire();
 auto* bt=label(lv_screen_active(),"Bluetooth");
 lv_obj_send_event(lv_obj_get_parent(bt),LV_EVENT_CLICKED,nullptr);pump();
 if(!check(bluetooth_manager_powered()&&radio_mode(RadioKind::Bluetooth)==RadioMode::On,"Bluetooth idle claim alongside existing owner"))return 36;
 lv_obj_send_event(lv_obj_get_parent(bt),LV_EVENT_CLICKED,nullptr);pump();
 if(!check(!bluetooth_manager_powered()&&!ble_stack_acquire(),"Bluetooth global Off drains existing owner"))return 36;
 ble_stack_release();lv_obj_send_event(lv_obj_get_parent(bt),LV_EVENT_CLICKED,nullptr);pump();
 pager_start(433.92f,PAGER_POCSAG_1200);
 auto* lora=label(lv_screen_active(),"LoRa");
 lv_obj_send_event(lv_obj_get_parent(lora),LV_EVENT_CLICKED,nullptr);pump();
 if(!check(pager_is_running()&&sx1262_powered(),"LoRa On retains current modem owner"))return 37;
 lv_obj_send_event(lv_obj_get_parent(lora),LV_EVENT_CLICKED,nullptr);pump();
 if(!check(!pager_is_running()&&!sx1262_powered(),"LoRa global Off stops owner"))return 37;
 lv_obj_send_event(lv_obj_get_parent(lora),LV_EVENT_CLICKED,nullptr);pump();
 auto* brightness=label(lv_screen_active(),"Brightness");if(!brightness)return 26;
 auto* brightness_button=lv_obj_get_parent(brightness);
 auto* value=lv_obj_get_child(brightness_button,2);
 if(!check(compact_control(brightness,value),"brightness percentage in upper-right"))return 67;
 auto* settings=label(lv_screen_active(),LV_SYMBOL_SETTINGS "  Settings");
 auto* lock=label(lv_screen_active(),"Lock");
 if(!check(settings&&lock&&lv_obj_get_height(lv_obj_get_parent(settings))==60&&
    lv_obj_get_height(lv_obj_get_parent(lock))==60,"enlarged Settings and Lock actions"))return 68;
 for(int expected:{85,170,255}){lv_obj_send_event(lv_obj_get_parent(brightness),LV_EVENT_CLICKED,nullptr);pump();if(sim::hardware.watch.brightness()!=expected || settings_get_brightness()!=expected)return 27;
  auto saved=sim_sd_files.find("/Settings/settings.txt");
  if(saved==sim_sd_files.end() || saved->second->find("brightness="+std::to_string(expected))==std::string::npos)return 35;}
 sim::back_button_click();pump();if(!check(lv_screen_active()==home,"Back closes shortcuts"))return 28;
 sim::show_quick_controls();pump();sample(115,425,true);sample(115,425,false);pump();
 if(!check(settings_screen_is_active(),"Settings shortcut opens original settings"))return 29;
 sim::back_button_click();pump();if(!check(lv_screen_active()==home,"Settings Back returns home"))return 30;
 auto settings_usage=recent_tools_view();
 if(!check(settings_usage.recent_count&&!strcmp(settings_usage.recent[0].reference,"Settings"),"Quick Settings recorded"))return 30;
 recent_tools_show();pump();
 auto* recent_settings=label(lv_screen_active(),"Settings");
 if(!check(recent_settings!=nullptr,"Recent Settings tile"))return 30;
 lv_obj_send_event(lv_obj_get_parent(recent_settings),LV_EVENT_CLICKED,nullptr);pump();
 if(!check(settings_screen_is_active()&&recent_tools_view().recent[0].count==settings_usage.recent[0].count+1,"Recent Settings opens once"))return 30;
 sim::back_button_click();pump();if(!check(recent_tools_active(),"Settings Back returns to Recent Tools"))return 30;
 sim::back_button_hold();pump();if(!check(lv_screen_active()==home,"leave Recent Tools"))return 30;
 // Home Back opens the grid, never auto-launches or records a tool.
 for(auto id:{ToolId::Calendar,ToolId::Stopwatch,ToolId::Timer,ToolId::Alarm,ToolId::GpsStatus,ToolId::Time})recent_tools_note(unsigned(id));
 const auto list_before=recent_tools_view();
 sim::back_button_click();pump();if(!check(recent_tools_active()&&same_usage(list_before,recent_tools_view()),"Home Back opens Recent Tools without usage changes"))return 88;
 auto* recent_time=label(lv_screen_active(),"Time Tools");
 if(!check(recent_time!=nullptr,"Recent Time tile"))return 88;
 lv_obj_send_event(lv_obj_get_parent(recent_time),LV_EVENT_CLICKED,nullptr);pump();
 if(!check(time_screen_is_active(),"tap recent Time folder"))return 88;
 auto* folder_stopwatch=label(lv_screen_active(),"Stopwatch");
 if(!check(folder_stopwatch!=nullptr,"recent Time folder has Stopwatch"))return 88;
 lv_obj_send_event(lv_obj_get_parent(folder_stopwatch),LV_EVENT_CLICKED,nullptr);pump();
 if(!check(stopwatch_screen_is_active(),"recent folder child opens"))return 88;
 sim::back_button_click();pump();if(!check(time_screen_is_active(),"nested Back stays in recent folder"))return 88;
 sim::back_button_click();pump();if(!check(recent_tools_active(),"folder Back returns Recent Tools"))return 88;
 sim::back_button_click();pump();if(!check(lv_screen_active()==home,"Recent Tools Back returns Home"))return 88;
 const auto list_after=recent_tools_view();
 if(!check(list_after.recent[0].id==unsigned(ToolId::Stopwatch)&&list_after.recent[0].count==list_before.recent[4].count+1,"only explicit tool taps change history"))return 88;
 sim::back_button_click();pump();if(!check(recent_tools_active()&&same_usage(list_after,recent_tools_view()),"Home Back reopens the recent grid"))return 88;
 sim::back_button_hold();pump();if(!check(lv_screen_active()==home,"long Back closes Recent Tools"))return 88;
 settings_screen_launch();pump();sim::back_button_click();pump();
 sim::back_button_click();pump();if(!check(recent_tools_active(),"Home Back opens recent Settings tile"))return 88;
 auto* settings_tile=label(lv_screen_active(),"Settings");if(!settings_tile)return 88;
 lv_obj_send_event(lv_obj_get_parent(settings_tile),LV_EVENT_CLICKED,nullptr);pump();
 if(!check(settings_screen_is_active(),"tap recent Settings"))return 88;
 sim::back_button_hold();pump();if(!check(lv_screen_active()==home,"long Back from recent Settings"))return 88;
 for(bool ready:{false,true}){
  sim::hardware.sd_ready=ready;for(int j=0;j<4;++j)pump();
  if(!check(highlighted(home,"SD",ready),"home SD icon follows simulated card"))return 32;
 }
 gps_screen_power_on();sim::hardware.satellites=12;for(int j=0;j<4;++j)pump();
 if(!check(label(home,LV_SYMBOL_GPS " 12")!=nullptr,"home GPS satellite count"))return 33;
 gps_screen_power_off();pump();
 if(!check(label(home,LV_SYMBOL_GPS)!=nullptr && highlighted(home,"GPS",false),"GPS off clears count and highlight"))return 34;
 lv_indev_delete(input);lv_deinit();return 0;
}
