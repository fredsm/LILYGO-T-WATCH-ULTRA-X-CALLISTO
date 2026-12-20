#include "../../src/network_access.h"
#include "../../src/map_screen.h"
#include "../../src/bluetooth_screen.h"
#include "../../src/wifi_screen.h"
#include "../../src/wifi_radio_screen.h"
#include "../../src/wifi_lan_screen.h"
#include "../../src/wifi_diagnostics_screen.h"
#include "../../src/wifi_audit_screen.h"
#include "../../src/bluetooth_manager.h"
#include "../../src/threat_radar_screen.h"
#include "../../src/wardriver_screen.h"
#include "../../src/lora_radio_screen.h"
#include "../../src/lora_screen.h"
#include "../../src/meshtastic_screen.h"
#include "../../src/meshtastic.h"
#include "../../src/subghz_manager.h"
#include "../../src/shortcut_registry.h"
#include "../../src/nfc_screen.h"
#include "../../src/nfc_write_screen.h"
#include "../../src/nfc_memory_screen.h"
#include "../../src/nfc_diagnostics_screen.h"
#include "../../src/screen_owner.h"
#include "../../src/gps_tool_icons.h"
#include "../../src/adsb_screen.h"
#include "../../src/api_tools_screen.h"
#include "../../src/gps_manager.h"
#include "../../src/scan_radio.h"
#include "../../src/adsb.h"
#include "../../src/layout_config.h"
#include "../../src/record_mirror.h"
#include "../../src/tool_policy.h"
#include "../../src/ble_pair_audit.h"
#include "../../src/layout_remote.h"
#include "../../src/radio_manager.h"
#include "../../src/sim/mock/WiFi.h"
#include "../../src/sim/screens.hpp"
#include "../../src/sim/clock.hpp"
#include "../../src/sim/pointer.hpp"
#include "../../src/sim/mock/SD.h"
#include "../../src/sim/mock/FFat.h"
#include "../../src/sim/mock/Preferences.h"
#include "../../src/storage_manager.h"
#include "../../src/quick_controls_screen.h"
#include "../../src/tools_screen.h"
#include "../../src/recent_tools_usage.h"
#include "../../src/settings_screen.h"
#include "../../src/layout_manager_screen.h"
#ifdef TWATCH_ADDON_SDK
#include "manager_screen.h"
#endif
#include "../../src/time_screen.h"
#include "../../src/gps_screen.h"
#include "../../src/calendar_screen.h"
#include "../../src/pin_lock_screen.h"
#include "../../src/power_manager.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <string>
#define CHECK(x) do{if(!(x)){std::fprintf(stderr,"line %d: %s\n",__LINE__,#x);return 1;}}while(0)
namespace {
bool parse(const char* value,LayoutConfig& dest){
    std::string s(value);s.push_back(0);return layout_parse(s.data(),s.size()-1,dest);
}
lv_indev_t* input=nullptr;lv_point_t point{};bool pressed=false;
void pump(){for(int i=0;i<15;++i){lv_tick_inc(20);sim::tick();lv_timer_handler();}}
void sample(int x,int y,bool down){point={x,y};pressed=down;lv_tick_inc(20);sim::dispatch_pointer(input,pressed);lv_timer_handler();}
void swipe(int x,int y,int dx,int dy){
    sample(x,y,true);for(int i=1;i<=8;++i)sample(x+dx*i/8,y+dy*i/8,true);
    sample(x+dx,y+dy,false);pump();
}
lv_obj_t* label(lv_obj_t* root,const char* value){
    if(lv_obj_check_type(root,&lv_label_class)&&!strcmp(lv_label_get_text(root),value))return root;
    for(unsigned i=0;i<lv_obj_get_child_count(root);++i)
        if(auto* o=label(lv_obj_get_child(root,i),value))return o;
    return nullptr;
}
bool same_usage(const RecentToolsView& a,const RecentToolsView& b){
    if(a.recent_count!=b.recent_count||a.frequent_count!=b.frequent_count)return false;
    for(unsigned i=0;i<a.recent_count;++i)
        if(a.recent[i].id!=b.recent[i].id||a.recent[i].count!=b.recent[i].count)return false;
    for(unsigned i=0;i<a.frequent_count;++i)
        if(a.frequent[i].id!=b.frequent[i].id||a.frequent[i].count!=b.frequent[i].count)return false;
    return true;
}
constexpr ToolId gps_icons[]={ToolId::Gps,ToolId::GpsStatus,ToolId::Car,ToolId::Map,
                            ToolId::Waypoints,ToolId::Track,ToolId::SavedPlaces};
bool gps_icon_on_tile(lv_obj_t* caption,ToolId id,bool compact){
    if(!caption)return false;
    auto* tile=lv_obj_get_parent(caption);
    const auto* expected=gps_tool_icon_descriptor(unsigned(id),compact);
    if(!expected)return false;
    for(unsigned i=0;i<lv_obj_get_child_count(tile);++i){
        auto* child=lv_obj_get_child(tile,i);
        if(lv_obj_check_type(child,&lv_image_class)&&lv_image_get_src(child)==expected)
            return !lv_obj_has_flag(child,LV_OBJ_FLAG_CLICKABLE)&&
                   lv_obj_get_style_image_recolor_opa(child,LV_PART_MAIN)==LV_OPA_COVER;
    }
    return false;
}
lv_obj_t* textarea(lv_obj_t* root){
    if(lv_obj_check_type(root,&lv_textarea_class))return root;
    for(unsigned i=0;i<lv_obj_get_child_count(root);++i)if(auto* o=textarea(lv_obj_get_child(root,i)))return o;
    return nullptr;
}
void save(const char* text,const char* path=LAYOUT_SD_PATH){auto f=SD.open(path,FILE_WRITE);f.print(text);f.close();}
constexpr const char* custom=
    "# user config\r\n"
    "home.swipe_left=tools\r\n"
    "home.swipe_right=time\n"
    "home.swipe_up=quick_controls\n"
    "home.swipe_down=gps\n"
    "home.back=calendar\n"
    "home.power=settings\n"
    "tools.order=Task Mgr,Duress,Download,Time\n"
    "tools.hide=Mouse,Duress,Download\n"
    "quick.controls=brightness,gps,wifi\n"
    "quick.actions=lock,settings\n";
}
int main(){
    // Every GPS artwork has a unique, nonempty, native-size flash alpha mask.
    for(bool compact : {false,true}){
        for(unsigned i=0;i<sizeof(gps_icons)/sizeof(gps_icons[0]);++i){
            auto* icon=gps_tool_icon_descriptor(unsigned(gps_icons[i]),compact);
            const unsigned size=compact?36:64;
            CHECK(icon&&icon->header.cf==LV_COLOR_FORMAT_A8&&icon->header.w==size&&
                  icon->header.h==size&&icon->header.stride==size&&icon->data_size==size*size);
            bool clear=false,opaque=false;
            for(unsigned j=0;j<icon->data_size;++j){clear|=icon->data[j]==0;opaque|=icon->data[j]==255;}
            CHECK(clear&&opaque);
            for(unsigned j=0;j<i;++j){
                auto* other=gps_tool_icon_descriptor(unsigned(gps_icons[j]),compact);
                CHECK(memcmp(icon->data,other->data,icon->data_size)!=0);
            }
        }
        CHECK(!gps_tool_icon_descriptor(unsigned(ToolId::Count),compact));
    }
    // Ranking is deterministic, unique, bounded, and ignores unavailable tools.
    RecentToolsUsage<14> history;
    for(unsigned i=0;i<14;++i)history.record(i);
    for(unsigned i=0;i<5;++i)history.record(0);
    for(unsigned i=0;i<3;++i)history.record(1);
    auto ranking=history.select([](unsigned id){return id!=13;});
    CHECK(ranking.recent_count==6&&ranking.frequent_count==6);
    CHECK(ranking.recent[0]==1&&ranking.recent[1]==0&&ranking.recent[2]==12);
    CHECK(ranking.frequent[0]==8&&ranking.frequent[5]==3);
    for(unsigned i=0;i<ranking.recent_count;++i)for(unsigned j=0;j<ranking.frequent_count;++j)CHECK(ranking.recent[i]!=ranking.frequent[j]);
    for(unsigned i=0;i<20;++i)history.record(3);
    for(unsigned i=4;i<10;++i)history.record(i);
    CHECK(history.select([](unsigned){return true;}).frequent[0]==3);
    CHECK(layout_embedded_valid());
    auto c=layout_defaults();
    CHECK(c.home[0]==HomeTarget::Shortcuts&&c.home[5]==HomeTarget::WifiRadio);
    CHECK(c.home[4]==HomeTarget::RecentApps&&layout_settings_reachable_without_back(c));
    auto recent_config=c;
    CHECK(!parse("home.swipe_down=none\nhome.back=recent_apps",recent_config));
    CHECK(!parse("home.power.stack=recent_apps",recent_config));
    CHECK(!parse("home.swipe_up=recent_apps",recent_config));
    CHECK(parse("home.swipe_down=none\nhome.back=settings",recent_config)&&!layout_settings_reachable_without_back(recent_config));
    CHECK(c.stacks[0].configured&&c.stacks[0].count==2&&c.stacks[0].targets[0]==unsigned(HomeTarget::Shortcuts)&&c.stacks[0].targets[1]==unsigned(HomeTarget::Time));
    CHECK(c.stacks[1].configured&&c.stacks[1].count==1&&c.stacks[2].configured&&c.stacks[2].count==5);
    auto stacks=c;
    CHECK(parse("home.swipe_left.stack=calendar,stopwatch,settings\nhome.swipe_right.stack=tools\nhome.power.stack=gps,wifi_radio",stacks));
    CHECK(stacks.stacks[0].configured&&stacks.stacks[0].count==3);
    CHECK(stacks.stacks[0].targets[0]==unsigned(HomeTarget::Calendar)&&stacks.stacks[0].targets[2]==unsigned(HomeTarget::Settings));
    CHECK(stacks.stacks[2].targets[0]==unsigned(HomeTarget::Gps));
    CHECK(!parse("home.power.stack=gps,gps",stacks));
    CHECK(!parse("home.power.stack=none",stacks));
    CHECK(!parse("home.power.stack=unknown",stacks));
    CHECK(!parse("home.power.stack=gps\nhome.power.stack=tools",stacks));
    CHECK(stacks.stacks[2].count==2);
    CHECK(!parse("home.back=none\nhome.swipe_down=none\nhome.power=settings\nhome.power.stack=gps",stacks));
    CHECK(parse("home.power.stack=",stacks)&&stacks.stacks[2].configured&&stacks.stacks[2].count==0);
    auto shortcut_stack=c;
    CHECK(parse("home.swipe_left.stack=shortcuts,time\nhome.swipe_right=shortcuts\nhome.power.stack=shortcuts,calendar",shortcut_stack));
    CHECK(shortcut_stack.stacks[0].count==2&&shortcut_stack.stacks[0].targets[0]==unsigned(HomeTarget::Shortcuts));
    CHECK(shortcut_stack.home[1]==HomeTarget::Shortcuts&&shortcut_stack.stacks[2].targets[0]==unsigned(HomeTarget::Shortcuts));
    CHECK(!parse("home.swipe_left.stack=shortcuts,shortcuts",shortcut_stack));
    CHECK(c.shortcut_count==8);
    CHECK(layout_tool_id("LoRa Radio")>=0&&layout_tool_id("SX1262 Sub-GHz Radio")>=0);
    for(auto* retired:{"Tesla CP","TPMS","Printer","LoRa APRS","Sentinel","Flock","Waterfall","Cameras","Pet"})CHECK(layout_tool_id(retired)==-1);
    auto retired=c;
    CHECK(parse("tools.order=Tesla CP,TPMS,Printer,LoRa APRS,Sentinel,Pet,LoRa Radio\ntools.hide=Printer,Pet\nshortcuts.tools=Pet,LoRa APRS,SX1262 Sub-GHz Radio",retired));
    CHECK(retired.tools[0]==layout_tool_id("LoRa Radio")&&retired.shortcut_count==1&&retired.shortcuts[0]==layout_tool_id("SX1262 Sub-GHz Radio"));
    CHECK(layout_tool_id("BLE Spoof")>=0&&layout_tool_id("RID Spoof")==-1);
    CHECK(layout_tool_id("Wardriver")>=0&&layout_tool_id("Analyze")>=0&&layout_tool_id("Scanner")>=0);
    CHECK(c.tool_count==30&&c.tool_count==LAYOUT_TOOL_COUNT&&c.control_count==6&&c.action_count==2);
    CHECK(!strcmp(layout_tool_name(c.tools[0]),"Recent Tools"));
    CHECK(!strcmp(layout_tool_name(c.tools[1]),"Layout Manager"));
    CHECK(!strcmp(layout_tool_name(c.tools[2]),"Task Manager"));
    CHECK(!strcmp(layout_tool_name(c.tools[3]),"Diagnostics"));
    CHECK(!strcmp(layout_tool_name(c.tools[4]),"Memory Details"));
    CHECK(!strcmp(layout_tool_name(c.tools[5]),"SD Manager"));
    const char* expected[]={"Recent Tools","Layout Manager","Task Manager","Diagnostics","Memory Details","SD Manager","Date & Time","Time Tools","Scanner","Analyze","Wardriver","WiFi","WiFi Audit","Bluetooth","BLE Audit","BLE Spoof","Mouse","LoRa Radio","Meshtastic","SX1262 Sub-GHz Radio","Pager","NFC","API Tools","ESP-NOW","GPS","Mic Rec","Assist","Vault","IDWallet","Panel"};
    for(unsigned i=0;i<c.tool_count;++i)CHECK(!strcmp(layout_tool_name(c.tools[i]),expected[i]));
    CHECK(tool_catalog_index("Time")==tool_catalog_index("Time Tools")&&tool_catalog_index("Task Mgr")==tool_catalog_index("Task Manager"));
    CHECK(!parse("tools.order=Time,Time Tools",retired));
    CHECK(!parse("shortcuts.tools=Task Mgr,Task Manager",retired));
    const char* previous="tools.order = Layout Manager, Memory Details, SD Manager, Time, Date & Time, Bluetooth, Wardriver, Analyze, Scanner, WiFi, WiFi Audit, Mouse, Pager, Meshtastic, LoRa Radio, Task Mgr, BLE Audit, BLE Spoof, SX1262 Sub-GHz Radio, API Tools, NFC, ESP-NOW, GPS, Mic Rec, Assist, Panel, Vault\nshortcuts.tools=Time,Task Mgr\n";
    CHECK(parse(previous,retired));
    for(unsigned i=0;i<retired.tool_count;++i)CHECK(!strcmp(layout_tool_name(retired.tools[i]),expected[i]));
    std::string upgraded;bool factory=false;
    CHECK(layout_upgrade_text(previous,strlen(previous),upgraded,&factory)&&factory);
    CHECK(upgraded.find("Tools Manager, Layout Manager, Add-on Manager, Task Manager")!=std::string::npos);
    CHECK(upgraded.find("shortcuts.tools=Time Tools,Task Manager")!=std::string::npos);
    std::string before_diagnostics="tools.order = ";
    for(auto* name:expected)if(strcmp(name,"Diagnostics")){if(before_diagnostics.back()!=' ')before_diagnostics+=", ";before_diagnostics+=name;}
    CHECK(layout_upgrade_text(before_diagnostics.c_str(),before_diagnostics.size(),upgraded,&factory)&&factory);
    CHECK(upgraded.find("Task Manager, Diagnostics, Memory Details")!=std::string::npos);
    CHECK(parse(before_diagnostics.c_str(),retired));
    for(unsigned i=0;i<retired.tool_count;++i)CHECK(!strcmp(layout_tool_name(retired.tools[i]),expected[i]));
    CHECK(parse("shortcuts.tools=Diagnostics,tool:wifi-audit/diagnostics",retired)&&retired.shortcut_count==2&&retired.shortcuts[0]==layout_tool_id("Diagnostics")&&retired.shortcuts[0]!=retired.shortcuts[1]);
    CHECK(layout_upgrade_text(custom,strlen(custom),upgraded,&factory)&&!factory);
    CHECK(upgraded.find("tools.order=Task Manager,Duress,Download,Time Tools")!=std::string::npos);
    for(unsigned i=0;i<LAYOUT_TOOL_COUNT;++i)CHECK(strcmp(layout_tool_name(i),"Radar")&&strcmp(layout_tool_name(i),"Duress")&&strcmp(layout_tool_name(i),"Download")&&strcmp(layout_tool_name(i),"USB SD"));
    CHECK(parse(custom,c));
    CHECK(c.home[0]==HomeTarget::Tools&&c.home[5]==HomeTarget::Settings);
    CHECK(!strcmp(layout_tool_name(c.tools[0]),"Task Manager"));
    CHECK(!strcmp(layout_tool_name(c.tools[1]),"Time Tools"));
    CHECK(!strcmp(layout_tool_name(c.tools[2]),"Recent Tools"));
    CHECK(!strcmp(layout_tool_name(c.tools[3]),"Layout Manager"));
    CHECK(!strcmp(layout_tool_name(c.tools[4]),"Diagnostics"));
    CHECK(!strcmp(layout_tool_name(c.tools[5]),"Memory Details"));
    CHECK(!strcmp(layout_tool_name(c.tools[6]),"SD Manager"));
    CHECK(!strcmp(layout_tool_name(c.tools[7]),"Date & Time"));CHECK(!strcmp(layout_tool_name(c.tools[8]),"Scanner"));CHECK(!strcmp(layout_tool_name(c.tools[9]),"Analyze")); // unlisted tools follow ordered entries
    CHECK(!strcmp(layout_tool_name(c.tools[c.tool_count-1]),"Panel"));
    CHECK(c.controls[0]==5&&c.control_count==3&&c.actions[0]==1);
    auto new_tool=c;
    CHECK(parse("shortcuts.tools=Time,Layout Manager",new_tool)&&new_tool.shortcut_count==2);
    CHECK(parse("shortcuts.tools=Time,Download,Duress,USB SD,Layout Manager",new_tool)&&new_tool.shortcut_count==2);
    CHECK(!strcmp(layout_tool_name(new_tool.shortcuts[0]),"Time Tools"));
    CHECK(!strcmp(layout_tool_name(new_tool.shortcuts[1]),"Layout Manager"));
    CHECK(parse("tools.order=SD Manager,USB SD,Time\ntools.hide=USB SD",new_tool));
    CHECK(parse("shortcuts.tools=Download,Download",new_tool)&&new_tool.shortcut_count==0);
    CHECK(!parse("shortcuts.tools=Time,Time",new_tool));
    CHECK(parse("shortcuts.tools=unknown",new_tool)&&new_tool.shortcut_count==0);
    const int adsb_feature=tool_catalog_index("tool:api/adsb");
    CHECK(adsb_feature>=0 && !strcmp(tool_catalog_entry(adsb_feature)->parent,"API Tools"));
    CHECK(parse("shortcuts.tools=Time,tool:api/adsb,feature:future/unknown,tool:gps/map",new_tool));
    CHECK(new_tool.shortcut_count==3&&new_tool.shortcuts[1]==LAYOUT_CHILD_BASE+adsb_feature-TOOL_ROOT_COUNT);
    CHECK(parse("shortcuts.tools=feature:api/adsb,feature:wardriver/history,feature:lora/tx,feature:nfc/ndef,tool:gps/map",new_tool));
    CHECK(new_tool.shortcut_count==2); // preserve real tools only
    CHECK(!parse("shortcuts.tools=feature:api/adsb,tool:api/adsb",new_tool));
    for(unsigned i=0;i<TOOL_ROOT_COUNT;++i){
        auto* e=tool_catalog_entry(i);CHECK(e&&!e->parent&&!strcmp(e->reference,layout_tool_name(i)));
    }
    CHECK(tool_catalog_entry(unsigned(ToolId::Api))->kind==ToolKind::Folder);
    CHECK(tool_catalog_entry(unsigned(ToolId::Wardriver))->kind==ToolKind::Tool);
    CHECK(tool_catalog_entry(unsigned(ToolId::Bluetooth))->kind==ToolKind::Tool);
    CHECK(parse("shortcuts.tools=Bluetooth",new_tool)&&new_tool.shortcuts[0]==layout_tool_id("Bluetooth"));
    CHECK(parse("shortcuts.tools=Tools Manager,Layout Manager",new_tool)&&new_tool.shortcut_count==2&&new_tool.shortcuts[0]==LAYOUT_TOOLS_MANAGER_SHORTCUT);
    CHECK(!layout_is_child(LAYOUT_TOOLS_MANAGER_SHORTCUT));
    CHECK(!parse("shortcuts.tools=Tools Manager,Tools Manager",new_tool));
    CHECK(tool_catalog_index("tool:wardriver/history")==-1);
    CHECK(tool_catalog_shortcut_index("feature:sd/usb")==-1);
    CHECK(tool_catalog_shortcut_index("feature:ble-audit/signatures")==-1);
    CHECK(tool_catalog_shortcut_index("feature:wifi-audit/library")==-1);
    unsigned folders=0;
    for(unsigned i=0;i<TOOL_ROOT_COUNT;++i)if(tool_catalog_entry(i)->kind==ToolKind::Folder)++folders;
    CHECK(folders==7&&TOOL_CHILD_COUNT==34);
    const int saved_places=tool_catalog_index("tool:gps/savedplaces");
    CHECK(saved_places==int(ToolId::SavedPlaces));
    CHECK(saved_places>=0&&!strcmp(tool_catalog_entry(saved_places)->parent,"GPS"));
    CHECK(!strcmp(tool_catalog_entry(saved_places)->label,"Saved Places"));
    CHECK(parse("shortcuts.tools=tool:gps/savedplaces",new_tool)&&new_tool.shortcut_count==1);
    CHECK(new_tool.shortcuts[0]==LAYOUT_CHILD_BASE+saved_places-TOOL_ROOT_COUNT);
    CHECK(layout_tool_id("WiFi Networks / LAN")==-1&&layout_tool_id("WiFi Network Diagnostics")==-1);
    CHECK(layout_tool_id("Meshtastic")>=0&&layout_tool_id("Sub-GHz Radio")==-1);
    CHECK(!strcmp(tool_catalog_entry(unsigned(ToolId::Networks))->parent,"WiFi Audit"));
    CHECK(!strcmp(tool_catalog_entry(unsigned(ToolId::Diagnostics))->parent,"WiFi Audit"));
    CHECK(!parse("shortcuts.tools=tool:api/adsb,tool:api/adsb",new_tool));
    CHECK(parse("tools.order=tool:api/adsb,Time\ntools.hide=tool:api/adsb",new_tool));
    CHECK(new_tool.tool_count==LAYOUT_TOOL_COUNT&&new_tool.tools[0]==layout_tool_id("Time"));
    std::string all_features;
    for(unsigned i=TOOL_ROOT_COUNT;i<TOOL_CATALOG_COUNT;++i){
        auto* e=tool_catalog_entry(i);CHECK(e&&layout_tool_id(e->parent)>=0);
        CHECK(tool_catalog_entry(layout_tool_id(e->parent))->kind==ToolKind::Folder);
        CHECK(tool_catalog_index(e->reference)==int(i));
        if(i>TOOL_ROOT_COUNT)all_features+=", ";all_features+=e->reference;
    }
    CHECK(parse(("shortcuts.tools="+all_features).c_str(),new_tool)&&new_tool.shortcut_count==TOOL_CHILD_COUNT);
    const int dongle_id=layout_tool_id("API Tools");
    CHECK(dongle_id>=0&&layout_tool_id("Calmati")==-1);
    CHECK(parse("tools.order=Calmati,Time,Future Tool,API Tools\ntools.hide=Calmati,Mouse\nshortcuts.tools=Calmati,API Tools,Future Tool",new_tool));
    CHECK(!strcmp(layout_tool_name(new_tool.tools[0]),"Time Tools")&&new_tool.tools[1]==dongle_id);
    CHECK(!new_tool.hidden[dongle_id]&&new_tool.hidden[layout_tool_id("Mouse")]);
    CHECK(new_tool.shortcut_count==1&&new_tool.shortcuts[0]==dongle_id);
    CHECK(parse("tools.order=Future Tool,Future Tool\ntools.hide=Future Tool",new_tool));
    CHECK(new_tool.tool_count==LAYOUT_TOOL_COUNT&&!new_tool.hidden[dongle_id]);
    CHECK(!parse("tools.order=Future Tool,Time,Time",new_tool));
    CHECK(!parse("shortcuts.tools=Future Tool,",new_tool));
#ifdef TWATCH_ADDON_SDK
    CHECK(parse("shortcuts.tools=Add-on Manager,Future Tool,addon:net.example.demo/main",new_tool)&&new_tool.shortcut_count==2);
#endif

    CHECK(parse("tools.order=Layout Manager,Time\ntools.hide=Layout Manager",new_tool));
    CHECK(!strcmp(layout_tool_name(new_tool.tools[0]),"Layout Manager"));
    CHECK(new_tool.hidden[new_tool.tools[0]]);

    // Grid values are strict and legacy partial profiles still default to 4x4.
    CHECK(parse("shortcuts.tools=Time",new_tool)&&new_tool.shortcut_grid==ShortcutGrid::Grid4x4);
    struct GridCase {const char* value;unsigned columns,rows;};
    const GridCase grids[]={{"2x2",2,2},{"3x2",2,3},{"3x3",3,3},{"4x3",3,4},{"4x4",4,4}};
    int previous_art_scale=256;
    const int expected_scales[]={224,160,144,112,96};
    unsigned grid_index=0;
    for(const auto& g:grids){
        const auto profile=std::string("shortcuts.grid=")+g.value;
        CHECK(parse(profile.c_str(),new_tool));
        CHECK(layout_shortcut_columns(new_tool.shortcut_grid)==g.columns);
        CHECK(layout_shortcut_rows(new_tool.shortcut_grid)==g.rows);
        CHECK(!strcmp(layout_shortcut_grid_name(new_tool.shortcut_grid),g.value));
        const int scale=layout_shortcut_art_scale(new_tool.shortcut_grid);
        CHECK(scale==expected_scales[grid_index++]&&scale<previous_art_scale);previous_art_scale=scale;
    }
    CHECK(layout_tile_art_scale(112,86)==112);
    CHECK(!parse("shortcuts.grid=2x3",new_tool));
    CHECK(!parse("shortcuts.grid=5x5",new_tool));
    CHECK(!parse("shortcuts.grid=",new_tool));
    CHECK(!parse("shortcuts.grid=2x2\nshortcuts.grid=3x3",new_tool));
    CHECK(new_tool.shortcut_grid==ShortcutGrid::Grid4x4);

    // Reject whole files without changing the caller's last good configuration.
    for(auto* bad:{"home.power=not_a_screen","home.power=time\nhome.power=gps",
        "tools.order=Time,Time","tools.hide=Duress,","quick.controls=gps,","quick.actions=lock,lock",
        "bad=key","home.back=none\nhome.swipe_down=none","home.back=none\nquick.actions=lock"}){
        CHECK(!parse(bad,c));CHECK(c.home[5]==HomeTarget::Settings);
    }
    // Legacy imports are canonicalized with prior navigation intact.
    std::string legacy_text="\xef\xbb\xbf# Valid direct Home shortcut targets (none disables the shortcut).\r\n"
        "  available-home-targets = none,time # old inventory\r\n"
        "available-screens=home,time\r\nhome.swipe_left=time\r\nhome.power=wifi_radio\r\n"
        "home.swipe_right=meshtastic\r\nhome.swipe_right.stack=calendar\r\n# unrelated comment";
    auto legacy_config=c;CHECK(parse(legacy_text.c_str(),legacy_config));
    std::string canonical_text;
    CHECK(layout_canonical_text(legacy_text.data(),legacy_text.size(),legacy_config,canonical_text));
    CHECK(canonical_text=="\xef\xbb\xbf" "home.swipe_left.stack = shortcuts, time\r\n"
        "home.power.stack = wifi_radio, gps, lora, bluetooth, nfc\r\n"
        "home.swipe_right.stack=calendar\r\n# unrelated comment");
    auto reloaded=c;CHECK(parse(canonical_text.c_str(),reloaded));
    for(unsigned i=0;i<3;++i){CHECK(legacy_config.stacks[i].count==reloaded.stacks[i].count);
        CHECK(!memcmp(legacy_config.stacks[i].targets,reloaded.stacks[i].targets,reloaded.stacks[i].count));}
    CHECK(parse("home.power.stack=timer\nhome.power=gps",reloaded)&&reloaded.home[5]==HomeTarget::Timer&&reloaded.stacks[2].count==1);
    CHECK(parse("home.power=gps",reloaded)&&reloaded.stacks[2].count==4);
    CHECK(parse("available-screens=home,time\navailable-home-targets=none,time\nhome.power=none\nquick.controls=\n",c));
    CHECK(!parse("available-home-targets=unregistered\nhome.power=unregistered",c));
    CHECK(c.home[5]==HomeTarget::None&&c.stacks[2].configured&&c.stacks[2].count==0&&c.control_count==0&&c.home[0]==HomeTarget::Shortcuts);
#ifdef TWATCH_ADDON_SDK
    CHECK(parse("home.power=addon:net.example.demo/main",reloaded));
    CHECK(reloaded.stacks[2].count==1&&reloaded.stacks[2].targets[0]>=LAYOUT_STACK_ADDON_BASE);
    const char* addon_legacy="home.power=addon:net.example.demo/main";
    CHECK(layout_canonical_text(addon_legacy,strlen(addon_legacy),reloaded,canonical_text));
    CHECK(canonical_text=="home.power.stack = addon:net.example.demo/main");
    CHECK(parse(canonical_text.c_str(),reloaded));
    CHECK(!parse("home.power.stack=addon:net.example.demo/main,time",reloaded));
    CHECK(!parse("home.power.stack=time,addon:net.example.demo/main",reloaded));
#endif
    std::string huge(LAYOUT_MAX_BYTES+2,'#');CHECK(!layout_parse(huge.data(),huge.size()-1,c));
    char nul[]={'a',0,'b',0};CHECK(!layout_parse(nul,3,c));

    lv_init();auto* d=lv_display_create(410,502);
    static std::array<uint16_t,410*32> buf{};
    lv_display_set_color_format(d,LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(d,buf.data(),nullptr,sizeof(buf),LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(d,[](lv_display_t* disp,const lv_area_t*,uint8_t*){lv_display_flush_ready(disp);});
    input=lv_indev_create();lv_indev_set_type(input,LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(input,[](lv_indev_t*,lv_indev_data_t* data){data->point=point;data->state=pressed?LV_INDEV_STATE_PRESSED:LV_INDEV_STATE_RELEASED;});
    lv_indev_set_mode(input,LV_INDEV_MODE_EVENT);lv_indev_set_scroll_limit(input,35);
    // SD edits must not influence initial boot.
    save("home.power=timer\n",LAYOUT_SD_DEFAULT_PATH);
    save(custom);
    auto* home=sim::create_clock();sim::initialize_screens(home);power_init();pump();
    CHECK(layout_status().source==LayoutSource::Embedded&&layout_status().flash_ready);
    CHECK(layout_config().home[5]==HomeTarget::WifiRadio);
    // Installed previous factory layout upgrades in place, retaining a backup.
    CHECK(FFat.mkdir("/Settings"));
    auto legacy=FFat.open(LAYOUT_PATH,FILE_WRITE);CHECK(legacy&&legacy.print(previous)==strlen(previous));legacy.close();
    layout_load();tools_screen_apply_layout();
    CHECK(layout_status().source==LayoutSource::Internal);
    CHECK(sim_ffat_files[LAYOUT_PATH]->find("Tools Manager, Layout Manager, Add-on Manager, Task Manager")!=std::string::npos);
    CHECK(*sim_ffat_files["/Settings/layout.bak"]==previous);
    for(unsigned i=0;i<layout_config().tool_count;++i)CHECK(!strcmp(layout_tool_name(layout_config().tools[i]),expected[i]));
    CHECK(layout_restore_defaults()==LayoutResult::Ok);
    // Simulate an installed legacy profile on first boot after the Power reorder.
    const char* old_power="# legacy profile\nhome.power = gps # previous default\nshortcuts.tools=Scanner,Pager\n";
    Preferences migration;CHECK(migration.begin("layout_nav",false));migration.remove("power_v2");migration.end();
    auto old_file=FFat.open(LAYOUT_PATH,FILE_WRITE);CHECK(old_file&&old_file.print(old_power)==strlen(old_power));old_file.close();
    layout_load();CHECK(layout_config().home[5]==HomeTarget::WifiRadio);
    CHECK(*sim_ffat_files["/Settings/layout.bak"]==old_power);
    CHECK(*sim_ffat_files[LAYOUT_PATH]=="# legacy profile\nhome.power.stack = wifi_radio, gps, lora, bluetooth, nfc # previous default\nshortcuts.tools=Scanner,Pager\n");
    CHECK(layout_config().shortcut_count==2);
    // New explicit selection of GPS is still supported and survives reload.
    CHECK(layout_save_text("home.power=gps",strlen("home.power=gps"))==LayoutResult::Ok);
    layout_load();CHECK(layout_config().home[5]==HomeTarget::Gps);
    CHECK(layout_restore_defaults()==LayoutResult::Ok);
    // Removed tool names never disable an unrelated or newly renamed tool.
    Preferences prefs;CHECK(prefs.begin("tool_policy",false));
    prefs.putString("disabled","\nCalmati\nFuture Tool\nAPI Tools\n");prefs.end();
    tool_policy_load();
    CHECK(!tool_policy_enabled("API Tools"));
    CHECK(!tool_policy_set("Calmati",false));
    CHECK(tool_policy_set("API Tools",true));tool_policy_load();
    CHECK(tool_policy_enabled("API Tools"));
    CHECK(prefs.begin("tool_policy",true));
    CHECK(!std::strstr(prefs.getString("disabled","").c_str(),"Calmati"));
    CHECK(!std::strstr(prefs.getString("disabled","").c_str(),"Future Tool"));prefs.end();
    CHECK(prefs.begin("tool_policy",false));
    prefs.putString("disabled","\nDeauth\ntool:wifi/networks\n");prefs.end();tool_policy_load();
    CHECK(!tool_policy_enabled("tool:wifi-audit/deauth")&&!tool_policy_enabled("tool:wifi-audit/networks")&&tool_policy_enabled("WiFi"));
    CHECK(tool_policy_set("tool:wifi-audit/deauth",true)&&tool_policy_set("tool:wifi-audit/networks",true));
    const ToolPolicyChange invalid[]={{"Mic Rec",true,false},{"Tools Manager",true,false}};
    CHECK(tool_policy_apply(invalid,2)==ToolPolicyApplyResult::Invalid&&tool_policy_configured_enabled("Mic Rec"));
    const ToolPolicyChange stale[]={{"Mic Rec",false,true},{"Pager",true,false}};
    CHECK(tool_policy_apply(stale,2)==ToolPolicyApplyResult::Conflict&&tool_policy_configured_enabled("Pager"));

    // Policy is independent of profile and rejects starts even via service APIs.
    tools_screen_show();pump();
    auto* tm=label(lv_screen_active(),"Tools Manager");CHECK(tm);
    CHECK(bpa_start()&&bpa_is_running());
    lv_obj_send_event(lv_obj_get_parent(tm),LV_EVENT_CLICKED,nullptr);pump();
    CHECK(tools_manager_is_active());
    lv_obj_t* air=nullptr;
    auto* policy_list=lv_obj_get_child(lv_screen_active(),0);
    for(unsigned i=0;i<lv_obj_get_child_count(policy_list);++i){
        auto* row=lv_obj_get_child(policy_list,i);
        if(lv_obj_check_type(row,&lv_checkbox_class)&&!strcmp(lv_checkbox_get_text(row),"BLE Audit"))air=row;
    }
    CHECK(air&&lv_obj_has_state(air,LV_STATE_CHECKED));
    lv_obj_clear_state(air,LV_STATE_CHECKED);lv_obj_send_event(air,LV_EVENT_VALUE_CHANGED,nullptr);pump();
    CHECK(tool_policy_enabled("BLE Audit")&&bpa_is_running()); // draft only
    auto* refresh=label(lv_screen_active(),"Refresh");CHECK(refresh);
    lv_obj_send_event(lv_obj_get_parent(refresh),LV_EVENT_CLICKED,nullptr);pump();
    CHECK(tool_policy_enabled("BLE Audit")&&bpa_is_running());
    air=nullptr;policy_list=lv_obj_get_child(lv_screen_active(),0);
    for(unsigned i=0;i<lv_obj_get_child_count(policy_list);++i){
        auto* row=lv_obj_get_child(policy_list,i);
        if(lv_obj_check_type(row,&lv_checkbox_class)&&!strcmp(lv_checkbox_get_text(row),"BLE Audit"))air=row;
    }
    CHECK(air&&lv_obj_has_state(air,LV_STATE_CHECKED));
    lv_obj_clear_state(air,LV_STATE_CHECKED);lv_obj_send_event(air,LV_EVENT_VALUE_CHANGED,nullptr);pump();
    auto* policy_apply_label=label(lv_screen_active(),"Apply");CHECK(policy_apply_label);
    lv_obj_send_event(lv_obj_get_parent(policy_apply_label),LV_EVENT_CLICKED,nullptr);pump();
    CHECK(!tool_policy_enabled("BLE Audit")&&!bpa_is_running()&&!bpa_start());
    tool_policy_load();CHECK(!tool_policy_enabled("BLE Audit"));
    CHECK(!tool_policy_set("Tools Manager",false));
    CHECK(!tool_policy_set("Memory Details",false));
    CHECK(tools_manager_back());pump();
    auto* air_tile=label(lv_screen_active(),"BLE Audit");CHECK(air_tile&&lv_obj_has_flag(lv_obj_get_parent(air_tile),LV_OBJ_FLAG_HIDDEN));
    CHECK(layout_restore_defaults()==LayoutResult::Ok&&!tool_policy_enabled("BLE Audit"));
    CHECK(tool_policy_set("BLE Audit",true)&&tool_policy_enabled("BLE Audit"));
    CHECK(!lv_obj_has_flag(lv_obj_get_parent(air_tile),LV_OBJ_FLAG_HIDDEN));
    sim::show_home();pump();

    // On-watch editor selection is persistent without overwriting other layout keys.
    const char* custom_power="home.power=timer\nshortcuts.tools=Time\navailable-home-targets=none,time";
    CHECK(layout_save_text(custom_power,strlen(custom_power))==LayoutResult::Ok);
    std::string cleaned_layout;CHECK(layout_active_text(cleaned_layout));
    CHECK(cleaned_layout=="home.power.stack = timer\nshortcuts.tools=Time\n");
    std::string favorites;
    for(unsigned i=0;i<17;++i){if(i)favorites+=", ";favorites+=layout_tool_name(i);}
    CHECK(layout_set_shortcuts(favorites.c_str())==LayoutResult::Ok);
    CHECK(layout_config().shortcut_count==17&&layout_config().home[5]==HomeTarget::Timer);
    layout_load();CHECK(layout_config().shortcut_count==17&&layout_config().home[5]==HomeTarget::Timer);
    sim::show_home();pump();swipe(330,250,-240,0);CHECK(tool_shortcuts_active());
    CHECK(lv_obj_get_child_count(lv_screen_active())==17); // 16 tiles + page indicator
    swipe(330,250,-240,0);CHECK(tool_shortcuts_active());
    CHECK(lv_obj_get_child_count(lv_screen_active())==2); // final tile + page indicator
    swipe(330,250,-240,0);CHECK(time_screen_is_active());
    sim::back_button_hold();pump();CHECK(lv_screen_active()==home);
    // Every grid uses the same ordered list, with correctly sized tiles and pages.
    for(const auto& g:grids){
        CHECK(layout_set_shortcuts(favorites.c_str(),g.value)==LayoutResult::Ok);
        layout_load();
        const unsigned capacity=g.columns*g.rows,pages=(17+capacity-1)/capacity;
        CHECK(layout_shortcut_capacity(layout_config().shortcut_grid)==capacity);
        CHECK(layout_config().shortcut_count==17&&layout_config().home[5]==HomeTarget::Timer);
        CHECK(layout_set_shortcuts(favorites.c_str())==LayoutResult::Ok); // list-only APIs preserve grid
        CHECK(layout_shortcut_capacity(layout_config().shortcut_grid)==capacity);
        sim::show_home();pump();CHECK(tool_shortcuts_show_first());pump();
        for(unsigned page=0;page<pages;++page){
            const unsigned count=std::min(capacity,17-page*capacity);
            auto* screen=lv_screen_active();
            CHECK(lv_obj_get_child_count(screen)==count+1);
            const auto indicator=std::to_string(page+1)+" / "+std::to_string(pages);
            CHECK(label(screen,indicator.c_str()));
            for(unsigned slot=0;slot<count;++slot){
                auto* tile=lv_obj_get_child(screen,slot);
                CHECK(label(tile,layout_tool_name(page*capacity+slot)));
                CHECK(lv_obj_get_width(tile)==int((352-5*(g.columns-1))/g.columns));
                CHECK(lv_obj_get_height(tile)==int((386-6*(g.rows-1))/g.rows));
                CHECK(lv_obj_get_x(tile)==29+int(slot%g.columns)*(lv_obj_get_width(tile)+5));
                CHECK(lv_obj_get_y(tile)==63+int(slot/g.columns)*(lv_obj_get_height(tile)+6));
                if(!strcmp(layout_tool_name(page*capacity+slot),"Time Tools")){
                    auto* caption=label(tile,"Time Tools");CHECK(caption&&lv_obj_get_child_count(tile)==2);
                    auto* art=lv_obj_get_child(tile,lv_obj_get_child(tile,0)==caption?1:0);
                    CHECK(lv_obj_get_width(art)==(180*layout_shortcut_art_scale(layout_config().shortcut_grid)+128)/256);
                }
            }
            CHECK(tool_shortcuts_page_step(true)==(page+1<pages));pump();
        }
        for(unsigned page=pages-1;page>0;--page){CHECK(tool_shortcuts_page_step(false));pump();}
        CHECK(!tool_shortcuts_page_step(false));
        CHECK(tool_shortcuts_show_last());pump();
        CHECK(label(lv_screen_active(),(std::to_string(pages)+" / "+std::to_string(pages)).c_str()));
        sim::show_home();pump();
    }
    CHECK(layout_set_shortcuts(favorites.c_str(),"2x3")==LayoutResult::InvalidFile);
    CHECK(layout_config().shortcut_grid==ShortcutGrid::Grid4x4);
    // Explicit shortcuts expand to every page in either direction, including
    // return from a child launched on the last page.
    std::string paged;
    for(unsigned i=0;i<16;++i){if(i)paged+=", ";paged+=layout_tool_name(i);}
    paged+=", tool:api/adsb";
    std::string shortcut_profile="home.power=timer\nhome.swipe_left.stack=shortcuts,time,calendar\nshortcuts.tools="+paged;
    CHECK(layout_save_text(shortcut_profile.c_str(),shortcut_profile.size())==LayoutResult::Ok);
    sim::show_home();pump();swipe(330,250,-240,0);CHECK(tool_shortcuts_active()&&layout_stack_active());
    CHECK(lv_obj_get_child_count(lv_screen_active())==17);
    swipe(330,250,-240,0);CHECK(tool_shortcuts_active()&&label(lv_screen_active(),"2 / 2"));
    auto* last_page_adsb=label(lv_screen_active(),"ADS-B Radar");CHECK(last_page_adsb);
    lv_obj_send_event(lv_obj_get_parent(last_page_adsb),LV_EVENT_CLICKED,nullptr);pump();
    CHECK(adsb_screen_is_active()&&!layout_stack_active());
    CHECK(api_tools_screen_back()&&tool_shortcuts_active()&&layout_stack_active());pump();
    CHECK(label(lv_screen_active(),"2 / 2"));
    swipe(330,250,-240,0);CHECK(time_screen_is_active()&&layout_stack_active());
    CHECK(layout_stack_step(true)&&calendar_screen_is_active());pump();
    CHECK(layout_stack_step(false)&&time_screen_is_active());pump();
    CHECK(layout_stack_step(false)&&tool_shortcuts_active()&&label(lv_screen_active(),"2 / 2"));pump();
    CHECK(layout_stack_step(false)&&tool_shortcuts_active()&&label(lv_screen_active(),"1 / 2"));pump();
    CHECK(layout_stack_step(false)&&lv_screen_active()==home);pump();

    shortcut_profile="home.swipe_left=shortcuts\nshortcuts.tools="+paged;
    CHECK(layout_save_text(shortcut_profile.c_str(),shortcut_profile.size())==LayoutResult::Ok);
    sim::show_home();pump();swipe(330,250,-240,0);CHECK(tool_shortcuts_active()&&layout_stack_active());
    swipe(330,250,-240,0);CHECK(tool_shortcuts_active()&&label(lv_screen_active(),"2 / 2"));
    swipe(330,250,-240,0);CHECK(lv_screen_active()==home);

    shortcut_profile="home.swipe_right.stack=shortcuts,calendar\nshortcuts.tools="+paged;
    CHECK(layout_save_text(shortcut_profile.c_str(),shortcut_profile.size())==LayoutResult::Ok);
    sim::show_home();pump();swipe(90,250,240,0);CHECK(tool_shortcuts_active()&&label(lv_screen_active(),"1 / 2"));
    swipe(90,250,240,0);CHECK(tool_shortcuts_active()&&label(lv_screen_active(),"2 / 2"));
    swipe(90,250,240,0);CHECK(calendar_screen_is_active());
    CHECK(layout_stack_step(false)&&tool_shortcuts_active()&&label(lv_screen_active(),"2 / 2"));pump();
    sim::show_home();pump();

    const char* empty_shortcuts="home.swipe_left.stack=shortcuts,calendar\nshortcuts.tools=";
    CHECK(layout_save_text(empty_shortcuts,strlen(empty_shortcuts))==LayoutResult::Ok);
    sim::show_home();pump();swipe(330,250,-240,0);CHECK(calendar_screen_is_active()&&layout_stack_active());
    CHECK(layout_stack_step(false)&&lv_screen_active()==home);pump();
    CHECK(layout_save_text(custom_power,strlen(custom_power))==LayoutResult::Ok);
    CHECK(layout_set_shortcuts("Recent Tools")==LayoutResult::Ok);
    sim::show_home();pump();CHECK(tool_shortcuts_show_first());
    auto* recent_shortcut=label(lv_screen_active(),"Recent Tools");CHECK(recent_shortcut);
    lv_obj_send_event(lv_obj_get_parent(recent_shortcut),LV_EVENT_CLICKED,nullptr);pump();
    CHECK(recent_tools_active()&&recent_tools_back()&&tool_shortcuts_active());pump();
    CHECK(layout_set_shortcuts("Tools Manager, Layout Manager")==LayoutResult::Ok);
    layout_load();CHECK(layout_config().shortcuts[0]==LAYOUT_TOOLS_MANAGER_SHORTCUT);
    sim::show_home();pump();CHECK(tool_shortcuts_show_first());
    auto* manager_shortcut=label(lv_screen_active(),"Tools Manager");CHECK(manager_shortcut);
    lv_obj_send_event(lv_obj_get_parent(manager_shortcut),LV_EVENT_CLICKED,nullptr);pump();
    CHECK(tools_manager_is_active());
    CHECK(tools_manager_back()&&tool_shortcuts_active());pump();
    CHECK(layout_set_shortcuts("GPS,tool:gps/status,tool:gps/car,tool:gps/map,tool:gps/waypoints,tool:gps/track,tool:gps/savedplaces")==LayoutResult::Ok);
    sim::show_home();pump();CHECK(tool_shortcuts_show_first());pump();
    for(unsigned i=0;i<sizeof(gps_icons)/sizeof(gps_icons[0]);++i){
        auto id=gps_icons[i];
        CHECK(gps_icon_on_tile(label(lv_screen_active(),tool_catalog_entry(unsigned(id))->label),id,true));
    }
    CHECK(layout_set_shortcuts("tool:api/adsb, tool:gps/map, tool:gps/car")==LayoutResult::Ok);
    layout_load();CHECK(layout_config().shortcut_count==3);
    sim::show_home();pump();CHECK(tool_shortcuts_show_first());
    auto* adsb_tile=label(lv_screen_active(),"ADS-B Radar");CHECK(adsb_tile);
    lv_obj_send_event(lv_obj_get_parent(adsb_tile),LV_EVENT_CLICKED,nullptr);pump();
    CHECK(adsb_screen_is_active()&&!adsb_is_running()&&!gps_manager_has_owner(GpsClient::Adsb));
    CHECK(api_tools_screen_back()&&tool_shortcuts_active());pump();
    auto* map_tile=label(lv_screen_active(),"Maps");CHECK(map_tile);
    lv_obj_send_event(lv_obj_get_parent(map_tile),LV_EVENT_CLICKED,nullptr);pump();
    CHECK(map_screen_is_active()&&gps_manager_has_owner(GpsClient::Map));
    CHECK(map_screen_gps_back()&&tool_shortcuts_active());CHECK(!gps_manager_has_owner(GpsClient::Map));
    // The same child destinations opened inside a folder still return to their parent.
    sim::show_home();pump();tools_screen_show();pump();
    CHECK(tool_catalog_open(ToolId::Api)&&api_tools_screen_is_active());
    CHECK(tool_catalog_open_from_folder(ToolId::Adsb)&&adsb_screen_is_active());
    CHECK(api_tools_screen_back()&&api_tools_screen_is_active());
    CHECK(api_tools_screen_back()&&tools_screen_is_active());
    CHECK(tool_catalog_open(ToolId::Gps)&&tool_folder_active());
    CHECK(tool_catalog_open_from_folder(ToolId::Map)&&map_screen_is_active());pump();
    CHECK(gps_manager_has_owner(GpsClient::Map));
    CHECK(map_screen_gps_back()&&tool_folder_active());CHECK(!gps_manager_has_owner(GpsClient::Map));
    CHECK(tool_folder_back()&&tools_screen_is_active());
    tools_screen_show();pump();
    auto* gps_root=label(lv_screen_active(),"GPS");CHECK(gps_icon_on_tile(gps_root,ToolId::Gps,false));
    lv_obj_send_event(lv_obj_get_parent(gps_root),LV_EVENT_CLICKED,nullptr);pump();CHECK(tool_folder_active());
    for(unsigned i=1;i<sizeof(gps_icons)/sizeof(gps_icons[0]);++i){
        auto id=gps_icons[i];
        CHECK(gps_icon_on_tile(label(lv_screen_active(),tool_catalog_entry(unsigned(id))->label),id,true));
    }
    auto* status_tile=label(lv_screen_active(),"GPS Status");
    lv_obj_send_event(lv_obj_get_parent(status_tile),LV_EVENT_CLICKED,nullptr);pump();
    CHECK(gps_screen_is_active());sim::back_button_click();pump();CHECK(tool_folder_active());
    sim::back_button_click();pump();CHECK(tools_screen_is_active());
    for(unsigned i=1;i<sizeof(gps_icons)/sizeof(gps_icons[0]);++i)recent_tools_note(unsigned(gps_icons[i]));
    recent_tools_show();pump();CHECK(recent_tools_active());
    for(unsigned i=1;i<sizeof(gps_icons)/sizeof(gps_icons[0]);++i){
        auto id=gps_icons[i];
        CHECK(gps_icon_on_tile(label(lv_screen_active(),tool_catalog_entry(unsigned(id))->label),id,true));
    }
    auto* recent_map=label(lv_screen_active(),"Maps");CHECK(recent_map);
    auto* recent_map_tile=lv_obj_get_parent(recent_map);
    auto* recent_map_icon=lv_obj_get_child(recent_map_tile,1);
    CHECK(lv_obj_check_type(recent_map_icon,&lv_image_class)&&lv_image_get_scale(recent_map_icon)>256);
    CHECK(recent_tools_back()&&tools_screen_is_active());pump();
    CHECK(tool_policy_protected("Bluetooth")&&!tool_policy_set("Bluetooth",false));
    CHECK(tool_catalog_open(ToolId::Bluetooth)&&bluetooth_screen_is_active());
    auto* bt_screen=lv_screen_active();
    bluetooth_screen_set_powered(true);CHECK(bluetooth_manager_manual_powered()&&!ble_scan_active());
    bluetooth_screen_set_powered(false);CHECK(!bluetooth_manager_powered());
    tools_screen_show();bluetooth_screen_show();CHECK(lv_screen_active()==bt_screen);
    tools_screen_show();
    CHECK(tool_policy_protected("WiFi")&&!tool_policy_set("WiFi",false));
    CHECK(tool_catalog_open(ToolId::Wifi)&&wifi_screen_is_active());
    auto* wifi_root=lv_screen_active();wifi_radio_screen_show();CHECK(lv_screen_active()==wifi_root);
    CHECK(tool_catalog_open(ToolId::Networks)&&wifi_lan_screen_is_active()&&!wifi_radio_screen_is_active());
    CHECK(wifi_lan_screen_back()&&wifi_audit_screen_is_active());CHECK(tool_catalog_open(ToolId::Diagnostics)&&wifi_diagnostics_screen_is_active());
    CHECK(wifi_diagnostics_screen_back()&&wifi_audit_screen_is_active());CHECK(tool_catalog_open(ToolId::WifiAudit)&&wifi_audit_screen_is_active());
    CHECK(label(lv_screen_active(),"WiFi Networks / LAN")&&label(lv_screen_active(),"WiFi Network Diagnostics"));
    CHECK(label(lv_screen_active(),"Evil Twin")&&label(lv_screen_active(),"Pwn")&&label(lv_screen_active(),"Deauth")&&label(lv_screen_active(),"ARP MitM")&&label(lv_screen_active(),"WPA3 SAE"));
    CHECK(tool_policy_set("tool:wifi-audit/deauth",false));CHECK(!tool_catalog_open(ToolId::Deauth));
    CHECK(tool_policy_set("WiFi Audit",false)&&!tool_policy_enabled("tool:wifi-audit/pwn")&&tool_policy_enabled("WiFi"));
    CHECK(!tool_catalog_open(ToolId::Networks)&&!tool_catalog_open(ToolId::Diagnostics));
    CHECK(tool_policy_set("WiFi Audit",true)&&!tool_policy_enabled("tool:wifi-audit/deauth"));CHECK(tool_policy_set("tool:wifi-audit/deauth",true));
    tools_screen_show();
    CHECK(tool_catalog_open(ToolId::Meshtastic)&&meshtastic_screen_is_active());
    lora_screen_set_powered(true);CHECK(meshtastic_is_active());
    CHECK(tool_policy_set("Meshtastic",false)&&!meshtastic_is_active());
    CHECK(!tool_catalog_open(ToolId::Meshtastic));
    lora_screen_set_powered(true);CHECK(!meshtastic_is_active());
    CHECK(tool_policy_set("Meshtastic",true));
    tools_screen_show();
    CHECK(tool_catalog_open(ToolId::Lora));CHECK(lora_radio_screen_is_active()&&!subghz_active());
    CHECK(label(lv_screen_active(),"LoRa TX"));CHECK(lora_radio_screen_back());
    CHECK(tool_catalog_open(ToolId::Nfc));CHECK(tool_folder_active());
    CHECK(label(lv_screen_active(),"NFC Reader")&&label(lv_screen_active(),"NFC Writer")&&label(lv_screen_active(),"NFC Memory")&&label(lv_screen_active(),"Saved Tags")&&label(lv_screen_active(),"NFC Diagnostics"));
    CHECK(!label(lv_screen_active(),"MIFARE Audit")&&!label(lv_screen_active(),"Emulator"));
    CHECK(!tool_catalog_open_from_folder(ToolId::Mifare)&&!tool_catalog_open_from_folder(ToolId::NfcEmulator));
    CHECK(tool_catalog_open_from_folder(ToolId::NfcWriter)&&nfc_write_screen_is_active());
    CHECK(!strcmp(screen_owner_get(lv_screen_active()).tool,"tool:nfc/writer"));
    nfc_tools_return();CHECK(tool_folder_active());
    CHECK(tool_catalog_open_from_folder(ToolId::NfcMemory)&&nfc_memory_screen_is_active());
    CHECK(!strcmp(screen_owner_get(lv_screen_active()).tool,"tool:nfc/memory"));
    nfc_tools_return();CHECK(tool_folder_active());
    CHECK(tool_catalog_open_from_folder(ToolId::NfcDiagnostics)&&nfc_diagnostics_screen_is_active());
    CHECK(nfc_diagnostics_screen_back()&&tool_folder_active());
    CHECK(tool_policy_set("tool:nfc/writer",false)&&!tool_catalog_open_from_folder(ToolId::NfcWriter));
    CHECK(tool_policy_set("tool:nfc/writer",true));
    CHECK(tool_folder_back());
    CHECK(tool_catalog_open(ToolId::BleAudit));CHECK(tool_folder_active());
    CHECK(label(lv_screen_active(),"Advertisement Audit")&&label(lv_screen_active(),"GATT Explorer"));
    CHECK(tool_folder_back());
    // Individual child switches live in Tools Manager, not the top-level grid.
    tools_manager_show();pump();
    lv_obj_t* adsb_box=nullptr;
    unsigned child_switches=0;
    policy_list=lv_obj_get_child(lv_screen_active(),0);
    for(unsigned i=0;i<lv_obj_get_child_count(policy_list);++i){
        auto* row=lv_obj_get_child(policy_list,i);
        if(!lv_obj_check_type(row,&lv_checkbox_class))continue;
        const char* text=lv_checkbox_get_text(row);
        if(strstr(text," / "))++child_switches;
        if(!strcmp(text,"API Tools / ADS-B Radar"))adsb_box=row;
    }
    CHECK(child_switches>=TOOL_CHILD_COUNT-2&&adsb_box&&lv_obj_has_state(adsb_box,LV_STATE_CHECKED));
    lv_obj_clear_state(adsb_box,LV_STATE_CHECKED);lv_obj_send_event(adsb_box,LV_EVENT_VALUE_CHANGED,nullptr);pump();
    CHECK(tool_policy_configured_enabled("tool:api/adsb"));
    policy_apply_label=label(lv_screen_active(),"Apply");CHECK(policy_apply_label);lv_obj_send_event(lv_obj_get_parent(policy_apply_label),LV_EVENT_CLICKED,nullptr);pump();
    CHECK(!tool_policy_configured_enabled("tool:api/adsb")&&!tool_policy_enabled("tool:api/adsb"));
    CHECK(tool_policy_enabled("tool:api/dongle")&&tool_policy_enabled("API Tools"));
    tool_policy_load();CHECK(!tool_policy_enabled("tool:api/adsb"));
    CHECK(!tool_catalog_open(ToolId::Adsb)&&!tool_catalog_open_from_folder(ToolId::Adsb));
    CHECK(tool_catalog_open(ToolId::Api));pump();
    auto* hidden_adsb=label(lv_screen_active(),"ADS-B Radar (Internet)");
    CHECK(hidden_adsb&&lv_obj_has_flag(lv_obj_get_parent(hidden_adsb),LV_OBJ_FLAG_HIDDEN));
    CHECK(!lv_obj_has_flag(lv_obj_get_parent(label(lv_screen_active(),"T-Dongle-C5 (LAN)")),LV_OBJ_FLAG_HIDDEN));
    CHECK(tool_shortcuts_show_first()&&!label(lv_screen_active(),"ADS-B Radar"));
    CHECK(tool_policy_set("API Tools",false));
    CHECK(!tool_policy_enabled("tool:api/dongle")&&tool_policy_configured_enabled("tool:api/dongle"));
    CHECK(tool_policy_set("tool:api/dongle",false));
    CHECK(tool_policy_set("tool:api/adsb",true));
    CHECK(!tool_policy_enabled("tool:api/adsb")&&tool_policy_configured_enabled("tool:api/adsb"));
    tool_policy_load();
    CHECK(tool_policy_set("API Tools",true));
    CHECK(tool_policy_enabled("tool:api/adsb")&&!tool_policy_enabled("tool:api/dongle"));
    CHECK(tool_policy_set("tool:api/dongle",true));
    CHECK(tool_policy_set("tool:gps/car",false));
    CHECK(tool_catalog_open(ToolId::Gps)&&!label(lv_screen_active(),"Car Finder"));
    CHECK(label(lv_screen_active(),"Maps")&&!tool_catalog_open_from_folder(ToolId::Car));
    CHECK(tool_policy_set("tool:gps/car",true));
    CHECK(tool_policy_set("tool:time/timer",false));
    CHECK(tool_catalog_open(ToolId::Time));
    auto* hidden_timer=label(lv_screen_active(),"Timer");
    CHECK(hidden_timer&&lv_obj_has_flag(lv_obj_get_parent(hidden_timer),LV_OBJ_FLAG_HIDDEN));
    CHECK(!tool_catalog_open(ToolId::Timer)&&tool_policy_enabled("tool:time/alarm"));
    sim::show_home();layout_open_home(HomeInput::Power);CHECK(lv_screen_active()==home);
    CHECK(tool_policy_set("tool:time/timer",true));
    CHECK(tool_policy_set("API Tools",false));CHECK(!tool_catalog_open(adsb_feature));
    sim::show_home();pump();CHECK(tool_shortcuts_show_first());
    CHECK(!label(lv_screen_active(),"ADS-B Radar"));
    CHECK(layout_config().shortcut_count==3); // dormant selection retained
    CHECK(tool_policy_set("API Tools",true));
    CHECK(layout_save_text("tools.hide=API Tools\nshortcuts.tools=tool:api/adsb",strlen("tools.hide=API Tools\nshortcuts.tools=tool:api/adsb"))==LayoutResult::Ok);
    CHECK(!tool_catalog_available(adsb_feature));CHECK(!tool_shortcuts_show_first());
    CHECK(layout_save_text(custom_power,strlen(custom_power))==LayoutResult::Ok);
    sim::show_home();pump();
    // Toggle all off from the same persisted config and skip empty pages.
    CHECK(layout_set_shortcuts("")==LayoutResult::Ok);
    swipe(330,250,-240,0);CHECK(time_screen_is_active());
    sim::back_button_hold();pump();CHECK(lv_screen_active()==home);
    CHECK(layout_restore_defaults()==LayoutResult::Ok);
    std::string everything=all_features+", Tools Manager";
    for(unsigned i=0;i<LAYOUT_TOOL_COUNT;++i){everything+=", ";everything+=layout_tool_name(i);}
#ifdef TWATCH_ADDON_SDK
    everything+=", Add-on Manager";
    for(unsigned i=0;i<LAYOUT_ADDON_MAX;++i){
        everything+=", addon:net.example.longname"+std::to_string(i)+"/long-tool-name";
    }
#endif
    CHECK(layout_set_shortcuts(everything.c_str())==LayoutResult::Ok);
    layout_load();
#ifdef TWATCH_ADDON_SDK
    CHECK(layout_config().shortcut_count==LAYOUT_SHORTCUT_COUNT);
#else
    CHECK(layout_config().shortcut_count==LAYOUT_TOOL_COUNT+TOOL_CHILD_COUNT+1);
#endif
    CHECK(layout_restore_defaults()==LayoutResult::Ok);
    layout_manager_screen_show();pump();
    auto* config_favorites=label(lv_screen_active(),"Configure home shortcuts");CHECK(config_favorites);
    lv_obj_send_event(lv_obj_get_parent(config_favorites),LV_EVENT_CLICKED,nullptr);pump();
    auto* save_favorites=label(lv_screen_active(),"Save shortcuts");CHECK(save_favorites);
    lv_obj_t* grid_selector=nullptr;
    for(unsigned i=0;i<lv_obj_get_child_count(lv_screen_active());++i){
        auto* obj=lv_obj_get_child(lv_screen_active(),i);
        if(lv_obj_check_type(obj,&lv_dropdown_class))grid_selector=obj;
    }
    CHECK(grid_selector&&lv_dropdown_get_selected(grid_selector)==0);
    lv_dropdown_set_selected(grid_selector,unsigned(ShortcutGrid::Grid3x2));
    for(unsigned i=0;i<lv_obj_get_child_count(lv_screen_active());++i){
        auto* obj=lv_obj_get_child(lv_screen_active(),i);
        if(lv_obj_check_type(obj,&lv_checkbox_class))lv_obj_clear_state(obj,LV_STATE_CHECKED);
    }
    lv_obj_t* feature_box=nullptr;
    for(unsigned i=0;i<lv_obj_get_child_count(lv_screen_active());++i){
        auto* obj=lv_obj_get_child(lv_screen_active(),i);
        if(lv_obj_check_type(obj,&lv_checkbox_class)&&strstr(lv_checkbox_get_text(obj),"ADS-B Radar"))feature_box=obj;
    }
    for(unsigned i=0;i<lv_obj_get_child_count(lv_screen_active());++i){
        auto* obj=lv_obj_get_child(lv_screen_active(),i);
        if(lv_obj_check_type(obj,&lv_checkbox_class)){
            auto* t=lv_checkbox_get_text(obj);
            CHECK(!strstr(t,"Survey History")&&!strstr(t,"LoRa TX")&&!strstr(t,"NDEF Write"));
        }
    }
    CHECK(feature_box);lv_obj_add_state(feature_box,LV_STATE_CHECKED);
    lv_obj_send_event(lv_obj_get_parent(save_favorites),LV_EVENT_CLICKED,nullptr);pump();
    CHECK(layout_manager_screen_is_active()&&layout_config().shortcut_count==1);
    CHECK(layout_config().shortcut_grid==ShortcutGrid::Grid3x2);
    CHECK(layout_config().shortcuts[0]==LAYOUT_CHILD_BASE+adsb_feature-TOOL_ROOT_COUNT);
    CHECK(layout_set_shortcuts("")==LayoutResult::Ok);

    layout_load();CHECK(layout_config().shortcut_count==0);
    CHECK(layout_restore_defaults()==LayoutResult::Ok);

    // Manager tools are reached through Tools. Settings keeps only system controls.
    settings_screen_show();pump();
    CHECK(!label(lv_screen_active(),"Import layout from SD"));
    CHECK(!label(lv_screen_active(),"Layout Manager") && !label(lv_screen_active(),"Add-on Manager"));
    tools_screen_show();pump();
    auto* shortcut=label(lv_screen_active(),"Layout Manager");CHECK(shortcut);
    lv_obj_send_event(lv_obj_get_parent(shortcut),LV_EVENT_CLICKED,nullptr);pump();
    CHECK(layout_manager_screen_is_active());
    sim::back_button_click();pump();CHECK(tools_screen_is_active());
    shortcut=label(lv_screen_active(),"Layout Manager");CHECK(shortcut);
    lv_obj_send_event(lv_obj_get_parent(shortcut),LV_EVENT_CLICKED,nullptr);pump();
    CHECK(layout_manager_screen_is_active());
    // Import using the real Layout Manager button; apply only after persistence.
    auto* import=label(lv_screen_active(),"Import layout from SD");CHECK(import);
    CHECK(SD.exists("/Layouts")&&SD.exists("/Settings")&&SD.exists("/Addons"));
    save(custom,"/Layouts/layout-power.txt");
    save("home.power=timer","/Layouts/layout-travel.TXT");
    save("not a layout","/Layouts/layout.bin");
    save("home.power=calendar","/Layouts/nested/hidden.txt");
    save("home.power=alarm",LAYOUT_PATH); // legacy file remains explicit
    std::vector<std::string> names;
    CHECK(layout_list_sd(names)==LayoutResult::Ok&&names.size()==5);
    CHECK(names[0]=="layout-power.txt"&&names[1]=="layout-travel.TXT"&&names.back()==LAYOUT_PATH);
    CHECK(layout_import_sd("../Settings/layout.txt")==LayoutResult::InvalidFile);
    CHECK(layout_import_sd("/Layouts/layout-power.txt")==LayoutResult::InvalidFile);
    CHECK(layout_import_sd("not-here.txt")==LayoutResult::MissingFile);
    lv_obj_send_event(lv_obj_get_parent(import),LV_EVENT_CLICKED,nullptr);pump();
    CHECK(label(lv_screen_active(),"SELECT LAYOUT")&&label(lv_screen_active(),"layout-power.txt"));
    CHECK(!label(lv_screen_active(),"layout.bin")&&!label(lv_screen_active(),"hidden.txt"));
    CHECK(layout_status().source==LayoutSource::Embedded);
    CHECK(layout_manager_screen_back());pump();
    CHECK(label(lv_screen_active(),"Import layout from SD"));
    lv_obj_send_event(lv_obj_get_parent(import),LV_EVENT_CLICKED,nullptr);pump();
    auto* named=label(lv_screen_active(),"layout-power.txt");CHECK(named);
    lv_obj_send_event(lv_obj_get_parent(named),LV_EVENT_CLICKED,nullptr);pump();
    CHECK(layout_status().source==LayoutSource::Internal);
    CHECK(FFat.exists(LAYOUT_PATH));
    CHECK(layout_import_sd("layout-travel.TXT")==LayoutResult::Ok);
    CHECK(layout_config().home[5]==HomeTarget::Timer);
    save("home.power=invalid","/Layouts/invalid.txt");
    CHECK(layout_import_sd("invalid.txt")==LayoutResult::InvalidFile);
    CHECK(layout_config().home[5]==HomeTarget::Timer);
    CHECK(layout_import_sd(LAYOUT_PATH)==LayoutResult::Ok&&layout_config().home[5]==HomeTarget::Alarm);
    CHECK(layout_import_sd("layout-power.txt")==LayoutResult::Ok&&layout_config().home[5]==HomeTarget::Settings);
    sim::show_home();pump();
    swipe(330,250,-240,0);CHECK(tools_screen_is_active());
    CHECK(!label(lv_screen_active(),"Duress"));
    CHECK(!label(lv_screen_active(),"Download"));
    auto* layout_tile=label(lv_screen_active(),"Layout Manager");
    CHECK(layout_tile&&lv_obj_get_index(lv_obj_get_parent(layout_tile))==2);
    auto* recent_tile=label(lv_screen_active(),"Recent Tools");CHECK(recent_tile&&lv_obj_get_index(lv_obj_get_parent(recent_tile))==0);
#ifdef TWATCH_ADDON_SDK
    constexpr unsigned manager_count=8;
#else
    constexpr unsigned manager_count=7;
#endif
    auto* first=label(lv_screen_active(),"Task Manager");CHECK(first&&lv_obj_get_index(lv_obj_get_parent(first))==manager_count-4);
    auto* diagnostics=label(lv_screen_active(),"Diagnostics");CHECK(diagnostics&&lv_obj_get_index(lv_obj_get_parent(diagnostics))==manager_count-3);
    auto* time=label(lv_screen_active(),"Time Tools");CHECK(time&&lv_obj_get_index(lv_obj_get_parent(time))==manager_count);
    auto* mouse=label(lv_screen_active(),"Mouse");CHECK(mouse&&lv_obj_has_flag(lv_obj_get_parent(mouse),LV_OBJ_FLAG_HIDDEN));
    auto* grid=lv_obj_get_parent(lv_obj_get_parent(first));
    auto* tools_manager=label(lv_screen_active(),"Tools Manager");CHECK(tools_manager);
    CHECK(lv_obj_get_parent(lv_obj_get_parent(tools_manager))==grid);
    CHECK(lv_obj_get_index(lv_obj_get_parent(tools_manager))==1);
    auto* memory_details=label(lv_screen_active(),"Memory Details");CHECK(memory_details);
    CHECK(lv_obj_get_index(lv_obj_get_parent(memory_details))==manager_count-2);
    auto* sd_manager=label(lv_screen_active(),"SD Manager");CHECK(sd_manager);
    CHECK(!label(lv_screen_active(),"USB SD"));
    CHECK(lv_obj_get_parent(lv_obj_get_parent(sd_manager))==grid);
    CHECK(lv_obj_get_index(lv_obj_get_parent(sd_manager))==manager_count-1);
#ifdef TWATCH_ADDON_SDK
    // Empty add-on registry: layout inventory plus Tools and Add-on Managers.
    auto* addons=label(lv_screen_active(),"Add-on Manager");CHECK(addons);
    CHECK(lv_obj_get_parent(lv_obj_get_parent(addons))==grid);
    CHECK(lv_obj_get_index(lv_obj_get_parent(addons))==3);
    CHECK(lv_obj_get_child_count(grid)==LAYOUT_TOOL_COUNT+2);
    lv_obj_send_event(lv_obj_get_parent(addons),LV_EVENT_CLICKED,nullptr);pump();
    CHECK(label(lv_screen_active(),"ADD-ON MANAGER"));
    CHECK(label(lv_screen_active(),"Publisher setup required"));
    CHECK(!label(lv_screen_active(),"Back"));
    CHECK(lv_obj_get_scroll_bottom(lv_screen_active())>0);
    CHECK(!lv_obj_has_flag(lv_obj_get_child(lv_screen_active(),1),LV_OBJ_FLAG_SCROLLABLE));
    lv_obj_scroll_to_y(lv_screen_active(),100,LV_ANIM_OFF);pump();
    CHECK(lv_obj_get_scroll_y(lv_screen_active())>0);
    CHECK(addon_manager_screen_back());pump();
    CHECK(tools_screen_is_active());
#else
    CHECK(lv_obj_get_child_count(grid)==LAYOUT_TOOL_COUNT+1);
    CHECK(!label(lv_screen_active(),"Add-on Manager"));
#endif
    lv_obj_send_event(lv_obj_get_parent(layout_tile),LV_EVENT_CLICKED,nullptr);pump();
    CHECK(layout_manager_screen_is_active());
    CHECK(!label(lv_screen_active(),"Back"));
    CHECK(lv_obj_get_scroll_bottom(lv_screen_active())>0);
    lv_obj_scroll_to_y(lv_screen_active(),100,LV_ANIM_OFF);pump();
    CHECK(lv_obj_get_scroll_y(lv_screen_active())>0);
    sim::back_button_click();pump();
    CHECK(tools_screen_is_active());

    const auto usage_before_home=recent_tools_view();
    CHECK(usage_before_home.recent_count>0);
    sim::show_home();pump();swipe(80,250,240,0);CHECK(time_screen_is_active());
    sim::show_home();pump();swipe(205,330,0,-240);CHECK(quick_controls_screen_is_active());
    auto* brightness=label(lv_screen_active(),"Brightness");CHECK(brightness);
    auto* tile=lv_obj_get_parent(brightness);CHECK(lv_obj_get_x(tile)==35&&lv_obj_get_y(tile)==76);
    auto* bluetooth=label(lv_screen_active(),"Bluetooth");CHECK(bluetooth&&lv_obj_has_flag(lv_obj_get_parent(bluetooth),LV_OBJ_FLAG_HIDDEN));
    auto* lock=label(lv_screen_active(),"Lock");CHECK(lock&&lv_obj_get_x(lv_obj_get_parent(lock))==35);
    sim::show_home();pump();swipe(205,100,0,240);CHECK(gps_screen_is_active());
    sim::show_home();pump();sim::back_button_click();CHECK(calendar_screen_is_active());
    sim::show_home();pump();sim::power_button_click();CHECK(settings_screen_is_active());
    // Custom stacks can advance/reverse and return Home at each endpoint.
    std::string original_layout;CHECK(layout_active_text(original_layout));
    const char* stack_profile="home.power.stack=calendar,tools,settings\nhome.swipe_left.stack=tools,calendar";
    CHECK(layout_save_text(stack_profile,strlen(stack_profile))==LayoutResult::Ok);
    sim::show_home();pump();sim::power_button_click();pump();CHECK(calendar_screen_is_active()&&layout_stack_active());
    sim::power_button_click();pump();CHECK(tools_screen_is_active()&&layout_stack_active());
    sim::back_button_click();pump();CHECK(calendar_screen_is_active());
    sim::back_button_click();pump();CHECK(lv_screen_active()==home&&!layout_stack_active());
    // Forward all the way through custom Power stack, including Settings.
    sim::power_button_click();pump();CHECK(calendar_screen_is_active());
    sim::power_button_click();pump();CHECK(tools_screen_is_active());
    sim::power_button_click();pump();CHECK(settings_screen_is_active());
    sim::power_button_click();pump();CHECK(lv_screen_active()==home);
    layout_open_home(HomeInput::SwipeLeft);pump();CHECK(tools_screen_is_active());
    swipe(390,250,-200,0);CHECK(calendar_screen_is_active());
    swipe(20,250,200,0);CHECK(tools_screen_is_active());
    // Neither direct Home mappings nor repeated stack traversal changes ranking or counts.
    CHECK(same_usage(usage_before_home,recent_tools_view()));
    CHECK(layout_save_text(original_layout.data(),original_layout.size())==LayoutResult::Ok);
    sim::show_home();pump();
    // Editing SD after import cannot change the active layout or boot.
    save("home.power=bad");CHECK(layout_status().source==LayoutSource::Internal);
    CHECK(layout_import_sd()==LayoutResult::InvalidFile);
    sim::show_home();pump();sim::power_button_click();CHECK(settings_screen_is_active());
    sim::show_home();pin_lock_activate();layout_open_home(HomeInput::Power);
    CHECK(lv_screen_active()==home);
    deepsleep();CHECK(power_is_asleep());power_button_down(10000);
    power_tick(15000);power_button_up(15100);
    CHECK(layout_status().source==LayoutSource::Internal);
    CHECK(layout_config().home[5]==HomeTarget::Settings);
    CHECK(lv_obj_has_flag(lv_obj_get_parent(mouse),LV_OBJ_FLAG_HIDDEN));
    CHECK(lv_obj_get_index(lv_obj_get_parent(time))==manager_count);
    CHECK(lv_obj_has_flag(lv_obj_get_parent(bluetooth),LV_OBJ_FLAG_HIDDEN));

    // A new validated file replaces internal storage, and retains previous good file.
    save("available-home-targets=none,time\nhome.power=timer\ntools.order=Time");
    CHECK(layout_import_sd()==LayoutResult::Ok);
    CHECK(layout_config().home[5]==HomeTarget::Timer&&FFat.exists("/Settings/layout.bak"));
    CHECK(!lv_obj_has_flag(lv_obj_get_parent(mouse),LV_OBJ_FLAG_HIDDEN));
    // Inject failed writes and publication; the saved configuration must survive.
    save("home.power=calendar");
    sim_ffat_fail_write=true;
    CHECK(layout_import_sd()==LayoutResult::WriteFailed&&layout_config().home[5]==HomeTarget::Timer);
    sim_ffat_fail_publish=true;
    CHECK(layout_import_sd()==LayoutResult::WriteFailed);
    layout_load();CHECK(layout_config().home[5]==HomeTarget::Timer);
    // Export current and canonical default independently. Preserve prior SD copy.
    CHECK(layout_export_sd(false)==LayoutResult::Ok);
    CHECK(*sim_sd_files[LAYOUT_SD_PATH]=="home.power.stack = timer\ntools.order=Time Tools");
    CHECK(*sim_sd_files["/Layouts/layout-power.txt"]==custom);
    CHECK(*sim_sd_files["/Layouts/layout_export.bak"]=="home.power=calendar");
    CHECK(layout_export_sd(true)==LayoutResult::Ok);
    size_t len;const auto* embedded=layout_embedded_data(len);
    CHECK(*sim_sd_files[LAYOUT_SD_DEFAULT_PATH]==std::string(embedded,len));
    // SD absence and USB ownership cannot affect internal boot; transfer is refused.
    sim::hardware.sd_ready=false;storage_media_removed();layout_load();
    CHECK(layout_status().source==LayoutSource::Internal&&layout_config().home[5]==HomeTarget::Timer);
    CHECK(layout_import_sd()==LayoutResult::NoSd&&layout_export_sd(false)==LayoutResult::NoSd);
    CHECK(layout_list_sd(names)==LayoutResult::NoSd&&names.empty());
    sim::hardware.sd_ready=true;storage_media_inserted();
    CHECK(storage_try_usb_claim());
    CHECK(layout_import_sd()==LayoutResult::NoSd&&layout_export_sd(true)==LayoutResult::NoSd);
    CHECK(layout_list_sd(names)==LayoutResult::NoSd);
    storage_usb_release();
    storage_media_inserted(); // USB ejected and local FAT remounted
    // Remote source is held in NVS, never the SD boot source.
    CHECK(!layout_remote_valid_url("ftp://host/layout.txt"));
    CHECK(!layout_remote_valid_url("https://user:pass@host/layout.txt"));
    CHECK(!layout_remote_valid_url("https://"));
    CHECK(!layout_remote_valid_url("https://host/layout.txt#fragment"));
    CHECK(!layout_remote_valid_url("https://host/layout file.txt"));
    CHECK(layout_remote_valid_url("http://192.168.1.10/layout.txt"));
    layout_manager_screen_show();pump();
    auto* url_button=label(lv_screen_active(),"Layout Source URL");CHECK(url_button);
    lv_obj_send_event(lv_obj_get_parent(url_button),LV_EVENT_CLICKED,nullptr);
    auto* url_input=textarea(lv_screen_active());CHECK(url_input);
    auto* save_url=label(lv_screen_active(),"Save URL");CHECK(save_url);
    lv_textarea_set_text(url_input,"ftp://host/layout.txt");
    lv_obj_send_event(lv_obj_get_parent(save_url),LV_EVENT_CLICKED,nullptr);
    CHECK(!*layout_remote_url());
    lv_textarea_set_text(url_input,"https://example.com/layout.txt");
    lv_obj_send_event(lv_obj_get_parent(save_url),LV_EVENT_CLICKED,nullptr);
    CHECK(!strcmp(layout_remote_url(),"https://example.com/layout.txt"));
    layout_remote_load();
    CHECK(!strcmp(layout_remote_url(),"https://example.com/layout.txt"));
    WiFi.disconnect();
    CHECK(!layout_remote_start(true)&&layout_remote_result()==LayoutRemoteResult::NoWifi);
    WiFi.begin("SIM");
    CHECK(radio_job_begin(RadioJob::Weather));
    CHECK(!layout_remote_start(true)&&layout_remote_result()==LayoutRemoteResult::RadioBusy);
    radio_job_end(RadioJob::Weather);
    CHECK(layout_remote_start(false));layout_remote_sim_pump();CHECK(layout_remote_poll()&&layout_remote_result()==LayoutRemoteResult::InternetBlocked);
    CHECK(network_access_set_enabled(true));
    // The actual Layout Manager actions start a deferred worker. Only the UI poll
    // publishes the newly persisted layout.
    layout_manager_screen_show();pump();
    auto* remote=label(lv_screen_active(),"Download layout to SD");CHECK(remote);
    auto* apply=label(lv_screen_active(),"Download & Apply Layout");CHECK(apply);
    layout_remote_sim_response("home.power=alarm");
    lv_obj_send_event(lv_obj_get_parent(remote),LV_EVENT_CLICKED,nullptr);
    CHECK(layout_remote_busy()&&layout_remote_result()==LayoutRemoteResult::Pending);
    CHECK(!layout_remote_start(true)&&!layout_remote_set_url("http://other/layout.txt"));
    CHECK(lv_obj_has_state(lv_obj_get_parent(apply),LV_STATE_DISABLED));
    CHECK(layout_manager_screen_back());CHECK(tools_screen_is_active());
    pump(); // completion service continues while the tool is not on screen
    layout_manager_screen_show();pump();
    CHECK(!lv_obj_has_state(lv_obj_get_parent(apply),LV_STATE_DISABLED));
    CHECK(layout_remote_result()==LayoutRemoteResult::Downloaded);
    CHECK(*sim_sd_files[LAYOUT_SD_PATH]=="home.power.stack = alarm");
    CHECK(layout_config().home[5]==HomeTarget::Timer);
    layout_remote_sim_response("home.power=stopwatch");
    lv_obj_send_event(lv_obj_get_parent(apply),LV_EVENT_CLICKED,nullptr);
    layout_remote_sim_pump();
    CHECK(layout_config().home[5]==HomeTarget::Timer);
    pump();
    CHECK(layout_remote_result()==LayoutRemoteResult::Applied);
    CHECK(layout_config().home[5]==HomeTarget::Stopwatch);
    layout_load();CHECK(layout_config().home[5]==HomeTarget::Stopwatch);
    // Failure paths: neither an invalid HTTP response nor an oversized,
    // truncated or invalid file may replace the SD editing copy or FFat.
    auto remote_fail=[&](const char* body,int response,bool complete,LayoutRemoteResult expect){
        layout_remote_sim_response(body,response,complete);
        if(!layout_remote_start(true))return false;
        pump();
        return layout_remote_result()==expect &&
            layout_config().home[5]==HomeTarget::Stopwatch &&
            *sim_sd_files[LAYOUT_SD_PATH]=="home.power.stack = stopwatch";
    };
    CHECK(remote_fail("home.power=alarm",302,true,LayoutRemoteResult::HttpError));
    CHECK(remote_fail("home.power=alarm",200,false,LayoutRemoteResult::Incomplete));
    CHECK(remote_fail("home.power=bad",200,true,LayoutRemoteResult::InvalidLayout));
    CHECK(remote_fail("",200,true,LayoutRemoteResult::Incomplete));
    CHECK(remote_fail(huge.c_str(),200,true,LayoutRemoteResult::TooLarge));
    layout_remote_sim_error(LayoutRemoteResult::Timeout);
    CHECK(layout_remote_start(true));pump();
    CHECK(layout_remote_result()==LayoutRemoteResult::Timeout);
    layout_remote_sim_response("home.power=alarm");
    sim::hardware.sd_ready=false;storage_media_removed();
    CHECK(!layout_remote_start(true)&&layout_remote_result()==LayoutRemoteResult::NoSd);
    sim::hardware.sd_ready=true;storage_media_inserted();
    CHECK(layout_remote_start(true));
    radio_manager_suspend(true);pump();radio_manager_suspend(false);
    CHECK(layout_remote_result()==LayoutRemoteResult::RadioBusy);
    CHECK(layout_remote_start(true));
    CHECK(storage_try_usb_claim());pump();
    CHECK(layout_remote_result()==LayoutRemoteResult::NoSd);
    storage_usb_release();storage_media_inserted();
    CHECK(layout_config().home[5]==HomeTarget::Stopwatch);
    sim_ffat_fail_write=true;
    CHECK(layout_remote_start(true));pump();
    CHECK(layout_remote_result()==LayoutRemoteResult::FlashWriteFailed);
    CHECK(layout_config().home[5]==HomeTarget::Stopwatch);
    CHECK(*sim_sd_files[LAYOUT_SD_PATH]=="home.power.stack = alarm");
    // A failed internal write leaves the validated download on SD for retry.
    CHECK(layout_import_sd()==LayoutResult::Ok&&layout_config().home[5]==HomeTarget::Alarm);
    deepsleep();CHECK(power_is_asleep());power_button_down(20000);
    power_tick(25000);power_button_up(25100);
    CHECK(!strcmp(layout_remote_url(),"https://example.com/layout.txt"));
    CHECK(layout_config().home[5]==HomeTarget::Alarm);
    CHECK(layout_remote_set_url(""));
    layout_remote_load();CHECK(!*layout_remote_url());
    // Simulate interrupted publication/corrupted internal primary; fallback to backup.
    auto recovered=FFat.open("/Settings/layout.bak",FILE_WRITE);
    recovered.print("home.power=calendar");recovered.close();
    auto corrupt=FFat.open(LAYOUT_PATH,FILE_WRITE);corrupt.print("home.power=bad");corrupt.close();
    layout_load();CHECK(layout_status().source==LayoutSource::Backup&&layout_status().invalid_internal);
    CHECK(layout_config().home[5]==HomeTarget::Calendar);
    CHECK(layout_restore_defaults()==LayoutResult::Ok);
    layout_load();CHECK(layout_status().source==LayoutSource::Embedded&&layout_config().home[5]==HomeTarget::WifiRadio);
    CHECK(!FFat.exists(LAYOUT_PATH)&&!FFat.exists("/Settings/layout.bak"));
    // Mount failure is non-destructive. Only explicit initialize can format.
    sim_ffat_files["/keep.txt"]=std::make_shared<std::string>("preserve");
    sim_ffat_available=false;layout_load();
    CHECK(!layout_status().flash_ready&&layout_status().source==LayoutSource::Embedded);
    CHECK(sim_ffat_files.count("/keep.txt"));
    CHECK(layout_save_text(custom,strlen(custom))==LayoutResult::FlashUnavailable);
    if(record_mirror::flash_contains_records()){
        CHECK(!layout_initialize_flash()&&sim_ffat_files.count("/keep.txt"));
        sim_ffat_available=true;layout_load();CHECK(layout_status().flash_ready);
    }else{
        CHECK(layout_initialize_flash()&&layout_status().flash_ready);
        CHECK(!sim_ffat_files.count("/keep.txt"));
    }
    return 0;
}

