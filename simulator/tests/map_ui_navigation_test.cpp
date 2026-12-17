#ifdef NDEBUG
#undef NDEBUG
#endif
#include "../../src/map_screen.h"
#include "../../src/map_menu_art.h"
#include "../../src/map_vector_renderer.h"
#include "../../src/sim/screens.hpp"
#include "../../src/sim/clock.hpp"
#include "../../src/power_manager.h"
#include <lvgl.h>
#include <array>
#include <cstdio>
#include <cstring>
#define CHECK(x) do{if(!(x)){std::fprintf(stderr,"line %d: %s\n",__LINE__,#x);return 1;}}while(0)
static lv_obj_t* label(lv_obj_t* o,const char* t){
    if(lv_obj_has_flag(o,LV_OBJ_FLAG_HIDDEN))return nullptr;
    if(lv_obj_check_type(o,&lv_label_class)&&!std::strcmp(lv_label_get_text(o),t))return o;
    for(unsigned i=0;i<lv_obj_get_child_count(o);++i)if(auto* r=label(lv_obj_get_child(o,i),t))return r;
    return nullptr;
}
static void pump(){for(unsigned i=0;i<60;++i){lv_tick_inc(20);sim::tick();lv_timer_handler();}}
static bool click(const char* t){auto* l=label(lv_screen_active(),t);if(!l)return false;lv_obj_send_event(lv_obj_get_parent(l),LV_EVENT_CLICKED,nullptr);pump();return true;}
static lv_obj_t* control_at(int x,int y){
    auto* root=lv_screen_active();lv_obj_update_layout(root);
    for(unsigned i=0;i<lv_obj_get_child_count(root);++i){
        auto* o=lv_obj_get_child(root,i);if(lv_obj_has_flag(o,LV_OBJ_FLAG_HIDDEN)||!lv_obj_check_type(o,&lv_button_class))continue;
        lv_area_t a;lv_obj_get_coords(o,&a);if(x>=a.x1&&x<=a.x2&&y>=a.y1&&y<=a.y2)return o;
    }return nullptr;
}
static bool menu(){auto* b=control_at(maps::menu_art::x+20,maps::menu_art::y+20);if(!b)return false;lv_obj_send_event(b,LV_EVENT_CLICKED,nullptr);pump();return label(lv_screen_active(),"MAPS MENU");}
int main(){
    lv_init();auto* d=lv_display_create(410,502);static std::array<uint16_t,410*32> buf{};
    lv_display_set_color_format(d,LV_COLOR_FORMAT_RGB565);lv_display_set_buffers(d,buf.data(),nullptr,sizeof(buf),LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(d,[](lv_display_t* d,const lv_area_t*,uint8_t*){lv_display_flush_ready(d);});
    sim::initialize_screens(sim::create_clock());power_init();map_screen_show_gps();pump();
    CHECK(map_screen_is_active()&&label(lv_screen_active(),"Search"));
    // A recessed 52 px control remains fully tappable; about 30% of the
    // original disk is clipped, including the lower-right concave edge.
    using namespace maps::menu_art;
    unsigned alpha=0,outer_samples=0;
    for(int py=0;py<size;++py)for(int px=0;px<size;++px){
        alpha+=fill[py*size+px];
        for(int j=0;j<4;++j)for(int i=0;i<4;++i)outer_samples+=outer(px*8+2*i+1,py*8+2*j+1);
    }
    const double visible_fraction=double(alpha)*16/(255.0*outer_samples);
    CHECK(visible_fraction>0.68&&visible_fraction<0.72);
    CHECK(fill[20*size+20]==255&&fill[42*size+42]==0);
    auto* recessed=control_at(x+20,y+20);CHECK(recessed&&control_at(x+42,y+42)==recessed);
    lv_area_t bounds;lv_obj_get_coords(recessed,&bounds);
    CHECK(bounds.x1==x&&bounds.y1==y&&bounds.x2==x+size-1&&bounds.y2==y+size-1);
    CHECK(menu());CHECK(!label(lv_screen_active(),"Saved Routes")&&!label(lv_screen_active(),"Trails")&&!label(lv_screen_active(),"Go to map region"));
    CHECK(click("Layers")&&label(lv_screen_active(),"LAYERS"));
    CHECK(click("Buildings")&&click("Cancel"));
    CHECK(menu()&&click("Layers")&&click("Buildings")&&map_screen_gps_back());pump();
    CHECK(maps::vector_groups()==maps::AllVectorGroups);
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
    CHECK(label(lv_screen_active(),"Zoom slider: ON"));CHECK(map_screen_gps_back());pump();
    CHECK(control_at(378,191));CHECK(menu()&&click("Map Settings")&&click("Zoom slider: ON"));CHECK(map_screen_gps_back());pump();CHECK(!control_at(378,191));
    CHECK(menu()&&click("Route")&&label(lv_screen_active(),"Routing Settings"));
    CHECK(label(lv_screen_active(),"Saved Routes")&&label(lv_screen_active(),"Trails"));
    CHECK(click("Trails")&&label(lv_screen_active(),"TRAILS"));
    CHECK(map_screen_gps_back());pump();CHECK(menu()&&click("Route"));
    CHECK(click("Routing Settings")&&label(lv_screen_active(),"ROUTING SETTINGS"));
    CHECK(map_screen_gps_back());pump();CHECK(label(lv_screen_active(),"ROUTE"));
    CHECK(map_screen_gps_back());pump();CHECK(menu()&&click("Destination")&&click("Pick on map"));
    CHECK(label(lv_screen_active(),"Tap destination • Back cancels"));CHECK(map_screen_gps_back());pump();CHECK(menu());
    CHECK(click("Destination")&&click("Pin map center"));CHECK(!label(lv_screen_active(),"Search"));
    CHECK(control_at(262,125)&&control_at(148,125));
    CHECK(click("Route")&&label(lv_screen_active(),"Calculate from GPS"));
    CHECK(label(lv_screen_active(),"Offline routes need a road graph (.rg2) in /maps/index/routing. PMTiles display the map."));
    CHECK(map_screen_gps_back());pump();
    CHECK(click("Cancel")&&map_screen_is_active()&&label(lv_screen_active(),"Search"));
    CHECK(!control_at(262,125)&&!control_at(148,125));
    CHECK(menu()&&click("Destination")&&click("Pin map center"));
    CHECK(menu()&&click("Destination")&&click("Clear destination"));CHECK(label(lv_screen_active(),"Search"));
    CHECK(menu()&&click("Search"));CHECK(!map_screen_is_active());CHECK(map_screen_gps_back());pump();
    lv_obj_t* source_filter=nullptr;
    auto* search_screen=lv_screen_active();
    for(unsigned i=0;i<lv_obj_get_child_count(search_screen);++i){
        auto* child=lv_obj_get_child(search_screen,i);
        if(lv_obj_check_type(child,&lv_dropdown_class)){source_filter=child;break;}
    }
    CHECK(source_filter&&lv_dropdown_get_selected(source_filter)==0);
    CHECK(!std::strcmp(lv_dropdown_get_options(source_filter),"All sources\nPersonal\nMap data\nImported\nOnline only"));
    CHECK(map_screen_gps_back());pump();CHECK(map_screen_is_active());
    CHECK(menu()&&click("Map Manager"));
    CHECK(label(lv_screen_active(),"Map Profiles")&&label(lv_screen_active(),"Map Collections"));
    CHECK(label(lv_screen_active(),"Download Map Data")&&label(lv_screen_active(),"Index Manager"));
    CHECK(!label(lv_screen_active(),"Map Provider")&&!label(lv_screen_active(),"Search Provider")&&!label(lv_screen_active(),"Routing Provider"));
    CHECK(click("Providers")&&click("Map Provider"));
    CHECK(label(lv_screen_active(),"Edit HTTPS URL")&&!label(lv_screen_active(),"Clear downloaded tile cache"));
    CHECK(click("Advanced map settings")&&label(lv_screen_active(),"Clear downloaded tile cache")&&!label(lv_screen_active(),"Edit HTTPS URL"));
    CHECK(click("Clear downloaded tile cache")&&label(lv_screen_active(),"Confirm clear cache"));
    CHECK(map_screen_gps_back());pump();CHECK(label(lv_screen_active(),"Clear downloaded tile cache"));
    CHECK(map_screen_gps_back());pump();CHECK(label(lv_screen_active(),"Edit HTTPS URL"));
    CHECK(click("Cancel provider edits")&&click("Search Provider")&&label(lv_screen_active(),"Edit search endpoint"));
    CHECK(map_screen_gps_back());pump();CHECK(click("Routing Provider")&&label(lv_screen_active(),"Edit routing endpoint"));
    CHECK(click("Back to Providers")&&click("Back to Map Manager"));
    CHECK(map_screen_gps_back());pump();CHECK(map_screen_is_active());
    sim::show_home();pump();CHECK(!map_screen_is_active());map_screen_show_gps();pump();CHECK(menu());CHECK(map_screen_gps_back());pump();CHECK(map_screen_is_active());
    return 0;
}
