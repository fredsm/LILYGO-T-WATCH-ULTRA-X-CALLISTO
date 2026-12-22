#include "../../src/network_access.h"
#include "../../src/sim/pointer.hpp"
#include "../../src/map_screen.h"
#include "../../src/map_scope.h"
#include "../../src/map_tile_loader.h"
#include "../../src/gps_manager.h"
#include "../../src/gps_screen.h"
#include "../../src/gps_navigation_screen.h"
#include "../../src/track_logger.h"
#include "../../src/track_file.h"
#include "../../src/storage_manager.h"
#include "../../src/watch_display_geometry.h"
#include "esp_heap_caps.h"
#include "../../src/memory_manager.h"
#include "../../src/task_manager.h"
#include "../../src/map_gpx.h"
#include "../../src/adsb.h"
#include "../../src/meshtastic.h"
#include "../../src/mesh_privacy.h"
#include "../../src/configuration_screen.h"
#include "Preferences.h"
#include "../../src/car_screen.h"
#include "../../src/car_finder.h"
#include "../../src/car_screen.h"
#include "../../src/scan_engine.h"
#include "../../src/scan_screen.h"
#include "../../src/scan_radio.h"
#include "../../src/wifi_beacon_manager.h"
#include "../../src/wifi_manager.h"
#include "../../src/wifi_audit_screen.h"
#include "../../src/wifi_arp_screen.h"
#include "../../src/wifi_lan_screen.h"
#include "../../src/wifi_diagnostics_screen.h"
#include "../../src/wardriver_screen.h"
#include "../../src/threat_radar.h"
#include "../../src/threat_radar_screen.h"
#include "../../src/radio_analyze_screen.h"
#include "../../src/subghz_manager.h"
#include "../../src/radio_manager.h"
#include "../../src/radio_control.h"
#include "WiFi.h"
#include "../../src/power_manager.h"
#include "../../src/sim/screens.hpp"
#include "../../src/portscan.h"
#include "../../src/ble_pair_audit.h"
#include "../../src/nfc_screen.h"
#include "../../src/nfc_write_screen.h"
#include "../../src/nfc_reader_manager.h"
#include <LilyGoLib.h>
#include "../../src/nfc_memory_screen.h"
#include "../../src/nfc_saved_screen.h"
#include "../../src/nfc_profiles.h"
#include "../../src/nfc_diagnostics_screen.h"
#include "../../src/gatt_explorer_screen.h"
#include "../../src/voice_screen.h"
#include "../../src/assist_manager.h"
#include "../../src/audio_manager.h"
#include "../../src/badusb_screen.h"
#include "../../src/badusb.h"
#include "../../src/mic_rec.h"
#include "../../src/bluetooth_manager.h"
#include "../../src/bluetooth_screen.h"
#include "../../src/ble_smart_link_gatt.h"
#include "../../src/ble_smart_link_manager.h"
#include "../../src/panel_screen_share.h"
#include "../../src/ble_spoof_screen.h"
#include "../../src/ble_signatures.h"
#include "esp_bt.h"
#include "SD.h"
#include <array>
#include <cstdio>
#include <cstring>
namespace {
std::array<uint16_t,410*32> buffer{};
lv_indev_t* input=nullptr;lv_point_t touch{};bool pressed=false;
void read_touch(lv_indev_t*,lv_indev_data_t* data){data->point=touch;data->state=pressed?LV_INDEV_STATE_PRESSED:LV_INDEV_STATE_RELEASED;}
void sample(int x,int y,bool down){touch={x,y};pressed=down;lv_tick_inc(20);sim::dispatch_pointer(input,down);lv_timer_handler();}

void flush(lv_display_t* d,const lv_area_t*,uint8_t*){lv_display_flush_ready(d);}
void pump(int ms=1000){for(int i=0;i<ms;i+=20){lv_tick_inc(20);sim::tick();lv_timer_handler();}}
lv_obj_t* label(lv_obj_t* root,const char* text,bool exact=false){
 if(lv_obj_check_type(root,&lv_label_class)&&(exact?std::strcmp(lv_label_get_text(root),text)==0:std::strstr(lv_label_get_text(root),text)!=nullptr))return root;
 for(unsigned i=0;i<lv_obj_get_child_count(root);++i)if(auto* found=label(lv_obj_get_child(root,i),text,exact))return found;return nullptr;
}
// Follow LVGL's foreground-first stacking order for interactions. A hidden
// floating map control or a control behind a modal must not receive the click.
lv_obj_t* action_label(lv_obj_t* root,const char* text,bool exact){
 if(lv_obj_has_flag(root,LV_OBJ_FLAG_HIDDEN))return nullptr;
 for(unsigned i=lv_obj_get_child_count(root);i>0;--i)if(auto* found=action_label(lv_obj_get_child(root,i-1),text,exact))return found;
 if(lv_obj_check_type(root,&lv_label_class)&&(exact?std::strcmp(lv_label_get_text(root),text)==0:std::strstr(lv_label_get_text(root),text)!=nullptr))return root;
 return nullptr;
}
bool click(const char* text){auto* l=action_label(lv_screen_active(),text,true);if(!l)l=action_label(lv_screen_active(),text,false);if(!l){std::fprintf(stderr,"Missing label: %s\n",text);return false;}lv_obj_send_event(lv_obj_get_parent(l),LV_EVENT_CLICKED,nullptr);return true;}
bool open(const char* name){std::size_t n;auto* entries=sim::screens(n);sim::show_home();for(size_t i=0;i<n;++i)if(!std::strcmp(name,entries[i].name)){entries[i].show();pump();return true;}return false;}
#define CHECK(x) do{if(!(x)){std::fprintf(stderr,"Check failed at %d: %s\n",__LINE__,#x);return 1;}}while(0)
}
int main(){
 lv_init();auto* d=lv_display_create(410,502);lv_display_set_color_format(d,LV_COLOR_FORMAT_RGB565);
 lv_display_set_buffers(d,buffer.data(),nullptr,sizeof(buffer),LV_DISPLAY_RENDER_MODE_PARTIAL);lv_display_set_flush_cb(d,flush);
 // A non-scanning GATT/advertising holder keeps the controller alive after
 // the last scanner leaves; registering the same consumer is idempotent.
 auto scan=[](const BleAdvertisement*){};
 CHECK(ble_stack_acquire());CHECK(ble_scan_add(scan));CHECK(ble_scan_add(scan));
 CHECK(ble_scan_consumer_count()==1);ble_scan_remove(scan);
 CHECK(!ble_scan_active());CHECK(esp_bt_controller_get_status()==ESP_BT_CONTROLLER_STATUS_ENABLED);
 ble_stack_release();CHECK(esp_bt_controller_get_status()==ESP_BT_CONTROLLER_STATUS_IDLE);
 // Manual ON holds only controller power, not a dummy scan.
 CHECK(bluetooth_manager_set_powered(true)&&bluetooth_manager_manual_powered()&&bluetooth_manager_powered());
 CHECK(!ble_scan_active()&&ble_scan_consumer_count()==0);
 CHECK(bluetooth_manager_set_powered(true)&&ble_scan_add(scan));
 CHECK(!bluetooth_manager_set_powered(false)&&!bluetooth_manager_manual_powered()&&bluetooth_manager_powered());
 ble_scan_remove(scan);CHECK(!bluetooth_manager_powered());
 CHECK(bluetooth_manager_set_powered(true)&&bluetooth_manager_set_powered(false)&&!bluetooth_manager_powered());

 input=lv_indev_create();lv_indev_set_type(input,LV_INDEV_TYPE_POINTER);lv_indev_set_read_cb(input,read_touch);
 lv_indev_set_scroll_limit(input,35);lv_indev_set_mode(input,LV_INDEV_MODE_EVENT);
 // Legacy SD settings must never opt in to sharing on upgrade.
 SD.mkdir("/Meshtastic");
 {auto f=SD.open("/Meshtastic/config.txt",FILE_WRITE);f.print("long_name=Legacy Mesh\nlocation_share=1\ntelemetry=1\nannounce=1\n");f.close();}
 sim::initialize_screens(lv_screen_active());
 // GPS leases are independent. Opening/closing tools cannot disable manual GPS.
 CHECK(!meshtastic_position_sharing_enabled()&&!meshtastic_telemetry_enabled()&&!meshtastic_announce_enabled());
 CHECK(!std::strcmp(meshtastic_get_long_name(),"Legacy Mesh"));
 configuration_screen_show();
 auto control=[](const char* name,const lv_obj_class_t* type)->lv_obj_t*{
    auto* l=label(lv_screen_active(),name,true);if(!l)return nullptr;
    auto* row=lv_obj_get_parent(l);
    for(unsigned i=0;i<lv_obj_get_child_count(row);++i){auto* o=lv_obj_get_child(row,i);if(lv_obj_check_type(o,type))return o;}
    return nullptr;
 };
 auto* identity=control("Announce Identity",&lv_switch_class);
 auto* telemetry=control("Share device telemetry",&lv_switch_class);
 auto* position=control("Share GPS Location",&lv_switch_class);
 auto* cadence=control("Telemetry Interval",&lv_dropdown_class);
 auto* gps_cadence=control("Broadcast Interval",&lv_dropdown_class);
 CHECK(identity&&telemetry&&position&&cadence&&gps_cadence);
 // The two name captions must use the same inset as their input fields.
 auto* cfg=lv_screen_active();
 lv_obj_update_layout(cfg);
 CHECK(lv_obj_get_scroll_dir(cfg)==LV_DIR_VER);
 for(const char* name:{"Long Name","Short Name"}){
    auto* caption=label(cfg,name,true);CHECK(caption);
    lv_area_t box;lv_obj_get_coords(caption,&box);
    CHECK(box.x1>=20&&box.x2<=389);
    auto* field=lv_obj_get_child(cfg,lv_obj_get_index(caption)+1);
    CHECK(lv_obj_check_type(field,&lv_textarea_class));
    lv_area_t input_box;lv_obj_get_coords(field,&input_box);
    CHECK(box.x1==input_box.x1&&box.x2==input_box.x2);
 }
 // Check every switch and interval row, including the off-screen scroll content.
 for(const char* name:{"Share GPS Location","Broadcast Interval","Rebroadcast Packets",
                       "Vibrate on DM","Vibrate on Broadcast","Announce Identity",
                       "Announce Interval","Share device telemetry","Telemetry Interval"}){
    auto* caption=label(cfg,name,true);CHECK(caption);
    auto* widget=control(name,&lv_switch_class);
    if(!widget)widget=control(name,&lv_dropdown_class);CHECK(widget);
    lv_area_t a,b;lv_obj_get_coords(caption,&a);lv_obj_get_coords(widget,&b);
    CHECK(a.x1>=20&&b.x2<=389&&b.x1-a.x2>=8);
 }
 CHECK(lv_obj_get_scroll_bottom(cfg)>0);

 lv_obj_add_state(telemetry,LV_STATE_CHECKED);lv_obj_send_event(telemetry,LV_EVENT_VALUE_CHANGED,nullptr);
 lv_dropdown_set_selected(cadence,0);lv_obj_send_event(cadence,LV_EVENT_VALUE_CHANGED,nullptr);
 CHECK(meshtastic_telemetry_enabled()&&meshtastic_telemetry_interval_ms()==60000);
 CHECK(!meshtastic_announce_enabled()&&meshtastic_announce_interval_ms()==600000&&!meshtastic_position_sharing_enabled());
 auto privacy=mesh_privacy_load();CHECK(privacy.telemetry&&privacy.telemetry_interval==0&&!privacy.identity&&!privacy.position);
 lv_obj_add_state(identity,LV_STATE_CHECKED);lv_obj_send_event(identity,LV_EVENT_VALUE_CHANGED,nullptr);
 privacy=mesh_privacy_load();CHECK(privacy.identity&&privacy.telemetry&&!privacy.position);
 lv_dropdown_set_selected(gps_cadence,0);lv_obj_send_event(gps_cadence,LV_EVENT_VALUE_CHANGED,nullptr);
 lv_obj_add_state(position,LV_STATE_CHECKED);lv_obj_send_event(position,LV_EVENT_VALUE_CHANGED,nullptr);
 CHECK(meshtastic_position_sharing_enabled());CHECK(!mesh_privacy_load().position);
 lv_obj_clear_state(position,LV_STATE_CHECKED);lv_obj_send_event(position,LV_EVENT_VALUE_CHANGED,nullptr);
 lv_obj_clear_state(identity,LV_STATE_CHECKED);lv_obj_send_event(identity,LV_EVENT_VALUE_CHANGED,nullptr);
 lv_obj_clear_state(telemetry,LV_STATE_CHECKED);lv_obj_send_event(telemetry,LV_EVENT_VALUE_CHANGED,nullptr);
 lv_dropdown_set_selected(gps_cadence,2);lv_obj_send_event(gps_cadence,LV_EVENT_VALUE_CHANGED,nullptr);
 {Preferences p;CHECK(p.begin("mesh_privacy",false));uint8_t bad[]={1,1,1,1,99,0,2};CHECK(p.putBytes("sharing_v1",bad,sizeof(bad))==sizeof(bad));p.end();}
 privacy=mesh_privacy_load();CHECK(!privacy.identity&&!privacy.telemetry&&!privacy.position);
 sim::show_home();
 CHECK(gps_manager_acquire(GpsClient::Manual));CHECK(gps_manager_acquire(GpsClient::Car));
 gps_manager_release(GpsClient::Car);CHECK(gps_manager_powered()&&gps_manager_has_owner(GpsClient::Manual));
 gps_manager_release(GpsClient::Manual);CHECK(gps_manager_powered()&&!gps_manager_owners());
 CHECK(gps_manager_cooldown_remaining()>0);CHECK(gps_manager_set_cooldown(0));CHECK(!gps_manager_powered());
 gps_tools_show();CHECK(click("Car Finder"));CHECK(gps_manager_has_owner(GpsClient::Car));
 screenoff();CHECK(!gps_manager_powered());screenon();CHECK(gps_manager_has_owner(GpsClient::Car));
 auto car_control=[](const char* text)->lv_obj_t*{auto* l=action_label(lv_screen_active(),text,false);return l?lv_obj_get_parent(l):nullptr;};
 auto touch_car=[&](const char* text){auto* b=car_control(text);if(!b)return false;lv_obj_update_layout(lv_screen_active());lv_area_t a;lv_obj_get_coords(b,&a);const int x=(a.x1+a.x2)/2,y=(a.y1+a.y2)/2;sample(x,y,true);sample(x,y,false);return true;};
 CHECK(!car_finder_has()&&!car_control("Find Car"));
 auto* save_car=car_control("SAVE CAR LOCATION");CHECK(save_car);lv_obj_update_layout(lv_screen_active());lv_area_t save_area;lv_obj_get_coords(save_car,&save_area);
 CHECK(lv_obj_get_width(save_car)==350&&lv_obj_get_height(save_car)==78&&save_area.y1<300&&watch_display_contains(save_area.x1,save_area.y1)&&watch_display_contains(save_area.x2,save_area.y2));
 CHECK(touch_car("SAVE CAR LOCATION"));pump(1000);
 CHECK(car_finder_has()&&car_control("Find Car")&&car_control("MAP")&&car_control("CLEAR")&&!gps_manager_has_owner(GpsClient::Car)&&!gps_manager_powered()&&!car_screen_guidance_active());
 double parked_lat=0,parked_lon=0;CHECK(car_finder_get(&parked_lat,&parked_lon));
 // Reopen and wake a saved-location view without requesting GPS.
 sim::show_home();gps_tools_show();CHECK(click("Car Finder"));CHECK(car_control("Find Car")&&!gps_manager_has_owner(GpsClient::Car));
 screenoff();pump(1000);screenon();pump(1000);CHECK(!gps_manager_powered()&&!car_screen_guidance_active());
 CHECK(radio_control_set_mode(RadioKind::Gps,RadioMode::Off));pump(200);
 CHECK(touch_car("Find Car"));CHECK(car_control("Find Car")&&!gps_manager_has_owner(GpsClient::Car));
 CHECK(radio_control_set_mode(RadioKind::Gps,RadioMode::Auto));pump(200);
 // Find explicitly claims GPS; waiting and distance guidance keep normal
 // navigation semantics. Back releases only the Car lease.
 CHECK(gps_manager_acquire(GpsClient::Manual));sim::hardware.gps_fix=false;
 CHECK(touch_car("Find Car"));CHECK(!car_control("Find Car")&&gps_manager_has_owner(GpsClient::Car)&&car_screen_guidance_active());
 const auto initial_lat=sim::hardware.gps_lat;sim::hardware.gps_lat+=0.0005;sim::hardware.gps_fix=true;pump(1200);
 CHECK(car_screen_guidance_active()&&power_navigation_active());CHECK(car_screen_back());
 CHECK(car_control("Find Car")&&!gps_manager_has_owner(GpsClient::Car)&&gps_manager_has_owner(GpsClient::Manual)&&!car_screen_guidance_active());
 gps_manager_release(GpsClient::Manual);CHECK(!gps_manager_powered());
 // Updating from a passive view requires an explicit new save, not an
 // automatic overwrite when the radio acquires a fix.
 CHECK(touch_car("Update to current location"));CHECK(car_control("SAVE NEW LOCATION")&&gps_manager_has_owner(GpsClient::Car)&&!car_screen_guidance_active());
 double old_lat=0,old_lon=0;CHECK(car_finder_get(&old_lat,&old_lon)&&old_lat==parked_lat&&old_lon==parked_lon);
 CHECK(car_screen_back()&&car_control("Find Car")&&!gps_manager_has_owner(GpsClient::Car));
 CHECK(touch_car("Update to current location"));pump(1000);CHECK(touch_car("SAVE NEW LOCATION"));pump(1000);
 CHECK(car_finder_get(&old_lat,&old_lon)&&old_lat==sim::hardware.gps_lat&&car_control("Find Car")&&!gps_manager_has_owner(GpsClient::Car));
 // Map remains an explicit navigation action with its independent lease;
 // returning to the car tool presents the passive view again.
 CHECK(touch_car("MAP"));pump(200);CHECK(map_screen_is_active()&&gps_manager_has_owner(GpsClient::Map)&&!gps_manager_has_owner(GpsClient::Car));
 CHECK(map_screen_gps_back()&&car_screen_is_active()&&car_control("Find Car")&&!gps_manager_has_owner(GpsClient::Car)&&!gps_manager_has_owner(GpsClient::Map));
 CHECK(touch_car("CLEAR"));CHECK(!car_finder_has()&&!car_control("Find Car")&&car_control("SAVE CAR LOCATION")&&!gps_manager_has_owner(GpsClient::Car));
 sim::hardware.gps_lat=initial_lat;
 sim::show_home();CHECK(!gps_manager_powered());
 // Unidentified legacy CSV stays untouched; only native groups are loaded.
 const char* legacy_waypoint="Legacy mark,35.1000000,-80.2000000\n";
 {auto f=SD.open("/gps_waypoints.csv",FILE_WRITE);CHECK(f);f.print(legacy_waypoint);f.close();}
 {auto* group=waypoints::allocate();CHECK(group);CHECK(waypoints::read("Default",*group)==vault::Result::Ok&&group->count==0);waypoints::release(group);}
 CHECK(waypoints::add("Default","Existing mark",35.1,-80.2,false)==vault::Result::Ok);
 gps_tools_show();CHECK(click("Waypoints"));CHECK(gps_manager_has_owner(GpsClient::Waypoints));
 auto find_ta=[](auto&& self,lv_obj_t* o)->lv_obj_t*{if(lv_obj_check_type(o,&lv_textarea_class))return o;for(unsigned i=0;i<lv_obj_get_child_count(o);++i)if(auto* v=self(self,lv_obj_get_child(o,i)))return v;return nullptr;};
 auto* waypoint=find_ta(find_ta,lv_screen_active());CHECK(waypoint);lv_textarea_set_text(waypoint,"Parking test");CHECK(click("Save current"));CHECK(SD.exists("/maps/mapsdata/Waypoints/Default.csv")&&SD.exists("/gps_waypoints.csv"));
 {auto f=SD.open("/gps_waypoints.csv",FILE_READ);CHECK(f&&f.size()==strlen(legacy_waypoint));char bytes[64]{};CHECK(f.read(reinterpret_cast<uint8_t*>(bytes),f.size())==strlen(legacy_waypoint)&&!strcmp(bytes,legacy_waypoint));f.close();}
 // Group files are independent; suggestions are non-mutating and counters survive reload/deletion.
 CHECK(waypoints::create("Trail test")==vault::Result::Ok);
 auto* wg=waypoints::allocate();CHECK(wg);char suggested[25];
 {auto f=SD.open("/maps/mapsdata/Waypoints/Bad.csv",FILE_WRITE);CHECK(f);f.print("001,35,-80\n");f.close();}
 CHECK(waypoints::read("Bad",*wg)==vault::Result::Invalid&&wg->count==0);
 {auto f=SD.open("/maps/mapsdata/Waypoints/Bad.csv",FILE_WRITE);CHECK(f);f.print("#CALLISTO,CAR_HISTORY,1,1\n");f.close();}
 CHECK(waypoints::read("Bad",*wg)==vault::Result::Invalid&&wg->count==0);CHECK(SD.remove("/maps/mapsdata/Waypoints/Bad.csv"));
 CHECK(waypoints::read("Trail test",*wg)==vault::Result::Ok);waypoints::suggest(*wg,false,suggested);CHECK(!strcmp(suggested,"001"));
 waypoints::suggest(*wg,false,suggested);CHECK(!strcmp(suggested,"001"));
 CHECK(waypoints::add("Trail test","001",35,-80,false)==vault::Result::Ok);
 CHECK(waypoints::remove("Trail test",0)==vault::Result::Ok);
 CHECK(waypoints::read("Trail test",*wg)==vault::Result::Ok);waypoints::suggest(*wg,false,suggested);CHECK(!strcmp(suggested,"002"));
 waypoints::suggest(*wg,true,suggested);CHECK(!strcmp(suggested,"A"));CHECK(waypoints::add("Trail test","A",35,-80,true)==vault::Result::Ok);
 CHECK(waypoints::read("Trail test",*wg)==vault::Result::Ok&&wg->letters);waypoints::suggest(*wg,true,suggested);CHECK(!strcmp(suggested,"B"));
 CHECK(waypoints::add("Trail test","A",35,-80,true)==vault::Result::Exists);
 for(unsigned i=1;i<gps_waypoint_limit;++i){char item[25];snprintf(item,sizeof(item),"Point %u",i);CHECK(waypoints::add("Trail test",item,35,-80,true)==vault::Result::Ok);}
 CHECK(waypoints::read("Trail test",*wg)==vault::Result::Ok&&wg->count==gps_waypoint_limit);CHECK(waypoints::add("Trail test","Too many",35,-80,true)==vault::Result::Limit);
 CHECK(waypoints::rename_group("Trail test","Renamed trail")==vault::Result::Ok);CHECK(waypoints::read("Renamed trail",*wg)==vault::Result::Ok&&wg->count==gps_waypoint_limit);CHECK(waypoints::delete_group("Renamed trail")==vault::Result::Ok);waypoints::release(wg);

 sim::show_home();CHECK(!gps_manager_powered());
 gps_tools_show();storage_sim_defer(true);CHECK(click("Track Logger"));CHECK(!gps_manager_powered());
 auto track_control=[](const char* title)->lv_obj_t*{auto* l=action_label(lv_screen_active(),title,true);return l?lv_obj_get_parent(l):nullptr;};
 auto touch_track=[&](const char* title){auto* b=track_control(title);if(!b||lv_obj_has_state(b,LV_STATE_DISABLED))return false;lv_obj_update_layout(lv_screen_active());lv_area_t a;lv_obj_get_coords(b,&a);const int x=(a.x1+a.x2)/2,y=(a.y1+a.y2)/2;sample(x,y,true);sample(x,y,false);return true;};
 CHECK(track_control("Checking SD...")&&lv_obj_has_state(track_control("Checking SD..."),LV_STATE_DISABLED)&&!track_logger_running());
 CHECK(!track_control("Pause")&&!track_control("Recover"));
 while(storage_sim_pump()){}storage_sim_defer(false);pump(200);
 CHECK(track_control("START")&&!lv_obj_has_state(track_control("START"),LV_STATE_DISABLED));
 CHECK(track_control("Interval: 5 s")&&!track_control("Pause")&&!track_control("Recover"));
 // All controls must have comfortable target sizes and fit the curved display.
 for(auto title:{"START","Interval: 5 s","Open Maps","History"}){
    auto* b=track_control(title);CHECK(b);lv_obj_update_layout(lv_screen_active());lv_area_t a;lv_obj_get_coords(b,&a);
    CHECK(lv_obj_get_height(b)>=74&&lv_obj_get_width(b)>=172&&watch_display_contains(a.x1,a.y1)&&watch_display_contains(a.x2,a.y2));
 }
 CHECK(touch_track("START"));pump(6000);CHECK(gps_manager_has_owner(GpsClient::Track));CHECK(SD.exists("/maps/mapsdata/Tracks/.recording.trk"));
 CHECK(track_control("STOP")&&track_control("Pause")&&!track_control("Interval: 5 s")&&!track_control("Recover"));
 auto live=track_logger_live_view();CHECK(live.active&&live.points&&live.count>0&&live.points[0].starts_segment);
 const unsigned before_background=live.count;const auto before_revision=live.revision;
 const double original_lat=sim::hardware.gps_lat;
 screenoff();pump(6000);CHECK(gps_manager_has_owner(GpsClient::Track));
 live=track_logger_live_view();CHECK(live.active&&live.count==before_background&&live.revision==before_revision);
 sim::hardware.gps_lat+=0.00005;pump(6000);screenon();
 live=track_logger_live_view();CHECK(live.active&&live.count>before_background&&live.revision!=before_revision);
 sim::show_home();pump(6000);CHECK(gps_manager_has_owner(GpsClient::Track));
 unsigned logger_task=task_manager_count();for(unsigned i=0;i<task_manager_count();++i)if(!std::strcmp(task_manager_name(i),"Track Logger"))logger_task=i;
 CHECK(logger_task<task_manager_count()&&task_manager_running(logger_task));
 gps_tools_show();CHECK(click("Waypoints"));CHECK(gps_manager_has_owner(GpsClient::Track));
 sim::show_home();gps_tools_show();CHECK(click("Track Logger"));CHECK(touch_track("Pause"));pump(1000);
 CHECK(track_control("Resume")&&!track_control("Pause")&&!track_control("Recover"));
 const unsigned paused_count=track_logger_live_view().count;pump(6000);CHECK(track_logger_live_view().count==paused_count);
 CHECK(gps_manager_has_owner(GpsClient::Track));CHECK(touch_track("Resume"));pump(6000);
 live=track_logger_live_view();CHECK(live.count>paused_count&&live.points[paused_count].starts_segment);
 CHECK(touch_track("STOP"));CHECK(!track_logger_live_view().active&&!track_logger_live_view().points&&tw_memory::stats(MemoryOwner::TrackLive).bytes==0);
 CHECK(track_control("Saving...")&&lv_obj_has_state(track_control("Saving..."),LV_STATE_DISABLED)&&!track_control("Pause")&&!track_control("Recover"));
 pump(2000);CHECK(!gps_manager_has_owner(GpsClient::Track));CHECK(track_control("START")&&!track_control("Pause")&&!track_control("Recover"));
 CHECK(!SD.exists("/maps/mapsdata/Tracks/.recording.trk"));
 sim::hardware.gps_lat=original_lat;
 bool native_saved=false;
 for(const auto& entry:sim_sd_files){
    if(entry.first.find("/maps/mapsdata/Tracks/Track-")!=0||!track_format::native_name(entry.first.c_str()))continue;
    auto f=SD.open(entry.first.c_str(),FILE_READ);track_format::Header h;track_format::Block b;
    CHECK(track_format::read_header(f,h)&&h.interval==5&&h.version==track_format::pause_version&&track_format::read_block(f,b,0,h.version)==track_format::Read::Ready);
    native_saved=true;
 }
 CHECK(native_saved);
 // The optional PSRAM layer can fail without disrupting journal recording.
 power_set_save_enabled(true);gps_track_show();sim_heap_mock::fail_psram=true;CHECK(click("START"));sim_heap_mock::fail_psram=false;
 CHECK(track_logger_live_view().active&&!track_logger_live_view().points);screenoff();pump(6000);
 CHECK(gps_manager_has_owner(GpsClient::Track));screenon();gps_track_show();CHECK(click("STOP"));pump(1000);
 CHECK(!gps_manager_powered());power_set_save_enabled(false);
 CHECK(!SD.exists("/maps/mapsdata/Tracks/.recording.trk"));
 // The reminder is global, but is deferred while the screen is blank.
 // Advance fresh simulated receiver fixes rather than jumping the clock
 // across a GPS gap. No rendering loop is needed for every observation.
 gps_track_show();CHECK(click("START"));pump(1000);sim::show_home();screenoff();
 auto still=[&](){for(unsigned i=0;i<901;++i){lv_tick_inc(1000);sim::tick();lv_timer_handler();}};
 still();CHECK(track_logger_stationary_reminder_pending()&&!gps_track_reminder_visible()&&power_screen_off());
 screenon();pump(1000);CHECK(gps_track_reminder_visible()&&track_logger_status().recording);
 screenlock();pump(1000);CHECK(!gps_track_reminder_visible()&&track_logger_stationary_reminder_pending());
 screenunlock();pump(1000);CHECK(gps_track_reminder_visible());
 auto reminder_click=[&](const char* title){auto* item=action_label(lv_layer_top(),title,true);if(!item)return false;lv_obj_update_layout(lv_layer_top());lv_area_t a;lv_obj_get_coords(lv_obj_get_parent(item),&a);const int x=(a.x1+a.x2)/2,y=(a.y1+a.y2)/2;sample(x,y,true);sample(x,y,false);return true;};
 auto* underlying=lv_screen_active();CHECK(reminder_click("Cancel"));pump(1000);
 CHECK(!gps_track_reminder_visible()&&lv_screen_active()==underlying&&track_logger_status().recording&&!track_logger_status().paused);
 sim::hardware.gps_lat+=0.00004;still();CHECK(gps_track_reminder_visible());
 CHECK(reminder_click("Pause"));CHECK(track_logger_status().recording&&track_logger_status().paused&&!gps_track_reminder_visible());
 gps_track_show();pump();CHECK(click("Resume"));sim::show_home();still();CHECK(gps_track_reminder_visible());
 CHECK(reminder_click("Stop"));pump(1000);CHECK(!track_logger_running()&&!gps_track_reminder_visible()&&!gps_manager_has_owner(GpsClient::Track));
 CHECK(!SD.exists("/maps/mapsdata/Tracks/.recording.trk"));sim::hardware.gps_lat=original_lat;
 // A 15-minute reminder left unanswered cannot prevent the hard Stop.
 // While blanked, finalization and the one-time result notice remain local.
 gps_track_show();CHECK(click("START"));pump(1000);sim::show_home();still();
 CHECK(gps_track_reminder_visible()&&track_logger_status().recording);
 screenoff();still();still();still();pump(1000);
 CHECK(!track_logger_running()&&!gps_manager_has_owner(GpsClient::Track)&&!SD.exists("/maps/mapsdata/Tracks/.recording.trk"));
 CHECK(power_screen_off()&&!gps_track_reminder_visible()&&track_logger_auto_stop_notice()==TrackAutoStopNotice::Saved);
 screenon();pump(1000);CHECK(gps_track_reminder_visible()&&label(lv_layer_top(),"Your track has been saved."));
 CHECK(reminder_click("OK"));pump(1000);CHECK(!gps_track_reminder_visible()&&track_logger_auto_stop_notice()==TrackAutoStopNotice::None);
 // Legacy interrupted final sample: preserve complete samples and publish a valid GPX.
 {auto f=SD.open("/maps/mapsdata/Tracks/.recording",FILE_WRITE);CHECK(bool(f));
 f.print("TRK1,0,999\n1,35.0000000,-80.0000000,0,0.00,0\n1,35.0010000,-80.0010000,0,0.00,0\n0,35.");f.close();}
 gps_track_show();pump(200);CHECK(track_control("Recover")&&!track_control("START")&&!track_control("Pause")&&!track_control("Interval: 5 s"));
 CHECK(touch_track("Recover"));pump(2000);CHECK(track_control("START")&&!track_control("Recover"));
 storage_suspend();pump(1100);CHECK(track_control("START")&&lv_obj_has_state(track_control("START"),LV_STATE_DISABLED)&&!track_control("Recover"));
 storage_resume();pump(1100);CHECK(track_control("START")&&!lv_obj_has_state(track_control("START"),LV_STATE_DISABLED));
 // If an external Stop finishes during a physical press on Stop, releasing
 // the finger must not activate the newly displayed Start control.
 CHECK(touch_track("START"));pump(1000);auto* stop_control=track_control("STOP");CHECK(stop_control);
 lv_obj_update_layout(lv_screen_active());lv_area_t stop_area;lv_obj_get_coords(stop_control,&stop_area);
 const int stop_x=(stop_area.x1+stop_area.x2)/2,stop_y=(stop_area.y1+stop_area.y2)/2;
 sample(stop_x,stop_y,true);track_logger_stop();pump(2100);CHECK(track_control("START")&&!track_logger_running());
 sample(stop_x,stop_y,false);pump(200);CHECK(!track_logger_running()&&!gps_manager_has_owner(GpsClient::Track));
 CHECK(!SD.exists("/maps/mapsdata/Tracks/.recording"));
 static maps::RoutePoint recorded[8];static maps::GpxData gpx;gpx.points=recorded;gpx.capacity=8;
 CHECK(maps::load_gpx("/maps/mapsdata/Tracks/Track-undated-999.gpx",gpx)==maps::GpxStatus::Ready&&gpx.count==2&&recorded[1].starts_segment);
 CHECK(!task_manager_running(logger_task));
 CHECK(open("api_tools"));CHECK(click("ADS-B Radar"));CHECK(!adsb_is_running()&&!gps_manager_powered());
 CHECK(click("START"));CHECK(!adsb_is_running());CHECK(network_access_set_enabled(true));
 CHECK(click("START"));CHECK(adsb_is_running()&&gps_manager_has_owner(GpsClient::Adsb));
 sim::show_home();CHECK(!adsb_is_running()&&!gps_manager_powered());CHECK(network_access_set_enabled(false));
 meshtastic_set_active(true);CHECK(!gps_manager_powered());
 meshtastic_set_telemetry(true);CHECK(meshtastic_telemetry_enabled()&&!gps_manager_powered());
 meshtastic_set_position_sharing(true,120000);CHECK(gps_manager_has_owner(GpsClient::Mesh));
 meshtastic_set_announce(false,600000);CHECK(meshtastic_position_sharing_enabled()&&meshtastic_telemetry_enabled());
 gps_screen_power_off();CHECK(!meshtastic_position_sharing_enabled()&&!gps_manager_powered());
 meshtastic_set_active(false);meshtastic_set_telemetry(false);meshtastic_set_announce(true,600000);
 // Offline destination navigation and GPS lifecycle through the floating controls.
 auto visible_label=[](auto&& self,lv_obj_t* o,const char* t,bool exact)->lv_obj_t*{
    if(lv_obj_has_flag(o,LV_OBJ_FLAG_HIDDEN))return nullptr;
    if(lv_obj_check_type(o,&lv_label_class)&&(exact?std::strcmp(lv_label_get_text(o),t)==0:std::strstr(lv_label_get_text(o),t)!=nullptr))return o;
    for(unsigned i=0;i<lv_obj_get_child_count(o);++i)if(auto* found=self(self,lv_obj_get_child(o,i),t,exact))return found;
    return nullptr;
 };
 auto visible=[&](const char* t,bool exact=false){return visible_label(visible_label,lv_screen_active(),t,exact);};
 auto map_menu=[&](){sample(342,446,true);sample(342,446,false);pump(100);return visible("MAPS MENU",true)!=nullptr;};
 auto destination=[&](){return map_menu()&&click("Destination");};
 maps::Scope selected;maps::clear_collections(selected);CHECK(maps::set_collection(selected,"/map",true));CHECK(maps::save_scope(selected));
 map_screen_show_gps();pump();CHECK(gps_manager_has_owner(GpsClient::Map));
 // Long-press actions share standalone GPS tools, without creating guidance.
 auto location_actions=[&](){for(int i=0;i<40;++i)sample(130,235,true);sample(130,235,false);pump(100);return visible("MAP LOCATION",true)!=nullptr;};
 CHECK(location_actions()&&click("Save as car location")&&click("Map center"));
 CHECK(car_finder_has()&&visible("CAR",true)&&!power_navigation_active());
 CHECK(location_actions()&&click("Remove car location"));CHECK(!car_finder_has());
 CHECK(location_actions()&&click("Save as car location")&&click("Current location"));
 {double lat=0,lon=0;auto fix=gps_manager_fix();CHECK(car_finder_get(&lat,&lon)&&lat==fix.lat&&lon==fix.lon);}
 CHECK(location_actions()&&click("Remove car location"));CHECK(!car_finder_has());
 CHECK(location_actions()&&click("Save as car location")&&click("Pick on map"));
 CHECK(visible("Tap car location")&&map_screen_gps_back());CHECK(!car_finder_has());
 CHECK(visible("SAVE CAR LOCATION",true)&&click("Cancel"));CHECK(visible("MAP LOCATION",true));
 CHECK(click(LV_SYMBOL_LEFT " Back")&&!visible("MAP LOCATION",true));
 CHECK(location_actions()&&click("Save as car location")&&click("Pick on map"));
 sample(130,235,true);sample(130,235,false);pump(100);CHECK(car_finder_has()&&!power_navigation_active());
 CHECK(location_actions()&&click("Remove car location"));CHECK(!car_finder_has());
 CHECK(location_actions()&&click("Save waypoint"));
 if(visible("SAVE WAYPOINT TO",true)){CHECK(click("Default")&&click("Keep adding to this group"));}
 auto* map_name=find_ta(find_ta,lv_screen_active());CHECK(map_name);lv_textarea_set_text(map_name,"Map test");
 CHECK(click("Save"));
 {auto* group=waypoints::allocate();CHECK(group);CHECK(waypoints::read("Default",*group)==vault::Result::Ok&&group->count==3);CHECK(!std::strcmp(group->points[0].name,"Existing mark")&&!std::strcmp(group->points[1].name,"Parking test")&&!std::strcmp(group->points[2].name,"Map test"));waypoints::release(group);}
 CHECK(location_actions()&&click("End live waypoints"));CHECK(!*waypoints::active());
 CHECK(location_actions()&&click("Save waypoint")&&click("+ New group")&&click("Auto Name"));
 auto* group_field=find_ta(find_ta,lv_screen_active());CHECK(group_field&&*lv_textarea_get_text(group_field));lv_textarea_set_text(group_field,"Map Group");CHECK(click("Save")&&click("Ask every time"));
 auto* generated_point=find_ta(find_ta,lv_screen_active());CHECK(generated_point&&!strcmp(lv_textarea_get_text(generated_point),"001"));CHECK(click("Naming: 123"));CHECK(!strcmp(lv_textarea_get_text(generated_point),"A"));CHECK(click("Save"));
 CHECK(location_actions()&&click("End live waypoints"));CHECK(!*waypoints::active());
 {auto* group=waypoints::allocate();CHECK(group&&waypoints::read("Map Group",*group)==vault::Result::Ok&&group->count==1&&!strcmp(group->points[0].name,"A"));waypoints::release(group);}

 CHECK(!power_navigation_active()&&!gps_manager_has_owner(GpsClient::Waypoints));
 CHECK(location_actions()&&click("Start live tracker"));pump(6000);
 CHECK(track_logger_status().recording&&gps_manager_has_owner(GpsClient::Track)&&track_logger_live_view().active);
 CHECK(location_actions()&&click("Stop live tracker"));pump(1000);
 CHECK(!track_logger_status().recording&&!gps_manager_has_owner(GpsClient::Track)&&gps_manager_has_owner(GpsClient::Map));
 CHECK(destination());CHECK(click("Pin map center"));CHECK(visible("Direct: near target"));
 CHECK(destination());CHECK(click("Clear destination"));CHECK(destination());CHECK(click("Pick on map"));
 CHECK(visible("Tap destination"));
 // Drag while picking must pan without selecting or leaving GPS map.
 sample(205,290,true);for(int i=1;i<7;i++)sample(205+i*9,290,true);sample(259,290,false);pump(100);
 CHECK(map_screen_is_active());CHECK(visible("Tap destination"));
 sample(255,250,true);sample(255,250,false);pump(100);
 CHECK(!visible("Tap destination"));CHECK(visible("Direct"));
 CHECK(destination());CHECK(click("Clear destination"));CHECK(destination());CHECK(click("Pick on map"));CHECK(map_screen_gps_back());pump(100);CHECK(!visible("Tap destination")&&visible("DESTINATION",true));CHECK(map_screen_gps_back());CHECK(visible("MAPS MENU",true));CHECK(click("Cancel"));
 map_screen_focus(35.001,-80.0);pump();
 CHECK(visible("111 m | 000"));CHECK(visible("North up"));
 sim::hardware.gps_fix=false;pump(1200);CHECK(visible("Waiting for GPS fix"));CHECK(!visible("111 m |"));
 sim::hardware.gps_fix=true;pump(1200);CHECK(visible("111 m |"));
 CHECK(map_menu());CHECK(click("Map Settings"));CHECK(click("Go to map region"));
 // Panning to the map region keeps the active destination and its GPS lease.
 CHECK(power_navigation_active());
 screenoff();CHECK(gps_manager_powered()&&gps_manager_has_owner(GpsClient::Map));
 screenon();CHECK(gps_manager_has_owner(GpsClient::Map));pump(100);
 CHECK(destination());CHECK(click("Clear destination"));CHECK(!power_navigation_active());
 // With guidance cleared and cooldown disabled, ordinary map browsing can release GPS.
 screenoff();CHECK(!gps_manager_powered());screenon();CHECK(gps_manager_has_owner(GpsClient::Map));
 sim::show_home();CHECK(!gps_manager_powered());
 // A sparse map pack skips missing zoom folders, and empty coverage is explicit.
 SD.mkdir("/map/4");maps::invalidate_scope_index();map_screen_show_gps();pump();
 CHECK(map_menu());CHECK(click("Map Settings"));CHECK(click("Zoom slider: OFF"));CHECK(click("Zoom level: OFF"));CHECK(map_screen_gps_back());CHECK(visible("MAPS MENU",true));CHECK(map_screen_gps_back());pump(100);
 // The 1.4 s zoom hint temporarily replaces the persistent badge.
 // Allow the next 1 Hz refresh before checking the exact level.
 sample(378,191,true);sample(378,191,false);pump(100);CHECK(visible("Zoom 4"));pump(2500);CHECK(visible("z4",true));CHECK(visible("No tiles for this view"));
 sample(378,311,true);sample(378,311,false);pump(100);CHECK(visible("Zoom 2"));pump(2500);CHECK(visible("z2",true));sim::show_home();CHECK(!gps_manager_powered());
 // Opening Scanner must not activate either radio. Each explicit scan is
 // stoppable in both phases, on screen unload/idle, and at the time limit.
 CHECK(open("scan"));CHECK(!scan_engine_running());CHECK(!wifi_beacon_active());CHECK(!ble_scan_active());
 auto other=[](const WifiBeacon*){};
 CHECK(wifi_beacon_add(other));CHECK(click("START"));CHECK(!scan_engine_running());CHECK(wifi_beacon_active());CHECK(label(lv_screen_active(),"Radio unavailable / busy"));wifi_beacon_remove(other);
 CHECK(click("START"));CHECK(scan_engine_running()&&wifi_beacon_active()&&!ble_scan_active());
 pump(2800);CHECK(scan_engine_running()&&!wifi_beacon_active()&&ble_scan_active());
 CHECK(click("STOP ("));CHECK(!scan_engine_running()&&!wifi_beacon_active()&&!ble_scan_active());
 CHECK(click("START"));CHECK(scan_engine_running()&&wifi_beacon_active());
 lv_obj_t* elsewhere=lv_obj_create(nullptr);lv_screen_load(elsewhere);pump();
 CHECK(!scan_engine_running()&&!wifi_beacon_active()&&!ble_scan_active());CHECK(!scan_screen_is_active());
 CHECK(open("scan"));CHECK(!scan_engine_running());CHECK(click("START"));screenoff();pump();CHECK(!scan_engine_running());screenon();
 CHECK(click("START"));lv_tick_inc(SCAN_RADIO_SESSION_MS);sim::tick();pump();CHECK(!scan_engine_running()&&!wifi_beacon_active()&&!ble_scan_active());
 CHECK(label(lv_screen_active(),"START",true));lv_obj_delete(elsewhere);
 // WiFi discovery is opt-in and releases its temporary station at every exit.
 WiFi.disconnect();WiFi.mode(WIFI_OFF);WiFi.scan_result=-1;
 CHECK(open("wifi"));CHECK(WiFi.getMode()==WIFI_OFF);
 CHECK(click("SCAN"));CHECK(wifi_discovery_state()==WifiDiscoveryState::Running);
 CHECK(click("STOP SCAN"));pump();CHECK(WiFi.getMode()==WIFI_OFF);
 CHECK(click("SCAN"));sim::show_home();pump();CHECK(WiFi.getMode()==WIFI_OFF);
 CHECK(open("wifi"));CHECK(click("SCAN"));screenoff();pump();CHECK(WiFi.getMode()==WIFI_OFF);screenon();
 WiFi.scan_result=1;CHECK(click("SCAN"));pump();CHECK(wifi_discovery_state()==WifiDiscoveryState::Complete);
 CHECK(WiFi.getMode()==WIFI_OFF);CHECK(label(lv_screen_active(),"SIM"));
 CHECK(open("wifi_lan"));CHECK(WiFi.getMode()==WIFI_OFF&&label(lv_screen_active(),"Connect using WiFi first"));
 CHECK(open("wifi_diagnostics"));CHECK(WiFi.getMode()==WIFI_OFF);
 CHECK(open("wifi"));CHECK(label(lv_screen_active(),"SCAN"));

 // WiFi Audit and its nested pages use passive discovery; no automatic radio.
 CHECK(open("wifi_audit"));CHECK(WiFi.getMode()==WIFI_OFF);
 CHECK(click("Access Points"));CHECK(WiFi.getMode()==WIFI_OFF);
 CHECK(click("SCAN"));pump();CHECK(label(lv_screen_active(),"Scan complete"));CHECK(WiFi.getMode()==WIFI_OFF);
 CHECK(wifi_audit_screen_back());CHECK(open("radio_analyze"));CHECK(!scan_radio_running()&&!subghz_active());
 CHECK(click("START"));CHECK(scan_radio_owned(ScanRadioClient::Analyze));pump(2800);CHECK(ble_scan_active());
 CHECK(click("STOP"));CHECK(!scan_radio_running()&&!ble_scan_active());
 CHECK(click("Start WiFi Channel Activity"));CHECK(radio_job_busy());
 CHECK(radio_analyze_screen_back());CHECK(!radio_job_busy()&&WiFi.getMode()==WIFI_OFF);
 CHECK(click("Start Packet Activity Waterfall"));CHECK(radio_job_busy());
 CHECK(radio_analyze_screen_back());CHECK(!radio_job_busy()&&WiFi.getMode()==WIFI_OFF);
 CHECK(open("wardriver"));CHECK(!gps_manager_has_owner(GpsClient::Survey));
 CHECK(click("Enable GPS"));CHECK(gps_manager_has_owner(GpsClient::Survey));
 CHECK(click("START (60s)"));pump();CHECK(wardriver_is_running());
 sim::show_home();CHECK(!wardriver_is_running());CHECK(!gps_manager_has_owner(GpsClient::Survey));
 CHECK(open("wardriver"));CHECK(click("Enable GPS"));CHECK(click("Duration: 60s"));
 CHECK(click("Screen off: stop"));CHECK(click("START (15 m)"));CHECK(wardriver_is_running());
 CHECK(click("Results / History"));CHECK(threat_radar_screen_is_active()&&wardriver_is_running());
 CHECK(click("Survey"));CHECK(wardriver_screen_is_active()&&wardriver_is_running());
 screenoff();CHECK(wardriver_is_running());screenon();CHECK(wardriver_is_running());
 lv_tick_inc(900000);scan_radio_tick();wardriver_bg_tick();CHECK(!wardriver_is_running()&&!gps_manager_has_owner(GpsClient::Survey));
 CHECK(click("Results / History"));CHECK(click("History"));CHECK(label(lv_screen_active(),"Recent local sessions"));CHECK(label(lv_screen_active(),"Motion_"));
 CHECK(click("Survey"));CHECK(click("Screen off: run"));CHECK(click("Enable GPS"));CHECK(click("START (15 m)"));
 screenoff();CHECK(!wardriver_is_running());screenon();
 // Real engine, deterministic survey points: stationary sightings and the
 // same MAC on different radios cannot create one combined trajectory.
 const uint8_t moving[]={2,0,0,0,0,1}, idle[]={2,0,0,0,0,2}, split[]={2,0,0,0,0,3};
 threatradar_begin(false,"/Wardrive/test_motion.txt");
 uint32_t base=lv_tick_get();
 threatradar_survey_observe(moving,'L',-55,TR_CAT_AIRTAG,35,-80,base);
 threatradar_survey_observe(idle,'W',-40,TR_CAT_DEVICE,35,-80,base);
 threatradar_survey_observe(split,'W',-50,TR_CAT_DEVICE,35,-80,base);
 lv_tick_inc(300000);
 threatradar_survey_observe(moving,'L',-50,TR_CAT_DEVICE,35.003,-80,lv_tick_get());
 CHECK(threatradar_top_level()==TR_LVL_POSSIBLE);
 threatradar_survey_observe(split,'L',-50,TR_CAT_DEVICE,35.003,-80,lv_tick_get());
 lv_tick_inc(300000);
 threatradar_survey_observe(moving,'L',-50,TR_CAT_DEVICE,35.007,-80,lv_tick_get());
 CHECK(threatradar_top_level()==TR_LVL_LIKELY);
 CHECK(!threatradar_take_alert(nullptr));
 lv_tick_inc(480000);
 threatradar_survey_observe(moving,'L',-50,TR_CAT_DEVICE,35.015,-80,lv_tick_get());
 threatradar_survey_observe(idle,'W',-40,TR_CAT_DEVICE,35,-80,lv_tick_get());
 TrThreat found[4]{};CHECK(threatradar_get_threats(found,4)==1);
 CHECK(found[0].level==TR_LVL_CONFIRMED&&found[0].category==TR_CAT_AIRTAG&&found[0].radio=='L');
 CHECK(SD.exists("/Wardrive/test_motion.txt"));
 threatradar_end();threatradar_survey_observe(idle,'W',-40,TR_CAT_DEVICE,35.02,-80,lv_tick_get());
 CHECK(threatradar_get_threats(found,4)==1);threatradar_reset();

 CHECK(!open("pet"));CHECK(!wifi_beacon_active()&&WiFi.getMode()==WIFI_OFF);
 CHECK(open("wifi_audit"));CHECK(click("ARP Audit"));CHECK(label(lv_screen_active(),"Cached LAN sweep mappings"));
 CHECK(wifi_arp_screen_back());CHECK(click("Camera Discovery"));CHECK(!wifi_beacon_active());
 CHECK(open("portscan"));CHECK(click("START"));pump();CHECK(portscan_result_count()==2);CHECK(!portscan_is_running());CHECK(label(lv_screen_active(),"80"));
 CHECK(open("bluetooth"));CHECK(click("Pair phone"));pump(200);
 CHECK(bluetooth_screen_pairing_visible()&&smart_gatt_active()&&!panel_screen_content_safe());
 smart_gatt_sim_connect(21);pump(200);
 smart_gatt_sim_compare(42);pump(400);
 CHECK(label(lv_screen_active(),"000042",true)&&click("Confirm"));
 smart_gatt_sim_security(true,true,true);pump(400);
 CHECK(label(lv_screen_active(),"Secure test session ready")&&!panel_screen_content_safe());
 {
     using namespace smart_link;
     smart_gatt_sim_subscribe(21,Channel::Control,true);smart_gatt_sim_subscribe(21,Channel::Data,true);
     uint8_t value[value_bytes]{},capabilities[capability_bytes]{};
     encode_capabilities(capabilities,local_capabilities());
     auto n=encode_control(value,Opcode::Hello,1,capabilities,sizeof(capabilities));
     CHECK(smart_gatt_sim_write(21,Channel::Control,value,n)==SmartGattWrite::Accepted);pump(200);
     smart_gatt_sim_ack(21,Channel::Control);pump(400);
     CHECK(label(lv_screen_active(),"Capabilities negotiated"));
     const uint8_t gatt[]={uint8_t(Transport::Gatt)};
     n=encode_control(value,Opcode::SelectTransport,2,gatt,sizeof(gatt));
     CHECK(smart_gatt_sim_write(21,Channel::Control,value,n)==SmartGattWrite::Accepted);pump(200);
     smart_gatt_sim_ack(21,Channel::Control);pump(400);
     CHECK(label(lv_screen_active(),"GATT fallback ready"));
     const uint8_t fixture[]={1,2,3};n=encode_fragment(value,1,0,sizeof(fixture),fixture);
     CHECK(smart_gatt_sim_write(21,Channel::Data,value,n)==SmartGattWrite::Accepted);pump(200);
     smart_gatt_sim_ack(21,Channel::Data);pump(400);
     CHECK(label(lv_screen_active(),"RX 3 B / 1 frames")&&label(lv_screen_active(),"TX 3 B / 1 frames"));
 }
 CHECK(click("Stop"));pump(200);
 CHECK(!smart_gatt_active()&&!bluetooth_screen_pairing_visible());
 CHECK(click("Pair phone"));pump(200);CHECK(smart_gatt_active());
 {
     using namespace smart_link;
     smart_gatt_sim_connect(22);pump(200);smart_gatt_sim_security(true,true,true);pump(400);
     CHECK(click("Confirm"));pump(200);
     smart_gatt_sim_subscribe(22,Channel::Control,true);smart_gatt_sim_subscribe(22,Channel::Data,true);
     uint8_t value[value_bytes]{},capabilities[capability_bytes]{};
     encode_capabilities(capabilities,local_capabilities(true,true));
     auto n=encode_control(value,Opcode::Hello,1,capabilities,sizeof(capabilities));
     CHECK(smart_gatt_sim_write(22,Channel::Control,value,n)==SmartGattWrite::Accepted);pump(200);
     smart_gatt_sim_ack(22,Channel::Control);pump(200);
     const uint8_t coc[]={uint8_t(Transport::Coc)};
     n=encode_control(value,Opcode::SelectTransport,2,coc,sizeof(coc));
     CHECK(smart_gatt_sim_write(22,Channel::Control,value,n)==SmartGattWrite::Accepted);pump(200);
     smart_gatt_sim_ack(22,Channel::Control);pump(400);
     CHECK(label(lv_screen_active(),"CoC selected"));
     CHECK(smart_coc_sim_connect(22));pump(400);
     CHECK(label(lv_screen_active(),"L2CAP CoC ready")&&!panel_screen_content_safe());
     CHECK(click("Send test"));pump(400);
     uint8_t test_record[8]{};size_t test_size=0;
     CHECK(smart_coc_sim_take_tx(test_record,sizeof(test_record),test_size)&&test_size==5&&
           le16(test_record)==1&&le16(test_record+2)==1&&test_record[4]==0xa5);
     const uint8_t record[]={9,0,3,0,1,2,3};CHECK(smart_coc_sim_receive(22,record,sizeof(record)));pump(400);
     CHECK(smart_coc_sim_take_tx(test_record,sizeof(test_record),test_size)&&test_size==7&&le16(test_record)==2&&
           !memcmp(test_record+2,record+2,5));
     CHECK(label(lv_screen_active(),"RX 3 B / 1 frames")&&label(lv_screen_active(),"TX 4 B / 2 frames"));
 }
 CHECK(click("Stop"));pump(200);
 CHECK(click("Smart Link"));pump(200);
 CHECK(bluetooth_screen_pairing_visible()&&!panel_screen_content_safe());
 CHECK(label(lv_screen_active(),"No trusted phone")&&click("Enroll phone"));pump(200);
 smart_gatt_sim_bond(123,1);smart_gatt_sim_connect(23);pump(200);
 smart_gatt_sim_compare(654321);pump(200);CHECK(label(lv_screen_active(),"654321",true)&&click("Confirm"));
 smart_gatt_sim_security(true,true,true);pump(400);
 CHECK(label(lv_screen_active(),"Trust this phone?")&&click("Trust phone"));pump(400);
 CHECK(label(lv_screen_active(),"Enrollment saved")&&smart_link_manager_trust()==SmartLinkTrust::Trusted);
 CHECK(click("Close"));pump(200);CHECK(click("Smart Link"));pump(200);
 CHECK(label(lv_screen_active(),"Trusted phone enrolled")&&click("Connect"));pump(200);
 smart_gatt_sim_connect(24);pump(200);smart_gatt_sim_security(true,true,true);pump(400);
 CHECK(label(lv_screen_active(),"Trusted test session ready")&&!panel_screen_content_safe());
 CHECK(click("Stop"));pump(200);CHECK(click("Smart Link"));pump(200);
 CHECK(click("Keep connected"));pump(400);CHECK(smart_link_manager_enabled()&&smart_gatt_persistent());
 CHECK(click("Close"));pump(200);CHECK(smart_gatt_persistent()&&!bluetooth_screen_pairing_visible());
 CHECK(click("Smart Link"));pump(200);CHECK(click("Disable link"));pump(400);CHECK(!smart_link_manager_enabled()&&!smart_gatt_active());
 CHECK(click("Forget phone"));pump(200);CHECK(label(lv_screen_active(),"Forget trusted phone?"));
 CHECK(click("Back"));pump(200);CHECK(smart_link_manager_trust()==SmartLinkTrust::Trusted);
 CHECK(click("Forget phone"));pump(200);CHECK(click("Forget"));pump(200);
 CHECK(smart_link_manager_trust()==SmartLinkTrust::Empty&&label(lv_screen_active(),"Smart Link trust removed"));
 CHECK(click("Close"));pump(200);
 CHECK(open("ble_pair"));CHECK(!smart_gatt_active()&&bpa_count()==2);
 // Inspect the intended device rather than whichever duplicate button is
 // foremost. The second mock peripheral has no raw advertisement payload.
 auto inspect_device=[](const char* name){auto* title=label(lv_screen_active(),name,true);if(!title)return false;auto* action=action_label(lv_obj_get_parent(title),"Inspect advert",true);if(!action)return false;lv_obj_send_event(lv_obj_get_parent(action),LV_EVENT_CLICKED,nullptr);return true;};
 CHECK(inspect_device("SIM peripheral 2"));CHECK(label(lv_screen_active(),"0 raw bytes"));CHECK(click("Save raw snapshot"));CHECK(label(lv_screen_active(),"SD unavailable / empty"));CHECK(!SD.exists("/BLE/advertisements.txt"));CHECK(click("Close"));
 CHECK(inspect_device("SIM peripheral 1"));CHECK(label(lv_screen_active(),"4 raw bytes"));CHECK(click("Save raw snapshot"));CHECK(label(lv_screen_active(),"Snapshot queued to SD"));CHECK(SD.exists("/BLE/advertisements.txt"));CHECK(click("Close"));CHECK(click("CLEAR"));CHECK(bpa_count()==0);
 CHECK(open("ble_signature"));CHECK(click("BUILT-IN"));CHECK(label(lv_screen_active(),"Built-in signature groups"));
 CHECK(click("ALL"));CHECK(ble_signatures_builtin_selection()==BLE_BUILTIN_ALL);
 CHECK(click("NONE"));CHECK(ble_signatures_builtin_selection()==0);
 CHECK(click("SETTINGS"));CHECK(label(lv_screen_active(),"/BLE/signatures.json"));
 CHECK(click("EXPORT"));CHECK(label(lv_screen_active(),"OVERWRITE?"));CHECK(click("OVERWRITE?"));CHECK(SD.exists("/BLE/signatures.json"));
 CHECK(click("IMPORT"));CHECK(click("REPLACE?"));CHECK(ble_signatures_count()==0);
 CHECK(click("HISTORY"));CHECK(label(lv_screen_active(),"CLEAR HISTORY"));
 bpa_stop();
 CHECK(open("ble_spoof"));CHECK(click("TEST PROFILES"));CHECK(click("SAVE & SELECT"));
 CHECK(click("START TEST"));pump(1000);CHECK(ble_spoof_test_running());pump(31000);CHECK(!ble_spoof_test_running());
 CHECK(open("badusb"));CHECK(click("Type test line"));CHECK(click("RUN"));CHECK(badusb_is_running());pump(2500);CHECK(!badusb_is_running());CHECK(badusb_progress()==100);
 CHECK(open("nfc"));lv_obj_t* sw=nullptr;for(unsigned i=0;i<lv_obj_get_child_count(lv_screen_active());++i){auto* o=lv_obj_get_child(lv_screen_active(),i);if(lv_obj_check_type(o,&lv_dropdown_class))sw=o;}
 CHECK(sw);lv_dropdown_set_selected(sw,static_cast<unsigned>(RadioMode::Auto));lv_obj_send_event(sw,LV_EVENT_VALUE_CHANGED,nullptr);
 NFCReader.tag_present=false;CHECK(click("Read"));pump();
 radio_control_nfc_idle(true);pump();CHECK(!nfc_reader_powered()&&label(lv_screen_active(),"Read cancelled or failed"));
 NFCReader.tag_present=true;radio_control_nfc_idle(false);pump();
 CHECK(!nfc_reader_powered()&&!label(lv_screen_active(),"SIM NFC tag"));
 CHECK(click("Read"));pump();CHECK(label(lv_screen_active(),"SIM NFC tag"));
 CHECK(click("Save tag")&&nfc_saved_screen_is_active()&&!nfc_reader_powered());
 CHECK(label(lv_screen_active(),"Review content")&&label(lv_screen_active(),"SIM NFC tag"));
 CHECK(nfc_saved_screen_back()&&nfc_screen_is_active()&&!label(lv_screen_active(),"SIM NFC tag"));
 nfc_write_screen_show();lv_obj_t* value=nullptr;for(unsigned i=0;i<lv_obj_get_child_count(lv_screen_active());++i){auto* o=lv_obj_get_child(lv_screen_active(),i);if(lv_obj_check_type(o,&lv_textarea_class))value=o;}
 CHECK(value);lv_textarea_set_text(value,"SIM round trip");
 NFCReader.tag_present=false;CHECK(click("Write"));
 radio_control_nfc_idle(true);pump();CHECK(!nfc_reader_powered() && label(lv_screen_active(),"Cancelled"));
 NFCReader.tag_present=true;radio_control_nfc_idle(false);pump();
 CHECK(sim_ndef.value=="SIM NFC tag" && nfc_reader_owner()==NfcOwner::None);
 NFCReader.tag_present=false;CHECK(click("Write"));
 lv_tick_inc(59999);nfc_write_screen_worker();CHECK(nfc_reader_owner()==NfcOwner::Writer);
 NFCReader.tag_present=true;lv_tick_inc(1);nfc_write_screen_worker();
 CHECK(label(lv_screen_active(),"Write timed out") && !nfc_reader_powered() && sim_ndef.value=="SIM NFC tag");
 const auto nfc_baseline=tw_memory::stats(MemoryOwner::NFC).bytes;
 const unsigned original_writes=sim_ndef_writes;
 sim_heap_mock::fail_psram=true;
 CHECK(click("Write"));pump();CHECK(label(lv_screen_active(),"memory unavailable")&&!nfc_reader_powered()&&sim_ndef_writes==original_writes);
 sim_heap_mock::fail_psram=false;
 sim_ndef_state=NDEF_STATE_READONLY;
 CHECK(click("Write"));pump();CHECK(label(lv_screen_active(),"read-only")&&sim_ndef_writes==original_writes);
 sim_ndef_state=NDEF_STATE_READWRITE;sim_ndef_capacity=4;
 CHECK(click("Write"));pump();CHECK(label(lv_screen_active(),"Needs")&&sim_ndef_writes==original_writes);
 sim_ndef_capacity=504;
 CHECK(click("Write"));pump();CHECK(label(lv_screen_active(),"Replace existing")&&sim_ndef_writes==original_writes);
 CHECK(click("Cancel"));pump();CHECK(sim_ndef_writes==original_writes&&!nfc_reader_powered());
 CHECK(click("Write"));pump();NFCReader.device.nfcid[0]^=1;
 CHECK(click("Replace"));pump();CHECK(label(lv_screen_active(),"Different tag")&&sim_ndef_writes==original_writes);
 NFCReader.device.nfcid[0]^=1;
 CHECK(click("Write"));pump();CHECK(label(lv_screen_active(),"Replace existing"));
 sim_ndef.value[0]^=1; // Same identity and length, different original bytes.
 CHECK(click("Replace"));pump();CHECK(label(lv_screen_active(),"contents or access changed")&&sim_ndef_writes==original_writes);
 sim_ndef.value[0]^=1;
 CHECK(click("Write"));pump();CHECK(click("Replace"));pump();CHECK(label(lv_screen_active(),"Written successfully"));
 CHECK(sim_ndef_writes==original_writes+1);
 CHECK(nfc_reader_owner()==NfcOwner::None && !nfc_reader_powered());
 nfc_screen_show();CHECK(click("Read"));pump();CHECK(label(lv_screen_active(),"SIM round trip"));
 CHECK(tw_memory::stats(MemoryOwner::NFC).bytes==nfc_baseline+sizeof(NfcProfile));
 CHECK(click("Write content")&&nfc_write_screen_is_active()&&!nfc_reader_powered());
 CHECK(tw_memory::stats(MemoryOwner::NFC).bytes==nfc_baseline);
 CHECK(!strcmp(lv_textarea_get_text(value),"SIM round trip")&&sim_ndef_writes==original_writes+1);
 NFCReader.device.type=RFAL_NFC_LISTEN_TYPE_NFCV;sim_ndef_state=NDEF_STATE_INITIALIZED;
 sim_ndef_fail_read=true;CHECK(click("Write"));pump();CHECK(label(lv_screen_active(),"verification failed")&&sim_ndef_writes==original_writes+2);
 sim_ndef_fail_read=false;NFCReader.device.type=RFAL_NFC_LISTEN_TYPE_NFCA;
 sim_ndef_fail_write=true;sim_ndef_state=NDEF_STATE_INITIALIZED;
 CHECK(click("Write"));pump();CHECK(label(lv_screen_active(),"result uncertain")&&sim_ndef_writes==original_writes+3);
 pump();CHECK(sim_ndef_writes==original_writes+3&&!nfc_reader_powered());
 sim_ndef_fail_write=false;
 const auto formats=sim_ndef_formats;
 CHECK(click("Format"));pump();CHECK(label(lv_screen_active(),"not blank")&&sim_ndef_formats==formats);
 NFCReader.blank_memory=true;CHECK(click("Format"));pump();CHECK(label(lv_screen_active(),"Initialize empty")&&sim_ndef_formats==formats);
 CHECK(click("Initialize"));pump();CHECK(label(lv_screen_active(),"Formatted successfully")&&sim_ndef_formats==formats+1);
 CHECK(!nfc_reader_powered()&&nfc_reader_owner()==NfcOwner::None&&tw_memory::stats(MemoryOwner::NFC).bytes==nfc_baseline);
 auto nfc_health=nfc_health_stats();CHECK(nfc_health.operations[unsigned(NfcOperation::Write)].ok>=1&&nfc_health.operations[unsigned(NfcOperation::Write)].timed_out>=1&&nfc_health.operations[unsigned(NfcOperation::Format)].ok>=1);
 nfc_diagnostics_screen_show();CHECK(label(lv_screen_active(),"Last initialization: Succeeded")&&label(lv_screen_active(),"Operations (this boot)"));
 CHECK(click("Refresh")&&!nfc_reader_powered()&&nfc_health_stats().init_attempts==nfc_health.init_attempts);
 CHECK(open("nfc_memory"));CHECK(click("BEFORE"));pump();CHECK(click("AFTER"));pump();CHECK(click("Compare"));CHECK(label(lv_screen_active(),"0 changed pages"));CHECK(click("Save to SD"));pump();CHECK(SD.exists("/nfc_after.txt"));CHECK(click("Saved Captures"));CHECK(label(lv_screen_active(),"AFTER (saved)"));
 CHECK(open("gatt_explorer"));pump();pump();CHECK(click("no name"));pump(1000);CHECK(label(lv_screen_active(),"SVC 0x180F"));
 CHECK(open("map"));lv_image_header_t header{};CHECK(lv_image_decoder_get_info("A:/map/1/0/0.png",&header)==LV_RESULT_OK);CHECK(header.w==256&&header.h==256);
 WiFi.disconnect();WiFi.mode(WIFI_OFF);
 // Missing and public endpoint config fail closed: no audio/network work.
 SD.remove("/assist.txt");CHECK(!assist_start());CHECK(!mic_rec_is_recording());
 {auto f=SD.open("/assist.txt",FILE_WRITE);f.println("8.8.8.8:8082");}
 CHECK(!assist_start());CHECK(!mic_rec_is_recording());
 {auto f=SD.open("/assist.txt",FILE_WRITE);f.println("192.168.4.20:8082");}
 {auto f=SD.open("/wifi2.txt",FILE_WRITE);f.println("SIM private network");}
 CHECK(open("voice"));CHECK(click("SPEAK"));CHECK(mic_rec_is_recording());pump(11000);
 CHECK(label(lv_screen_active(),"Simulated assistant response."));CHECK(WiFi.getMode()==WIFI_OFF);
 sim::show_home();
 // Other tools may call Assist without constructing or opening its UI.
 auto token=assist_start();CHECK(token&&audio_stats().mic==AudioClient::Assist);
 CHECK(!assist_start());CHECK(!assist_finish(token+1));CHECK(!assist_cancel(token+1));
 mic_rec_toggle();CHECK(mic_rec_is_recording());pump(500);
 CHECK(assist_finish(token));pump(1000);AssistResult result;
 CHECK(assist_result(token,result)&&result.state==AssistState::Complete);
 CHECK(!strcmp(result.transcript,"SIM voice request"));CHECK(!strcmp(result.response,"Simulated assistant response."));
 CHECK(WiFi.getMode()==WIFI_OFF&&audio_idle());
 auto next=assist_start();CHECK(next&&next!=token&&!assist_result(token,result));pump(500);
 CHECK(assist_cancel(next));pump();CHECK(assist_result(next,result)&&result.state==AssistState::Cancelled);
 CHECK(!mic_rec_is_recording()&&audio_idle()&&WiFi.getMode()==WIFI_OFF);
 sim::show_home();lv_deinit();std::puts("Original UI interaction flows passed");return 0;
}
