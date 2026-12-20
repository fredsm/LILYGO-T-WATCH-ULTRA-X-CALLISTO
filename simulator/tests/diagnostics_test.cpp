#include "../../src/diagnostic_log.h"
#include "../../src/crash_history.h"
#include "../../src/startup_trace.h"
#include "../../src/fault_recovery.h"
#include "../../src/boot_recovery.h"
#include "../../src/screen_owner.h"
#include "../../src/diagnostics_manager.h"
#include "../../src/diagnostics_screen.h"
#include "../../src/memory_manager.h"
#include "../../src/task_manager.h"
#include "../../src/tools_screen.h"
#include "../../src/shortcut_registry.h"
#include "../../src/tool_policy.h"
#include "../../src/power_manager.h"
#include "../../src/sim/screens.hpp"
#include "../../src/sim/mock/hardware.hpp"
#include <array>
#include <thread>
#include <Preferences.h>
#include "../../src/flash_preferences.h"
#include <cstdio>
#include <cstring>
#define CHECK(e) do {if(!(e)){std::fprintf(stderr,"line %d: %s\n",__LINE__,#e);return 1;}}while(0)
namespace {
lv_obj_t* find_label(lv_obj_t* p,const char* value){
    if(lv_obj_check_type(p,&lv_label_class)&&strstr(lv_label_get_text(p),value))return p;
    for(unsigned i=0;i<lv_obj_get_child_count(p);++i)
        if(auto* o=find_label(lv_obj_get_child(p,i),value))return o;
    return nullptr;
}
void step(uint32_t ms){lv_tick_inc(ms);diagnostics_sim_tick();}
void finish(){diagnostics_ui_handler();diagnostics_sim_tick();}
bool open_live_reports(){
    auto* button=find_label(lv_screen_active(),"Live System Reports");if(!button)return false;
    lv_obj_send_event(lv_obj_get_parent(button),LV_EVENT_CLICKED,nullptr);
    if(!find_label(lv_screen_active(),"LIVE SYSTEM REPORTS"))return false;
    for(unsigned i=0;i<30;++i){step(160);finish();}
    return true;
}
}
int main(){
    lv_init(); auto* d=lv_display_create(410,502);
    static std::array<uint16_t,410*32> buf{};
    lv_display_set_color_format(d,LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(d,buf.data(),nullptr,sizeof(buf),LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(d,[](lv_display_t* disp,const lv_area_t*,uint8_t*){lv_display_flush_ready(disp);});
    sim_heap_mock::fail_psram=true;
    diaglog::init();
    CHECK(!diaglog::status().ready&&!diaglog::enabled(diaglog::Storage,diaglog::Level::Fatal));
    sim_heap_mock::fail_psram=false;
    // Recovery startup keeps the established boot clock instead of
    // immediately applying a saved risky clock policy. NVS is unchanged.
    sim::initialize_screens(lv_screen_active());
    Preferences cpu_pref;CHECK(cpu_pref.begin("watchpower",false));
    CHECK(cpu_pref.putUInt("cpu_mhz",80)==sizeof(uint32_t));cpu_pref.end();
    const auto boot_frequency=getCpuFrequency();
    boot_recovery_flag()=true;power_init();boot_recovery_flag()=false;finish();
    CHECK(getCpuFrequency()==boot_frequency&&!cpuAutomaticEnabled());
    CHECK(cpu_pref.begin("watchpower",true)&&cpu_pref.getUInt("cpu_mhz",0)==80);cpu_pref.end();
    auto snap=diagnostics_snapshot();CHECK(snap.ready&&snap.simulated&&snap.stalls==0);
    CHECK(snap.heap_capacity>snap.heap&&snap.heap_used==snap.heap_capacity-snap.heap);
    CHECK(snap.psram_capacity>snap.psram&&snap.psram_used==snap.psram_capacity-snap.psram);
    // Count real redraw events during interaction, not idle timer firings.
    diagnostics_set_interacting(true);
    lv_display_send_event(d,LV_EVENT_RENDER_START,nullptr);
    lv_display_send_event(d,LV_EVENT_REFR_READY,nullptr);
    step(60);
    lv_display_send_event(d,LV_EVENT_REFR_READY,nullptr);
    CHECK(diagnostics_snapshot().scroll_frames==1);
    lv_display_send_event(d,LV_EVENT_RENDER_START,nullptr);
    lv_display_send_event(d,LV_EVENT_REFR_READY,nullptr);
    snap=diagnostics_snapshot();
    CHECK(snap.scroll_frames==2&&snap.scroll_gap_ms==60&&snap.scroll_slow_gaps==1);
    diagnostics_set_interacting(false);
    lv_display_send_event(d,LV_EVENT_RENDER_START,nullptr);
    lv_display_send_event(d,LV_EVENT_REFR_READY,nullptr);
    CHECK(diagnostics_snapshot().scroll_frames==2);
    finish();
    sim::hardware.core_load[0]=22;sim::hardware.core_load[1]=87;
    CHECK(setCpuFrequencyPreference(240));step(20);finish();
    snap=diagnostics_snapshot();
    CHECK(snap.core0==22&&snap.core1==87&&snap.cpu_mhz==240);
    // An in-flight operation is visible even before a UI handler completes.
    {
        DiagScope scope(DiagStage::WardriverSD);
        step(79);CHECK(!diagnostics_snapshot().stalled);
        step(21);snap=diagnostics_snapshot();
        CHECK(snap.stalled&&snap.history_count==1&&snap.history[0].stage==DiagStage::WardriverSD);
        step(29900);CHECK(diagnostics_snapshot().history[0].duration>=30000);
    }
    finish();snap=diagnostics_snapshot();
    CHECK(!snap.stalled&&snap.history[0].recovered&&snap.max_ui_gap_ms>=30000);
    CHECK(snap.timings[static_cast<unsigned>(DiagStage::WardriverSD)].maximum==30000);
    diagnostics_scheduler_profile(BackgroundProfile::Saving,true);
    diagnostics_scheduler_wait(50,true);
    diagnostics_scheduler_wait(12,false);
    diagnostics_scheduler_slice(3,5,18);diagnostics_scheduler_slice(4);diagnostics_scheduler_slice(17);
    snap=diagnostics_snapshot();
    CHECK(snap.slices==3&&snap.max_slice_ms==17&&snap.slice_overruns==1);
    CHECK(snap.scheduler.profile==BackgroundProfile::Saving && snap.scheduler.saving_passes==1);
    CHECK(snap.scheduler.dispatched==5 && snap.scheduler.skipped==18);
    CHECK(snap.scheduler.waits==2 && snap.scheduler.signals==1);
    CHECK(snap.scheduler.last_wait_ms==12 && snap.scheduler.max_wait_ms==50);
    // Intentional sleep or shutdown does not produce false stalls.
    diagnostics_pause();step(90000);diagnostics_scheduler_wait(100,true);
    CHECK(diagnostics_snapshot().scheduler.waits==2);
    diagnostics_scheduler_slice(90000);finish();CHECK(diagnostics_snapshot().stalls==1&&diagnostics_snapshot().max_slice_ms==17);
    diagnostics_resume();finish();CHECK(diagnostics_snapshot().stalls==1);
    // A stall spanning multiple operations must be attributed to the longest,
    // rather than only the first operation that happened to cross 100 ms.
    { DiagScope scope(DiagStage::Battery); step(110); }
    { DiagScope scope(DiagStage::NFC); step(900); }
    finish();CHECK(diagnostics_snapshot().history[0].stage==DiagStage::NFC);
    // Synthetic fault doesn't move watch time and captures the selected layer.
    auto before=lv_tick_get();
    diagnostics_simulate_stall(DiagStage::QspiFlush,30000);
    CHECK(lv_tick_get()==before);
    snap=diagnostics_snapshot();
    CHECK(snap.history[0].stage==DiagStage::QspiFlush&&snap.history[0].duration==30000);
    for(unsigned i=0;i<20;++i)diagnostics_simulate_stall(DiagStage::NFC,100+i);
    CHECK(diagnostics_snapshot().history_count==DIAG_HISTORY);
    task_manager_show();CHECK(!find_label(lv_screen_active(),"Diagnostics"));
    CHECK(tool_policy_protected("Diagnostics")&&!tool_policy_set("Diagnostics",false));
    tools_screen_show();CHECK(tool_catalog_open(ToolId::SystemDiagnostics));
    CHECK(diagnostics_screen_is_active());
    CHECK(!strcmp(screen_owner_get(lv_screen_active()).tool,"Diagnostics"));
    CHECK(!find_label(lv_screen_active(),"POWER CYCLES SINCE BOOT")&&find_label(lv_screen_active(),"Live System Reports"));
    auto* nvs_button=find_label(lv_screen_active(),"NVS Usage");CHECK(nvs_button);lv_obj_send_event(lv_obj_get_parent(nvs_button),LV_EVENT_CLICKED,nullptr);
    CHECK(find_label(lv_screen_active(),"NVS USAGE")&&find_label(lv_screen_active(),"No values are displayed"));CHECK(diagnostics_screen_back());
    crash_mark(CrashLane::Storage,"tool:gps/map","Map Viewer","Build index");crash_sim_reset(4);
    CrashReport report{};CHECK(crash_history_read(0,report)&&!strcmp(report.storage.stage,"Build index")&&crash_maps_blocked());
    crash_mark(CrashLane::UI,"Diagnostics","System Diagnostics","Ready");crash_sim_reset(9);
    CHECK(crash_history_count()==2&&!crash_maps_blocked());
    auto* logging=find_label(lv_screen_active(),"Tool logging");CHECK(logging);
    lv_obj_send_event(lv_obj_get_parent(logging),LV_EVENT_CLICKED,nullptr);
    CHECK(!strcmp(screen_owner_get(lv_screen_active()).tool,"Diagnostics"));
    CHECK(find_label(lv_screen_active(),"Abnormal restart detected"));
    CHECK(diagnostics_screen_back()&&diagnostics_screen_is_active());
    auto* crashes=find_label(lv_screen_active(),"Crash History");CHECK(crashes);lv_obj_send_event(lv_obj_get_parent(crashes),LV_EVENT_CLICKED,nullptr);
    CHECK(!strcmp(screen_owner_get(lv_screen_active()).tool,"Diagnostics"));CHECK(!find_label(lv_screen_active(),"Build index"));
    auto* older_crash=find_label(lv_screen_active(),"Older crash");CHECK(older_crash);
    lv_obj_send_event(lv_obj_get_parent(older_crash),LV_EVENT_CLICKED,nullptr);
    CHECK(find_label(lv_screen_active(),"Build index"));CHECK(diagnostics_screen_back()&&diagnostics_screen_is_active());
    auto* recovery_button=find_label(lv_screen_active(),"Recovery Manager");CHECK(recovery_button);
    lv_obj_send_event(lv_obj_get_parent(recovery_button),LV_EVENT_CLICKED,nullptr);
    CHECK(find_label(lv_screen_active(),"Maps: basemap index"));
    CHECK(find_label(lv_screen_active(),"Retry this boot"));
    CHECK(diagnostics_screen_back()&&diagnostics_screen_is_active());
    crash_maps_retry();CHECK(!crash_maps_blocked());CHECK(crash_history_clear());
    auto* title=find_label(lv_screen_active(),"SYSTEM DIAGNOSTICS");CHECK(title);
    auto* arrow=find_label(lv_screen_active(),LV_SYMBOL_LEFT);CHECK(arrow);
    auto* back_button=lv_obj_get_parent(arrow);lv_obj_update_layout(lv_screen_active());
    lv_area_t button_area{},title_area{};lv_obj_get_coords(back_button,&button_area);lv_obj_get_coords(title,&title_area);
    // Both header controls must fit the 90 px rounded upper corners.
    auto safe=[](int x,int y){int dx=x<90?90-x:(x>319?x-319:0);int dy=y<90?90-y:0;return dx*dx+dy*dy<=90*90;};
    CHECK(safe(button_area.x1,button_area.y1)&&safe(button_area.x2,button_area.y1));
    CHECK(safe(title_area.x1,title_area.y1)&&safe(title_area.x2,title_area.y1));
    CHECK(button_area.x2<title_area.x1);
    CHECK(open_live_reports());
    CHECK(find_label(lv_screen_active(),"Core 0: 22%"));
    CHECK(find_label(lv_screen_active(),"Auto sampled time"));
    CHECK(find_label(lv_screen_active(),"Fixed frequency"));
    CHECK(find_label(lv_screen_active(),"POWER CYCLES SINCE BOOT"));
    CHECK(find_label(lv_screen_active(),"UI stack capacity: 10240 B"));
    CHECK(find_label(lv_screen_active(),"Peak usage: 6144 B (60%)"));
    CHECK(find_label(lv_screen_active(),"Stack status: Healthy"));
    // Low watermarks are presentation-only. Zero is a critical sample, not
    // an unavailable sample, and crossing either threshold cannot quarantine.
    const auto prior_recovery=recovery_count(),prior_crashes=crash_history_count();
    const bool prior_safe=recovery_safe_mode();
    for(uint32_t headroom:{2049u,2048u,1564u,1024u,1023u,0u}){
        CHECK(diagnostics_screen_back());
        diagnostics_sim_set_ui_stack_headroom(headroom);diagnostics_sim_tick();
        const auto m=diagnostics_snapshot().stack_metrics();
        const char* expected=headroom<1024?"Critical":headroom<=2048?"Warning":"Healthy";
        CHECK(m.sampled&&m.headroom==headroom&&m.peak_used==10240-headroom&&!strcmp(m.status,expected));
        CHECK(open_live_reports());
        char expected_label[40];snprintf(expected_label,sizeof(expected_label),"Stack status: %s",expected);
        CHECK(find_label(lv_screen_active(),expected_label));
        CHECK(recovery_count()==prior_recovery&&crash_history_count()==prior_crashes&&recovery_safe_mode()==prior_safe);
    }
    CHECK(!ui_stack_metrics(UI_STACK_CAPACITY_BYTES,0,false).sampled);
    CHECK(!ui_stack_metrics(UI_STACK_CAPACITY_BYTES,UI_STACK_CAPACITY_BYTES+1,true).sampled);
    diagnostics_sim_set_ui_stack_headroom(4096);diagnostics_sim_tick();
    CHECK(diagnostics_screen_back()&&diagnostics_screen_is_active());
    auto* motion_test=find_label(lv_screen_active(),"Motion Diagnostics");CHECK(motion_test);
    lv_obj_send_event(lv_obj_get_parent(motion_test),LV_EVENT_CLICKED,nullptr);
    CHECK(!strcmp(screen_owner_get(lv_screen_active()).tool,"Diagnostics"));
    CHECK(find_label(lv_screen_active(),"Test interrupt"));
    CHECK(find_label(lv_screen_active(),"Arm to event:"));
    CHECK(find_label(lv_screen_active(),"Tilt:"));
    CHECK(diagnostics_screen_back() && diagnostics_screen_is_active());
    CHECK(open_live_reports());
    auto* start_test=find_label(lv_screen_active(),"Start battery test");CHECK(start_test);
    sim::hardware.watch.set_charging(true);
    lv_obj_send_event(lv_obj_get_parent(start_test),LV_EVENT_CLICKED,nullptr);
    CHECK(!power_trials().active());
    sim::hardware.watch.set_charging(false);
    sim::hardware.watch.set_usb_power(true); // full battery, external power present
    lv_obj_send_event(lv_obj_get_parent(start_test),LV_EVENT_CLICKED,nullptr);
    CHECK(!power_trials().active());
    sim::hardware.watch.set_usb_power(false);
    lv_obj_send_event(lv_obj_get_parent(start_test),LV_EVENT_CLICKED,nullptr);
    CHECK(power_trials().active() && find_label(lv_screen_active(),"Stop battery test"));
    sim::hardware.watch.set_charging(true);
    power_sample_battery();
    CHECK(power_trials().issue());
    sim::hardware.watch.set_charging(false);
    auto* cancel_test=find_label(lv_screen_active(),"Cancel current test");CHECK(cancel_test);
    lv_obj_send_event(lv_obj_get_parent(cancel_test),LV_EVENT_CLICKED,nullptr);
    CHECK(!power_trials().active() && !power_trials().issue());
    CHECK(find_label(lv_screen_active(),"BACKGROUND SCHEDULER"));
    CHECK(find_label(lv_screen_active(),"Idle waits / signals"));
    CHECK(find_label(lv_screen_active(),"RECENT UI STALLS"));
    CHECK(!task_manager_is_active());
    auto* mem=find_label(lv_screen_active(),"Memory Details");CHECK(mem);
    lv_obj_send_event(lv_obj_get_parent(mem),LV_EVENT_CLICKED,nullptr);
    CHECK(memory_details_screen_is_active());
    CHECK(find_label(lv_screen_active(),"SIMULATED DEMO"));
    CHECK(find_label(lv_screen_active(),"TRACKED TOOL ALLOCATIONS"));
    auto* capture=find_label(lv_screen_active(),"Capture baseline");CHECK(capture);
    lv_obj_send_event(lv_obj_get_parent(capture),LV_EVENT_CLICKED,nullptr);
    CHECK(find_label(lv_screen_active(),"Baseline at"));
    auto* data=tw_memory::allocate(MemoryOwner::Scanner,1024);CHECK(data);
    CHECK(memory_details_screen_back()&&diagnostics_screen_is_active());
    lv_obj_send_event(back_button,LV_EVENT_CLICKED,nullptr);CHECK(tools_screen_is_active());
    memory_details_screen_show();
    CHECK(find_label(lv_screen_active(),"Delta PSRAM +1024 B"));
    tw_memory::release(MemoryOwner::Scanner,data,1024);
    auto* clear=find_label(lv_screen_active(),"Clear baseline");CHECK(clear);
    lv_obj_send_event(lv_obj_get_parent(clear),LV_EVENT_CLICKED,nullptr);
    CHECK(find_label(lv_screen_active(),"No baseline captured"));
    diagnostics_reset();finish();snap=diagnostics_snapshot();CHECK(snap.ready&&snap.history_count==0&&snap.stalls==0);
    using namespace diaglog;
    Record failure{};
    char description[80];
    failure.event=Event::SdSingleWrite;
    failure.detail_id=13;
    CHECK(strstr(describe(failure,description,sizeof(description)),"write rejected (0x0D)"));
    failure.detail_id=33;
    CHECK(strstr(describe(failure,description,sizeof(description)),"busy timeout"));
    failure.detail_id=0xff;
    CHECK(strstr(describe(failure,description,sizeof(description)),"no token captured"));
    const auto mapId=unsigned(ToolId::Map);
    CHECK(diaglog::status().ready && setting(Global)==Level::Warning);
    CHECK(!configure(Global,Level::Inherit)&&!configure(Global+1,Level::Off));
    sim_preferences_fail_diaglog=true;
    CHECK(!configure(Global,Level::Debug)&&setting(Global)==Level::Warning);
    sim_preferences_fail_diaglog=false;
    CHECK(configure(Global,Level::Error)&&configure(mapId,Level::Debug));
    CHECK(!enabled(Storage,Level::Warning)&&enabled(mapId,Level::Debug));
    unsigned skipped=0;
    CALLISTO_LOG(Storage, Debug, StorageJob, ++skipped);
    CHECK(!skipped);
    CHECK(configure(Storage,Level::Off)&&!enabled(Storage,Level::Fatal));
    CHECK(configure(Storage,Level::Inherit)&&enabled(Storage,Level::Error));
    for(unsigned i=0;i<Retained+2;++i) CALLISTO_LOG(Storage, Error, StorageJob, i);
    auto session=diaglog::status().session;
    service();
    CHECK(!diaglog::status().dirty&&!diaglog::status().failed);
    for(unsigned i=0;i<Capacity+5;++i) CALLISTO_LOG(mapId, Debug, Tile, i);
    CHECK(diaglog::status().count==Capacity&&diaglog::status().overwritten>=5);
    Record entries[Capacity];
    CHECK(diaglog::read(entries,2,0,mapId)==2&&entries[0].duration==Capacity+4);
    CHECK(diaglog::read(entries,2,entries[1].seq,mapId)==2&&entries[0].duration==Capacity+2);
    CHECK(!diaglog::read(entries,Capacity,0,mapId,Level::Info));
    CALLISTO_LOG(Storage, Error, StorageJob, 99);
    service();
    CHECK(diaglog::status().dirty);
    diaglog::init();
    CHECK(setting(Global)==Level::Error&&setting(mapId)==Level::Debug);
    CHECK(diaglog::status().session!=session);
    CHECK(diaglog::read(entries,Capacity)==Retained&&entries[0].session==session);
    CHECK(entries[0].duration==Retained+1 && entries[Retained-1].duration==2);
    CALLISTO_LOG(Storage, Error, StorageJob);
    sim_preferences_fail_diaglog=true;
    service();
    CHECK(diaglog::status().dirty&&diaglog::status().failed);
    sim_preferences_fail_diaglog=false;
    lv_tick_inc(300000);
    service();
    CHECK(!diaglog::status().dirty&&!diaglog::status().failed);
    const auto initial=diaglog::status();
    auto producer=[](){for(unsigned i=0;i<500;++i) CALLISTO_LOG(ToolId::Map, Debug, Tile, i);};
    std::thread worker(producer);
    producer();
    worker.join();
    const auto finalState=diaglog::status();
    CHECK(finalState.count+finalState.overwritten+finalState.dropped==initial.count+1000);
    const unsigned recorded=diaglog::read(entries,Capacity);
    for(unsigned i=1;i<recorded;++i)CHECK(entries[i-1].seq>entries[i].seq);
    // A Maps operation quarantine is durable, independent of crash history,
    // and does not affect the standalone waypoint tool or other Maps layers.
    recovery_boot(false,nullptr);
    CHECK(recovery_count()==1&&!recovery_operation_allowed(RecoveryOperation::MapIndex));
    CHECK(recovery_tool_allowed("tool:gps/map"));
    RecoveryItem item{};CHECK(recovery_item(0,item)&&item.strikes==1&&item.operation&&!strcmp(item.owner,"tool:gps/map"));
    CHECK(recovery_retry(item.key)&&recovery_operation_allowed(RecoveryOperation::MapIndex));
    recovery_boot(false,nullptr);CHECK(!recovery_operation_allowed(RecoveryOperation::MapIndex));
    CHECK(recovery_retry(item.key)&&recovery_confirm(item.key)&&recovery_count()==0);
    CrashReport fatal{};fatal.reason=4;fatal.ui.uptime_ms=45000;
    strcpy(fatal.ui.tool,"Panel");strcpy(fatal.ui.stage,"Request");
    recovery_boot(true,&fatal);
    CHECK(!tool_policy_enabled("Panel")&&tool_policy_configured_enabled("Panel"));
    CHECK(recovery_tool_allowed("Diagnostics")&&recovery_tool_allowed("tool:gps/map"));
    CHECK(recovery_item(0,item)&&!item.trial&&!item.operation&&!strcmp(item.owner,"Panel"));
    CHECK(recovery_retry(item.key)&&tool_policy_enabled("Panel"));
    tools_screen_apply_layout();
    CHECK(tool_catalog_available(unsigned(ToolId::Panel)));
    CHECK(tool_shortcuts_show_first());
    bool panel_shortcut=find_label(lv_screen_active(),"Panel")!=nullptr;
    while(!panel_shortcut&&tool_shortcuts_page_step(true))panel_shortcut=find_label(lv_screen_active(),"Panel")!=nullptr;
    CHECK(panel_shortcut);
    sim::show_home();
    sim_preferences_fail_gfr=true;
    recovery_boot(true,&fatal);CHECK(recovery_item(0,item)&&item.strikes==2&&!item.trial&&!recovery_saved());
    CHECK(recovery_retry(item.key)&&tool_policy_enabled("Panel"));
    CHECK(recovery_confirm(item.key)&&tool_policy_enabled("Panel")&&!recovery_saved());
    CHECK(recovery_count()==0&&recovery_shortcut_requested(unsigned(ToolId::Panel)));
    sim_preferences_fail_gfr=false;recovery_boot(false,nullptr);
    CHECK(!tool_policy_enabled("Panel"));
    sim_preferences_fail_gfr=true;
    CHECK(recovery_retry(item.key)&&recovery_confirm(item.key)&&!recovery_saved()&&recovery_count()==0);
    sim_preferences_fail_gfr=false;CHECK(recovery_save());
    recovery_boot(false,nullptr);CHECK(recovery_count()==0&&tool_policy_enabled("Panel"));
    strcpy(fatal.ui.tool,"tool:gps/map");strcpy(fatal.storage.tool,"tool:gps/map");
    strcpy(fatal.storage.screen,"Map waypoints");strcpy(fatal.storage.stage,"Enumerate directory");
    recovery_boot(true,&fatal);
    CHECK(recovery_tool_allowed("tool:gps/map")&&recovery_tool_allowed("tool:gps/waypoints"));
    CHECK(!recovery_operation_allowed(RecoveryOperation::MapWaypoints));
    CHECK(recovery_operation_allowed(RecoveryOperation::MapOverlays));
    CHECK(recovery_item(0,item)&&recovery_retry(item.key)&&recovery_confirm(item.key));
    // A download-page panic must isolate the operation, not the whole viewer.
    fatal={};fatal.reason=4;fatal.ui.uptime_ms=45000;
    strcpy(fatal.ui.tool,"tool:gps/map");strcpy(fatal.ui.screen,"Download Map Data");
    strcpy(fatal.ui.stage,"Load download settings");
    recovery_boot(true,&fatal);
    CHECK(recovery_tool_allowed("tool:gps/map")&&!recovery_operation_allowed(RecoveryOperation::MapDownload));
    CHECK(recovery_operation_allowed(RecoveryOperation::MapIndex));
    CHECK(recovery_item(0,item)&&recovery_retry(item.key)&&recovery_confirm(item.key));
    fatal={};fatal.reason=4;fatal.ui.uptime_ms=45000;
    strcpy(fatal.ui.tool,"tool:gps/map");strcpy(fatal.ui.screen,"Map Viewer");
    strcpy(fatal.ui.stage,"LVGL handler");recovery_boot(true,&fatal);
    CHECK(!tool_catalog_available(unsigned(ToolId::Map)));
    CHECK(tool_folder_show("GPS")&&!find_label(lv_screen_active(),"Maps"));
    CHECK(recovery_item(0,item)&&!item.operation&&!strcmp(item.owner,"tool:gps/map"));
    CHECK(recovery_retry(item.key));tools_screen_apply_layout();
    CHECK(tool_folder_show("GPS")&&find_label(lv_screen_active(),"Maps"));
    CHECK(tool_shortcuts_show_first());
    bool map_shortcut=find_label(lv_screen_active(),"Maps")!=nullptr;
    while(!map_shortcut&&tool_shortcuts_page_step(true))map_shortcut=find_label(lv_screen_active(),"Maps")!=nullptr;
    CHECK(map_shortcut);
    CHECK(recovery_confirm(item.key));tools_screen_apply_layout();
    // Mark stable must not make a just-restored temporary shortcut vanish.
    CHECK(recovery_shortcut_requested(unsigned(ToolId::Map)));
    CHECK(tool_shortcuts_show_first());
    map_shortcut=find_label(lv_screen_active(),"Maps")!=nullptr;
    while(!map_shortcut&&tool_shortcuts_page_step(true))map_shortcut=find_label(lv_screen_active(),"Maps")!=nullptr;
    CHECK(map_shortcut);
    sim::show_home();
    // Exercise the actual Recovery Manager confirmation with a feature, its
    // owner, and its folder all quarantined after repeated crashes.
    strcpy(fatal.ui.screen,"Download Map Data");recovery_boot(true,&fatal);
    strcpy(fatal.ui.screen,"Map Viewer");recovery_boot(true,&fatal);
    strcpy(fatal.ui.tool,"GPS");strcpy(fatal.ui.screen,"GPS Radio");recovery_boot(true,&fatal);
    strcpy(fatal.ui.tool,"Panel");strcpy(fatal.ui.screen,"Panel");recovery_boot(true,&fatal);
    fatal={};fatal.reason=5;fatal.ui.uptime_ms=8000;strcpy(fatal.ui.screen,"Startup");
    recovery_boot(true,&fatal);CHECK(recovery_safe_mode()&&recovery_count()==4);
    CHECK(recovery_item(0,item)&&item.operation&&!strcmp(item.owner,"tool:gps/map"));
    CHECK(!recovery_retry(item.key)&&recovery_safe_mode());
    diagnostics_screen_show();
    auto* manager=find_label(lv_screen_active(),"Recovery Manager");CHECK(manager);
    lv_obj_send_event(lv_obj_get_parent(manager),LV_EVENT_CLICKED,nullptr);
    auto* exit_retry=find_label(lv_screen_active(),"Exit Safe Mode & retry");CHECK(exit_retry);
    lv_obj_send_event(lv_obj_get_parent(exit_retry),LV_EVENT_CLICKED,nullptr);
    auto* confirm_retry=find_label(lv_screen_active(),"Confirm retry");CHECK(confirm_retry);
    // Failed NVS writes must not veto an explicit exit or a feature release.
    sim_preferences_fail_gfr=true;
    lv_obj_send_event(lv_obj_get_parent(confirm_retry),LV_EVENT_CLICKED,nullptr);
    CHECK(!recovery_safe_mode()&&!recovery_saved()&&find_label(lv_screen_active(),"Retry granted"));
    CHECK(find_label(lv_screen_active(),"Open trial tool"));
    CHECK(tool_catalog_available(unsigned(ToolId::Map))&&recovery_operation_allowed(RecoveryOperation::MapDownload));
    CHECK(!tool_policy_enabled("Panel"));
    auto* mark_stable=find_label(lv_screen_active(),"Mark stable");CHECK(mark_stable);
    lv_obj_send_event(lv_obj_get_parent(mark_stable),LV_EVENT_CLICKED,nullptr);
    auto* confirm_stable=find_label(lv_screen_active(),"Confirm stable");CHECK(confirm_stable);
    lv_obj_send_event(lv_obj_get_parent(confirm_stable),LV_EVENT_CLICKED,nullptr);
    CHECK(find_label(lv_screen_active(),"Quarantine cleared for this boot")&&find_label(lv_screen_active(),"Save recovery state"));
    CHECK(recovery_count()==3&&!recovery_saved()&&recovery_operation_allowed(RecoveryOperation::MapDownload));
    CHECK(!tool_policy_enabled("Panel"));
    // The independent Panel quarantine is still listed, and even with a
    // failed save the UI offers a new retry rather than hiding the control.
    for(unsigned i=0;i<2;++i){
        auto* next=find_label(lv_screen_active(),"Next");CHECK(next);
        lv_obj_send_event(lv_obj_get_parent(next),LV_EVENT_CLICKED,nullptr);
    }
    CHECK(find_label(lv_screen_active(),"3 / 3: Panel")&&find_label(lv_screen_active(),"Retry this boot"));
    CHECK(tool_folder_show("GPS")&&find_label(lv_screen_active(),"Maps"));
    CHECK(tool_shortcuts_show_first());
    map_shortcut=find_label(lv_screen_active(),"Maps")!=nullptr;
    while(!map_shortcut&&tool_shortcuts_page_step(true))map_shortcut=find_label(lv_screen_active(),"Maps")!=nullptr;
    CHECK(map_shortcut);
    // Failed saves restore the old restrictions on reboot, not in this boot.
    sim_preferences_fail_gfr=false;
    recovery_boot(false,nullptr);CHECK(!recovery_shortcut_requested(unsigned(ToolId::Map)));
    CHECK(recovery_safe_mode()&&recovery_count()==4);
    CHECK(recovery_exit_safe_mode()&&recovery_saved());
    CHECK(!tool_catalog_available(unsigned(ToolId::Map))&&!recovery_operation_allowed(RecoveryOperation::MapDownload));
    while(recovery_count()){
        CHECK(recovery_item(0,item)&&recovery_retry(item.key)&&recovery_confirm(item.key));
    }
    tools_screen_apply_layout();sim::show_home();
    // An unattributed early panic may occur just after the boot splash.
    // Go directly to Safe Mode, then rescue if safe startup fails too.
    fatal={};fatal.reason=4;fatal.ui.uptime_ms=1000;
    recovery_boot(true,&fatal);CHECK(recovery_safe_mode()&&!recovery_rescue_mode());
    recovery_boot(true,&fatal);CHECK(recovery_rescue_mode());
    CHECK(recovery_safe_mode()&&recovery_tool_allowed("Diagnostics")&&!recovery_tool_allowed("Panel"));
    recovery_boot(false,nullptr);CHECK(recovery_safe_mode()&&recovery_exit_safe_mode());
    CHECK(!recovery_safe_mode()&&recovery_tool_allowed("Panel"));
    // Recoverable diagnostics never quarantine a tool.
    recovery_note_error();CHECK(recovery_error_count()==1&&recovery_count()==0);
    fatal={};fatal.reason=9;fatal.ui.uptime_ms=45000;
    strcpy(fatal.ui.tool,"Panel");strcpy(fatal.ui.stage,"Request");
    recovery_boot(true,&fatal);
    CHECK(recovery_count()==0&&recovery_tool_allowed("Panel"));
    // Upgrade a real V1 recovery record while simulating a nearly full NVS.
    // Clearing an item changes only this key; a final release needs no blob.
    {
        struct LegacyEntry{uint32_t key;uint8_t strikes,reserved[3];};
        struct LegacyState{uint32_t version;uint8_t early,safe,rescue,reserved;LegacyEntry entries[72];uint32_t checksum;};
        static_assert(sizeof(LegacyState)==588,"Legacy recovery fixture size");
        LegacyState old{};old.version=0x47465201;
        auto hash_ref=[](const char* ref){uint32_t h=2166136261u;while(*ref)h=(h^uint8_t(*ref++))*16777619u;return h;};
        old.entries[0].key=hash_ref("tool:gps/map");old.entries[0].strikes=2;
        old.entries[1].key=hash_ref("Panel");old.entries[1].strikes=1;
        old.checksum=2166136261u;auto* raw=reinterpret_cast<const uint8_t*>(&old);
        for(size_t i=0;i<offsetof(LegacyState,checksum);++i)old.checksum=(old.checksum^raw[i])*16777619u;
        Preferences p;CHECK(p.begin("gfr",false)&&p.putBytes("state",&old,sizeof(old))==sizeof(old));
        CHECK(p.putUInt("sentinel",123)==sizeof(uint32_t));p.end();
        recovery_boot(false,nullptr);CHECK(recovery_count()==2&&!recovery_tool_allowed("tool:gps/map"));
        sim_preferences_gfr_max_bytes=17;
        CHECK(recovery_retry(old.entries[0].key)&&recovery_confirm(old.entries[0].key));
        CHECK(p.begin("gfr",true)&&p.getBytesLength("state")==17);p.end();
        recovery_boot(false,nullptr);CHECK(recovery_count()==1&&recovery_tool_allowed("tool:gps/map")&&!recovery_tool_allowed("Panel"));
        sim_preferences_gfr_max_bytes=0;
        CHECK(recovery_retry(old.entries[1].key)&&recovery_confirm(old.entries[1].key));
        CHECK(p.begin("gfr",true)&&!p.isKey("state")&&p.getUInt("sentinel",0)==123);p.end();
        recovery_boot(false,nullptr);CHECK(recovery_saved()&&recovery_count()==0&&recovery_tool_allowed("Panel"));
        sim_preferences_gfr_max_bytes=SIZE_MAX;
    }
    Preferences corrupt;CHECK(corrupt.begin("gfr",false));uint32_t bad=1;
    CHECK(corrupt.putBytes("state",&bad,sizeof(bad))==sizeof(bad));corrupt.end();
    recovery_boot(false,nullptr);CHECK(recovery_safe_mode()&&!recovery_saved());
    CHECK(recovery_exit_safe_mode()&&recovery_saved());
    fatal={};fatal.reason=4;fatal.ui.uptime_ms=55000;
    strcpy(fatal.ui.tool,"Diagnostics");strcpy(fatal.ui.screen,"Startup");strcpy(fatal.ui.stage,"Load watch settings");
    recovery_boot(true,&fatal);
    CHECK(recovery_safe_mode()&&!recovery_rescue_mode());
    recovery_boot(true,&fatal);
    CHECK(recovery_safe_mode()&&recovery_rescue_mode());
    recovery_boot(false,nullptr);CHECK(recovery_rescue_mode());
    sim_preferences_fail_gfr=true;CHECK(!recovery_retry_startup()&&recovery_rescue_mode());
    sim_preferences_fail_gfr=false;CHECK(recovery_retry_startup()&&!recovery_rescue_mode()&&recovery_safe_mode());
    recovery_boot(false,nullptr);CHECK(!recovery_rescue_mode()&&recovery_safe_mode());
    CHECK(recovery_exit_safe_mode());
    // Independent startup evidence: no tool identity or quarantine decision.
    startup_trace_begin(1,0,"startup-test");
    CHECK(startup_trace_active()&&startup_trace_saved()&&!startup_trace_count());
    startup_trace_mode(StartupMode::Normal);
    startup_trace_mark(StartupStage::Sd,2300);
    startup_trace_sim_lose_rtc(); // durable stage survives loss of RTC
    startup_trace_begin(4,0,"startup-test");
    StartupTraceEntry boot{};
    CHECK(startup_trace_count()==1&&startup_trace_read(0,boot));
    CHECK(startup_trace_previous_interrupted(boot));
    CHECK(boot.attempt==1&&boot.stage==StartupStage::Sd&&boot.mode==StartupMode::Normal&&
          boot.reset_reason==4&&boot.at_ms==2300&&!boot.retained);
    // A stale tool breadcrumb and high uptime must not bypass startup recovery.
    fatal={};fatal.reason=4;fatal.ui.uptime_ms=55000;
    strcpy(fatal.ui.tool,"tool:gps/map");strcpy(fatal.ui.screen,"Map Viewer");strcpy(fatal.ui.stage,"LVGL handler");
    recovery_boot(true,&fatal,&boot);
    CHECK(recovery_safe_mode()&&!recovery_rescue_mode()&&recovery_count()==0);
    startup_trace_mode(StartupMode::Safe);
    startup_trace_mark(StartupStage::FirstFrame,3000);
    sim_preferences_fail_startup_trace=true;
    startup_trace_mark(StartupStage::LoopHardware,3100);
    CHECK(startup_trace_saved());
    sim_preferences_fail_startup_trace=false;
    startup_trace_loop_completed(3200);
    CHECK(startup_trace_active());
    sim_preferences_fail_startup_trace=true;
    startup_trace_mark(StartupStage::LoopWifi,4100);
    CHECK(startup_trace_saved()); // settling details do not write flash
    sim_preferences_fail_startup_trace=false;
    startup_trace_begin(6,0,"startup-test");
    CHECK(startup_trace_count()==2&&startup_trace_read(0,boot));
    CHECK(boot.attempt==2&&boot.stage==StartupStage::LoopWifi&&boot.mode==StartupMode::Safe&&
          boot.at_ms==4100&&boot.reset_reason==6&&boot.retained);
    CHECK(startup_trace_previous_interrupted(boot));
    fatal={};fatal.reason=6;fatal.ui.uptime_ms=55000;
    strcpy(fatal.ui.screen,"Watch face");strcpy(fatal.ui.stage,"LVGL handler");
    recovery_boot(true,&fatal,&boot);
    CHECK(recovery_safe_mode()&&recovery_rescue_mode());
    CHECK(recovery_exit_safe_mode());
    startup_trace_mode(StartupMode::Rescue);
    startup_trace_mark(StartupStage::Rescue,500);
    startup_trace_loop_completed(600);
    startup_trace_loop_completed(600+startup_trace_stable_ms-1);
    CHECK(startup_trace_active());
    startup_trace_loop_completed(600+startup_trace_stable_ms);
    CHECK(!startup_trace_active());
    startup_trace_mark(StartupStage::LoopRadio,40000); // normal runtime ignored
    startup_trace_sim_lose_rtc();
    startup_trace_begin(3,0,"new-build");
    CHECK(startup_trace_count()==2&&startup_trace_read(0,boot)&&boot.attempt==2);
    CHECK(!strcmp(boot.build,"startup-test"));
    CHECK(!startup_trace_previous_interrupted(boot));
    // Power details do not write flash, but survive watchdog RTC retention.
    startup_trace_mark(StartupStage::PowerInput,90);
    sim_preferences_fail_startup_trace=true;
    startup_trace_detail(StartupStage::PowerCpuPolicy,91);
    CHECK(startup_trace_saved()&&startup_stage_before_first_frame(StartupStage::PowerCpuPolicy));
    sim_preferences_fail_startup_trace=false;
    startup_trace_begin(5,0,"new-build");
    CHECK(startup_trace_previous_interrupted(boot)&&boot.stage==StartupStage::PowerCpuPolicy&&boot.retained);
    // Repeated interrupted boots preserve the most recent four stages.
    for(unsigned i=0;i<6;++i){
        startup_trace_mark(StartupStage::Display,100+i);
        startup_trace_begin(4,0,"new-build");
    }
    CHECK(startup_trace_count()==startup_trace_limit&&startup_trace_read(0,boot)&&boot.at_ms==105);
    CHECK(startup_trace_read(3,boot)&&boot.at_ms==102&&!startup_trace_read(4,boot));
    startup_trace_complete(1000); // intentional rescue retry
    startup_trace_begin(3,0,"new-build");
    CHECK(startup_trace_count()==startup_trace_limit&&startup_trace_read(0,boot)&&boot.at_ms==105);
    startup_trace_mark(StartupStage::FirstFrame,1000);
    startup_trace_loop_completed(1100);
    startup_trace_mark(StartupStage::LoopRadio,1200);
    startup_trace_sim_lose_rtc();
    startup_trace_begin(1,0,"new-build");
    CHECK(startup_trace_read(0,boot)&&boot.stage==StartupStage::Settling&&!boot.retained&&boot.at_ms==1100);
    sim_preferences_fail_startup_trace=true;
    startup_trace_mark(StartupStage::Board,10);
    CHECK(!startup_trace_saved()); // flash failure signaled; RTC still records
    sim_preferences_fail_startup_trace=false;
    startup_trace_begin(4,0,"new-build");
    CHECK(startup_trace_read(0,boot)&&boot.stage==StartupStage::Board&&boot.retained);
    // A reset during the logger's own flash transaction must not retry that
    // transaction automatically on the next boot. RTC history remains usable
    // even when every flash write on that boot fails.
    startup_trace_mode(StartupMode::Safe);
    startup_trace_detail(StartupStage::TraceWrite,17);
    sim_preferences_fail_startup_trace=true;
    startup_trace_begin(5,0,"new-build");
    CHECK(startup_trace_flash_deferred()&&!startup_trace_saved());
    CHECK(startup_trace_previous_interrupted(boot)&&boot.stage==StartupStage::TraceWrite&&boot.mode==StartupMode::Safe);
    startup_trace_mark(StartupStage::Board,20);
    startup_trace_detail(StartupStage::Display,21);
    startup_trace_detail(StartupStage::Splash,22);
    startup_trace_sim_damage_rtc(); // watchdog interrupted the newest retained copy
    sim_preferences_fail_startup_trace=false;
    startup_trace_begin(4,0,"new-build");
    CHECK(!startup_trace_flash_deferred());
    CHECK(startup_trace_previous_interrupted(boot)&&boot.stage==StartupStage::Display&&boot.retained);
    CHECK(startup_trace_read(1,boot)&&boot.stage==StartupStage::TraceWrite);
    // Several failed flash writes must not discard earlier startup evidence.
    sim_preferences_fail_startup_trace=true;
    startup_trace_mark(StartupStage::Board,30);
    startup_trace_begin(5,0,"new-build");
    startup_trace_mark(StartupStage::PowerInput,31);
    startup_trace_begin(5,0,"new-build");
    sim_preferences_fail_startup_trace=false;
    startup_trace_mark(StartupStage::Sd,32);
    startup_trace_begin(5,0,"new-build");
    CHECK(startup_trace_count()==startup_trace_limit);
    CHECK(startup_trace_read(0,boot)&&boot.stage==StartupStage::Sd);
    CHECK(startup_trace_read(1,boot)&&boot.stage==StartupStage::PowerInput);
    CHECK(startup_trace_read(2,boot)&&boot.stage==StartupStage::Board);
    startup_trace_complete(1000);
    // A reset during recovery-policy flash access must reach rescue without
    // replacing an existing quarantine record with empty defaults.
    fatal={};fatal.reason=4;fatal.ui.uptime_ms=45000;
    strcpy(fatal.ui.tool,"Panel");strcpy(fatal.ui.stage,"Request");recovery_boot(true,&fatal);
    CHECK(recovery_count()==1&&!tool_policy_enabled("Panel"));
    startup_trace_begin(3,0,"new-build");startup_trace_detail(StartupStage::RecoveryPolicy,10);
    startup_trace_begin(5,0,"new-build");CHECK(startup_trace_previous_interrupted(boot));
    fatal={};fatal.reason=5;sim_preferences_fail_gfr=true;recovery_boot(true,&fatal,&boot);
    CHECK(recovery_safe_mode()&&recovery_rescue_mode()&&!recovery_saved()&&!recovery_save());
    CHECK(!recovery_retry_startup()&&recovery_rescue_mode());
    sim_preferences_fail_gfr=false;CHECK(recovery_retry_startup());
    recovery_boot(false,nullptr);CHECK(recovery_count()==1&&recovery_safe_mode());
    CHECK(recovery_exit_safe_mode()&&!tool_policy_enabled("Panel"));
    CHECK(recovery_item(0,item)&&recovery_retry(item.key)&&recovery_confirm(item.key));
    startup_trace_complete(1000);
    // V1 flash history remains readable after expanding the fingerprint from
    // 39 characters to the full source hash. No destructive migration.
    struct LegacyFixture {uint32_t version,sequence,reason;char build[40];CrashContext ui,storage;uint32_t checksum;} legacy{};
    legacy.version=1;legacy.sequence=200;legacy.reason=4;strcpy(legacy.build,"legacy-build-prefix");strcpy(legacy.ui.tool,"Panel");
    legacy.checksum=2166136261u;
    const auto* raw=reinterpret_cast<const uint8_t*>(&legacy);
    for(size_t i=0;i<offsetof(LegacyFixture,checksum);++i)legacy.checksum=(legacy.checksum^raw[i])*16777619u;
    CHECK(crash_history_clear());
    Preferences old_crashes;CHECK(old_crashes.begin("crashlog",false));
    CHECK(old_crashes.putBytes("c9",&legacy,sizeof(legacy))==sizeof(legacy));old_crashes.end();
    crash_sim_reset(9);CHECK(crash_history_count()==2);
    CHECK(crash_history_read(0,report)&&report.sequence==201&&report.version==2);
    CHECK(crash_history_read(1,report)&&report.sequence==200&&!strcmp(report.build,"legacy-build-prefix")&&report.version==2);
    // Late archive preserves early recovery evidence. A second boot can
    // retire only the verified archived legacy slot, without losing reports.
    for(unsigned i=0;i<crash_history_limit;++i){lv_tick_inc(300);crash_history_service();}
    CHECK(old_crashes.begin("crashlog",true)&&old_crashes.isKey("c9"));old_crashes.end();
    flash_preferences_sim_reboot();crash_sim_reset(9);
    for(unsigned i=0;i<crash_history_limit;++i){lv_tick_inc(300);crash_history_service();}
    CHECK(old_crashes.begin("crashlog",true)&&!old_crashes.isKey("c9"));old_crashes.end();
    bool found_archived=false;for(unsigned i=0;i<crash_history_count();++i)if(crash_history_read(i,report)&&report.sequence==200)found_archived=true;CHECK(found_archived);
    return 0;
}
