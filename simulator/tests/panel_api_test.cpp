#include "../../src/diagnostic_log.h"
#include "../../src/location_manager.h"
#include "../../src/config_backup.h"
#include "../../src/timezone.h"
#include "../../src/tool_policy.h"
#include "../../src/shortcut_registry.h"
#include "../../src/firmware_version.h"
#include "../../src/panel_api.h"
#include "../../src/panel_data.h"
#include "../../src/panel_session.h"
#include "../../src/panel_pairing.h"
#include "../../src/task_manager.h"
#include "../../src/memory_manager.h"
#include "../../src/quick_controls_screen.h"
#include "../../src/idwallet_screen.h"
#include "../../src/webpanel.h"
#include "../../src/webpanel_screen.h"
#include <WiFi.h>
#include <SD.h>
#include <FFat.h>
#include "../../src/storage_manager.h"
#include "../../src/sd_folders.h"
#include "../../src/vault_manager.h"
#include "../../src/vault_screen.h"
#include "../../src/api_client.h"
#include "../../src/idwallet.h"
#include "../../src/radio_control.h"
#include "../../src/pin_lock_screen.h"
#include "../../src/power_manager.h"
#include "../../src/radio_power.h"
#include "../../src/nfc_reader_manager.h"
#include "../../src/sim/clock.hpp"
#include "../../src/sim/screens.hpp"
#include "../../src/sim/startup.hpp"
#include "../../src/settings_screen.h"
#include <lvgl.h>
#include <array>
#include <vector>
#include <cstdio>
#include <cstring>
#define CHECK(e) do{if(!(e)){std::fprintf(stderr,"failure line %d: %s\n",__LINE__,#e);return 1;}}while(0)
static lv_obj_t* find(lv_obj_t* root,const char* text){
    if(lv_obj_check_type(root,&lv_label_class)&&!strcmp(lv_label_get_text(root),text))return root;
    for(unsigned i=0;i<lv_obj_get_child_count(root);++i)if(auto* o=find(lv_obj_get_child(root,i),text))return o;
    return nullptr;
}
static lv_obj_t* find_contains(lv_obj_t* root,const char* text){
    if(lv_obj_check_type(root,&lv_label_class)&&strstr(lv_label_get_text(root),text))return root;
    for(unsigned i=0;i<lv_obj_get_child_count(root);++i)if(auto* o=find_contains(lv_obj_get_child(root,i),text))return o;
    return nullptr;
}
int main(){
    {
        PanelPairing ticket;
        const std::string a(64,'a'),b(64,'b');
        const uint32_t now=UINT32_MAX-30000;
        ticket.issue(a.data(),now);
        CHECK(!ticket.consume(b.data(),64,now)&&!ticket.consume(a.data(),63,now));
        CHECK(ticket.consume(a.data(),64,now+59999));
        CHECK(!ticket.consume(a.data(),64,now+59999));
        ticket.issue(a.data(),now);
        CHECK(!ticket.consume(a.data(),64,now+60000));
        ticket.issue(a.data(),now);ticket.issue(b.data(),now);
        CHECK(!ticket.consume(a.data(),64,now));
        ticket.revoke();CHECK(!ticket.consume(b.data(),64,now));
    }
    lv_init();
    auto* d=lv_display_create(410,502);
    static std::array<uint16_t,410*32> buf{};
    lv_display_set_color_format(d,LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(d,buf.data(),nullptr,sizeof(buf),LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(d,[](lv_display_t* disp,const lv_area_t*,uint8_t*){lv_display_flush_ready(disp);});
    auto* pointer=lv_indev_create();lv_indev_set_type(pointer,LV_INDEV_TYPE_POINTER);lv_indev_set_display(pointer,d);
    lv_indev_set_read_cb(pointer,[](lv_indev_t*,lv_indev_data_t* data){data->state=LV_INDEV_STATE_RELEASED;});
    auto* home=sim::create_clock();sim::initialize_screens(home);power_init();
    // Legacy settings may still contain the retired animation preference.
    SD.remove("/Settings/settings.txt");
    {auto f=SD.open("/Settings/settings.txt",FILE_WRITE);CHECK(f);f.print("matrix=1\nshow_day=0\nshow_date=1\n");f.close();}
    settings_screen_load();
    uint32_t pref=0;
    CHECK(!settings_panel_get("matrix",pref)&&!settings_panel_set("matrix",1));
    CHECK(settings_panel_get("show_day",pref)&&pref==0);
    CHECK(settings_panel_get("show_date",pref)&&pref==1);
    settings_backup_begin();CHECK(settings_panel_set("show_day",1));
    CHECK(settings_backup_end());
    {auto f=SD.open("/Settings/settings.txt",FILE_READ);CHECK(f);std::string contents;
     while(f.available()){contents+=char(f.read());}
     f.close();CHECK(contents.find("matrix=")==std::string::npos);}
    settings_screen_show();lv_obj_update_layout(lv_screen_active());
    CHECK(!find(lv_screen_active(),"Matrix BG"));
    auto* seconds=find(lv_screen_active(),"Display Seconds");
    auto* day=find(lv_screen_active(),"Show Day");
    CHECK(seconds&&day&&lv_obj_get_y(lv_obj_get_parent(day))-lv_obj_get_y(lv_obj_get_parent(seconds))==48);
    sim::show_home();
    CHECK(panel_api_dispatch(false,"/api/status","").status==403);
    CHECK(panel_api_dispatch(false,"/api/maps/status","").status==403);
    radio_control_set_mode(RadioKind::Wifi,RadioMode::Auto);radio_control_tick();radio_control_tick();
    CHECK(!webpanel_start_mode(PanelMode::AccessPoint)); // default PIN is not enough
    webpanel_screen_show();
    auto* unconfigured=find(lv_screen_active(),"Start direct AP");CHECK(unconfigured);
    lv_obj_send_event(lv_obj_get_parent(unconfigured),LV_EVENT_CLICKED,nullptr);
    CHECK(webpanel_screen_is_active()&&!webpanel_is_running());
    auto* setup=find(lv_screen_active(),"Set watch PIN");CHECK(setup&&!lv_obj_has_flag(lv_obj_get_parent(setup),LV_OBJ_FLAG_HIDDEN));
    lv_obj_send_event(lv_obj_get_parent(setup),LV_EVENT_CLICKED,nullptr);
    CHECK(pin_settings_is_active());
    for(const char* key:{"0","7","3","2","0","7","3","2"}){
        auto* label=find(lv_screen_active(),key);CHECK(label);
        lv_obj_send_event(lv_obj_get_parent(label),LV_EVENT_CLICKED,nullptr);
    }
    CHECK(pin_settings_configured());
    pin_settings_back();
    CHECK(webpanel_screen_is_active());
    CHECK(!webpanel_start_mode(PanelMode::Lan));
    webpanel_screen_show();
    auto* lan_button=find(lv_screen_active(),"Start LAN");CHECK(lan_button);
    lv_obj_send_event(lv_obj_get_parent(lan_button),LV_EVENT_CLICKED,nullptr);
    CHECK(webpanel_screen_is_active()&&!webpanel_is_running()&&!pin_challenge_is_active());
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
    CHECK(webpanel_screen_is_active()&&!webpanel_is_running());
    lv_tick_inc(200);lv_timer_handler();
    CHECK(webpanel_is_running()&&radio_session_active()==RadioSession::Panel);
    CHECK(!radio_power_request(RadioKind::Wifi,RadioPowerAction::Reduce,RadioPowerReason::Idle));
    CHECK(WiFi.getMode()==WIFI_MODE_AP);
    CHECK(webpanel_pair_remaining_ms()>0&&find(lv_screen_active(),"Manual login"));
    CHECK(find_contains(lv_screen_active(),"https://192.168.4.142"));
    CHECK(!panel_screen_content_safe());
    auto* manual=find(lv_screen_active(),"Manual login");
    lv_obj_send_event(lv_obj_get_parent(manual),LV_EVENT_CLICKED,nullptr);
    CHECK(!webpanel_pair_remaining_ms()&&find(lv_screen_active(),"Show login QR"));
    const char* fp=webpanel_fingerprint();CHECK(strlen(fp)==64);
    std::string fingerprint_suffix="SHA256: ..."+std::string(fp+54)+" (tap for full)";
    auto* fp_label=find_contains(lv_screen_active(),fingerprint_suffix.c_str());CHECK(fp_label);
    CHECK(!strstr(lv_label_get_text(fp_label),"SHA256 certificate:"));
    lv_obj_send_event(fp_label,LV_EVENT_CLICKED,nullptr);
    CHECK(strstr(lv_label_get_text(fp_label),"SHA256 certificate:")&&strstr(lv_label_get_text(fp_label),"Tap to shorten"));
    lv_obj_send_event(fp_label,LV_EVENT_CLICKED,nullptr);
    CHECK(strstr(lv_label_get_text(fp_label),fingerprint_suffix.c_str()));
    CHECK(panel_api_dispatch(false,"/api/screen/frame","").status==403);
    CHECK(panel_api_dispatch(true,"/api/screen/start","").status==200);
    CHECK(panel_api_dispatch(false,"/api/screen/frame","").status==403); // setup token never mirrored
    CHECK(panel_api_dispatch(true,"/api/screen/leave-setup","").status==200);
    CHECK(lv_screen_active()==home);
    unsigned frame_id=0;
    const auto before=tw_memory::stats(MemoryOwner::Panel).bytes;
    {
        auto frame=panel_api_dispatch(false,"/api/screen/frame","");
        CHECK(frame.status==200&&frame.frame&&frame.frame->width==410&&frame.frame->height==502);
        CHECK(frame.frame->bytes==frame.frame->stride*502&&frame.frame->stride>=820);
        CHECK(tw_memory::stats(MemoryOwner::Panel).bytes==before+frame.frame->allocated);
        frame_id=frame.frame->id;
        CHECK(panel_api_dispatch(false,"/api/screen/frame","").status==429);
    }
    CHECK(tw_memory::stats(MemoryOwner::Panel).bytes==before);
    CHECK(panel_api_dispatch(true,"/api/screen/input",std::to_string(frame_id)+" t -1 100 -1 100").status==400);
    CHECK(panel_api_dispatch(true,"/api/screen/input",std::to_string(frame_id)+" s 205 1 205 300").status==200);
    for(int i=0;i<22;++i){lv_tick_inc(20);lv_indev_read(pointer);sim::tick();lv_timer_handler();}
    CHECK(quick_controls_screen_is_active());
    CHECK(panel_api_dispatch(true,"/api/screen/input",std::to_string(frame_id)+" h").status==409);
    // A completed remote gesture gets one early refresh without the usual 850 ms delay.
    {
        auto frame=panel_api_dispatch(false,"/api/screen/frame","");
        CHECK(frame.status==200&&frame.frame);frame_id=frame.frame->id;
    }
    CHECK(panel_api_dispatch(true,"/api/screen/input",std::to_string(frame_id)+" h").status==200);
    CHECK(lv_screen_active()==home);
    idwallet_screen_show();CHECK(panel_screen_content_safe());
    sim::show_home();lv_tick_inc(91000);
    CHECK(panel_api_dispatch(false,"/api/screen/frame","").status==403);
    CHECK(panel_api_dispatch(true,"/api/screen/start","").status==200);
    lv_tick_inc(1000);
    // A real local input delays capture; remote navigation above does not.
    panel_screen_physical_input();
    CHECK(panel_api_dispatch(false,"/api/screen/frame/2","").status==429);
    lv_tick_inc(500);
    {auto reduced=panel_api_dispatch(false,"/api/screen/frame/2","");CHECK(reduced.status==200&&reduced.frame&&reduced.frame->width==205&&reduced.frame->height==251&&reduced.frame->bytes==205*251*2);}
    // Stable screen: an unchanged conditional refresh returns no framebuffer.
    auto* still=lv_obj_create(nullptr);lv_scr_load(still);lv_tick_inc(1000);
    CHECK(panel_api_dispatch(false,"/api/screen/frame/4","").status==400);
    std::vector<uint8_t> original;
    {auto frame=panel_api_dispatch(false,"/api/screen/frame/2","");CHECK(frame.status==200&&frame.frame&&!frame.frame->packed);original.assign(frame.frame->pixels,frame.frame->pixels+frame.frame->bytes);}
    lv_tick_inc(1000);
    unsigned unchanged_id=0;
    {auto frame=panel_api_dispatch(false,"/api/screen/frame/2/0/rle","");CHECK(frame.status==200&&frame.frame&&frame.frame->packed);
        auto& f=*frame.frame;CHECK(f.bytes<original.size()&&f.width==205&&f.height==251);
        CHECK(tw_memory::stats(MemoryOwner::Panel).bytes==before+f.allocated);
        std::vector<uint8_t> decoded;decoded.reserve(original.size());
        for(size_t i=0;i<f.bytes;){
            uint8_t tag=f.pixels[i++];size_t n=(tag&127)+1;
            CHECK(decoded.size()+2*n<=original.size());
            if(tag&128){CHECK(i+2<=f.bytes);uint8_t lo=f.pixels[i++],hi=f.pixels[i++];while(n--){decoded.push_back(lo);decoded.push_back(hi);}}
            else{CHECK(i+2*n<=f.bytes);decoded.insert(decoded.end(),f.pixels+i,f.pixels+i+2*n);i+=2*n;}
        }
        CHECK(decoded==original);unchanged_id=f.id;
    }
    lv_tick_inc(1000);
    {auto frame=panel_api_dispatch(false,("/api/screen/frame/2/"+std::to_string(unchanged_id)+"/rle").c_str(),"");CHECK(frame.status==204&&!frame.frame);}
    CHECK(tw_memory::stats(MemoryOwner::Panel).bytes==before);
    lv_obj_set_style_bg_color(still,lv_color_hex(0x772233),LV_PART_MAIN);lv_tick_inc(1000);
    {auto frame=panel_api_dispatch(false,("/api/screen/frame/2/"+std::to_string(unchanged_id)+"/rle").c_str(),"");CHECK(frame.status==200&&frame.frame&&frame.frame->id!=unchanged_id);}
    sim::show_home();lv_obj_delete(still);
    CHECK(panel_api_dispatch(true,"/api/screen/stop","").status==200);
    CHECK(panel_api_dispatch(false,"/api/screen/frame","").status==403);
    CHECK(tw_memory::stats(MemoryOwner::Panel).bytes==before);
    for(const char* path:{"/api/status","/api/tools","/api/tasks","/api/memory","/api/diagnostics","/api/network"})
        CHECK(panel_api_dispatch(false,path,"").status==200);
    CHECK(panel_api_dispatch(false,"/api/logs","").body.find("\"sources\"")!=std::string::npos);
    CHECK(panel_api_dispatch(false,"/api/logs/page/-1","").status==400);
    CHECK(panel_api_dispatch(false,"/api/logs/page/1","").status==200);
    CHECK(panel_api_dispatch(true,"/api/logs/level","1=7").status==400);
    CHECK(panel_api_dispatch(true,"/api/logs/level","1=1=2").status==400);
    auto logKey=std::to_string(unsigned(ToolId::Map))+"=";
    CHECK(panel_api_dispatch(true,"/api/logs/level",logKey+"5").status==200);
    CALLISTO_LOG(ToolId::Map, Debug, Tile, 77);
    CHECK(panel_api_dispatch(false,"/api/logs","").body.find("\"duration_ms\":77")!=std::string::npos);
    CHECK(panel_api_dispatch(true,"/api/logs/level",logKey+"6").status==200);
    CHECK(panel_api_dispatch(false,"/api/time-tools","").status==200);
    CHECK(panel_api_dispatch(true,"/api/alarm","24\n00\n1").status==400);
    CHECK(panel_api_dispatch(true,"/api/alarm","7\n25\n0").status==200);
    CHECK(panel_api_dispatch(true,"/api/timer/start","86400").status==400);
    CHECK(panel_api_dispatch(true,"/api/timer/start","120").status==200);
    CHECK(panel_api_dispatch(true,"/api/timer/start","60").status==409);
    CHECK(panel_api_dispatch(true,"/api/timer/pause","").status==200);
    CHECK(panel_api_dispatch(true,"/api/timer/resume","").status==200);
    CHECK(panel_api_dispatch(true,"/api/timer/reset","").status==200);
    CHECK(panel_api_dispatch(true,"/api/stopwatch/start","").status==200);
    CHECK(panel_api_dispatch(true,"/api/stopwatch/lap","").status==200);
    CHECK(panel_api_dispatch(true,"/api/stopwatch/pause","").status==200);
    CHECK(panel_api_dispatch(true,"/api/stopwatch/reset","").status==200);
    CHECK(panel_api_dispatch(false,"/api/gps/status","").status==200);
    CHECK(panel_api_dispatch(false,"/api/maps/status","").status==200);
    CHECK(panel_api_dispatch(true,"/api/maps/show","91,0").status==400);
    CHECK(panel_api_dispatch(true,"/api/maps/navigate","0,0\n4,1").status==400);
    CHECK(panel_api_dispatch(true,"/api/maps/personal-search","Home").status==403);
    CHECK(panel_api_dispatch(true,"/api/maps/place","1").status==403);
    CHECK(panel_api_dispatch(true,"/api/maps/result","1").status==404);
    CHECK(panel_api_dispatch(true,"/api/maps/cancel","1").status==404);
    CHECK(panel_api_dispatch(true,"/api/gps/hint","0\n0\n1\n10001").status==400);
    CHECK(panel_api_dispatch(true,"/api/gps/hint","180000001\n0\n1\n0").status==400);
    CHECK(panel_api_dispatch(true,"/api/gps/hint","0\n0\n0\n0").status==400);
    CHECK(panel_api_dispatch(true,"/api/gps/manual","2").status==400);
    CHECK(panel_api_dispatch(true,"/api/gps/manual","0").status==200);
    const auto mic=std::to_string(unsigned(ToolId::Mic));
    CHECK(panel_api_dispatch(true,"/api/tool",mic+"=0").status==200);
    CHECK(panel_api_dispatch(false,"/api/tools","").body.find("Mic Rec")!=std::string::npos);
    CHECK(panel_api_dispatch(false,"/api/tools","").body.find("\"reference\":\"Diagnostics\"")!=std::string::npos);
    const auto diagnostics_id=std::to_string(unsigned(ToolId::SystemDiagnostics));
    CHECK(panel_api_dispatch(true,"/api/tools/apply",diagnostics_id+"=1,0").status==403);
    CHECK(tool_policy_configured_enabled("Diagnostics"));
    const auto layout_catalog=panel_api_dispatch(false,"/api/layout/tools","");
    CHECK(layout_catalog.status==200&&layout_catalog.body.find("\"reference\":\"Tools Manager\"")!=std::string::npos);
    for(unsigned i=0;i<TOOL_CATALOG_COUNT;++i){
        const auto* entry=tool_catalog_entry(i);
        CHECK((layout_catalog.body.find(std::string("\"reference\":\"")+entry->reference+"\"")!=std::string::npos)==tool_catalog_listed(i));
    }
    CHECK(panel_api_dispatch(false,"/api/tools","").body.find("\"reference\":\"Tools Manager\"")==std::string::npos);
    const auto recent=panel_api_dispatch(false,"/api/recent-tools","");
    CHECK(recent.status==200&&recent.body.find("\"recent\":[")!=std::string::npos&&recent.body.find("\"frequent\":[")!=std::string::npos);
    CHECK(panel_api_dispatch(true,"/api/tool",mic+"=1").status==200);
    const auto pager=std::to_string(unsigned(ToolId::Pager)),panel_id=std::to_string(unsigned(ToolId::Panel));
    CHECK(panel_api_dispatch(true,"/api/tools/apply",mic+"=1,0\n"+panel_id+"=1,0").status==403);
    CHECK(tool_policy_configured_enabled("Mic Rec"));
    CHECK(panel_api_dispatch(true,"/api/tools/apply",mic+"=1,0\n"+mic+"=1,0").status==400);
    CHECK(panel_api_dispatch(true,"/api/tools/apply",mic+"=0,1\n"+pager+"=1,0").status==409);
    CHECK(tool_policy_configured_enabled("Mic Rec")&&tool_policy_configured_enabled("Pager"));
    CHECK(panel_api_dispatch(true,"/api/tools/apply",mic+"=1,0\n"+pager+"=1,0").status==200);
    CHECK(!tool_policy_configured_enabled("Mic Rec")&&!tool_policy_configured_enabled("Pager"));
    tool_policy_load();CHECK(!tool_policy_configured_enabled("Mic Rec")&&!tool_policy_configured_enabled("Pager"));
    CHECK(panel_api_dispatch(true,"/api/tools/apply",mic+"=0,1\n"+pager+"=0,1").status==200);

    // Transport stops remain available but are deferred until the response drains.
    unsigned panel_task=task_manager_count(),wifi_task=panel_task,idle_task=panel_task;
    for(unsigned i=0;i<task_manager_count();++i){
        if(!strcmp(task_manager_name(i),"Panel"))panel_task=i;
        if(!strcmp(task_manager_name(i),"WiFi (STA)"))wifi_task=i;
        if(!task_manager_running(i)&&!task_manager_disconnects_panel(i))idle_task=i;
    }
    CHECK(panel_task<task_manager_count()&&wifi_task<task_manager_count()&&idle_task<task_manager_count());
    CHECK(panel_api_dispatch(false,"/api/tasks","").body.find("\"disconnects\":true")!=std::string::npos);
    CHECK(panel_api_dispatch(true,"/api/task/stop",std::to_string(idle_task)).status==409);
    auto panel_stop=panel_api_dispatch(true,"/api/task/stop",std::to_string(panel_task));
    CHECK(panel_stop.status==202&&panel_stop.after_reply==PanelAfterReply::StopPanel&&webpanel_is_running());
    if(task_manager_running(wifi_task)){
        auto wifi_stop=panel_api_dispatch(true,"/api/task/stop",std::to_string(wifi_task));
        CHECK(wifi_stop.status==202&&wifi_stop.after_reply==PanelAfterReply::StopWifi&&webpanel_is_running());
    }
    auto stop_all=panel_api_dispatch(true,"/api/task/stop-all","");
    CHECK(stop_all.status==202&&stop_all.after_reply==PanelAfterReply::StopAll&&webpanel_is_running());
    auto radio_off=panel_api_dispatch(true,"/api/task/radio-off","");
    CHECK(radio_off.status==202&&radio_off.after_reply==PanelAfterReply::RadioOff&&webpanel_is_running());
    CHECK(panel_api_dispatch(true,"/api/radio","0=Off").status==409);
    CHECK(panel_api_dispatch(true,"/api/brightness","999").status!=200);
    CHECK(panel_api_dispatch(true,"/api/brightness","100").status==200);
    CHECK(settings_get_brightness()==100);
    CHECK(panel_api_dispatch(false,"/api/status","").body.find("\"matrix\"")==std::string::npos);
    CHECK(panel_api_dispatch(true,"/api/settings","matrix=1").status==409);
    CHECK(panel_api_dispatch(true,"/api/settings","save_cpu=2").status==409);
    CHECK(panel_api_dispatch(true,"/api/settings","save_cpu=1").status==200);
    CHECK(panel_api_dispatch(false,"/api/status","").body.find("\"save_cpu\":1")!=std::string::npos);
    CHECK(panel_api_dispatch(true,"/api/settings","save_cpu=0").status==200);
    CHECK(panel_api_dispatch(true,"/api/settings","save_minutes=0").status==409);
    CHECK(panel_api_dispatch(true,"/api/settings","save_minutes=1").status==200);
    CHECK(panel_api_dispatch(false,"/api/status","").body.find("\"save_minutes\":1,")!=std::string::npos);
    CHECK(panel_api_dispatch(true,"/api/settings","save_minutes=10").status==409);
    CHECK(panel_api_dispatch(true,"/api/settings","save_minutes=5").status==200);
    CHECK(panel_api_dispatch(false,"/api/status","").body.find("\"save_minutes\":5")!=std::string::npos);
    CHECK(panel_api_dispatch(true,"/api/settings","save_minutes=15").status==200);
    CHECK(panel_api_dispatch(false,"/api/diagnostics","").body.find("/api/brightness")!=std::string::npos);
    CHECK(panel_api_dispatch(true,"/api/exec","reboot").status==404);
    CHECK(panel_api_dispatch(true,"/api/layout",std::string("a\0b",3)).status==400);
    CHECK(panel_api_dispatch(false,"/api/layout/status","").status==200);
    CHECK(panel_api_dispatch(false,"/api/layout/default","").body.find("home.power")!=std::string::npos);
    CHECK(panel_api_dispatch(true,"/api/layout/sd/import","../secret.txt").status==400);
    CHECK(panel_api_dispatch(true,"/api/layout/url","file:///secret").status==400);
    CHECK(panel_api_dispatch(true,"/api/layout/download","invalid").status==404);
    auto job=[](const char* route,const std::string& body){
        std::string path="/api/data/";path+=route;
        auto r=panel_api_dispatch(true,path.c_str(),body);
        if(r.status!=202)return r;
        std::string result="/api/data/result/"+r.body;return panel_api_dispatch(false,result.c_str(),"");
    };
    CHECK(job("browse","/\n0").status==200);
    CHECK(job("browse","/Backups\n0").status==200);
    CHECK(job("browse","/Backups\ninvalid").status==400);
    CHECK(job("browse","/Backups\n0\nextra").status==400);
    CHECK(job("browse","/Vault\n0").status==403);
    CHECK(job("browse","/Screenshots\n0").status==403);
    CHECK(panel_screen_content_safe());
    CHECK(job("read","/Panel/../Vault/index\n0").status==403);
    CHECK(job("upload/begin","/Panel/test.bin").status==200);
    CHECK(job("upload/chunk","/Panel/test.bin\n0\n000102ff").status==200);
    CHECK(job("upload/chunk","/Panel/test.bin\n1\n00").status!=200);
    CHECK(job("upload/end","/Panel/test.bin\n4").status==200);
    CHECK(job("read","/Panel/test.bin\n0").body=="000102ff");
    {auto data=job("read/binary","/Panel/test.bin\n0");CHECK(data.status==200&&data.body==std::string("\0\1\2\377",4)&&!strcmp(data.type,"application/octet-stream"));}
    static_assert(panel_read_memory_needed(550,true)==2598);
    static_assert(panel_read_memory_needed(550,false)==3148);
    {auto f=SD.open("/Panel/tiny.bin",FILE_WRITE);CHECK(f);std::string bytes(550,'x');CHECK(f.write(reinterpret_cast<const uint8_t*>(bytes.data()),bytes.size())==bytes.size());f.close();
     auto data=job("read/binary","/Panel/tiny.bin\n0");CHECK(data.status==200&&data.body==bytes);
     auto last=job("read/binary","/Panel/tiny.bin\n550");CHECK(last.status==200&&last.body.empty());
     CHECK(job("read","/Panel/tiny.bin\n550").body.empty());}
    CHECK(job("upload/begin","/Panel/base64.bin").status==200);
    CHECK(job("upload/chunk64","/Panel/base64.bin\n0\nAAEC_w").status==200);
    CHECK(job("upload/end","/Panel/base64.bin\n4").status==200);
    CHECK(job("read","/Panel/base64.bin\n0").body=="000102ff");
    CHECK(job("upload/begin","/Panel/test.bin").status==409);
    // Recoverable upload: validate prefix before admitting a resumed session.
    const std::string recover="/Panel/recover.bin", fingerprint(64,'a');
    CHECK(job("upload/begin",recover+"\nnew\n9\n"+fingerprint).status==200);
    CHECK(job("upload/chunk",recover+"\n0\n31323334").status==200);
    CHECK(job("upload/pause",recover).body=="4");
    CHECK(!SD.exists(recover.c_str()));
    CHECK(job("upload/recovery-status","/").body.find("\"resumable\":true")!=std::string::npos);
    CHECK(SD.rename("/Panel/.upload.tmp","/Panel/staged-test.bin"));
    CHECK(SD.mkdir("/Panel/.upload.tmp"));
    CHECK(job("upload/recovery-status","/").body.find("\"resumable\":false")!=std::string::npos);
    sim_sd_dirs.erase("/Panel/.upload.tmp");
    CHECK(SD.rename("/Panel/staged-test.bin","/Panel/.upload.tmp"));
    CHECK(job("upload/probe",recover+"\n9\n"+fingerprint).body=="4");
    CHECK(job("upload/recover",recover+"\n9\n"+fingerprint+"\n4\n0").status==409);
    CHECK(job("upload/recover",recover+"\n9\n"+fingerprint+"\n4\n2615402659").body=="4");
    CHECK(job("upload/chunk",recover+"\n4\n3536373839").status==200);
    CHECK(job("upload/end",recover+"\n9\n0").status==409);
    CHECK(!SD.exists(recover.c_str()));
    CHECK(job("upload/end",recover+"\n9\n3421780262").status==200);
    CHECK(job("read/binary",recover+"\n0").body=="123456789");
    CHECK(!SD.exists("/Panel/.upload.meta"));
    CHECK(job("upload/history","/").body.find("completed 9 ")!=std::string::npos);
    CHECK(job("upload/begin","/Panel/cancel.bin\nnew\n9\n"+fingerprint).status==200);
    CHECK(job("upload/pause","/Panel/cancel.bin").status==200);
    CHECK(job("upload/discard","/Panel/cancel.bin").status==200);
    CHECK(!SD.exists("/Panel/.upload.tmp")&&!SD.exists("/Panel/.upload.meta"));

    panel_upload_worker_cleanup();
    // Actual HTTPS binary receiver path, including the first frame boundary.
    auto sendFrame=[](const std::string& frame){
        char* payload=nullptr;
        void* buffer=panel_binary_allocate(frame.size(),&payload);
        if(!buffer)return false;
        memcpy(payload,frame.data(),frame.size());
        return panel_binary_submit(buffer).status==200;
    };
    CHECK(job("upload/begin","/Panel/boundary.bin\nnew\n65539\n"+fingerprint).status==200);
    storage_sim_defer(true);
    CHECK(sendFrame("%2FPanel%2Fboundary.bin\n0|3273691647\n"+std::string(65536,'a')));
    CHECK(!sendFrame("%2FPanel%2Fboundary.bin\n0|3951999591\nxyz"));
    CHECK(!sendFrame("%2FPanel%2Fboundary.bin\n65536|3951999591|0\nxyz"));
    CHECK(sendFrame("%2FPanel%2Fboundary.bin\n65536|3951999591\nxyz"));
    CHECK(storage_sim_pump());
    CHECK(panel_binary_status().body.find("\"written\":65536")!=std::string::npos);
    CHECK(storage_sim_pump());
    storage_sim_defer(false);
    CHECK(panel_binary_status().body.find("\"written\":65539")!=std::string::npos);
    CHECK(job("upload/end","/Panel/boundary.bin\n65539\n102897114").status==200);
    CHECK(job("read/binary","/Panel/boundary.bin\n65535").body=="axyz");
    CHECK(job("delete","/Panel/boundary.bin").status==200);
    CHECK(panel_binary_status().body.find("\"frame_bytes\":131072")!=std::string::npos);
    CHECK(job("upload/begin","/Panel/large.bin\nnew\n131072\n"+fingerprint).status==200);
    CHECK(!sendFrame("%2FPanel%2Flarge.bin\n0|0\n"+std::string(131073,'a')));
    CHECK(sendFrame("%2FPanel%2Flarge.bin\n0|3398914352\n"+std::string(131072,'a')));
    CHECK(job("upload/end","/Panel/large.bin\n131072\n3398914352").status==200);
    CHECK(job("delete","/Panel/large.bin").status==200);
    CHECK(job("upload/begin","/Panel/bad-frame.bin").status==200);
    CHECK(sendFrame("%2FPanel%2Fbad-frame.bin\n0|0\nxyz"));
    CHECK(panel_binary_status().body.find("Binary checksum mismatch")!=std::string::npos);
    CHECK(panel_binary_status().body.find("\"written\":0")!=std::string::npos);
    panel_upload_worker_cleanup();
    CHECK(!SD.exists("/Panel/bad-frame.bin"));
    CHECK(job("mkdir","/Empty folder").status==200);
    CHECK(job("delete","/Empty folder").status==200&&!SD.exists("/Empty folder"));
    CHECK(job("mkdir","/WithHidden").status==200);
    auto hidden=SD.open("/WithHidden/.hidden",FILE_WRITE);CHECK(hidden);hidden.close();
    CHECK(job("delete","/WithHidden").body.find("not empty")!=std::string::npos);
    CHECK(SD.exists("/WithHidden/.hidden")&&SD.remove("/WithHidden/.hidden"));
    CHECK(job("delete","/WithHidden").status==200);
    // General SD browser, including root files, arbitrary folders and tree operations.
    CHECK(job("mkdir","/My Docs").status==200);
    CHECK(job("create","/root.txt").status==200);
    CHECK(job("upload/begin","/My Docs/large.bin").status==200);
    CHECK(job("upload/chunk64",std::string("/My Docs/large.bin\n0\n")+std::string(6144,'A')).status==200);
    CHECK(job("upload/chunk64",std::string("/My Docs/large.bin\n4608\n")+std::string(6144,'A')).status==200);
    CHECK(job("upload/end","/My Docs/large.bin\n9216").status==200);
    CHECK(job("read/binary","/My Docs/large.bin\n0").body.size()==8192);
    CHECK(job("read/binary","/My Docs/large.bin\n8192").body.size()==1024);

    CHECK(job("browse","/\n0").body.find("My Docs")!=std::string::npos);
    CHECK(job("move","/root.txt\n/My Docs/test.txt").status==200);
    CHECK(job("upload/begin","/My Docs/test.txt\noverwrite").status==200);
    CHECK(job("upload/chunk64","/My Docs/test.txt\n0\nYWJj").status==200);
    CHECK(job("upload/end","/My Docs/test.txt\n3").status==200);
    CHECK(job("read","/My Docs/test.txt\n0").body=="616263");
    CHECK(job("upload/begin","/My Docs/test.txt\noverwrite").status==200);
    CHECK(job("upload/chunk64","/My Docs/test.txt\n0\nZA").status==200);
    sim_sd_fail_upload_publish=true;
    CHECK(job("upload/end","/My Docs/test.txt\n1").status==409);
    CHECK(job("read","/My Docs/test.txt\n0").body=="616263");
    CHECK(job("upload/abort","/My Docs/test.txt").status==200);
    CHECK(!SD.exists("/Panel/.upload.tmp"));
    CHECK(job("copy","/My Docs\n/Copy").status==200);
    CHECK(job("read","/Copy/test.txt\n0").body=="616263");
    CHECK(job("move","/Copy\n/Renamed").status==200);
    CHECK(job("delete","/Renamed").status==409);
    CHECK(job("delete/tree","/Renamed\nERASE").status==200);
    CHECK(!SD.exists("/Renamed")&&!SD.exists("/Renamed/test.txt"));
    CHECK(job("delete/tree","/My Docs\nERASE").status==200);
    CHECK(job("browse","/VaUlT\n0").status==403);
    CHECK(job("browse","/VAULTB~1\n0").status==403);
    CHECK(job("browse","/IDWallet\n0").status==403);
    CHECK(job("read","/Meshtastic/channels.txt\n0").status==403);
    CHECK(job("move","/Meshtastic\n/Other").status==403);
    CHECK(job("create","/Settings/unsafe.txt").status==403);
    auto approve=[](const char* body){
        if(panel_api_dispatch(true,"/api/data/authorize",body).status!=202||!pin_challenge_is_active())return false;
        for(const char* key:{"0","7","3","2"}){
            auto* label=find(lv_screen_active(),key);if(!label)return false;
            lv_obj_send_event(lv_obj_get_parent(label),LV_EVENT_CLICKED,nullptr);
        }
        return panel_api_dispatch(false,"/api/data/approval","").body=="granted";
    };
    CHECK(job("stat","/Settings/settings.txt").status==403);
    CHECK(panel_api_dispatch(true,"/api/data/authorize","file\n/Vault/index").status==403);
    CHECK(panel_api_dispatch(true,"/api/data/authorize","file\n/Settings/settings.txt").status==202);
    CHECK(pin_challenge_back());
    CHECK(panel_api_dispatch(false,"/api/data/approval","").body=="denied");
    CHECK(job("stat","/Settings/settings.txt").status==403);
    if(!SD.exists("/Settings"))SD.mkdir("/Settings");
    SD.remove("/Settings/settings.txt");{auto f=SD.open("/Settings/settings.txt",FILE_WRITE);CHECK(f);f.print("brightness=100\n");f.close();}
    CHECK(approve("file\n/Settings/settings.txt"));
    CHECK(job("stat","/Settings/settings.txt").status==200);
    CHECK(job("delete","/Settings/settings.txt").status==403);
    CHECK(job("upload/begin","/Settings/settings.txt\noverwrite").status==200);
    CHECK(job("upload/chunk","/Settings/settings.txt\n0\n6272696768746e6573733d3130300a").status==200);
    CHECK(job("upload/end","/Settings/settings.txt\n15").status==200);
    CHECK(job("stat","/Settings/settings.txt").status==403);
    CHECK(panel_api_dispatch(false,"/api/sd/status","").body.find("total")!=std::string::npos);
    // Panel initialization repairs a partial USB-created tree, without replacing map data.
    const char* missing_maps_folders[]={"/maps/index","/maps/index/routing","/maps/index/search","/maps/cache",
                   "/maps/savedplaces","/maps/savedplaces/import","/maps/savedplaces/export","/maps/routes","/maps/inbox",
                   "/maps/mapsdata/Tracks"};
    for(auto path:missing_maps_folders)sim_sd_dirs.erase(path);
    constexpr unsigned missing_maps_count=sizeof(missing_maps_folders)/sizeof(missing_maps_folders[0]);
    unsigned map_folders=0;
    for(auto path:sd_folders::paths)if(sd_folders::is_maps(path))++map_folders;
    CHECK(diaglog::configure(unsigned(ToolId::Sd),diaglog::Level::Info));
    CHECK(panel_api_dispatch(true,"/api/sd/initialize","").status==202);
    auto initStatus=panel_api_dispatch(false,"/api/sd/status","").body;
    const auto maps_repair_summary=std::string("Maps: ")+std::to_string(missing_maps_count)+
        " created, "+std::to_string(map_folders-missing_maps_count)+" existing, 0 failed.";
    CHECK(initStatus.find(maps_repair_summary)!=std::string::npos);
    for(auto path:missing_maps_folders)CHECK(sim_sd_dirs.count(path));
    CHECK(panel_api_dispatch(false,"/api/logs","").body.find("Folder created: /maps/inbox")!=std::string::npos);
    CHECK(panel_api_dispatch(true,"/api/sd/initialize","").status==202);
    const auto maps_existing_summary=std::string("Maps: 0 created, ")+std::to_string(map_folders)+" existing, 0 failed.";
    CHECK(panel_api_dispatch(false,"/api/sd/status","").body.find(maps_existing_summary)!=std::string::npos);
    CHECK(diaglog::configure(unsigned(ToolId::Sd),diaglog::Level::Inherit));
    CHECK(panel_api_dispatch(true,"/api/sd/check","").status==202);
    CHECK(panel_api_dispatch(false,"/api/sd/status","").body.find("verification passed")!=std::string::npos);
    CHECK(panel_api_dispatch(true,"/api/sd/format","").status==400);
    CHECK(panel_api_dispatch(true,"/api/sd/format","ERASE SD CARD").status==202);
    CHECK(pin_challenge_is_active()&&pin_challenge_back());
    CHECK(SD.exists("/Panel/test.bin"));
    CHECK(panel_api_dispatch(true,"/api/sd/usb/mount","").status==202);
    CHECK(pin_challenge_is_active());
    for(const char* key:{"0","7","3","2"}){auto* label=find(lv_screen_active(),key);CHECK(label);lv_obj_send_event(lv_obj_get_parent(label),LV_EVENT_CLICKED,nullptr);}
    CHECK(storage_usb_owned());
    CHECK(job("browse","/\n0").status==503);
    CHECK(panel_api_dispatch(true,"/api/sd/usb/unmount","HOST EJECTED").status==200);
    CHECK(!storage_usb_owned());

    CHECK(job("card/save","\nMembership\nMembership\n1234\n1234\nQR_CODE\nNote\n\nUTF-8\n12345\n0\n1").status==200);
    CHECK(job("card/read","00000001").status==403);
    CHECK(job("card/save","\nNormal Card\nMembership\n1234\n1234\nQR_CODE\nNote\n\nUTF-8\n12345\n0\n0").status==200);
    CHECK(job("card/read","00000002").body.find("Normal Card")!=std::string::npos);
    CHECK(job("card/delete","00000001").status==403);
    CHECK(approve("card\n00000001"));
    CHECK(job("card/read","00000001").body.find("\"sensitive\":true")!=std::string::npos);
    CHECK(job("card/read","00000001").status==403);
    // Ordinary cards and their real barcode screen may be mirrored. The local
    // list has sensitive titles and the PIN-verified private card stays blocked.
    CHECK(panel_api_dispatch(true,"/api/screen/start","").status==200);
    idwallet_screen_show();CHECK(!panel_screen_content_safe());
    auto* ordinary=find(lv_screen_active(),"Normal Card");CHECK(ordinary);
    lv_obj_send_event(lv_obj_get_parent(ordinary),LV_EVENT_CLICKED,nullptr);
    CHECK(panel_screen_content_safe());
    auto* show_code=find(lv_screen_active(),"Show barcode");CHECK(show_code);
    lv_obj_send_event(lv_obj_get_parent(show_code),LV_EVENT_CLICKED,nullptr);
    CHECK(panel_screen_content_safe());
    CHECK(find(lv_screen_active(),"SCAN CARD"));
    lv_tick_inc(1000);
    {auto frame=panel_api_dispatch(false,"/api/screen/frame","");CHECK(frame.status==200&&frame.frame&&frame.frame->width==410&&frame.frame->height==502);}
    // A permission edit from the storage worker invalidates the open view.
    idwallet::Entry normal_ref;normal_ref.id="00000002";idwallet::Card normal_card;
    CHECK(idwallet::read(normal_ref,normal_card,false));
    normal_card.entry.sensitive=true;CHECK(idwallet::save(normal_card,false));
    CHECK(!panel_screen_content_safe());
    CHECK(panel_api_dispatch(false,"/api/screen/frame","").status==403);
    normal_card.entry.sensitive=false;CHECK(idwallet::save(normal_card,true));
    CHECK(idwallet_screen_back());CHECK(idwallet_screen_back());
    CHECK(!panel_screen_content_safe());
    auto* private_card=find(lv_screen_active(),LV_SYMBOL_EYE_CLOSE " Membership");CHECK(private_card);
    lv_obj_send_event(lv_obj_get_parent(private_card),LV_EVENT_CLICKED,nullptr);
    CHECK(!panel_screen_content_safe());
    for(const char* key:{"0","7","3","2"}){
        auto* label=find(lv_screen_active(),key);CHECK(label);
        lv_obj_send_event(lv_obj_get_parent(label),LV_EVENT_CLICKED,nullptr);
    }
    CHECK(idwallet_screen_is_active()&&!panel_screen_content_safe());
    show_code=find(lv_screen_active(),"Show barcode");CHECK(show_code);
    lv_obj_send_event(lv_obj_get_parent(show_code),LV_EVENT_CLICKED,nullptr);
    CHECK(!panel_screen_content_safe());
    CHECK(panel_api_dispatch(false,"/api/screen/frame","").status==403);
    sim::show_home();CHECK(panel_api_dispatch(true,"/api/screen/stop","").status==200);

    auto cards=job("cards","0");CHECK(cards.status==200&&cards.body.find("Sensitive card")!=std::string::npos&&cards.body.find("Membership")==std::string::npos);
    CHECK(job("vault/list","0").status==403);
    CHECK(vault::create("A long simulator passphrase")==vault::Result::Ok);
    CHECK(job("vault/add","3\nCloudflare\nCF-Access-Client-Secret\nmy-secret-value\napi-header-test\nhttps%3A%2F%2Fexample.com").status==200);
    auto vl=job("vault/list","0");CHECK(vl.status==200&&vl.body.find("Cloudflare")!=std::string::npos&&vl.body.find("my-secret-value")==std::string::npos);
    auto id_start=vl.body.find("\"id\":\"");CHECK(id_start!=std::string::npos);id_start+=6;
    auto record_id=vl.body.substr(id_start,vl.body.find('"',id_start)-id_start);CHECK(!record_id.empty());
    CHECK(job("vault/read",record_id).status==403);
    CHECK(approve(("vault\n"+record_id).c_str()));
    auto revealed=job("vault/read",record_id);CHECK(revealed.status==200&&revealed.body.find("my-secret-value")!=std::string::npos);
    CHECK(job("vault/read",record_id).status==403);
    CHECK(job("vault/secret",record_id+"\nnew-secret").status==403);
    CHECK(job("vault/delete",record_id).status==403);
    // No access with a Manage session alone; profile jobs never invoke NFC RF.
    const bool nfc_was_powered=nfc_reader_powered();
    CHECK(job("nfc/groups","0").status==403);
    CHECK(approve("nfc\nprofiles"));
    CHECK(job("nfc/groups","0").status==200);
    CHECK(job("nfc/save","Default\nOwned\ntext\nhello\n0").status==200);
    CHECK(job("nfc/save","Default\nOwned\ntext\nchanged\n0").status==409);
    CHECK(job("nfc/list","Default\n0\nOwned").body.find("Owned")!=std::string::npos);
    CHECK(job("nfc/read","Default\nOwned").body.find("hello")!=std::string::npos);
    // A grant edit invalidates even an already-produced, uncollected result.
    auto pending_nfc=panel_api_dispatch(true,"/api/data/nfc/read","Default\nOwned");
    CHECK(pending_nfc.status==202);
    vault::Grants grants_before;CHECK(vault::get_grants(record_id.c_str(),grants_before)==vault::Result::Ok);
    CHECK(vault::set_grants(record_id.c_str(),grants_before)==vault::Result::Ok);
    CHECK(panel_api_dispatch(false,("/api/data/result/"+pending_nfc.body).c_str(),"").status==404);
    CHECK(job("nfc/groups","0").status==403);
    CHECK(approve("nfc\nprofiles"));
    CHECK(job("nfc/import-bytes","Preview\nndef\nd101045402656e78").body.find("x")!=std::string::npos);
    CHECK(!SD.exists("/nfc/profiles/Default/Preview.nfc"));
    CHECK(job("nfc/import-bytes","Invalid\nndef\nff").status==400);
    CHECK(job("nfc/export","Default\nOwned\nnfc").status==200);
    CHECK(job("nfc/export","Default\nOwned\nndef").status==200);
    CHECK(job("nfc/export","Default\nOwned\nndef").status==409);
    CHECK(job("nfc/import","Owned\nnfc\n1").body.find("hello")!=std::string::npos);
    CHECK(job("read","/nfc/profiles/Default/Owned.nfc").status==403);
    CHECK(job("nfc/delete","Default\nOwned").status==200);
    CHECK(nfc_reader_powered()==nfc_was_powered);
    CHECK(panel_api_dispatch(true,"/api/data/nfc/revoke","").status==200);
    CHECK(job("nfc/groups","0").status==403);
    CHECK(approve("nfc\nprofiles"));
    CHECK(vault::set_locked()==vault::Result::Ok);
    CHECK(job("vault/list","0").status==403);
    CHECK(job("nfc/groups","0").status==403);
    vault_screen_show();
    CHECK(!panel_screen_content_safe());
    auto* records=find(lv_screen_active(),"Records / Search");CHECK(records);
    lv_obj_send_event(lv_obj_get_parent(records),LV_EVENT_CLICKED,nullptr);
    CHECK(vault::state()==vault::State::Locked&&!find(lv_screen_active(),"[API Secret] Cloudflare | api-header-test"));
    lv_obj_t* phrase_input=nullptr;
    for(unsigned i=0;i<lv_obj_get_child_count(lv_screen_active());++i){
        auto* child=lv_obj_get_child(lv_screen_active(),i);
        if(lv_obj_check_type(child,&lv_textarea_class)){phrase_input=child;break;}
    }
    CHECK(phrase_input);
    lv_textarea_set_text(phrase_input,"A long simulator passphrase");
    auto* unlock_button=find(lv_screen_active(),"Unlock");CHECK(unlock_button);
    lv_obj_send_event(lv_obj_get_parent(unlock_button),LV_EVENT_CLICKED,nullptr);
    for(int i=0;i<4;++i){lv_tick_inc(250);sim::tick();lv_timer_handler();}
    CHECK(vault::state()==vault::State::Unlocked&&find(lv_screen_active(),"[API Secret] Cloudflare | api-header-test"));
    CHECK(vault::set_locked()==vault::Result::Ok);
    lv_tick_inc(250);lv_timer_handler();
    CHECK(!find(lv_screen_active(),"[API Secret] Cloudflare | api-header-test")&&find(lv_screen_active(),"Unlock Vault"));
    sim::show_home();
    CHECK(panel_api_dispatch(true,"/api/profile/save","0\nTest\n0\nhttps%3A%2F%2Fexample.com\n\n5\nCF-Access-Client-Secret\napi-header-test\n\n").status==200);
    CHECK(panel_api_dispatch(true,"/api/profile/details","0").body.find("api-header-test")!=std::string::npos);
    const auto api_wait=api_client_next_ms(millis());
    CHECK(api_wait>0 && api_wait<=300000);
    CHECK(api_client_next_ms(millis()+300000u)==0);
    sim_ffat_fail_publish=true;
    CHECK(panel_api_dispatch(true,"/api/profile/save","0\nChanged\n0\nhttps%3A%2F%2Fexample.com\n\n0\n\n\n\n").status!=200);
    CHECK(panel_api_dispatch(true,"/api/profile/details","0").body.find("Test")!=std::string::npos);
    CHECK(panel_api_dispatch(false,"/api/time","").status==200);
    CHECK(panel_api_dispatch(true,"/api/time","3\n0\n99\n0\n0\nntp.local\n").status!=200);
    CHECK(panel_api_dispatch(false,"/api/addons","").status==200);
    CHECK(panel_api_dispatch(true,"/api/profile/run","0").status==409); // AP owns radio
    CHECK(panel_api_dispatch(true,"/api/profile/save","1\nBad\n0\nhttp%3A%2F%2F192.168.4.2\n\n5\nAuthorization\napi-header-test\n\n").status!=200);
    storage_sim_defer(true);
    auto canceled=panel_api_dispatch(true,"/api/data/delete","/Panel/test.bin");CHECK(canceled.status==202);
    CHECK(panel_api_dispatch(false,"/api/data/result/0","").status==404);
    CHECK(panel_api_dispatch(true,"/api/data/cancel",canceled.body).status==200);
    CHECK(storage_sim_pump());storage_sim_defer(false);CHECK(SD.exists("/Panel/test.bin"));
    storage_sim_defer(true);
    CHECK(panel_api_dispatch(true,"/api/data/delete","/Panel/test.bin").status==202);
    webpanel_stop();CHECK(storage_sim_pump());storage_sim_defer(false);
    CHECK(SD.exists("/Panel/test.bin")); // stopped session cancels queued mutation
    CHECK(!webpanel_is_running()&&radio_session_active()==RadioSession::None);
    CHECK(panel_api_dispatch(false,"/api/status","").status==403);
    WiFi.mode(WIFI_STA);WiFi.begin("SIM");
    // LAN enforces full performance even before the idle deadline.
    WiFi.setSleep(true);WiFi.modem_max=true;
    CHECK(webpanel_start_mode(PanelMode::Lan));
    CHECK(!WiFi.modem_sleep && WiFi.connected);
    CHECK(radio_job_begin(RadioJob::TimeSync));
    radio_job_end(RadioJob::TimeSync);
    CHECK(!WiFi.modem_sleep);
    power_note_activity(millis());
    CHECK(!radio_power_request(RadioKind::Wifi,RadioPowerAction::Reduce,RadioPowerReason::Idle));
    CHECK(!WiFi.modem_sleep);
    webpanel_stop();
    CHECK(WiFi.modem_sleep && !WiFi.modem_max && WiFi.connected);
    WiFi.setSleep(true);
    CHECK(webpanel_start_mode(PanelMode::Lan));
    CHECK(webpanel_mode()==PanelMode::Lan&&radio_session_active()==RadioSession::None);
    CHECK(panel_api_dispatch(false,"/api/status","").body.find("\"LAN\"")!=std::string::npos);
    CHECK(panel_api_dispatch(true,"/api/profile/run","0").status==200);
    CHECK(api_client_status().slot==0);
    CHECK(api_client_history_count()>0);
    CHECK(panel_api_dispatch(false,"/api/profiles","").body.find("\"history\"")!=std::string::npos);
    CHECK(panel_api_dispatch(true,"/api/profile/remove","0").status==200);
    CHECK(api_client_next_ms(millis())==UINT32_MAX);
    // Date & Time reports current watch clock, offset, age and GPS progress.
    {
        auto old=timezone_config();
        auto time=panel_api_dispatch(false,"/api/time","");CHECK(time.status==200);
        CHECK(time.body.find("\"clock_local\"")!=std::string::npos&&time.body.find("\"gps_timeout_s\":300")!=std::string::npos);
        CHECK(panel_api_dispatch(true,"/api/time/manual","2026-03-08T02:30:00\n1\n0\n1\n0\n1\npool.ntp.org\n").status==409);
        CHECK(timezone_config().zone==old.zone&&timezone_config().source==old.source);
        CHECK(panel_api_dispatch(true,"/api/time/manual","2026-12-07T10:30:00\n1\n0\n1\n0\n1\npool.ntp.org\n").status==200);
        time=panel_api_dispatch(false,"/api/time","");
        CHECK(time.body.find("\"last_sync_source\":1")!=std::string::npos&&time.body.find("\"utc_offset\":-300")!=std::string::npos);
        CHECK(time.body.find("2026-12-07T10:30:00")!=std::string::npos);
        CHECK(timezone_save(old));
    }
    // Strict same-build checks, corruption rejection, and actual restore with PIN.
    CHECK(panel_api_dispatch(false,"/api/status","").body.find(TWATCH_FW_VERSION)!=std::string::npos);
    auto memory_status=panel_api_dispatch(false,"/api/status","").body;
    CHECK(memory_status.find("\"power_mode\":\"Awake\"")!=std::string::npos);
    CHECK(memory_status.find("\"power_state\"")!=std::string::npos);
    CHECK(memory_status.find("\"save_light\"")==std::string::npos);
    for(const char* key:{"heap_capacity","heap_used","heap_free_blocks","psram_capacity","psram_used","psram_largest","psram_min","ui_stack","ui_stack_capacity","ui_stack_peak_used","ui_stack_peak_percent","ui_stack_sampled","ui_stack_status","memory_sample_ms"})
        CHECK(memory_status.find(std::string("\"")+key+"\":")!=std::string::npos);
    auto frame_status=panel_api_dispatch(false,"/api/diagnostics","").body;
    for(const char* key:{"ui_stack_capacity","ui_stack_peak_used","ui_stack_peak_percent","ui_stack_sampled","ui_stack_status"})
        CHECK(frame_status.find(std::string("\"")+key+"\":")!=std::string::npos);
    for(const char* key:{"saving_entries","light_wakes","motion_cpu_wakes","last_sleep_blocker",
                         "sleep_blocked_periods","last_sleep_error","motion_gpio_edges","motion_armed_edges",
                         "motion_source_changes","motion_backup_moves","motion_verified","motion_test","battery_tests","battery_test_active","battery_test_issue","scheduler_profile","scheduler_saving_passes","scheduler_jobs_run",
                         "scheduler_jobs_skipped","scheduler_idle_waits","scheduler_signals",
                         "scheduler_last_request_ms","scheduler_max_request_ms"})
        CHECK(frame_status.find(std::string("\"")+key+"\":")!=std::string::npos);
    for(const char* key:{"scroll_frames","scroll_gap_ms","scroll_max_gap_ms","scroll_slow_gaps","prior_blockers","power_mode","saving_seconds","power_owners","cpu_mhz","cpu_preference","cpu_temporary","cpu_restore_pending","cpu_smart_entries","cpu_smart_restores","cpu_smart_boosts","cpu_smart_failures","gps_power_state","gps_stationary_ms","gps_suspensions","gps_restores","motion_profile","motion_glance","motion_glances","motion_arms","motion_arm_failures","motion_events","motion_sleep_events","nfc_power_state","nfc_consumer","ble_power_state","ble_link_requested","ble_link_applied","ble_link_interval_us","ble_link_latency","ble_link_requests","ble_link_accepted","ble_link_failures","ble_link_timeouts","ble_link_retry_ms","ble_link_pending","ble_consumer","ble_operation","ble_idle_entries","ble_slow_advertising_entries","ble_restores","ble_failures","ble_cooldown_ms","wifi_power_state","wifi_requested","wifi_driver","wifi_last_error","wifi_retry_seconds","wifi_last_wake","wifi_modem_policy_seconds","wifi_normal_seconds","wifi_performance_seconds","wifi_listen_beacons","wifi_cooldown_ms","wifi_fallbacks","wifi_fallback_seconds","wifi_idle_reconnects","last_wake","next_wake","light_seconds"})
        CHECK(frame_status.find(std::string("\"")+key+"\":")!=std::string::npos);
    CHECK(panel_api_dispatch(true,"/api/brightness","100").status==200);
    auto created=panel_api_dispatch(true,"/api/backup/create","");CHECK(created.status==200);
    std::vector<std::string> backups;CHECK(config_backup_list(backups)&&backups.size()==1);
    auto backup=backups[0];std::string why;
    auto listed=job("browse","/Backups\n0");
    CHECK(listed.status==200&&listed.body.find(backup)!=std::string::npos);
    CHECK(panel_api_dispatch(true,"/api/data/browse",std::string(8193,'x')).status==400);
    CHECK(config_backup_inspect(backup.c_str(),why));
    auto source=*sim_sd_files["/Backups/"+backup];
    auto incompatible=source;incompatible.replace(incompatible.find(TWATCH_FW_VERSION),strlen(TWATCH_FW_VERSION),"9.9.9");
    sim_sd_files["/Backups/wrong-version.twb"]=std::make_shared<std::string>(incompatible);
    CHECK(panel_api_dispatch(true,"/api/backup/restore","wrong-version.twb").status==409);
    incompatible=source;auto version_end=incompatible.find('\n',incompatible.find('\n')+1);
    auto edition_end=incompatible.find('\n',version_end+1);auto build_end=incompatible.find('\n',edition_end+1);
    incompatible.replace(edition_end+1,build_end-edition_end-1,"another-build");
    sim_sd_files["/Backups/wrong-build.twb"]=std::make_shared<std::string>(incompatible);
    CHECK(!config_backup_inspect("wrong-build.twb",why)&&why=="Firmware build mismatch");
    incompatible=source;incompatible.replace(version_end+1,edition_end-version_end-1,"other");
    sim_sd_files["/Backups/wrong-edition.twb"]=std::make_shared<std::string>(incompatible);
    CHECK(!config_backup_inspect("wrong-edition.twb",why)&&why=="Firmware edition mismatch");
    incompatible=source;incompatible.back()^=1;
    sim_sd_files["/Backups/corrupt.twb"]=std::make_shared<std::string>(incompatible);
    CHECK(!config_backup_inspect("corrupt.twb",why));
    CHECK(!config_backup_inspect("../bad.twb",why));
    CHECK(panel_api_dispatch(true,"/api/brightness","140").status==200);
    CHECK(panel_api_dispatch(true,"/api/backup/restore",backup).status==202);
    CHECK(pin_challenge_is_active());
    for(const char* key:{"0","7","3","2"}){
        auto* label=find(lv_screen_active(),key);CHECK(label);lv_obj_send_event(lv_obj_get_parent(label),LV_EVENT_CLICKED,nullptr);
    }
    CHECK(!webpanel_is_running()&&settings_get_brightness()==100);
    CHECK(config_backup_screen_is_active());CHECK(config_backup_list(backups)&&backups.size()==6);
    settings_set_brightness(140);sim_ffat_fail_publish=true;
    CHECK(!config_backup_restore(backup.c_str(),why));CHECK(settings_get_brightness()==140&&why.find("previous configuration reapplied")!=std::string::npos);
    sim::show_home();CHECK(WiFi.status()==WL_CONNECTED);
    CHECK(webpanel_start_mode(PanelMode::Lan,PanelAccess::ViewOnly));
    PanelPairUrl pair_url{};
    CHECK(webpanel_pair_issue(pair_url));
    CHECK(std::string(pair_url).find("https://192.0.2.10/#pair=")==0);
    CHECK(std::strlen(pair_url)==std::strlen(webpanel_address())+7+64);
    CHECK(panel_api_dispatch(true,"/api/session/extend","1").status==400);
    CHECK(panel_api_dispatch(true,"/api/session/extend","").status==200);
    CHECK(webpanel_session_remaining_ms()>3599000&&webpanel_access()==PanelAccess::ViewOnly);
    lv_tick_inc(300001);webpanel_tick();
    CHECK(webpanel_is_paused()&&webpanel_is_running());
    CHECK(!webpanel_pair_remaining_ms()&&!webpanel_pair_issue(pair_url));
    CHECK(panel_api_dispatch(false,"/api/status","").status==423);
    const auto paused_left=webpanel_session_remaining_ms();
    CHECK(webpanel_extend_session(true)&&webpanel_is_paused());
    CHECK(webpanel_resume()&&!webpanel_is_paused());
    CHECK(webpanel_session_remaining_ms()==paused_left+1800000&&webpanel_access()==PanelAccess::ViewOnly);
    CHECK(panel_api_dispatch(false,"/api/logs","").status==200);
    CHECK(panel_api_dispatch(true,"/api/logs/level","0=0").status==403);
    CHECK(panel_api_dispatch(false,"/api/status","").body.find("\"view_only\":true")!=std::string::npos);
    CHECK(panel_api_dispatch(true,"/api/brightness","99").status==403);
    CHECK(job("nfc/groups","0").status==403);
    CHECK(panel_api_dispatch(true,"/api/gps/hint","90000000\n180000000\n20\n0").status==403);
    CHECK(panel_api_dispatch(true,"/api/gps/manual","1").status==403);
    CHECK(panel_api_dispatch(true,"/api/task/radio-off","").status==403);
    CHECK(panel_api_dispatch(true,"/api/task/stop-all","").status==403);
    CHECK(panel_api_dispatch(true,"/api/timer/start","60").status==403);
    CHECK(panel_api_dispatch(true,"/api/backup/create","").status==403);
    CHECK(panel_api_dispatch(true,"/api/data/browse","/\n0").status==403);
    CHECK(panel_api_dispatch(true,"/api/tools/apply",mic+"=1,0").status==403);
    CHECK(panel_api_dispatch(true,"/api/screen/input","1 h").status==403);
    CHECK(panel_api_dispatch(true,"/api/sd/initialize","").status==403);
    CHECK(panel_api_dispatch(true,"/api/sd/format","ERASE SD CARD").status==403);
    webpanel_stop();CHECK(webpanel_start_mode(PanelMode::Lan));
    // Format only the simulated card, and only after physical PIN approval.
    CHECK(panel_api_dispatch(true,"/api/sd/format","ERASE SD CARD").status==202);
    CHECK(SD.exists("/Panel/test.bin"));
    for(const char* key:{"0","7","3","2"}){auto* label=find(lv_screen_active(),key);CHECK(label);lv_obj_send_event(lv_obj_get_parent(label),LV_EVENT_CLICKED,nullptr);}
    CHECK(panel_api_dispatch(false,"/api/sd/status","").body.find("FAT32 formatted")!=std::string::npos);
    CHECK(!SD.exists("/Panel/test.bin")&&SD.exists("/Panel")&&SD.exists("/Backups"));
    // The on-watch stop controls must not act until Confirm is tapped.
    task_manager_show();CHECK(task_manager_is_active());
    auto click_label=[](const char* text){
        auto* l=find(lv_screen_active(),text);
        if(!l)return false;
        lv_obj_send_event(lv_obj_get_parent(l),LV_EVENT_CLICKED,nullptr);return true;
    };
    CHECK(click_label("STOP ALL")&&find(lv_screen_active(),"Confirm")&&webpanel_is_running());
    CHECK(task_manager_cancel_confirmation()&&webpanel_is_running());
    lv_timer_handler();
    CHECK(click_label("RADIO OFF")&&find(lv_screen_active(),"Confirm")&&webpanel_is_running());
    CHECK(click_label("Cancel")&&webpanel_is_running());
    lv_timer_handler();
    CHECK(click_label("Panel")&&find(lv_screen_active(),"Confirm")&&webpanel_is_running());
    CHECK(click_label("Confirm")&&!webpanel_is_running());
    lv_timer_handler();
    sim::show_home();CHECK(webpanel_start_mode(PanelMode::Lan));
    panel_upload_worker_cleanup();
    CHECK(panel_api_dispatch(true,"/api/gps/hint","91000000\n178000000\n20\n0").status==200);
    auto shared=location::for_map({},0,true);
    CHECK(shared.source==location::Source::Panel && shared.lat==1 && shared.lon==-2);
    CHECK(!location::for_map({},0,false).phone());
    CHECK(panel_api_dispatch(true,"/api/gps/hint","clear").status==200);
    CHECK(!location::for_map({},0,true).phone());
    CHECK(!location::from_ble(0,{1,-2,20,0}));
    CHECK(location::from_panel({1,-2,100,10000}));
    lv_tick_inc(49999);
    CHECK(location::for_map({},lv_tick_get(),true).phone());
    lv_tick_inc(1);
    CHECK(!location::for_map({},lv_tick_get(),true).phone());
    GpsSnapshot weatherFix{};weatherFix.valid=true;weatherFix.satellites=4;weatherFix.fix_ms=100;
    CHECK(location::weather_reusable(weatherFix,60099)&&!location::weather_reusable(weatherFix,60100));
    weatherFix.speed_valid=true;weatherFix.speed_kmph=31;
    CHECK(!location::weather_reusable(weatherFix,200));
    CHECK(job("upload/begin","/Panel/locked.bin").status==200);
    CHECK(sendFrame("%2FPanel%2Flocked.bin\n0|3951999591\nxyz"));
    CHECK(webpanel_pair_issue(pair_url));
    pin_lock_activate();
    CHECK(!webpanel_pair_remaining_ms()&&!webpanel_pair_issue(pair_url));
    webpanel_tick();
    CHECK(webpanel_is_running()&&pin_lock_active());
    CHECK(panel_api_dispatch(false,"/api/status","").status==200);
    CHECK(panel_api_dispatch(true,"/api/screen/start","").status==403);
    CHECK(panel_api_dispatch(true,"/api/data/cards","").status==403);
    CHECK(panel_api_dispatch(true,"/api/data/authorize","file\n/Settings/settings.txt").status==403);
    CHECK(panel_api_dispatch(true,"/api/sd/format","ERASE SD CARD").status==403);
    // The location freshness test above already advanced this session by 50 seconds.
    const auto remaining_before_extend=webpanel_session_remaining_ms();
    CHECK(remaining_before_extend>0);
    CHECK(panel_api_dispatch(true,"/api/session/extend","").status==200);
    CHECK(webpanel_session_remaining_ms()==remaining_before_extend+30u*60000u);
    // Keep one frame in flight beyond the idle limit, then drain it.
    storage_sim_defer(true);
    CHECK(sendFrame("%2FPanel%2Flocked.bin\n3|3951999591\nxyz"));
    for(int i=0;i<6;++i){lv_tick_inc(60000);webpanel_tick();CHECK(webpanel_is_running());}
    CHECK(storage_sim_pump());storage_sim_defer(false);
    CHECK(job("upload/end","/Panel/locked.bin\n6").status==200);
    CHECK(job("read/binary","/Panel/locked.bin\n0").body=="xyzxyz");
    lv_tick_inc(300001);webpanel_tick();
    CHECK(webpanel_is_running()&&webpanel_is_paused()&&!webpanel_resume());
    CHECK(panel_api_dispatch(true,"/api/session/extend","").status==423);
    CHECK(panel_api_dispatch(false,"/api/status","").status==423);
    CHECK(panel_api_dispatch(false,"/api/session/check","").status==200&&webpanel_is_paused());
    lv_tick_inc(webpanel_session_remaining_ms()+1);webpanel_tick();
    CHECK(!webpanel_is_running());
    CHECK(panel_api_dispatch(true,"/api/session/extend","").status==403);

    PanelSessionClock clock;
    const uint32_t start=UINT32_MAX-2000u;
    clock.start(start,60,15);
    CHECK(clock.activity(start+10000u));
    CHECK(clock.idle(start+9999u)==900000u); // UI sampled before HTTPS update
    CHECK(clock.extend(start+10000u)&&clock.remaining(start+10000u)==5390000u);
    CHECK(!clock.extend(start+910000u));
    CHECK(clock.resume(start+910000u)&&clock.idle(start+910000u)==900000u);
    CHECK(!clock.resume(start+5400000u));
    clock.start(0,30,5);
    for(uint32_t t=240000;t<1800000;t+=240000)CHECK(clock.activity(t));
    CHECK(!clock.activity(1800000)&&!clock.extend(1800000));
    return 0;
}
