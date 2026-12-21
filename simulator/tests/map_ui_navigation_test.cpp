#ifdef NDEBUG
#undef NDEBUG
#endif
#include "../../src/map_screen.h"
#include "../../src/map_menu_art.h"
#include "../../src/map_menu_navigation.h"
#include "../../src/map_vector_renderer.h"
#include "../../src/sim/screens.hpp"
#include "../../src/sim/clock.hpp"
#include "../../src/sim/pointer.hpp"
#include "../../src/sim/mock/hardware.hpp"
#include "../../src/watch_display_geometry.h"
#include "../../src/power_manager.h"
#include "../../src/motion_wake.h"
#include "../../src/map_search_builder.h"
#include "../../src/map_scope.h"
#include "../../src/map_service.h"
#include "../../src/map_download.h"
#include "../../src/waypoint_groups.h"
#include "../../src/storage_manager.h"
#include "../../src/track_logger.h"
#include "../../src/gps_navigation_screen.h"
#include "../../src/map_overlay_loader.h"
#include "../../src/map_saved_places_screen.h"
#include "../../src/car_history.h"
#include "../../src/car_screen.h"
#include "../../src/tool_policy.h"
#include "Preferences.h"
#include "../../src/flash_preferences.h"
#include "SD.h"
#include "watch_gsi2_fixture.hpp"
#include <lvgl.h>
#include <array>
#include <cstdio>
#include <cstring>
#define CHECK(x) do{if(!(x)){std::fprintf(stderr,"line %d: %s\n",__LINE__,#x);return 1;}}while(0)
static lv_obj_t* label(lv_obj_t* o,const char* t){
    if(lv_obj_has_flag(o,LV_OBJ_FLAG_HIDDEN))return nullptr;
    if(lv_obj_check_type(o,&lv_label_class)&&!std::strcmp(lv_label_get_text(o),t))return o;
    // Prefer the foreground modal over identically named map controls
    // (in particular the guidance Cancel and the modal footer Cancel).
    for(unsigned i=lv_obj_get_child_count(o);i>0;--i)if(auto* r=label(lv_obj_get_child(o,i-1),t))return r;
    return nullptr;
}
static bool label_prefix(lv_obj_t* o,const char* prefix){
    if(lv_obj_has_flag(o,LV_OBJ_FLAG_HIDDEN))return false;
    if(lv_obj_check_type(o,&lv_label_class)&&!std::strncmp(lv_label_get_text(o),prefix,std::strlen(prefix)))return true;
    for(unsigned i=0;i<lv_obj_get_child_count(o);++i)if(label_prefix(lv_obj_get_child(o,i),prefix))return true;
    return false;
}
static lv_obj_t* find_label_prefix(lv_obj_t* o,const char* prefix){
    if(lv_obj_has_flag(o,LV_OBJ_FLAG_HIDDEN))return nullptr;
    if(lv_obj_check_type(o,&lv_label_class)&&!std::strncmp(lv_label_get_text(o),prefix,std::strlen(prefix)))return o;
    for(unsigned i=0;i<lv_obj_get_child_count(o);++i)if(auto* r=find_label_prefix(lv_obj_get_child(o,i),prefix))return r;
    return nullptr;
}
static lv_obj_t* find_slider(lv_obj_t* o,bool horizontal,bool visible=true){
    if(visible&&lv_obj_has_flag(o,LV_OBJ_FLAG_HIDDEN))return nullptr;
    if(lv_obj_check_type(o,&lv_slider_class)&&((lv_obj_get_width(o)>lv_obj_get_height(o))==horizontal))return o;
    for(unsigned i=0;i<lv_obj_get_child_count(o);++i)if(auto* d=find_slider(lv_obj_get_child(o,i),horizontal,visible))return d;
    return nullptr;
}
static bool safe_button(lv_obj_t* text){
    if(!text)return false;lv_obj_update_layout(lv_screen_active());lv_area_t a;lv_obj_get_coords(lv_obj_get_parent(text),&a);
    return watch_display_contains(a.x1,a.y1)&&watch_display_contains(a.x2,a.y1)&&watch_display_contains(a.x1,a.y2)&&watch_display_contains(a.x2,a.y2);
}
static lv_obj_t* find_dropdown(lv_obj_t* o){
    if(lv_obj_check_type(o,&lv_dropdown_class))return o;
    for(unsigned i=0;i<lv_obj_get_child_count(o);++i)if(auto* d=find_dropdown(lv_obj_get_child(o,i)))return d;
    return nullptr;
}
static void pump(){for(unsigned i=0;i<60;++i){lv_tick_inc(20);sim::tick();lv_timer_handler();}}
static lv_indev_t* touch_input;
static lv_point_t touch_point{};
static bool touch_down=false;
static void read_touch(lv_indev_t*,lv_indev_data_t* data){data->point=touch_point;data->state=touch_down?LV_INDEV_STATE_PRESSED:LV_INDEV_STATE_RELEASED;}
static void tap(int x,int y){
    touch_point={x,y};
    touch_down=true;lv_tick_inc(20);sim::dispatch_pointer(touch_input,true);lv_timer_handler();
    touch_down=false;lv_tick_inc(20);sim::dispatch_pointer(touch_input,false);pump();
}
static bool tap_apply(){
    auto* l=label(lv_screen_active(),"Apply layers");if(!l)return false;
    lv_obj_update_layout(lv_screen_active());lv_area_t a;lv_obj_get_coords(lv_obj_get_parent(l),&a);
    // Tap the newly enlarged left side instead of synthesizing a click event.
    tap(a.x1+12,(a.y1+a.y2)/2);return !label(lv_screen_active(),"LAYERS");
}
static bool click(const char* t){auto* l=label(lv_screen_active(),t);if(!l)return false;lv_obj_send_event(lv_obj_get_parent(l),LV_EVENT_CLICKED,nullptr);pump();return true;}
static lv_obj_t* control_at(int x,int y){
    auto* root=lv_screen_active();lv_obj_update_layout(root);
    for(unsigned i=0;i<lv_obj_get_child_count(root);++i){
        auto* o=lv_obj_get_child(root,i);if(lv_obj_has_flag(o,LV_OBJ_FLAG_HIDDEN)||!lv_obj_check_type(o,&lv_button_class))continue;
        lv_area_t a;lv_obj_get_coords(o,&a);if(x>=a.x1&&x<=a.x2&&y>=a.y1&&y<=a.y2)return o;
    }return nullptr;
}
static bool menu(){if(label(lv_screen_active(),"MAPS MENU"))return true;auto* b=control_at(maps::menu_art::x+20,maps::menu_art::y+20);if(!b)return false;lv_obj_send_event(b,LV_EVENT_CLICKED,nullptr);pump();return label(lv_screen_active(),"MAPS MENU");}
static bool dropdown_colors(lv_obj_t* d){
    if(!d||!lv_obj_check_type(d,&lv_dropdown_class))return false;
    const auto text=lv_color_to_u32(lv_color_hex(0xF1F6FA)),bg=lv_color_to_u32(lv_color_hex(0x152B39));
    if(lv_color_to_u32(lv_obj_get_style_text_color(d,LV_PART_MAIN))!=text||lv_color_to_u32(lv_obj_get_style_bg_color(d,LV_PART_MAIN))!=bg)return false;
    lv_dropdown_open(d);pump();auto* list=lv_dropdown_get_list(d);
    const bool ok=list&&lv_color_to_u32(lv_obj_get_style_text_color(list,LV_PART_MAIN))==text&&
        lv_color_to_u32(lv_obj_get_style_bg_color(list,LV_PART_MAIN))==bg&&
        lv_color_to_u32(lv_obj_get_style_text_color(list,LV_PART_SELECTED))==text&&
        lv_color_to_u32(lv_obj_get_style_bg_color(list,LV_PART_SELECTED))==lv_color_to_u32(lv_color_hex(0x20634E));
    lv_dropdown_close(d);pump();return ok;
}
int main(){
    maps::MenuTrail trail;using maps::MenuPage;
    trail.enter(MenuPage::Location);trail.enter(MenuPage::Car);
    CHECK(trail.back()==MenuPage::Location);
    trail.enter(MenuPage::WaypointGroups);trail.enter(MenuPage::WaypointSession);trail.enter(MenuPage::WaypointName);
    CHECK(trail.back()==MenuPage::WaypointSession&&trail.back()==MenuPage::WaypointGroups);
    trail.enter(MenuPage::WaypointGroups);CHECK(trail.back()==MenuPage::Location);
    CHECK(trail.back()==MenuPage::None);
    lv_init();auto* d=lv_display_create(410,502);static std::array<uint16_t,410*32> buf{};
    lv_display_set_color_format(d,LV_COLOR_FORMAT_RGB565);lv_display_set_buffers(d,buf.data(),nullptr,sizeof(buf),LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(d,[](lv_display_t* d,const lv_area_t*,uint8_t*){lv_display_flush_ready(d);});
    touch_input=lv_indev_create();lv_indev_set_type(touch_input,LV_INDEV_TYPE_POINTER);lv_indev_set_read_cb(touch_input,read_touch);
    lv_indev_set_scroll_limit(touch_input,35);lv_indev_set_mode(touch_input,LV_INDEV_MODE_EVENT);
    sim::initialize_screens(sim::create_clock());power_init();map_screen_show_gps();pump();
    CHECK(map_screen_is_active()&&label(lv_screen_active(),"Search"));
    // The button retains its exact position and normal circular style.
    using namespace maps::menu_art;
    auto* recessed=control_at(x+20,y+20);CHECK(recessed&&control_at(x+42,y+42)==recessed);
    lv_area_t bounds;lv_obj_get_coords(recessed,&bounds);
    CHECK(bounds.x1==x&&bounds.y1==y&&bounds.x2==x+size-1&&bounds.y2==y+size-1);
    CHECK(lv_obj_get_style_radius(recessed,LV_PART_MAIN)==size/2);
    CHECK(lv_obj_get_style_bg_opa(recessed,LV_PART_MAIN)==LV_OPA_30);
    auto* icon=lv_obj_get_child(recessed,0);CHECK(icon);lv_area_t icon_bounds;lv_obj_get_coords(icon,&icon_bounds);
    CHECK(icon_bounds.x1+icon_bounds.x2==bounds.x1+bounds.x2&&icon_bounds.y1+icon_bounds.y2==bounds.y1+bounds.y2);
    power_set_save_enabled(false);clock_screen_set_motion_wake(true);
    auto* map=lv_screen_active();
    screenoff();pump();CHECK(power_motion_wake(lv_tick_get())&&lv_screen_active()==map);
    screenoff();pump();CHECK(power_touch_wake(lv_tick_get())&&lv_screen_active()==map);
    screenoff();power_button_down(lv_tick_get());power_button_up(lv_tick_get());CHECK(!power_allow_click()&&lv_screen_active()==map);
    screenoff();CHECK(power_back_button_down(lv_tick_get()));power_back_button_up(lv_tick_get());CHECK(lv_screen_active()==map);
    power_set_save_enabled(true);screenoff();CHECK(power_motion_wake(lv_tick_get())&&!power_motion_glance()&&lv_screen_active()==map);
    power_set_save_enabled(false);
    pump();
    auto* shortcut=control_at(378,126);CHECK(shortcut&&control_at(345,126)==shortcut);
    lv_obj_get_coords(shortcut,&bounds);CHECK(lv_obj_get_width(shortcut)>=54&&lv_obj_get_height(shortcut)>=54);
    CHECK(watch_display_contains(bounds.x1-2,bounds.y1-2)&&watch_display_contains(bounds.x2+2,bounds.y2+2)&&bounds.y2+2<158);
    tap(345,126);CHECK(label(lv_screen_active(),"LAYERS"));
    {auto* back=label(lv_screen_active(),LV_SYMBOL_LEFT " Back");auto* apply=label(lv_screen_active(),"Apply layers");CHECK(back&&apply);
     auto* back_btn=lv_obj_get_parent(back);auto* apply_btn=lv_obj_get_parent(apply);auto* header=lv_obj_get_parent(apply_btn);
     CHECK(lv_obj_get_parent(back_btn)==header);lv_obj_update_layout(lv_screen_active());
     lv_area_t a,b,h;lv_obj_get_coords(apply_btn,&a);lv_obj_get_coords(back_btn,&b);lv_obj_get_coords(header,&h);
     CHECK(lv_obj_get_width(apply_btn)>=172&&lv_obj_get_height(apply_btn)>=54);
     CHECK(a.x1-3>b.x2&&a.y1-3>=h.y1&&a.y2+3<=h.y2);
     CHECK(watch_display_contains(a.x1-3,a.y1-3)&&watch_display_contains(a.x2+3,a.y1-3));}
    CHECK(map_screen_gps_back());pump();CHECK(!label(lv_screen_active(),"MAPS MENU")&&!label(lv_screen_active(),"LAYERS"));
    CHECK(menu());
    {auto* back=label(lv_screen_active(),LV_SYMBOL_LEFT " Back");auto* cancel=label(lv_screen_active(),"Cancel");auto* search=label(lv_screen_active(),"Search");CHECK(back&&cancel&&search);
     lv_obj_update_layout(lv_screen_active());lv_area_t a,b;lv_obj_get_coords(back,&a);lv_obj_get_coords(cancel,&b);CHECK(a.y2<b.y1&&b.x1+b.x2>=405&&b.x1+b.x2<=415);}
    CHECK(!label(lv_screen_active(),"Saved Routes")&&!label(lv_screen_active(),"Trails")&&!label(lv_screen_active(),"Go to map region"));
    CHECK(click("Layers")&&label(lv_screen_active(),"LAYERS"));
    CHECK(!label(lv_screen_active(),"Overlays"));
    CHECK(label(lv_screen_active(),"Live Tracker"));
    // All six choices remain accessible, with live first and saved second.
    const char* layer_names[]={"Live Waypoints","Live Car Location","Live Tracker","Saved Waypoints","Car Location History","Saved Tracker"};
    int previous=-1;
    for(auto name:layer_names){auto* l=label(lv_screen_active(),name);CHECK(l);int index=lv_obj_get_index(lv_obj_get_parent(l));CHECK(index>previous);previous=index;}
    CHECK(click("Live Car Location")&&click("Live Tracker")&&tap_apply());
    {Preferences p;CHECK(p.begin("maps-ui",true));CHECK(!p.getBool("live-car",true));p.end();}
    CHECK(menu()&&click("Layers")&&click("Live Car Location")&&tap_apply());
    {Preferences p;CHECK(p.begin("maps-ui",true));CHECK(p.getBool("live-car",false));p.end();}
    {Preferences p;CHECK(p.begin("maps-ui",true));CHECK(!p.getBool("live-track",true));p.end();}
    CHECK(menu()&&click("Layers")&&click("Live Tracker")&&click("Apply layers"));
    CHECK(menu()&&click("Layers"));
    track_logger_start(1);pump();CHECK(track_logger_live_view().active&&label(lv_screen_active(),"Live Tracker"));
    CHECK(click("Live Tracker")&&click("Apply layers"));
    {Preferences p;CHECK(p.begin("maps-ui",true));CHECK(!p.getBool("live-track",true));p.end();}
    CHECK(track_logger_live_view().active);
    CHECK(menu()&&click("Layers")&&click("Live Tracker")&&click("Apply layers"));
    {Preferences p;CHECK(p.begin("maps-ui",true));CHECK(p.getBool("live-track",false));p.end();}
    // Live playback freezes the current part and does not pause the logger.
    const double prev_lat=sim::hardware.gps_lat;
    sim::hardware.gps_lat+=.0001;pump();pump();
    CHECK(track_logger_live_view().count>=2&&safe_button(label(lv_screen_active(),"Live play")));
    CHECK(click("Live play")&&label_prefix(lv_screen_active(),"Live track | ")&&label(lv_screen_active(),LV_SYMBOL_CLOSE));
    CHECK(click("Pause")&&label(lv_screen_active(),"Resume"));
    auto* live_slider=find_slider(lv_screen_active(),true);CHECK(live_slider);
    const int live_max=lv_slider_get_max_value(live_slider);const unsigned live_count=track_logger_live_view().count;
    sim::hardware.gps_lat+=.0001;pump();pump();
    CHECK(track_logger_live_view().count>live_count&&track_logger_status().recording&&!track_logger_status().paused);
    CHECK(lv_slider_get_max_value(live_slider)==live_max&&label(lv_screen_active(),"Resume"));
    maps::notify_map_change(maps::track_data_root);pump();
    CHECK(label(lv_screen_active(),"Resume")&&lv_slider_get_max_value(live_slider)==live_max);
    // Keep the display awake through a normal checkpoint while paused.
    // The background writer must persist new GPS records independently.
    const unsigned before_checkpoint=track_logger_status().persisted_points;
    for(unsigned i=0;i<55;++i){power_note_activity(lv_tick_get());pump();}
    CHECK(track_logger_status().persisted_points>before_checkpoint&&track_logger_status().recording&&!track_logger_status().paused);
    CHECK(label(lv_screen_active(),"Resume")&&lv_slider_get_max_value(live_slider)==live_max);
    CHECK(map_screen_gps_back());pump();CHECK(track_logger_live_view().active&&!label(lv_screen_active(),LV_SYMBOL_CLOSE)&&label(lv_screen_active(),"Live play"));
    sim::hardware.gps_lat=prev_lat;pump();pump();
    CHECK(menu()&&click("Layers"));track_logger_stop();pump();CHECK(label(lv_screen_active(),"Live Tracker"));
    CHECK(click("Buildings")&&click("Cancel")&&label(lv_screen_active(),"MAPS MENU"));
    CHECK(menu()&&click("Layers")&&click("Buildings")&&map_screen_gps_back());pump();CHECK(label(lv_screen_active(),"MAPS MENU"));
    CHECK(maps::vector_groups()==maps::AllVectorGroups);
    CHECK(menu()&&click("Layers")&&click("Saved Waypoints")&&click("Apply layers"));
    {Preferences p;CHECK(p.begin("maps-ui",true));CHECK(!p.getBool("waypoints",true));p.end();}
    CHECK(menu()&&click("Layers")&&click("Saved Waypoints")&&click("Apply layers"));
    {Preferences p;CHECK(p.begin("maps-ui",true));CHECK(p.getBool("waypoints",false));p.end();}
    CHECK(menu()&&click("Layers")&&click("Live Waypoints")&&click("Saved Tracker")&&click("Apply layers"));
    {Preferences p;CHECK(p.begin("maps-ui",true));CHECK(!p.getBool("live-waypoints",true)&&!p.getBool("tracks",true));p.end();}
    CHECK(menu()&&click("Layers")&&click("Live Waypoints")&&click("Saved Tracker")&&click("Apply layers"));

    CHECK(menu()&&click("Layers")&&click("Street Names")&&click("Water & Oceans"));
    CHECK(click("Apply layers")&&map_screen_is_active());
    CHECK(maps::vector_groups()==(maps::AllVectorGroups&~(maps::Water|maps::Streets)));
    CHECK(menu()&&click("Layers")&&click("Water & Oceans")&&click("Street Names")&&click("Apply layers"));
    CHECK(maps::vector_groups()==maps::AllVectorGroups);
    CHECK(control_at(205,464)&&control_at(345,59)&&!control_at(378,191));
    CHECK(!label(lv_screen_active(),"Pan map • Pin center or Pick point"));
    CHECK(map_screen_pinch(true,{120,230},{280,230}));
    CHECK(map_screen_pinch(true,{155,230},{245,230}));
    CHECK(!map_screen_pinch(false,{},{}));
    CHECK(map_screen_pinch(true,{155,230},{245,230}));
    CHECK(map_screen_pinch(true,{120,230},{280,230}));
    CHECK(!map_screen_pinch(false,{},{}));
    CHECK(menu());CHECK(!map_screen_pinch(true,{120,230},{280,230}));auto* toggle=control_at(maps::menu_art::x+20,maps::menu_art::y+20);CHECK(toggle);lv_obj_send_event(toggle,LV_EVENT_CLICKED,nullptr);pump();CHECK(!label(lv_screen_active(),"MAPS MENU"));CHECK(menu()&&click("Map Settings")&&click("Zoom slider: OFF"));
    CHECK(label(lv_screen_active(),"Zoom slider: ON"));CHECK(click(LV_SYMBOL_LEFT " Back")&&label(lv_screen_active(),"MAPS MENU"));
    CHECK(control_at(378,191));CHECK(menu()&&click("Map Settings")&&click("Zoom slider: ON"));CHECK(map_screen_gps_back());pump();CHECK(!control_at(378,191));
    const bool previous_fix=sim::hardware.gps_fix;sim::hardware.gps_fix=false;
    CHECK(menu()&&click("Map Settings")&&click("Coordinates: OFF")&&click("Zoom level: OFF"));
    CHECK(map_screen_gps_back());pump();if(label(lv_screen_active(),"MAPS MENU")){CHECK(map_screen_gps_back());pump();}
    {auto* info=find_label_prefix(lv_screen_active(),"z");auto* search=label(lv_screen_active(),"Search");auto* gps=find_label_prefix(lv_screen_active(),"GPS ");CHECK(info&&search&&gps);
     lv_obj_update_layout(lv_screen_active());lv_area_t a,b,text,g;lv_obj_get_coords(lv_obj_get_parent(info),&a);lv_obj_get_coords(lv_obj_get_parent(search),&b);lv_obj_get_coords(info,&text);lv_obj_get_coords(gps,&g);
     CHECK(a.y1>=4&&a.y2<b.y1&&g.y1>b.y2&&g.x2<338&&text.y1>=a.y1&&text.y2<=a.y2&&watch_display_contains(a.x1,a.y1)&&watch_display_contains(a.x2,a.y1));
     const auto* value=lv_label_get_text(info);CHECK(std::strchr(value,',')&&!std::strchr(value,'\n'));
     lv_point_t size{};lv_text_get_size(&size,"z22  -90.0000, -180.0000",&lv_font_montserrat_14,0,0,1000,LV_TEXT_FLAG_NONE);CHECK(size.x<=lv_obj_get_width(info));}
    CHECK(menu()&&click("Map Settings")&&click("Coordinates: ON")&&click("Zoom level: ON"));CHECK(map_screen_gps_back());pump();if(label(lv_screen_active(),"MAPS MENU")){CHECK(map_screen_gps_back());pump();}
    CHECK(!find_label_prefix(lv_screen_active(),"z")&&find_label_prefix(lv_screen_active(),"GPS "));
    sim::hardware.gps_fix=previous_fix;pump();if(previous_fix)CHECK(!find_label_prefix(lv_screen_active(),"GPS "));
    CHECK(menu()&&click("Route")&&label(lv_screen_active(),"Routing Settings"));
    CHECK(label(lv_screen_active(),"Saved Routes")&&label(lv_screen_active(),"Trails"));
    CHECK(click("Trails")&&label(lv_screen_active(),"TRAILS"));
    CHECK(map_screen_gps_back());pump();CHECK(label(lv_screen_active(),"ROUTE"));
    CHECK(click("Routing Settings")&&label(lv_screen_active(),"ROUTING SETTINGS"));
    CHECK(map_screen_gps_back());pump();CHECK(label(lv_screen_active(),"ROUTE"));
    CHECK(map_screen_gps_back());pump();CHECK(label(lv_screen_active(),"MAPS MENU"));CHECK(menu()&&click("Destination")&&click("Pick on map"));
    CHECK(label(lv_screen_active(),"Tap destination • Back cancels"));CHECK(map_screen_gps_back());pump();CHECK(label(lv_screen_active(),"DESTINATION"));
    CHECK(click("Pin map center"));CHECK(!label(lv_screen_active(),"Search"));
    CHECK(menu()&&click("Destination")&&click("Save destination"));
    for(unsigned i=0;i<12&&!map_screen_is_active();++i){pump();CHECK(map_screen_gps_back());}
    pump();CHECK(map_screen_is_active()&&label(lv_screen_active(),"DESTINATION"));
    CHECK(click("Cancel")&&label(lv_screen_active(),"MAPS MENU"));
    CHECK(click("Cancel")&&!label(lv_screen_active(),"MAPS MENU"));
    CHECK(control_at(262,125)&&control_at(148,125));
    CHECK(click("Route")&&label(lv_screen_active(),"Calculate from GPS"));
    CHECK(label(lv_screen_active(),"Offline routes need a road graph (.rg2) in /maps/index/routing. PMTiles display the map."));
    CHECK(map_screen_gps_back());pump();
    CHECK(click("Cancel")&&map_screen_is_active()&&label(lv_screen_active(),"Search"));
    CHECK(!control_at(262,125)&&!control_at(148,125));
    CHECK(menu()&&click("Destination")&&click("Pin map center"));
    CHECK(menu()&&click("Destination")&&click("Enter coordinates"));
    CHECK(map_screen_gps_back());pump();CHECK(label(lv_screen_active(),"DESTINATION"));
    CHECK(click("Cancel")&&label(lv_screen_active(),"MAPS MENU"));
    CHECK(click("Cancel")&&!label(lv_screen_active(),"MAPS MENU"));
    CHECK(menu()&&click("Destination")&&click("Clear destination"));CHECK(label(lv_screen_active(),"Search"));
    CHECK(menu()&&click("Search"));CHECK(!map_screen_is_active());CHECK(map_screen_gps_back());pump();
    lv_obj_t* source_filter=nullptr;
    auto* search_screen=lv_screen_active();
    for(unsigned i=0;i<lv_obj_get_child_count(search_screen);++i){
        auto* child=lv_obj_get_child(search_screen,i);
        if(lv_obj_check_type(child,&lv_dropdown_class)){source_filter=child;break;}
    }
    CHECK(source_filter&&lv_dropdown_get_selected(source_filter)==0);
    CHECK(dropdown_colors(source_filter));
    CHECK(!std::strcmp(lv_dropdown_get_options(source_filter),"All sources\nPersonal\nMap data\nImported\nOnline only"));
    CHECK(click("Saved Places manager"));
    for(unsigned i=0;i<12&&!label(lv_screen_active(),"Saved Places manager");++i){pump();CHECK(map_screen_gps_back());}
    pump();CHECK(label(lv_screen_active(),"Saved Places manager"));
    CHECK(map_screen_gps_back());pump();CHECK(map_screen_is_active()&&label(lv_screen_active(),"MAPS MENU"));
    CHECK(menu()&&click("Map Manager"));
    CHECK(label(lv_screen_active(),"Map Profiles")&&label(lv_screen_active(),"Map Collections"));
    auto* manager_back=lv_obj_get_parent(label(lv_screen_active(),"Back"));
    auto* manager_cancel=lv_obj_get_parent(label(lv_screen_active(),"Cancel"));
    CHECK(lv_obj_get_parent(manager_back)==lv_screen_active()&&lv_obj_get_parent(manager_cancel)==lv_screen_active());
    CHECK(lv_obj_get_y(manager_cancel)>lv_obj_get_y(manager_back));
    CHECK(label(lv_screen_active(),"Download Map Data")&&label(lv_screen_active(),"Index Manager"));
    CHECK(!label(lv_screen_active(),"Map Provider")&&!label(lv_screen_active(),"Search Provider")&&!label(lv_screen_active(),"Routing Provider"));
    // Opening the download settings must be passive and repeatable even
    // without networking or a valid download URL.
    for(unsigned i=0;i<3;++i){
        CHECK(click("Download Map Data")&&label(lv_screen_active(),"Edit download URL"));
        CHECK(label(lv_screen_active(),"Start / resume download")&&!maps::map_download_busy());
        CHECK(click("Edit download URL")&&map_screen_gps_back());pump();
        CHECK(label(lv_screen_active(),"Edit download URL"));
        CHECK(map_screen_gps_back());pump();CHECK(label(lv_screen_active(),"Map Profiles"));
    }
    CHECK(click("Providers")&&click("Map Provider"));
    auto* provider_dropdown=find_dropdown(lv_screen_active());
    CHECK(dropdown_colors(provider_dropdown));
    CHECK(label(lv_screen_active(),"Edit HTTPS URL")&&!label(lv_screen_active(),"Clear downloaded tile cache"));
    CHECK(click("Advanced map settings")&&label(lv_screen_active(),"Clear downloaded tile cache")&&!label(lv_screen_active(),"Edit HTTPS URL"));
    CHECK(click("Clear downloaded tile cache")&&label(lv_screen_active(),"Confirm clear cache"));
    CHECK(map_screen_gps_back());pump();CHECK(label(lv_screen_active(),"Clear downloaded tile cache"));
    CHECK(map_screen_gps_back());pump();CHECK(label(lv_screen_active(),"Edit HTTPS URL"));
    CHECK(click("Cancel")&&click("Search Provider")&&label(lv_screen_active(),"Edit search endpoint"));
    CHECK(map_screen_gps_back());pump();CHECK(click("Routing Provider")&&label(lv_screen_active(),"Edit routing endpoint"));
    CHECK(click("Back")&&click("Cancel"));
    CHECK(map_screen_gps_back());pump();CHECK(map_screen_is_active()&&label(lv_screen_active(),"MAPS MENU"));
    sim::show_home();pump();CHECK(!map_screen_is_active());map_screen_show_gps();pump();CHECK(menu());CHECK(map_screen_gps_back());pump();CHECK(map_screen_is_active());
    // Even with no queued SD job between committed steps, the background
    // index builder must prevent CPU sleep and finish with the display off.
    const char* source="/maps/mapsdata/background-test.pmtiles";
    {StorageAccess lease;CHECK(bool(lease));auto f=SD.open(source,FILE_WRITE);CHECK(f&&f.write(pmtiles_gsi2_fixture,sizeof(pmtiles_gsi2_fixture))==sizeof(pmtiles_gsi2_fixture));f.close();}
    CHECK(maps::search_build_start(source));screenoff();power_set_save_enabled(true);
    lightsleep();CHECK(!power_is_asleep()&&(power_lifecycle_stats().blockers&BlockStorage));
    for(unsigned i=0;i<40&&maps::search_build_running();++i)pump();
    CHECK(power_screen_off()&&maps::search_build_progress().phase==maps::SearchBuildPhase::Complete);
    screenon();power_set_save_enabled(false);CHECK(map_screen_is_active());
    // The empty Waypoints root must be safe to select, reopen and leave while
    // its bounded collection job runs; no virtual group is decoded.
    sim::show_home();pump();maps::Scope waypoint_scope;maps::clear_collections(waypoint_scope);
    CHECK(maps::set_collection(waypoint_scope,waypoint_group_root,true));
    static maps::LayerRules waypoint_rules;CHECK(maps::save_map_settings(waypoint_scope,waypoint_rules));
    map_screen_show_gps();pump();CHECK(map_screen_is_active());
    sim::show_home();pump();map_screen_show_gps();pump();CHECK(map_screen_is_active());
    // Selecting Tracks alongside Waypoints needs only the compact record,
    // not a full flash write or basemap index validation.
    CHECK(car_history::record(35.5,-80.5,car_history::Source::MapCenter));pump();
    maps::FolderPage car_files;CHECK(maps::list_folders(maps::car_history_root,0,car_files)&&car_files.count==1);
    char selection_label[104];std::snprintf(selection_label,sizeof(selection_label),"[ ] %s",car_files.names[0]);
    CHECK(menu()&&click("Map Manager")&&click("Map Collections")&&click("Selected Collections"));
    CHECK(label(lv_screen_active(),waypoint_group_root)&&click("Back")&&click("Browse & Select"));
    CHECK(!label(lv_screen_active(),"Legacy map root"));
    auto* car_folder=label(lv_screen_active(),"[ ] car_location_history");CHECK(car_folder);
    auto* car_row=lv_obj_get_parent(lv_obj_get_parent(car_folder));
    lv_obj_send_event(lv_obj_get_child(car_row,1),LV_EVENT_CLICKED,nullptr);pump();
    CHECK(click(selection_label)&&click("Parent folder"));
    CHECK(click("[ ] Tracks")&&click("[~] car_location_history"));sim_flash_preferences_fail_key="settings";
    CHECK(click("Apply collection settings")&&map_screen_is_active());sim_flash_preferences_fail_key=nullptr;
    CHECK(maps::load_scope(waypoint_scope)&&maps::collection_selected(waypoint_scope,maps::track_data_root)&&maps::collection_selected(waypoint_scope,waypoint_group_root)&&maps::collection_selected(waypoint_scope,maps::car_history_root));
    CHECK(menu()&&click("Layers")&&click("Car Location History")&&click("Apply layers"));
    {Preferences p;CHECK(p.begin("maps-ui",true));CHECK(!p.getBool("car-history",true));p.end();}
    sim::show_home();pump();CHECK(!map_screen_is_active()&&storage_stats().local_users==0);
    // Track history selection is temporary even when the persistent collection
    // includes the whole Tracks root.
    for(const char* name:{"HistoryA.gpx","HistoryB.gpx","HistoryC.gpx"}){char path[160];snprintf(path,sizeof(path),"%s/%s",maps::track_data_root,name);auto f=SD.open(path,FILE_WRITE);CHECK(f);f.print("<gpx creator='CALLISTO Track Logger v1'><trk><trkseg>");for(unsigned i=0;i<12;++i){char row[160];snprintf(row,sizeof(row),"<trkpt lat='%.6f' lon='-80'><time>2026-12-20T12:00:%02uZ</time></trkpt>",35.+i*.0001,i);f.print(row);}f.print("</trkseg></trk></gpx>");f.close();}
    map_screen_show_gps();pump();
    CHECK(maps::overlay_scene()&&maps::overlay_scene()->files>=3);
    // Normal collection playback includes the enabled saved layers; a
    // screen-off must release the active playback without leaving Maps.
    {auto* play=label(lv_screen_active(),"Play");CHECK(safe_button(play));lv_area_t a;lv_obj_get_coords(lv_obj_get_parent(play),&a);CHECK(a.y1>=415&&a.x1<80);tap((a.x1+a.x2)/2,(a.y1+a.y2)/2);CHECK(label(lv_screen_active(),LV_SYMBOL_CLOSE));}
    screenoff();pump();CHECK(power_screen_off());screenon();pump();
    CHECK(map_screen_is_active()&&!label(lv_screen_active(),LV_SYMBOL_CLOSE));
    CHECK(menu()&&click("Layers")&&!label(lv_screen_active(),"Overlays")&&!label(lv_screen_active(),"HistoryA.gpx"));
    CHECK(click("Apply layers"));sim::show_home();pump();
    gps_track_show();pump();CHECK(click("History")&&label(lv_screen_active(),"TRACK HISTORY"));
    CHECK(click("HistoryA.gpx")&&click("HistoryB.gpx")&&click("View on map"));pump();
    CHECK(map_screen_is_active()&&maps::overlay_scene()&&maps::overlay_scene()->temporary&&maps::overlay_scene()->files==2);
    // Playback uses the already-published temporary scene. Pause/resume and
    // speed changes must not reload it or change the persistent collection.
    const auto playback_scene=maps::overlay_scene_revision();const auto playback_writes=storage_stats().write_calls;
    CHECK(click("Play")&&label(lv_screen_active(),"Pause")&&label(lv_screen_active(),LV_SYMBOL_CLOSE));
    // Hold/drag the track-label row while playing: no automatic advance
    // during the contact, and release resumes automatically.
    {auto* slider=find_slider(lv_screen_active(),true);CHECK(slider);lv_obj_update_layout(lv_screen_active());lv_area_t a;lv_obj_get_coords(slider,&a);
     touch_point={a.x1+5,a.y1-18};touch_down=true;lv_tick_inc(20);sim::dispatch_pointer(touch_input,true);lv_timer_handler();CHECK(label(lv_screen_active(),"Resume"));
     touch_point.x=(a.x1+a.x2)/2;lv_tick_inc(20);sim::dispatch_pointer(touch_input,true);lv_timer_handler();const auto held=lv_slider_get_value(slider);pump();CHECK(lv_slider_get_value(slider)==held&&label(lv_screen_active(),"Resume"));
     touch_down=false;lv_tick_inc(20);sim::dispatch_pointer(touch_input,false);lv_timer_handler();CHECK(label(lv_screen_active(),"Pause"));}
    CHECK(click("Pause")&&label(lv_screen_active(),"Resume"));
    {auto* slider=find_slider(lv_screen_active(),true);CHECK(slider);lv_area_t a;lv_obj_update_layout(lv_screen_active());lv_obj_get_coords(slider,&a);
     auto* panel=lv_obj_get_parent(slider);auto* date=lv_obj_get_child(panel,0);auto* track=lv_obj_get_child(panel,1);lv_area_t d,t,p,s,c,r;
     lv_obj_get_coords(date,&d);lv_obj_get_coords(track,&t);lv_obj_get_coords(panel,&p);
     auto* speed=label(lv_screen_active(),"1x");auto* resume=label(lv_screen_active(),"Resume");auto* close=label(lv_screen_active(),LV_SYMBOL_CLOSE);
     CHECK(a.y1>430&&lv_obj_get_width(slider)>=298&&safe_button(speed)&&safe_button(resume)&&!label(lv_screen_active(),"Stop")&&safe_button(close));
     lv_obj_get_coords(lv_obj_get_parent(speed),&s);lv_obj_get_coords(lv_obj_get_parent(resume),&r);lv_obj_get_coords(lv_obj_get_parent(close),&c);
     CHECK(t.y2<a.y1&&d.y1>a.y2&&d.y2<=p.y2&&d.y1>460&&r.x1<=12&&s.x2>=397&&r.y2==p.y1-1&&s.y2==p.y1-1&&c.x1>=320&&c.y1>30&&c.y2<110);
     CHECK(watch_display_contains(p.x1,p.y1)&&watch_display_contains(p.x2,p.y1)&&watch_display_contains(p.x1,p.y2)&&watch_display_contains(p.x2,p.y2));
     tap(a.x1+3,(a.y1+a.y2)/2);CHECK(lv_slider_get_value(slider)<=1&&label(lv_screen_active(),"Resume"));
     // Both label rows and the surrounding full-width panel control the
     // same scrubber, with no separate clock or pan gesture.
     tap((d.x1+d.x2)/2,(d.y1+d.y2)/2);CHECK(lv_slider_get_value(slider)>1&&lv_slider_get_value(slider)<lv_slider_get_max_value(slider)&&label(lv_screen_active(),"Resume"));
     tap(p.x2-3,(d.y1+d.y2)/2);CHECK(lv_slider_get_value(slider)>=lv_slider_get_max_value(slider)-1&&label(lv_screen_active(),"Resume"));
     tap(p.x1+4,(t.y1+t.y2)/2);CHECK(lv_slider_get_value(slider)<=1&&label(lv_screen_active(),"Resume"));}
    CHECK(click("1x")&&label(lv_screen_active(),"2x"));
    // A short overview can complete in the 1.2s pump at 2x. Check the
    // immediate state transition without depending on that old dwell time.
    {auto* resume=label(lv_screen_active(),"Resume");CHECK(resume);lv_obj_send_event(lv_obj_get_parent(resume),LV_EVENT_CLICKED,nullptr);CHECK(label(lv_screen_active(),"Pause"));}
    CHECK(maps::overlay_scene_revision()==playback_scene&&storage_stats().write_calls==playback_writes);
    CHECK(map_screen_gps_back());pump();CHECK(map_screen_is_active()&&label(lv_screen_active(),"Play")&&!label(lv_screen_active(),LV_SYMBOL_CLOSE));
    CHECK(click("Play"));
    {auto* close=label(lv_screen_active(),LV_SYMBOL_CLOSE);CHECK(safe_button(close));lv_area_t a;lv_obj_get_coords(lv_obj_get_parent(close),&a);tap((a.x1+a.x2)/2,(a.y1+a.y2)/2);CHECK(map_screen_is_active()&&!find_slider(lv_screen_active(),true)&&!label(lv_screen_active(),LV_SYMBOL_CLOSE));}
    CHECK(map_screen_gps_back());pump();CHECK(label(lv_screen_active(),"TRACK HISTORY")&&label(lv_screen_active(),"2 / 8 selected  |  Page 1"));
    CHECK(gps_navigation_history_back());pump();CHECK(label(lv_screen_active(),"TRACK LOGGER"));
    CHECK(maps::load_scope(waypoint_scope)&&maps::collection_selected(waypoint_scope,maps::track_data_root));
    CHECK(waypoints::create("HistoryHike")==vault::Result::Ok&&waypoints::add("HistoryHike","Point A",35.1,-80.1,false)==vault::Result::Ok);
    CHECK(waypoints::create("HistoryPark")==vault::Result::Ok&&waypoints::add("HistoryPark","Point B",35.2,-80.2,false)==vault::Result::Ok);
    waypoints::end();gps_waypoints_show();pump();CHECK(click("Start live waypoints")&&label(lv_screen_active(),"End live waypoints"));
    CHECK(click("End live waypoints")&&label(lv_screen_active(),"Start live waypoints"));
    CHECK(click("History")&&click("HistoryHike")&&click("HistoryPark")&&click("View on map"));pump();
    CHECK(map_screen_is_active()&&label(lv_screen_active(),"Groups: 2 / 2 | 2 points"));
    CHECK(map_screen_gps_back());pump();CHECK(label(lv_screen_active(),"WAYPOINT HISTORY")&&label(lv_screen_active(),"2 / 8 selected  |  Page 1"));
    CHECK(gps_navigation_history_back());
    // More than 512 selected saved locations: sample across all five groups,
    // not just the first four groups. Temporary view leaves collections alone.
    maps::Scope many;maps::clear_collections(many);
    for(unsigned group=0;group<5;++group){char name[24],path[128];std::snprintf(name,sizeof(name),"Sample group %u",group);CHECK(waypoints::path(name,path,sizeof(path)));
        auto f=SD.open(path,FILE_WRITE);CHECK(f);f.print("#CALLISTO,WAYPOINTS,2,0,1,1\n");
        for(unsigned i=0;i<gps_waypoint_limit;++i){char row[80];std::snprintf(row,sizeof(row),"P%u,%.7f,-80,1700000000\n",i,35.0+group*.01+i*.00001);f.print(row);}f.close();CHECK(maps::set_collection(many,path,true));}
    CHECK(maps::maps_open_history(maps::MapCaller::Waypoints,many)==maps::MapServiceStatus::Ready);pump();
    CHECK(map_screen_is_active()&&label(lv_screen_active(),"Groups: 5 / 5 | 321 points (sampled/limited)"));
    CHECK(click("Play")&&label(lv_screen_active(),"Pause"));
    maps::notify_map_change(waypoint_group_root);pump();
    CHECK(map_screen_is_active()&&!label(lv_screen_active(),LV_SYMBOL_CLOSE));
    CHECK(label(lv_screen_active(),"Play"));
    CHECK(map_screen_gps_back());pump();CHECK(gps_navigation_history_back());sim::show_home();pump();
    // Car Finder's explicit file picker is independent of the disabled
    // persistent car-history layer and even a disabled per-file rule.
    const char* car_names[]={"2024-01-0000.csv","2024-02-0000.csv","2024-03-0000.csv"};
    for(unsigned file=0;file<3;++file){
        char path[160];snprintf(path,sizeof(path),"%s/%s",maps::car_history_root,car_names[file]);auto f=SD.open(path,FILE_WRITE);CHECK(f);
        f.print("#CALLISTO,CAR_HISTORY,1,7\n");for(unsigned i=0;i<6;++i){char row[100];snprintf(row,sizeof(row),"%u,%u,%.6f,-80,3.0,0,\n",i+1,1700000000u+file*1000+i*10,35.+file*.02+i*.001);f.print(row);}f.close();
    }
    // Older empty canonical shards force a second listing page without
    // affecting the map sample counts.
    for(unsigned i=0;i<24;++i){char path[160];snprintf(path,sizeof(path),"%s/2023-01-%04u.csv",maps::car_history_root,i);auto f=SD.open(path,FILE_WRITE);CHECK(f);f.print("#CALLISTO,CAR_HISTORY,1,1\n");f.close();}
    char first_car_path[160];snprintf(first_car_path,sizeof(first_car_path),"%s/%s",maps::car_history_root,car_names[0]);
    static maps::LayerRules car_rules;maps::Scope before_car;CHECK(maps::load_map_settings(before_car,car_rules));
    auto disabled_rule=maps::layer_rule(car_rules,first_car_path);disabled_rule.enabled=false;
    CHECK(maps::set_layer_rule(car_rules,disabled_rule)&&maps::save_map_settings(before_car,car_rules));
    CHECK(maps::load_layer_rules(car_rules)&&!maps::layer_rule(car_rules,first_car_path).enabled);
    car_screen_show();pump();CHECK(click("History")&&click("Select files for map"));
    CHECK(label(lv_screen_active(),"CAR HISTORY FILES")&&label(lv_screen_active(),"0 / 8 selected  |  Page 1"));
    CHECK(click("[ ] 2024-01-0000.csv")&&click("[ ] 2024-02-0000.csv"));
    CHECK(click("Next")&&label(lv_screen_active(),"2 / 8 selected  |  Page 2"));
    CHECK(click("[ ] 2023-01-0000.csv")&&label(lv_screen_active(),"3 / 8 selected  |  Page 2"));
    CHECK(click("[x] 2023-01-0000.csv")&&click("Previous")&&label(lv_screen_active(),"2 / 8 selected  |  Page 1"));
    CHECK(click("View on map")&&map_screen_is_active()&&map_screen_car_history_visible());
    CHECK(label(lv_screen_active(),"Car files: 2 / 2 | 12 locations")&&car_history::view()&&car_history::view()->count==12&&!maps::overlay_scene());
    for(unsigned i=0;i<car_history::view()->count;++i)CHECK(std::strcmp(car_history::view()->entries[i].file,car_names[2]));
    const auto* car_samples=car_history::view()->entries;
    CHECK(click("Play")&&label(lv_screen_active(),"Pause")&&map_screen_car_history_visible());
    CHECK(click("Pause")&&label(lv_screen_active(),"Resume")&&car_history::view()->entries==car_samples);
    CHECK(map_screen_gps_back());pump();CHECK(map_screen_is_active()&&label(lv_screen_active(),"Play"));
    CHECK(map_screen_gps_back());pump();CHECK(car_screen_history_visible()&&label(lv_screen_active(),"2 / 8 selected  |  Page 1"));
    CHECK(label(lv_screen_active(),"[x] 2024-01-0000.csv")&&label(lv_screen_active(),"[x] 2024-02-0000.csv")&&!car_history::view());
    maps::Scope after_car;CHECK(maps::load_scope(after_car)&&!std::memcmp(&before_car,&after_car,sizeof(before_car)));
    {Preferences p;CHECK(p.begin("maps-ui",true)&&!p.getBool("car-history",true));p.end();}
    CHECK(maps::load_layer_rules(car_rules)&&!maps::layer_rule(car_rules,first_car_path).enabled);
    // A late file-list result cannot re-open a picker after screen exit.
    storage_sim_defer(true);CHECK(click("Refresh"));sim::show_home();pump();
    while(storage_sim_pump()){}storage_sim_defer(false);pump();CHECK(!car_screen_history_visible()&&!car_history::view()&&storage_stats().local_users==0);
    car_screen_show();pump();CHECK(click("History")&&click("Select files for map")&&label(lv_screen_active(),"0 / 8 selected  |  Page 1"));
    CHECK(click("[ ] 2024-01-0000.csv")&&click("View on map")&&click("Play"));
    CHECK(tool_policy_set("tool:gps/car",false));pump();
    CHECK(!map_screen_is_active()&&!car_history::view()&&!label(lv_screen_active(),LV_SYMBOL_CLOSE));
    CHECK(tool_policy_set("tool:gps/car",true));sim::show_home();pump();
    // Normal Maps chronologically plays all three enabled saved layers,
    // retaining the same snapshot through completion and replay.
    map_screen_show_gps();pump();CHECK(menu()&&click("Layers")&&click("Car Location History")&&click("Apply layers"));
    pump();CHECK(maps::overlay_scene()&&car_history::view()&&label(lv_screen_active(),"Play"));
    const auto mixed_scene=maps::overlay_scene_revision();const auto* mixed_cars=car_history::view()->entries;
    auto* play=label(lv_screen_active(),"Play");lv_obj_send_event(lv_obj_get_parent(play),LV_EVENT_CLICKED,nullptr);
    bool seen_track=false,seen_waypoint=false,seen_car=false;
    for(unsigned i=0;i<3000&&!label(lv_screen_active(),"Replay");++i){
        seen_track|=label_prefix(lv_screen_active(),"Track | ");seen_waypoint|=label_prefix(lv_screen_active(),"Waypoint | ");seen_car|=label_prefix(lv_screen_active(),"Car history | ");
        lv_tick_inc(20);sim::tick();lv_timer_handler();
    }
    CHECK(seen_track&&seen_waypoint&&seen_car&&label(lv_screen_active(),"Replay"));
    CHECK(maps::overlay_scene_revision()==mixed_scene&&car_history::view()&&car_history::view()->entries==mixed_cars);
    // Finished playback had released its index; scrub can reconstruct it
    // from the same snapshot and stay paused for inspection. Then Replay
    // must preserve a manual zoom change rather than fitting a second time.
    auto* scrub=find_slider(lv_screen_active(),true);CHECK(scrub);lv_area_t scrub_area;lv_obj_update_layout(lv_screen_active());lv_obj_get_coords(scrub,&scrub_area);
    CHECK(lv_slider_get_value(scrub)==lv_slider_get_max_value(scrub));
    tap(scrub_area.x1+4,(scrub_area.y1+scrub_area.y2)/2);CHECK(label(lv_screen_active(),"Resume")&&lv_slider_get_value(scrub)<=2);
    auto* zoom=find_slider(lv_screen_active(),false,false);CHECK(zoom);const int initial_zoom=lv_slider_get_value(zoom);
    const int requested=initial_zoom>lv_slider_get_min_value(zoom)?lv_slider_get_min_value(zoom):lv_slider_get_max_value(zoom);
    lv_slider_set_value(zoom,requested,LV_ANIM_OFF);lv_obj_send_event(zoom,LV_EVENT_RELEASED,nullptr);pump();const int manual_zoom=lv_slider_get_value(zoom);
    CHECK(manual_zoom!=initial_zoom);
    tap(scrub_area.x2-2,(scrub_area.y1+scrub_area.y2)/2);CHECK(label(lv_screen_active(),"Resume"));
    CHECK(click("Resume"));for(unsigned i=0;i<3000&&!label(lv_screen_active(),"Replay");++i){lv_tick_inc(20);sim::tick();lv_timer_handler();}
    CHECK(label(lv_screen_active(),"Replay")&&lv_slider_get_value(zoom)==manual_zoom);
    CHECK(click("Replay")&&label(lv_screen_active(),LV_SYMBOL_CLOSE)&&lv_slider_get_value(zoom)==manual_zoom);
    CHECK(maps::overlay_scene_revision()==mixed_scene&&car_history::view()->entries==mixed_cars);
    // Invalidate the borrowed buffers while the playback slider has touch focus.
    touch_point={scrub_area.x1+6,scrub_area.y2+17};touch_down=true;lv_tick_inc(20);sim::dispatch_pointer(touch_input,true);lv_timer_handler();
    CHECK(label(lv_screen_active(),"Resume"));
    storage_media_removed();pump();CHECK(!label(lv_screen_active(),LV_SYMBOL_CLOSE)&&!car_history::view()&&!find_slider(lv_screen_active(),true));
    touch_down=false;lv_tick_inc(20);sim::dispatch_pointer(touch_input,false);pump();
    storage_media_inserted();pump();sim::show_home();pump();CHECK(storage_stats().local_users==0);
    saved_places_show();pump();CHECK(label(lv_screen_active(),"SAVED PLACES"));
    {auto* back=label(lv_screen_active(),"Back");auto* refresh=label(lv_screen_active(),"Refresh");CHECK(back&&refresh&&lv_obj_get_parent(lv_obj_get_parent(back))==lv_screen_active()&&lv_obj_get_parent(lv_obj_get_parent(refresh))==lv_screen_active());}
    CHECK(click("Refresh")&&label(lv_screen_active(),"SAVED PLACES"));sim::show_home();pump();
    return 0;
}
