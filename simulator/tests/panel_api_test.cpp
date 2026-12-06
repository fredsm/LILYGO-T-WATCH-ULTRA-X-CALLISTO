#include "../../src/panel_api.h"
#include "../../src/webpanel.h"
#include "../../src/webpanel_screen.h"
#include <WiFi.h>
#include "../../src/radio_control.h"
#include "../../src/pin_lock_screen.h"
#include "../../src/power_manager.h"
#include "../../src/sim/clock.hpp"
#include "../../src/sim/screens.hpp"
#include "../../src/sim/startup.hpp"
#include "../../src/settings_screen.h"
#include <lvgl.h>
#include <array>
#include <cstdio>
#include <cstring>
#define CHECK(e) do{if(!(e)){std::fprintf(stderr,"failure line %d: %s\n",__LINE__,#e);return 1;}}while(0)
static lv_obj_t* find(lv_obj_t* root,const char* text){
    if(lv_obj_check_type(root,&lv_label_class)&&!strcmp(lv_label_get_text(root),text))return root;
    for(unsigned i=0;i<lv_obj_get_child_count(root);++i)if(auto* o=find(lv_obj_get_child(root,i),text))return o;
    return nullptr;
}
int main(){
    lv_init();
    auto* d=lv_display_create(410,502);
    static std::array<uint16_t,410*32> buf{};
    lv_display_set_color_format(d,LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(d,buf.data(),nullptr,sizeof(buf),LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(d,[](lv_display_t* disp,const lv_area_t*,uint8_t*){lv_display_flush_ready(disp);});
    auto* home=sim::create_clock();sim::initialize_screens(home);power_init();
    CHECK(panel_api_dispatch(false,"/api/status","").status==403);
    radio_control_set_mode(RadioKind::Wifi,RadioMode::OnDemand);
    CHECK(!webpanel_start_mode(PanelMode::AccessPoint)); // default PIN is not enough
    pin_settings_show();
    for(const char* key:{"0","7","3","2","0","7","3","2"}){
        auto* label=find(lv_screen_active(),key);CHECK(label);
        lv_obj_send_event(lv_obj_get_parent(label),LV_EVENT_CLICKED,nullptr);
    }
    CHECK(pin_settings_configured());
    pin_settings_back();
    CHECK(!webpanel_start_mode(PanelMode::Lan));
    webpanel_screen_show();
    auto* launch=find(lv_screen_active(),"Start direct AP");CHECK(launch);
    lv_obj_send_event(lv_obj_get_parent(launch),LV_EVENT_CLICKED,nullptr);
    CHECK(!webpanel_is_running());
    CHECK(pin_challenge_back());
    CHECK(webpanel_screen_is_active()&&!webpanel_is_running());
    launch=find(lv_screen_active(),"Start direct AP");CHECK(launch);
    lv_obj_send_event(lv_obj_get_parent(launch),LV_EVENT_CLICKED,nullptr);
    for(const char* key:{"0","7","3","2"}){
        auto* label=find(lv_screen_active(),key);CHECK(label);
        lv_obj_send_event(lv_obj_get_parent(label),LV_EVENT_CLICKED,nullptr);
    }
    CHECK(webpanel_is_running()&&radio_session_active()==RadioSession::Panel);
    for(const char* path:{"/api/status","/api/tools","/api/tasks","/api/memory","/api/diagnostics","/api/network"})
        CHECK(panel_api_dispatch(false,path,"").status==200);
    CHECK(panel_api_dispatch(true,"/api/radio","0=Off").status==409);
    CHECK(panel_api_dispatch(true,"/api/brightness","999").status!=200);
    CHECK(panel_api_dispatch(true,"/api/brightness","100").status==200);
    CHECK(settings_get_brightness()==100);
    CHECK(panel_api_dispatch(true,"/api/exec","reboot").status==404);
    CHECK(panel_api_dispatch(true,"/api/layout",std::string("a\0b",3)).status==400);
    webpanel_stop();
    CHECK(!webpanel_is_running()&&radio_session_active()==RadioSession::None);
    CHECK(panel_api_dispatch(false,"/api/status","").status==403);
    WiFi.mode(WIFI_STA);WiFi.begin("SIM");
    CHECK(webpanel_start_mode(PanelMode::Lan));
    CHECK(webpanel_mode()==PanelMode::Lan&&radio_session_active()==RadioSession::None);
    CHECK(panel_api_dispatch(false,"/api/status","").body.find("\"LAN\"")!=std::string::npos);
    webpanel_stop();CHECK(WiFi.status()==WL_CONNECTED);
    CHECK(webpanel_start_mode(PanelMode::Lan));
    pin_lock_activate();
    CHECK(!webpanel_is_running());
    CHECK(panel_api_dispatch(false,"/api/status","").status==403);
    return 0;
}
