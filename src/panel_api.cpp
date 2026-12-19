#include "diagnostic_log.h"
#include "crash_history.h"
#include "alarm.h"
#include "timer_screen.h"
#include "stopwatch_screen.h"
#include "gps_manager.h"
#include "location_manager.h"
#include "sd_manager.h"
#include "usb_sd.h"
#include "config_backup.h"
#include "firmware_version.h"
#include "panel_api.h"
#include "panel_data.h"
#include "panel_maps.h"
#include "storage_manager.h"
#include "record_mirror.h"
#include "webpanel.h"
#include "radio_control.h"
#include "radio_power.h"
#include "ble_link_power.h"
#include "motion_wake.h"
#include "network_access.h"
#include "settings_screen.h"
#include "power_manager.h"
#include "pin_lock_screen.h"
#include "tool_policy.h"
#include "shortcut_registry.h"
#include "tools_screen.h"
#include "task_manager.h"
#include "layout_config.h"
#include "layout_remote.h"
#include "diagnostics_manager.h"
#include "qspi_display.h"
#include "status_cache.h"
#include "memory_manager.h"
#include "vault_manager.h"
#include "wifi_creds.h"
#include "wifi_manager.h"
#include "weather.h"
#include "meshtastic.h"
#include "mesh_privacy.h"
#include <WiFi.h>
#include "timezone.h"
#include "api_client.h"
#ifdef TWATCH_ADDON_SDK
#include "manager_service.h"
#include "platform_hooks.h"
#include "json_session.h"
#endif
#include <Arduino.h>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <vector>
#include <new>
void clock_screen_get_local_time(struct tm*);
void clock_screen_show();
namespace {
PanelReply reply(int code,const char* message){PanelReply r;r.status=code;r.body="{\"message\":\"";r.body+=message;r.body+="\"}";return r;}
void quote(std::string& s,const char* p){
    s+='"';for(;p&&*p;++p){unsigned char c=*p;if(c=='"'||c=='\\'){s+='\\';s+=char(c);}
    else if(c<32){char b[7];snprintf(b,sizeof(b),"\\u%04x",unsigned(c));s+=b;}else s+=char(c);}s+='"';
}
void field(std::string& s,const char* key,const char* value){s+=',';quote(s,key);s+=':';quote(s,value);}
void number(std::string& s,const char* key,long v){s+=',';quote(s,key);s+=':';s+=std::to_string(v);}
void flag(std::string& s,const char* key,bool v){s+=',';quote(s,key);s+=v?":true":":false";}
// Session-local metadata only; never store request bodies, file paths or secrets.
struct AuditEvent { uint32_t ms; int status; char operation[48]; };
constexpr unsigned audit_capacity=16;
static_assert(sizeof(AuditEvent)*audit_capacity<=1024,"Panel audit allocation");
AuditEvent* audit=nullptr;
unsigned audit_count=0,audit_next=0;
void audit_append(const char* path,int status){
    if(!audit){audit=static_cast<AuditEvent*>(storage_allocate(1024));if(!audit)return;}
    auto& e=audit[audit_next];e.ms=millis();e.status=status;
    snprintf(e.operation,sizeof(e.operation),"%s",path);
    audit_next=(audit_next+1)%audit_capacity;
    if(audit_count<audit_capacity)++audit_count;
}
constexpr RadioKind radios[]={RadioKind::Wifi,RadioKind::Bluetooth,RadioKind::Gps,RadioKind::LoRa,RadioKind::Nfc};
const char* names[]={"WiFi","Bluetooth","GPS","LoRa","NFC"};
bool numeric(const std::string& text,unsigned max,unsigned& out){
    if(text.empty()||text.size()>10)return false;unsigned long n=0;
    for(char c:text){if(c<'0'||c>'9'||unsigned(c-'0')>max||n>(max-unsigned(c-'0'))/10ul)return false;n=n*10+unsigned(c-'0');if(n>max)return false;}out=unsigned(n);return true;
}
PanelReply time_tools(){
    const auto t=timer_panel_state();const auto w=stopwatch_panel_state();
    PanelReply r;auto& s=r.body;s="{\"alarm_hour\":"+std::to_string(alarm_get_hour());
    number(s,"alarm_minute",alarm_get_minute());flag(s,"alarm_enabled",alarm_is_enabled());
    flag(s,"alarm_available",tool_policy_enabled("tool:time/alarm"));flag(s,"alarm_ringing",alarm_is_ringing());
    flag(s,"alarm_vibrate",alarm_get_vibrate());flag(s,"alarm_audio",alarm_get_audio());number(s,"alarm_volume",alarm_get_volume());number(s,"alarm_snooze",alarm_get_snooze_minutes());
    flag(s,"timer_available",tool_policy_enabled("tool:time/timer"));number(s,"timer_state",t.state);number(s,"timer_remaining_ms",t.remaining_ms);number(s,"timer_total_ms",t.total_ms);
    struct tm local{};clock_screen_get_local_time(&local);flag(s,"calendar_available",tool_policy_enabled("tool:time/calendar"));number(s,"year",local.tm_year+1900);number(s,"month",local.tm_mon+1);number(s,"day",local.tm_mday);
    flag(s,"stopwatch_available",tool_policy_enabled("tool:time/stopwatch"));flag(s,"stopwatch_running",w.running);number(s,"stopwatch_elapsed_ms",w.elapsed_ms);number(s,"stopwatch_laps",w.laps);s+='}';return r;
}
PanelReply gps_status(){
    if(!tool_policy_enabled("tool:gps/status"))return reply(403,"GPS Status disabled");
    const auto fix=gps_manager_fix();PanelReply r;auto& s=r.body;s="{\"powered\":";s+=gps_manager_powered()?"true":"false";
    flag(s,"manual",gps_manager_has_owner(GpsClient::Manual));flag(s,"fix",fix.valid);flag(s,"external",fix.external);number(s,"satellites",fix.satellites);number(s,"fix_age_ms",fix.valid?long(uint32_t(millis()-fix.fix_ms)):-1);
    s+=",\"owners\":[";bool first=true;for(unsigned i=0;i<unsigned(GpsClient::Count);++i){auto client=GpsClient(i);if(!gps_manager_has_owner(client))continue;if(!first)s+=',';first=false;quote(s,gps_manager_client_name(client));}s+="]}";return r;
}
PanelReply time_tool_action(const char* path,const std::string& body){
    if(!strncmp(path,"/api/timer/",11)){
        const char* action=path+11;unsigned seconds=0;
        if(!strcmp(action,"start")){if(!numeric(body,86399,seconds)||!seconds)return reply(400,"Invalid duration");}
        else if(!body.empty())return reply(400,"Unexpected body");
        return reply(timer_panel_action(action,seconds)?200:409,"Timer action");
    }
    if(!strncmp(path,"/api/stopwatch/",15)){
        if(!body.empty())return reply(400,"Unexpected body");
        return reply(stopwatch_panel_action(path+15)?200:409,"Stopwatch action");
    }
    if(!tool_policy_enabled("tool:time/alarm"))return reply(403,"Alarm disabled");
    if(!strcmp(path,"/api/alarm")){
        unsigned values[3]{};size_t start=0;
        for(unsigned i=0;i<3;++i){auto end=body.find('\n',start);if((i<2&&end==std::string::npos)||(i==2&&end!=std::string::npos)||!numeric(body.substr(start,end==std::string::npos?end:end-start),i==0?23:i==1?59:1,values[i]))return reply(400,"Invalid alarm");start=end+1;}
        alarm_set(values[0],values[1],values[2]!=0);return reply(200,"Alarm updated");
    }
    if(!strcmp(path,"/api/alarm/alerts")){
        unsigned v[4]{};size_t start=0;
        for(unsigned i=0;i<4;++i){auto end=body.find('\n',start);if((i<3&&end==std::string::npos)||(i==3&&end!=std::string::npos)||!numeric(body.substr(start,end==std::string::npos?end:end-start),i<2?1:i==2?100:20,v[i]))return reply(400,"Invalid alert settings");start=end+1;}
        if(v[3]!=5&&v[3]!=10&&v[3]!=20)return reply(400,"Invalid snooze duration");
        alarm_set_vibrate(v[0]!=0);alarm_set_audio(v[1]!=0);alarm_set_volume(v[2]);alarm_set_snooze_minutes(v[3]);return reply(200,"Alert settings updated");
    }
    if(!body.empty())return reply(400,"Unexpected body");
    if(!alarm_is_ringing())return reply(409,"Alarm is not ringing");
    if(!strcmp(path,"/api/alarm/dismiss")){alarm_dismiss();return reply(200,"Alarm dismissed");}
    if(!strcmp(path,"/api/alarm/snooze")){alarm_snooze(alarm_get_snooze_minutes());return reply(200,"Alarm snoozed");}
    return reply(404,"Unknown time tool action");
}
enum class SdApproval:uint8_t { None, Format, UsbMount };
SdApproval sd_approval=SdApproval::None;
uint32_t sd_approval_generation=0,sd_approval_at=0;
bool sd_panel_job=false,sd_panel_format=false;
const char* sd_panel_message="Ready";
void sd_panel_tick(){
    if(sd_approval!=SdApproval::None&&!pin_challenge_is_active()){sd_approval=SdApproval::None;sd_panel_message="Approval cancelled";}
    if(sd_approval!=SdApproval::None&&millis()-sd_approval_at>=60000){sd_approval=SdApproval::None;pin_challenge_back();sd_panel_message="Approval expired";}
    if(sd_panel_job){
        sd_manager_poll();
        if(!sd_manager_busy()){sd_panel_job=false;sd_panel_message=sd_manager_view().success?"Maintenance completed":"Maintenance failed";if(sd_panel_format){sd_panel_format=false;storage_request_usage();}}
    }
}
bool sd_approval_request(SdApproval choice){
    sd_panel_tick();
    auto st=storage_stats();
    if(sd_approval!=SdApproval::None||sd_manager_busy()||!pin_settings_configured()||!st.media||st.usb_owned||!st.accepting)return false;
    sd_approval=choice;sd_approval_generation=st.media_generation;sd_approval_at=millis();
    if(!pin_challenge_show(choice==SdApproval::Format?"ERASE SD CARD":"USB SD MOUNT",[](bool ok){
        auto action=sd_approval;sd_approval=SdApproval::None;
        if(!ok||action==SdApproval::None||!webpanel_is_running()||pin_lock_active()||power_screen_off()||!tool_policy_enabled("SD Manager")||sd_approval_generation!=storage_stats().media_generation){sd_panel_message="Approval cancelled or card/session changed";}
        else if(action==SdApproval::Format){
            // Revoke all unlocked Vault access before erasing its backing card.
            if(vault::configured()&&vault::state()!=vault::State::Locked&&vault::set_locked()!=vault::Result::Ok)sd_panel_message="Could not lock Vault; format refused";
            else{panel_data_close();sd_panel_job=sd_manager_start(SdAction::Format,"/","",0,sd_approval_generation);sd_panel_format=sd_panel_job;sd_panel_message=sd_panel_job?"Formatting card":"SD busy; stop SD users and retry";}
        }else sd_panel_message=usb_sd_start()?"USB storage mounted":"USB mount failed; card busy";
        if(!pin_lock_active()&&!power_screen_off())clock_screen_show();
    })){sd_approval=SdApproval::None;return false;}
    sd_panel_message="Awaiting physical watch PIN";return true;
}
PanelReply sd_status(){
    sd_panel_tick();auto st=storage_stats();auto usage=storage_usage();
    // Full FAT usage scans are explicit, not triggered by polling the Panel.
    PanelReply r;auto& s=r.body;s="{\"status\":";quote(s,sd_panel_message);
    flag(s,"recovery",storage_recovery_blocked());field(s,"recovery_reason",storage_recovery_reason());
    field(s,"lifecycle",storage_state_name(st.state));flag(s,"ejecting",st.state==StorageState::Ejecting);flag(s,"ejected",st.state==StorageState::Ejected);flag(s,"upload_reserved",st.upload_reserved);flag(s,"usb_handover",st.usb_handover_pending);number(s,"usb_users",st.usb_users);number(s,"mounts",st.mounts);number(s,"ejects",st.ejects);number(s,"removals",st.removals);number(s,"priority_advances",st.priority_advances);flag(s,"media",st.media);flag(s,"usb",st.usb_owned);flag(s,"host_active",usb_sd_host_active());
    flag(s,"accepting",st.accepting);flag(s,"remount",storage_needs_remount());
    flag(s,"busy",sd_manager_busy()||st.maintenance_busy);flag(s,"approval",sd_approval!=SdApproval::None);
    flag(s,"usage_valid",usage.valid);flag(s,"usage_pending",usage.pending);
    s+=",\"total\":"+std::to_string(usage.total)+",\"used\":"+std::to_string(usage.used);
    auto flash=record_mirror::flash_usage();number(s,"flash_total",flash.total);number(s,"flash_used",flash.used);
    number(s,"generation",st.media_generation);number(s,"queued",st.pending);number(s,"local_users",st.local_users);
    number(s,"completed",st.completed);number(s,"failed",st.failed);number(s,"rejected",st.rejected);number(s,"cancelled",st.cancelled);number(s,"max_job_ms",st.max_job_ms);number(s,"min_stack_bytes",st.min_stack_bytes);
    field(s,"maintenance_result",sd_manager_view().message.c_str());s+='}';return r;
}
void ui_stack_fields(std::string& s,const DiagSnapshot& d){
    const auto m=d.stack_metrics();
    number(s,"ui_stack",m.headroom);number(s,"ui_stack_capacity",m.capacity);
    number(s,"ui_stack_peak_used",m.peak_used);number(s,"ui_stack_peak_percent",m.peak_percent);
    flag(s,"ui_stack_sampled",m.sampled);field(s,"ui_stack_status",m.status);
}
PanelReply status(){
    PanelReply r;auto& s=r.body;auto d=diagnostics_snapshot();auto c=status_cache_snapshot();
    s="{\"panel\":";quote(s,webpanel_mode()==PanelMode::Lan?"LAN":"AP");
    field(s,"firmware_version",TWATCH_FW_VERSION);field(s,"firmware_edition",TWATCH_FW_EDITION);field(s,"firmware_build",TWATCH_BUILD_ID);
    flag(s,"watch_locked",pin_lock_active());flag(s,"view_only",webpanel_access()==PanelAccess::ViewOnly);number(s,"session_ms",webpanel_session_remaining_ms());number(s,"idle_ms",webpanel_idle_remaining_ms());
    flag(s,"wifi_connected",wifi_manager_connected());field(s,"address",webpanel_address());flag(s,"sd_available",storage_stats().media);flag(s,"screen_off",power_screen_off());
    auto w=weather_get();char conditions[100]{},insight[96]{};weather_format_conditions(w,conditions,sizeof(conditions));weather_format_insight(w,insight,sizeof(insight));field(s,"weather",w.valid?conditions:weather_last_status_text());field(s,"forecast",w.valid?insight:"");
    number(s,"battery",c.battery_percent);flag(s,"charging",c.charging);number(s,"uptime_ms",d.uptime_ms);
    number(s,"heap",d.heap);number(s,"min_heap",d.min_heap);number(s,"largest",d.largest);number(s,"psram",d.psram);
    number(s,"heap_capacity",d.heap_capacity);number(s,"heap_used",d.heap_used);number(s,"heap_free_blocks",d.heap_free_blocks);
    number(s,"psram_capacity",d.psram_capacity);number(s,"psram_used",d.psram_used);number(s,"psram_largest",d.psram_largest);number(s,"psram_min",d.psram_min);
    ui_stack_fields(s,d);number(s,"memory_sample_ms",d.memory_sample_ms);flag(s,"memory_simulated",d.simulated);
    number(s,"core0",d.core0);number(s,"core1",d.core1);number(s,"cpu",d.cpu_mhz);
    number(s,"brightness",settings_get_brightness());number(s,"screenoff_ms",power_get_screenoff_timeout());
    field(s,"power_mode",power_mode_name(power_mode()));
    number(s,"autolock_ms",power_get_autolock_timeout());flag(s,"internet",network_access_enabled());
    for(auto key:{"analog_face","format_12h","show_ampm","show_secs","show_day","show_date","vibrate","motion_wake","screenshot","dim_timeout","dim_brightness","cpu_preference","powersave","save_minutes","save_poll","save_cpu","save_wifi","save_ble","save_nfc","save_gps","save_lora_rx"}){uint32_t value=0;if(settings_panel_get(key,value))number(s,key,value);}
    flag(s,"wifi_autoconnect",wifi_creds_autoconnect_enabled());
    field(s,"vault_storage",record_mirror::vault_store().status());field(s,"idwallet_storage",record_mirror::wallet_store().status());
    auto vs=record_mirror::vault_store().last_sync(),ws=record_mirror::wallet_store().last_sync();
    number(s,"vault_sync_age_s",vs?(millis()-vs)/1000:UINT32_MAX);number(s,"idwallet_sync_age_s",ws?(millis()-ws)/1000:UINT32_MAX);
    flag(s,"vault_configured",vault::configured());number(s,"vault_state",static_cast<int>(vault::state()));
    char clock[24]={};if(c.clock_valid){struct tm local{};clock_screen_get_local_time(&local);strftime(clock,sizeof(clock),"%Y-%m-%dT%H:%M:%S",&local);}
    field(s,"clock_local",clock);s+=",\"radios\":[";
    for(unsigned i=0;i<5;++i){if(i)s+=',';s+="{\"name\":";quote(s,names[i]);field(s,"mode",radio_mode_name(radio_mode(radios[i])));const auto status=radio_power_status(radios[i]);flag(s,"powered",status.powered);field(s,"power_state",radio_power_state(status.state));flag(s,"pending",radio_control_pending(radios[i]));s+='}';}s+="]}";return r;
}
PanelReply tools(){
    PanelReply r;auto& s=r.body;s="[";
    for(unsigned i=0;i<TOOL_CATALOG_COUNT;++i){auto* t=tool_catalog_entry(i);if(!t||!tool_catalog_listed(i))continue;if(s.size()>1)s+=',';
        s+="{\"id\":"+std::to_string(i);field(s,"name",t->label);field(s,"reference",t->reference);field(s,"parent",t->parent?t->parent:"");
        flag(s,"enabled",tool_policy_configured_enabled(t->reference));flag(s,"effective",tool_policy_enabled(t->reference));flag(s,"protected",tool_policy_protected(t->reference));s+='}';
    }s+=']';return r;
}
// Layout catalog includes pinned management tiles and SDK launchable tools;
// the policy catalog above deliberately retains its original IDs and scope.
PanelReply layout_tools(){
    PanelReply r;auto& s=r.body;s="[";
    auto append=[&](const char* ref,const char* name,const char* parent,bool shortcut_only){
        if(s.size()>1)s+=',';
        s+="{\"reference\":";quote(s,ref);field(s,"name",name);field(s,"parent",parent?parent:"");
        if(shortcut_only)flag(s,"shortcut_only",true);
        s+='}';
    };
    append("Tools Manager","Tools Manager",nullptr,true);
    for(unsigned i=0;i<TOOL_CATALOG_COUNT;++i){
        const auto* t=tool_catalog_entry(i);if(t&&tool_catalog_listed(i))append(t->reference,t->label,t->parent,false);
    }
#ifdef TWATCH_ADDON_SDK
    if(addon_sdk_enabled()){
        append("Add-on Manager","Add-on Manager",nullptr,true);
        using namespace twatch::addons;
        for(const auto& p:manager_view().installed.packages)if(p.valid&&compatible(p.manifest,Compatibility{}))
            for(const auto& choice:p.choices)if(choice.enabled)
                for(const auto& t:p.manifest.tools)if(t.id==choice.id&&(t.runtime==Json||t.runtime==Lua)){
                    std::string ref="addon:"+p.id+"/"+t.id;append(ref.c_str(),t.name.c_str(),nullptr,true);
                }
    }
#endif
    s+=']';return r;
}
PanelReply recent_tools(){
    PanelReply r;auto& s=r.body;const auto view=recent_tools_view();s="{\"recent\":[";
    auto append=[&](const RecentToolItem* items,unsigned count){
        for(unsigned i=0;i<count;++i){
            if(i)s+=',';const auto& t=items[i];
            s+="{\"reference\":";quote(s,t.reference);field(s,"name",t.label);field(s,"parent",t.parent?t.parent:"");number(s,"count",t.count);s+='}';
        }
    };
    append(view.recent,view.recent_count);s+="],\"frequent\":[";append(view.frequent,view.frequent_count);s+="]}";return r;
}
PanelReply tasks(){PanelReply r;auto& s=r.body;s="[";for(unsigned i=0;i<task_manager_count();++i){if(i)s+=',';s+="{\"id\":"+std::to_string(i);field(s,"name",task_manager_name(i));flag(s,"running",task_manager_running(i));flag(s,"disconnects",task_manager_disconnects_panel(i));s+='}';}s+=']';return r;}
PanelReply log_page(unsigned before){
    using namespace diaglog;
    auto state=diaglog::status();
    if(!state.ready)return reply(503,"Logging unavailable");
    PanelReply r;
    auto& s=r.body;
    s="{\"session\":"+std::to_string(state.session);
    number(s,"dropped",state.dropped);
    number(s,"overwritten",state.overwritten);
    flag(s,"flash_failed",state.failed);
    flag(s,"pending",state.dirty);
    if(!before){
        s+=",\"sources\":[";
        for(unsigned i=0;i<=Global;++i){
            if(i)s+=',';
            s+='[';quote(s,diaglog::name(i));s+=',';
            s+=std::to_string(unsigned(setting(i)));s+=']';
        }
        s+=']';
    }
    constexpr unsigned limit=12;
    Record rows[limit+1];
    unsigned n=diaglog::read(rows,limit+1,before);
    s+=",\"events\":[";
    for(unsigned i=0;i<n && i<limit;++i){
        const auto& row=rows[i];
        if(i)s+=',';
        s+="{\"boot\":"+std::to_string(row.session);
        s+=",\"uptime_ms\":"+std::to_string(row.ms);
        number(s,"source",row.source);
        number(s,"level",unsigned(row.level));
        char detail[80];
        field(s,"message",diaglog::describe(row,detail,sizeof(detail)));
        number(s,"duration_ms",row.duration);
        s+='}';
    }
    s+="],\"next\":"+std::to_string(n>limit?rows[limit-1].seq:0)+"}";
    return r;
}
PanelReply diag(){PanelReply r;auto& s=r.body;auto d=diagnostics_snapshot();s="{\"reset\":";quote(s,d.reset_reason);number(s,"cpu_mhz",d.cpu_mhz);flag(s,"cpu_auto",cpuAutomaticEnabled());number(s,"max_ui_gap_ms",d.max_ui_gap_ms);number(s,"scroll_frames",d.scroll_frames);number(s,"scroll_gap_ms",d.scroll_gap_ms);number(s,"scroll_max_gap_ms",d.scroll_max_gap_ms);number(s,"scroll_slow_gaps",d.scroll_slow_gaps);number(s,"scroll_render_ms",d.scroll_render_ms);number(s,"scroll_max_render_ms",d.scroll_max_render_ms);number(s,"scroll_refresh_ms",d.scroll_refresh_ms);number(s,"scroll_max_refresh_ms",d.scroll_max_refresh_ms);number(s,"scroll_layout_ms",d.scroll_layout_ms);number(s,"scroll_max_layout_ms",d.scroll_max_layout_ms);number(s,"scroll_display_ms",d.scroll_display_ms);number(s,"scroll_max_display_ms",d.scroll_max_display_ms);number(s,"scroll_other_ms",d.scroll_other_ms);number(s,"scroll_max_other_ms",d.scroll_max_other_ms);number(s,"scroll_gap_samples",d.scroll_gap_samples);number(s,"handler_refresh_ms",d.handler_refresh_ms);number(s,"handler_max_refresh_ms",d.handler_max_refresh_ms);number(s,"handler_other_ms",d.handler_other_ms);number(s,"handler_max_other_ms",d.handler_max_other_ms);auto display=qspi_display_stats();number(s,"qspi_dma_band_bytes",QspiPipeline::capacity);number(s,"qspi_render_strip_limit_bytes",QspiPipeline::render_capacity);number(s,"qspi_flushes",display.flushes);number(s,"qspi_completed",display.completed);number(s,"qspi_dropped",display.dropped);number(s,"qspi_dropped_paused",display.dropped_paused);number(s,"qspi_dropped_unavailable",display.dropped_unavailable);number(s,"qspi_dropped_invalid",display.dropped_invalid);number(s,"qspi_dropped_failed",display.dropped_failed);number(s,"qspi_timeouts",display.timeouts);number(s,"qspi_errors",display.errors);number(s,"qspi_recoveries",display.recoveries);number(s,"qspi_max_submit_us",display.max_submit_us);number(s,"qspi_max_wait_us",display.max_wait_us);number(s,"qspi_max_transfer_us",display.max_transfer_us);number(s,"qspi_max_queue_to_reap_us",display.max_transfer_us);number(s,"qspi_pixel_kib",display.bytes/1024);number(s,"stalls",d.stalls);number(s,"slice_overruns",d.slice_overruns);ui_stack_fields(s,d);number(s,"max_slice_ms",d.max_slice_ms);auto sd=storage_stats();field(s,"sd_lifecycle",storage_state_name(sd.state));number(s,"sd_generation",sd.media_generation);number(s,"sd_local_users",sd.local_users);number(s,"sd_usb_users",sd.usb_users);flag(s,"sd_upload_reserved",sd.upload_reserved);flag(s,"sd_usb_handover",sd.usb_handover_pending);number(s,"sd_mounts",sd.mounts);number(s,"sd_ejects",sd.ejects);number(s,"sd_removals",sd.removals);number(s,"sd_priority_advances",sd.priority_advances);number(s,"sd_background_jobs",sd.priority_dispatched[0]);number(s,"sd_normal_jobs",sd.priority_dispatched[1]);number(s,"sd_interactive_jobs",sd.priority_dispatched[2]);number(s,"sd_critical_jobs",sd.priority_dispatched[3]);number(s,"sd_allocation_failures",sd.allocation_failures);number(s,"sd_pending",sd.pending);number(s,"sd_failures",sd.failed);number(s,"sd_max_job_ms",sd.max_job_ms);number(s,"sd_timing_samples",sd.timing_samples);number(s,"sd_max_wait_ms",sd.max_wait_ms);number(s,"sd_peak_pending",sd.peak_pending);number(s,"sd_peak_bytes",sd.peak_bytes);number(s,"sd_avg_wait_ms",sd.timing_samples?sd.total_wait_ms/sd.timing_samples:0);number(s,"sd_avg_job_ms",sd.timing_samples?sd.total_job_ms/sd.timing_samples:0);s+=",\"sd_write_bytes\":"+std::to_string(sd.write_bytes)+",\"sd_write_elapsed_ms\":"+std::to_string(sd.write_elapsed_ms);number(s,"sd_write_calls",sd.write_calls);number(s,"sd_write_failures",sd.write_failures);flag(s,"sd_media",sd.media);flag(s,"sd_usb",sd.usb_owned);auto radio=radio_manager_stats();field(s,"radio_job",radio_job_name(radio.job));field(s,"radio_failure",radio_failure_name(radio.last_failure));field(s,"radio_stage",radio.last_stage);number(s,"radio_rejections",radio.rejected);number(s,"radio_lock_timeouts",radio.lock_timeouts);auto power=power_lifecycle_stats();field(s,"power_stage",power_stage_name(power.stage));number(s,"power_blockers",power.blockers);number(s,"light_entries",power.light_entries);number(s,"light_aborts",power.light_aborts);
        const auto governor=cpu_governor_stats();
        number(s,"cpu_preference",getPreferredCpuFrequency());
        flag(s,"cpu_temporary",governor.temporary);
        flag(s,"cpu_restore_pending",governor.restore_pending);
        number(s,"cpu_smart_entries",governor.smart_entries);
        number(s,"cpu_smart_restores",governor.smart_restores);
        number(s,"cpu_smart_boosts",governor.smart_boosts);
        number(s,"cpu_smart_failures",governor.smart_failures);
        field(s,"power_mode",power_mode_name(power.mode));
        const auto& bg=d.scheduler;
        field(s,"scheduler_profile",background_profile_name(bg.profile));
        number(s,"scheduler_saving_passes",bg.saving_passes);
        number(s,"scheduler_jobs_run",bg.dispatched);
        number(s,"scheduler_jobs_skipped",bg.skipped);
        number(s,"scheduler_idle_waits",bg.waits);
        number(s,"scheduler_signals",bg.signals);
        number(s,"scheduler_last_request_ms",bg.last_wait_ms);
        number(s,"scheduler_max_request_ms",bg.max_wait_ms);
        number(s,"awake_seconds",power.awake_ms/1000);
        number(s,"ble_normal_seconds",power.ble_normal_ms/1000);
        number(s,"ble_performance_seconds",power.ble_performance_ms/1000);
        number(s,"ble_saving_seconds",power.ble_reduced_ms/1000);
        number(s,"api_timer_wakes",power.scheduled_wakes);
        number(s,"grouped_wakes",power.grouped_wakes);
        number(s,"motion_panel_ms",power.motion_panel_ms);
        number(s,"motion_panel_max_ms",power.motion_panel_max_ms);
        number(s,"saving_seconds",power.saving_ms/1000);
        field(s,"power_owners",power.owners);
        const auto link=ble_link_stats();
        field(s,"ble_link_requested",ble_interval_name(link.requested));
        field(s,"ble_link_applied",ble_interval_name(link.applied));
        number(s,"ble_link_interval_us",uint32_t(link.interval)*1250);
        number(s,"ble_link_latency",link.latency);
        number(s,"ble_link_requests",link.requests);
        number(s,"ble_link_accepted",link.accepted);
        number(s,"ble_link_failures",link.failures);
        number(s,"ble_link_timeouts",link.timeouts);
        number(s,"ble_link_retry_ms",link.retry_ms);
        flag(s,"ble_link_pending",link.pending);
        const auto movement=motion_stats();
        char denial[192];power_last_denial(denial,sizeof(denial),power);
        field(s,"last_sleep_blocker",denial);
        number(s,"saving_entries",power.saving_entries);
        number(s,"sleep_blocked_periods",power.denied_periods);
        number(s,"light_wakes",power.light_wakes);
        number(s,"last_sleep_error",power.last_sleep_error);
        number(s,"short_sleep_bursts",power.short_sleep_bursts);
        number(s,"frequent_wakes",power.frequent_wakes);
        field(s,"burst_source",wake_name(power.burst_source));
        number(s,"motion_bursts",movement.event_bursts);
        number(s,"touch_low_skips",power.touch_low_skips);
        const auto unused=radio_control_idle_stats();
        char suspects[40];power_trial_radios(suspects,sizeof(suspects),unused.last);
        number(s,"idle_radio_periods",unused.episodes);
        field(s,"idle_radio_last",suspects);
        number(s,"idle_radio_released",unused.released);
        number(s,"idle_radio_skipped",unused.skipped);
        number(s,"motion_cpu_wakes",power.motion_cpu_wakes);
        number(s,"motion_gpio_edges",movement.edges);
        number(s,"motion_armed_edges",movement.armed_edges);
        number(s,"motion_source_changes",movement.source_changes);
        number(s,"motion_backup_moves",0); // Legacy API field. Smart Power uses interrupts only.
        flag(s,"motion_verified",movement.verified);
        field(s,"motion_test",movement.test_result);
        const auto gps_power=gps_manager_power_stats();
        field(s,"gps_power_state",gps_power.state);
        number(s,"gps_stationary_ms",gps_power.stationary_ms);
        number(s,"gps_suspensions",gps_power.suspensions);
        number(s,"gps_restores",gps_power.restores);
        if(gps_power.measured)number(s,"gps_last_navigation_ms",gps_power.last_fix_ms);
        field(s,"motion_profile",movement.profile);
        flag(s,"motion_glance",power.motion_glance);
        number(s,"motion_glances",power.motion_glances);
        number(s,"motion_arms",movement.arms);
        number(s,"motion_arm_failures",movement.failures);
        number(s,"motion_events",movement.events);
        number(s,"motion_sleep_events",movement.sleep_events);
        number(s,"motion_sensor_id",movement.sensor_id);
        number(s,"motion_irq_services",movement.irq_services);
        number(s,"motion_irq_wakes",movement.irq_wakes);
        number(s,"motion_unmatched_wakes",movement.unmatched_wakes);
        number(s,"motion_checks",movement.checks);
        number(s,"motion_recoveries",movement.recoveries);
        number(s,"motion_display_requests",power.motion_display_requests);
        number(s,"motion_display_restores",power.motion_display_restores);
        field(s,"nfc_power_state",power.nfc_state);
        field(s,"nfc_consumer",power.nfc_consumer);
        field(s,"ble_power_state",power.ble_state);
        field(s,"ble_consumer",power.ble_consumer);
        field(s,"ble_operation",power.ble_operation);
        number(s,"ble_slow_advertising_entries",power.ble_slow_adverts);
        number(s,"ble_idle_entries",power.ble_entries);
        number(s,"ble_restores",power.ble_restores);
        number(s,"ble_failures",power.ble_failures);
        number(s,"ble_cooldown_ms",power.ble_cooldown_ms);
        field(s,"wifi_power_state",power.wifi_state);
        field(s,"wifi_mode",power.wifi_mode);
        flag(s,"wifi_connected",power.wifi_connected);
        flag(s,"wifi_saving_enabled",power.wifi_enabled);
        flag(s,"wifi_saving_eligible",power.wifi_eligible);
        field(s,"wifi_requested",power.wifi_requested);
        field(s,"wifi_driver",power.wifi_actual);
        field(s,"wifi_consumer",power.wifi_consumer);
        field(s,"wifi_last_demand",power.wifi_last_demand);
        field(s,"wifi_last_error",power.wifi_last_error);
        if(power.wifi_retry_ms==UINT32_MAX)field(s,"wifi_retry_seconds","None");
        else number(s,"wifi_retry_seconds",(power.wifi_retry_ms+999)/1000);
        field(s,"wifi_power_reason",power.wifi_reason);
        field(s,"wifi_last_wake",power.wifi_last_wake);
        number(s,"wifi_performance_seconds",power.wifi_performance_ms/1000);
        number(s,"wifi_normal_seconds",power.wifi_normal_ms/1000);
        number(s,"wifi_listen_beacons",power.wifi_listen_beacons);
        number(s,"wifi_cooldown_ms",power.wifi_cooldown_ms);
        number(s,"wifi_fallbacks",power.wifi_fallbacks);
        number(s,"wifi_fallback_seconds",(power.wifi_fallback_ms+999)/1000);
        number(s,"wifi_modem_policy_seconds",power.wifi_reduced_ms/1000);
        number(s,"wifi_idle_entries",power.wifi_reductions);
        number(s,"wifi_restores",power.wifi_restores);
        number(s,"wifi_idle_reconnects",power.wifi_reconnects);
        number(s,"wifi_power_failures",power.wifi_failures);
        number(s,"lora_sleeps",power.lora_sleeps);
        number(s,"lora_wakes",power.lora_wakes);
        number(s,"lora_errors",power.lora_errors);
        field(s,"last_wake",wake_name(power.last_wake));
        field(s,"next_wake",wake_name(power.next.reason));
        number(s,"next_wake_seconds",power.next.ms==UINT32_MAX?0:power.next.ms/1000);
        number(s,"light_seconds",power.light_ms/1000);
        char blockers[208];
        power_blocks(blockers,sizeof(blockers),power.prior_blocks);
        field(s,"prior_blockers",blockers);
        power_blocks(blockers,sizeof(blockers),UINT32_MAX,power.blocked_ms);
        field(s,"blocked_since_boot",blockers);
        std::string samples;
        for(unsigned i=0;i<power.history_count;++i){
            const auto& point=power.history[i];
            if(i)samples+=" ";
            samples+=std::to_string(point.percent)+(point.charging?"%+":"%");
        }
        field(s,"battery_samples",samples.c_str());
        const auto& trials=power_trials();
        flag(s,"battery_test_active",trials.active());
        field(s,"battery_test_issue",trials.issue()?trials.issue():"");
        s+=",\"battery_tests\":[";
        bool wrote_run=false;
        for(unsigned i=0;i<2;++i){
            const auto& run=trials.result(i!=0);
            if(!run.elapsed)continue;
            if(wrote_run)s+=',';
            wrote_run=true;
            s+=i?"{\"smart_power\":true":"{\"smart_power\":false";
            number(s,"delay_minutes",run.delay_minutes);
            number(s,"duration_ms",run.elapsed);
            char radios[40];
            power_trial_radios(radios,sizeof(radios),run.radios_start);field(s,"radios_start",radios);
            power_trial_radios(radios,sizeof(radios),run.radios_end);field(s,"radios_end",radios);
            number(s,"start_percent",run.first);number(s,"end_percent",run.last);
            number(s,"screen_off_ms",run.blank);number(s,"saving_ms",run.saving);
            number(s,"light_ms",run.light);number(s,"wakes",run.wakes);
            number(s,"aborts",run.aborts);number(s,"glances",run.glances);
            power_blocks(blockers,sizeof(blockers),run.blocker);
            field(s,"top_blocker",blockers);number(s,"top_blocked_ms",run.blocked);
            if(run.rate()>=0)number(s,"drop_tenths_per_hour",run.rate());
            else s+=",\"drop_tenths_per_hour\":null";
            s+='}';
        }
        s+=']';
        number(s,"idle_seconds_left",power.idle_remaining/1000);
        s+=",\"stages\":[";
    for(unsigned i=0;i<unsigned(DiagStage::Count);++i){if(i)s+=',';s+="{\"name\":";quote(s,diagnostics_stage_name(DiagStage(i)));number(s,"last_ms",d.timings[i].last);number(s,"max_ms",d.timings[i].maximum);number(s,"count",d.timings[i].count);s+='}';}
    s+=']';flag(s,"lvgl_timer_trace",diagnostics_lvgl_timer_trace_available());
    flag(s,"crash_history_saved",crash_history_saved());s+=",\"crash_history\":[";
    for(unsigned i=0;i<crash_history_count();++i){CrashReport c{};if(!crash_history_read(i,c))continue;if(i)s+=',';s+="{\"sequence\":"+std::to_string(c.sequence);field(s,"reason",crash_reason_name(c.reason));field(s,"build",c.build);field(s,"tool",c.ui.tool);field(s,"screen",c.ui.screen);field(s,"ui_stage",c.ui.stage);field(s,"storage_tool",c.storage.tool);field(s,"storage_stage",c.storage.stage);number(s,"uptime_ms",c.ui.uptime_ms);number(s,"heap",c.ui.heap);number(s,"psram",c.ui.psram);number(s,"ui_stack",c.ui.stack);s+='}';}s+=']';
    s+=",\"lvgl_screens\":[";
    if(const auto* profile=diagnostics_lvgl_profile()){
        bool first=true;
        for(unsigned i=0;i<unsigned(LvglScreenTag::Count);++i){
            const auto& t=profile->screens[i];if(!t.frames)continue;
            if(!first)s+=',';first=false;s+="{\"screen\":";quote(s,lvgl_screen_name(LvglScreenTag(i)));
            number(s,"frames",t.frames);number(s,"gaps",t.gaps);number(s,"slow_gaps",t.slow_gaps);
            number(s,"max_gap_ms",t.max_gap);number(s,"max_refresh_ms",t.max_refresh);
            number(s,"max_layout_ms",t.max_layout);number(s,"max_display_ms",t.max_display);number(s,"max_other_ms",t.max_other);s+='}';
        }
    }
    s+="],\"lvgl_slow_timers\":[";
    if(const auto* profile=diagnostics_lvgl_profile()){
        bool first=true;
        for(const auto& t:profile->timers){if(!t.count)continue;
            if(!first)s+=',';first=false;s+="{\"screen\":";quote(s,lvgl_screen_name(t.screen));
            field(s,"kind",lvgl_timer_kind_name(t.kind));char addr[24];snprintf(addr,sizeof(addr),"0x%lx",(unsigned long)t.callback);
            field(s,"callback",addr);number(s,"count_over_20ms",t.count);number(s,"max_ms",t.max_ms);s+='}';
        }
    }
    s+="],\"panel_actions\":[";
    for(unsigned i=0;i<audit_count;++i){const auto& e=audit[(audit_next+audit_capacity-audit_count+i)%audit_capacity];if(i)s+=',';s+="{\"operation\":";quote(s,e.operation);number(s,"uptime_ms",e.ms);number(s,"status",e.status);s+='}';}
        s+="]}";
    return r;}
PanelReply memory(){PanelReply r;auto& s=r.body;s="[";for(unsigned i=0;i<unsigned(MemoryOwner::Count);++i){if(i)s+=',';auto owner=MemoryOwner(i);auto d=tw_memory::stats(owner);s+="{\"name\":";quote(s,tw_memory::name(owner));number(s,"bytes",d.bytes);number(s,"peak",d.peak);number(s,"stack",d.stack);number(s,"failures",d.failures);s+='}';}s+=']';return r;}
PanelReply activity(){PanelReply r;auto& s=r.body;s="[";for(size_t i=0;i<network_activity_count()&&i<NETWORK_ACTIVITY_CAPACITY;++i){NetworkActivity e{};if(!network_activity_read(i,e))break;if(s.size()>1)s+=',';char t[40]{};network_activity_format_time(e,t,sizeof(t));s+="{\"time\":";quote(s,t);field(s,"tool",e.tool);field(s,"destination",e.destination);field(s,"protocol",e.protocol);flag(s,"allowed",e.allowed);flag(s,"local",e.local);number(s,"count",e.count);s+='}';}s+=']';return r;}
PanelReply wifi_config(){
    PanelReply r;auto& s=r.body;s="{\"connected\":";s+=wifi_manager_connected()?"true":"false";
    field(s,"address",webpanel_address());flag(s,"ap",webpanel_mode()==PanelMode::AccessPoint);flag(s,"autoconnect",wifi_creds_autoconnect_enabled());
    flag(s,"vault_unlocked",vault::state()==vault::State::Unlocked);flag(s,"legacy",wifi_creds_legacy_available());
    if(wifi_manager_connected()){field(s,"ssid",WiFi.SSID().c_str());number(s,"rssi",WiFi.RSSI());auto ip=WiFi.localIP(),gw=WiFi.gatewayIP(),mask=WiFi.subnetMask();char b[24];
        auto format=[&](const char* key,IPAddress addr){snprintf(b,sizeof(b),"%u.%u.%u.%u",addr[0],addr[1],addr[2],addr[3]);field(s,key,b);};format("ip",ip);format("gateway",gw);format("mask",mask);}
    number(s,"scan",unsigned(wifi_discovery_state()));s+=",\"networks\":[";
    for(size_t i=0;i<wifi_discovery_count();++i){auto* n=wifi_discovery_network(i);if(!n)continue;if(i)s+=',';s+="{\"ssid\":";quote(s,n->ssid);number(s,"rssi",n->rssi);number(s,"channel",n->channel);flag(s,"open",n->open);s+='}';}s+="]}";return r;
}
PanelReply mesh_config(){
    auto m=mesh_privacy_load();PanelReply r;r.body="{\"identity\":";r.body+=meshtastic_announce_enabled()?"true":"false";flag(r.body,"telemetry",meshtastic_telemetry_enabled());flag(r.body,"position",meshtastic_position_sharing_enabled());number(r.body,"identity_interval",m.identity_interval);number(r.body,"telemetry_interval",m.telemetry_interval);number(r.body,"position_interval",m.position_interval);r.body+='}';return r;
}
PanelReply time_config(){
    const auto& c=timezone_config();PanelReply r;auto& b=r.body;b="{\"source\":"+std::to_string(unsigned(c.source));
    number(b,"interval",unsigned(c.interval));number(b,"zone",unsigned(c.zone));number(b,"offset",c.offset_minutes);flag(b,"dst",c.daylight);
    field(b,"primary",c.primary);field(b,"secondary",c.secondary);field(b,"status",timezone_status());flag(b,"running",timezone_running());
    number(b,"gps_elapsed_s",timezone_gps_elapsed_seconds());number(b,"gps_timeout_s",TIMEZONE_GPS_WAIT_MS/1000u);
    struct tm utc{};status_cache_clock(&utc);char local[24]={};
    if(status_cache_snapshot().clock_valid){number(b,"utc_offset",timezone_offset_minutes(c,utc));timezone_localize(&utc);strftime(local,sizeof(local),"%Y-%m-%dT%H:%M:%S",&utc);}
    else number(b,"utc_offset",c.offset_minutes);
    field(b,"clock_local",local);
    struct tm last{};TimeSource last_source=TimeSource::Rtc;char stamp[32]={};
    bool synced=timezone_last_sync(&last,&last_source);
    if(synced)strftime(stamp,sizeof(stamp),"%Y-%m-%d %H:%M:%S UTC",&last);
    flag(b,"last_sync_valid",synced);field(b,"last_sync_utc",stamp);number(b,"last_sync_source",unsigned(last_source));number(b,"last_sync_age_s",timezone_last_sync_age_seconds());b+='}';return r;
}
bool tokens(const std::string& body,std::vector<std::string>& parts,size_t max){
    size_t pos=0;while(true){if(parts.size()>=max)return false;auto end=body.find('\n',pos);parts.push_back(body.substr(pos,end==body.npos?body.npos:end-pos));if(end==body.npos)return true;pos=end+1;}
}
bool parse_time_config(const std::string& body,DateTimeConfig& c){
    std::vector<std::string> a;if(!tokens(body,a,7)||a.size()!=7)return false;
    unsigned src,interval,zone,offset;
    bool negative=!a[3].empty()&&a[3][0]=='-';
    if(!numeric(a[0],3,src)||!numeric(a[1],3,interval)||!numeric(a[2],unsigned(TimeZoneMode::Count)-1,zone)||!numeric(negative?a[3].substr(1):a[3],840,offset)||(a[4]!="0"&&a[4]!="1")||a[5].size()>=96||a[6].size()>=96)return false;
    c=timezone_config();c.source=TimeSource(src);c.interval=TimeInterval(interval);c.zone=TimeZoneMode(zone);c.offset_minutes=negative?-int(offset):int(offset);c.daylight=a[4]=="1";strcpy(c.primary,a[5].c_str());strcpy(c.secondary,a[6].c_str());
    return timezone_config_valid(c);
}
PanelReply save_time(const std::string& body){
    DateTimeConfig c;if(!parse_time_config(body,c))return reply(400,"Invalid timezone settings");
    return reply(timezone_save(c)?200:400,"Date and time settings");
}
template<size_t N>bool copy_field(char (&dest)[N],const std::string& value){if(value.size()>=N)return false;memcpy(dest,value.c_str(),value.size()+1);return true;}
bool decode_field(std::string& value){
    std::string decoded;auto nib=[](char c){return c>='0'&&c<='9'?c-'0':c>='a'&&c<='f'?c-'a'+10:c>='A'&&c<='F'?c-'A'+10:-1;};
    for(size_t i=0;i<value.size();++i){char c=value[i];if(c=='%'){if(i+2>=value.size())return false;int a=nib(value[i+1]),b=nib(value[i+2]);if(a<0||b<0)return false;c=char(a*16+b);i+=2;}if(!c)return false;decoded+=c;}
    value.swap(decoded);return true;
}
struct ProfileHeap{
    ApiProfile* p=static_cast<ApiProfile*>(tw_memory::allocate(MemoryOwner::Panel,sizeof(ApiProfile)));
    ProfileHeap(){if(p)new(p)ApiProfile;}
    ~ProfileHeap(){if(p){encryption::clear(p,sizeof(*p));tw_memory::release(MemoryOwner::Panel,p,sizeof(*p));}}
};
PanelReply api_profiles(){
    PanelReply r;auto& s=r.body;auto a=api_client_status();s="{\"status\":";quote(s,a.text);flag(s,"running",a.running);number(s,"slot",a.slot);number(s,"http",a.http);number(s,"bytes",a.bytes);
    s+=",\"profiles\":[";ProfileHeap p;if(!p.p)return reply(503,"Memory unavailable");
    uint8_t mask=0;if(!api_client_inventory(mask))return reply(503,"Internal flash busy or unavailable");
    bool first=true;for(unsigned i=0;i<API_PROFILE_COUNT;++i){if(!first)s+=',';first=false;s+="{\"slot\":"+std::to_string(i);bool exists=(mask&(1u<<i))!=0;flag(s,"exists",exists);bool readable=exists&&api_client_load(i,*p.p);flag(s,"readable",readable);
       if(readable){auto& v=*p.p;field(s,"name",v.name);number(s,"method",v.method);number(s,"interval",v.interval_minutes);}s+='}';}s+="],\"history\":[";
    for(unsigned i=0;i<api_client_history_count();++i){ApiClientHistory h;if(!api_client_history_get(i,h))break;if(i)s+=',';s+="{\"slot\":"+std::to_string(h.slot);number(s,"http",h.http);number(s,"bytes",h.bytes);number(s,"duration_ms",h.duration_ms);number(s,"finished_ms",h.finished_ms);field(s,"status",h.text);s+='}';}
    s+="]}";return r;
}
PanelReply profile_action(const char* path,const std::string& body){
    if(!tool_policy_enabled("API Tools"))return reply(403,"API Tools disabled");
    if(!strcmp(path,"/api/profile/stop")&&body.empty()){api_client_stop();return reply(200,"Stop requested");}
    unsigned i=0;
    if(!strcmp(path,"/api/profile/details")&&numeric(body,API_PROFILE_COUNT-1,i)){
        ProfileHeap p;if(!p.p||!api_client_load(i,*p.p))return reply(404,"Profile unavailable");
        auto& v=*p.p;PanelReply r;auto& s=r.body;s="{\"slot\":"+std::to_string(i);field(s,"name",v.name);number(s,"method",v.method);field(s,"url",v.url);number(s,"interval",v.interval_minutes);field(s,"body",v.body);field(s,"header1",v.headers[0].name);field(s,"ref1",v.headers[0].reference);field(s,"header2",v.headers[1].name);field(s,"ref2",v.headers[1].reference);s+='}';return r;
    }
    if(!strcmp(path,"/api/profile/run")&&numeric(body,API_PROFILE_COUNT-1,i))return reply(api_client_run(i)?200:409,"API run requested (requires STA or permitted WiFi credentials)");
    if(!strcmp(path,"/api/profile/remove")&&numeric(body,API_PROFILE_COUNT-1,i))return reply(api_client_remove(i)?200:409,"Remove profile");
    if(!strcmp(path,"/api/profile/save")){
        std::vector<std::string> a;unsigned method,interval;
        if(!tokens(body,a,10)||a.size()!=10)return reply(400,"Invalid API profile");
        for(auto& v:a)if(!decode_field(v))return reply(400,"Invalid profile encoding");
        if(!numeric(a[0],API_PROFILE_COUNT-1,i)||!numeric(a[2],4,method)||!numeric(a[5],1440,interval))return reply(400,"Invalid profile values");
        ProfileHeap p;if(!p.p)return reply(503,"Memory unavailable");auto& f=*p.p;f.method=method;f.interval_minutes=interval;
        if(!copy_field(f.name,a[1])||!copy_field(f.url,a[3])||!copy_field(f.body,a[4])||!copy_field(f.headers[0].name,a[6])||!copy_field(f.headers[0].reference,a[7])||!copy_field(f.headers[1].name,a[8])||!copy_field(f.headers[1].reference,a[9]))return reply(400,"Field exceeds limit");
        return reply(api_client_save(i,f)?200:409,"Save API profile");
    }
    return reply(404,"Unknown API profile operation");
}

#ifdef TWATCH_ADDON_SDK
using namespace twatch::addons;
bool panel_addon_job=false;
PanelReply addons(){
    PanelReply r;if(!addon_sdk_enabled()){r.body="{\"available\":false}";return r;}auto& s=r.body;const auto& v=manager_view();s="{\"available\":true";flag(s,"busy",manager_busy());flag(s,"ready",v.ready);flag(s,"trusted",v.trusted);field(s,"status",message(v.result));field(s,"source",v.url.c_str());field(s,"fingerprint",v.fingerprint.c_str());s+=",\"installed\":[";
    bool first=true;for(auto& p:v.installed.packages){if(!first)s+=',';first=false;s+="{\"id\":";quote(s,p.id.c_str());field(s,"name",p.manifest.name.c_str());field(s,"version",p.active.ver.str().c_str());flag(s,"rollback",p.previous.present());s+='}';}
    s+="],\"catalog\":[";first=true;for(auto& p:v.remote.packages){if(!first)s+=',';first=false;s+="{\"id\":";quote(s,p.id.c_str());field(s,"name",p.name.c_str());field(s,"version",p.ver.str().c_str());s+='}';}s+="]}";return r;
}
PanelReply addon_action(const char* path,const std::string& body){
    if(!tool_policy_enabled("Add-on Manager"))return reply(403,"Add-on Manager disabled");
    std::vector<std::string> a;if(!tokens(body,a,4))return reply(400,"Invalid add-on operation");
    const auto& v=manager_view();Request r;
    if(!strcmp(path,"/api/addon/details")&&a.size()==1){
        for(auto& p:v.installed.packages)if(p.id==a[0]){PanelReply out;out.body="[";bool first=true;for(auto& c:p.choices){if(!first)out.body+=',';first=false;out.body+="{\"id\":";quote(out.body,c.id.c_str());flag(out.body,"enabled",c.enabled);flag(out.body,"auto_start",c.auto_start);number(out.body,"grants",c.granted);out.body+='}';}out.body+=']';return out;}
        return reply(404,"Package not found");
    }
    if(manager_busy())return reply(409,"Add-on Manager busy");
    if(!strcmp(path,"/api/addon/load")&&body.empty())r.action=Action::Load;
    else if(!strcmp(path,"/api/addon/refresh")&&body.empty())r.action=Action::Refresh;
    else if(!strcmp(path,"/api/addon/source")&&https_url(body)){r.action=Action::SetUrl;r.value=body;}
    else if(!strcmp(path,"/api/addon/direct")&&https_url(body)){r.action=Action::InstallDirect;r.value=body;}
    else if(!strcmp(path,"/api/addon/sd")&&body.size()<=96&&!body.empty()&&body.find_first_of("/\\:") == body.npos){r.action=Action::ImportSd;r.value=body;}
    else if((!strcmp(path,"/api/addon/install")||!strcmp(path,"/api/addon/remove")||!strcmp(path,"/api/addon/rollback"))&&package_id(body)){
        r.package=body;r.action=!strcmp(path,"/api/addon/install")?Action::Install:!strcmp(path,"/api/addon/remove")?Action::Remove:Action::Rollback;
    }else if((!strcmp(path,"/api/addon/enable")||!strcmp(path,"/api/addon/autostart")||!strcmp(path,"/api/addon/stop"))&&a.size()==3&&package_id(a[0])&&tool_id(a[1])&&(a[2]=="0"||a[2]=="1")){
        bool found=false;for(auto& p:v.installed.packages)if(p.id==a[0])for(auto& c:p.choices)if(c.id==a[1]){found=true;r.grants=c.granted;}
        if(!found)return reply(404,"Unknown add-on tool");
        r.package=a[0];r.tool=a[1];r.enabled=a[2]=="1";
        if(!strcmp(path,"/api/addon/stop")){std::string ref="addon:"+r.package+"/"+r.tool;json_tool_stop(ref.c_str());return reply(200,"Stop requested");}
        r.action=!strcmp(path,"/api/addon/enable")?Action::SetTool:Action::SetAutoStart;
    }else return reply(400,"Invalid add-on operation");
    if(!manager_start(std::move(r)))return reply(409,"Add-on manager unavailable or busy");
    panel_addon_job=true;return reply(202,"Queued");
}
#else
PanelReply addons(){PanelReply r;r.body="{\"available\":false}";return r;}
#endif

}
static PanelReply dispatch_impl(bool post,const char* path,const std::string& body){
    if(power_shutting_down()||!webpanel_is_running())return reply(403,"Panel unavailable");
    if(!webpanel_session_remaining_ms())return reply(401,"Session expired");
    if(!post&&path&&!strcmp(path,"/api/session/check")){
        PanelReply r;r.body="{\"session_ms\":"+std::to_string(webpanel_session_remaining_ms())+
            ",\"idle_ms\":"+std::to_string(webpanel_idle_remaining_ms())+"}";
        return r;
    }
    if(webpanel_is_paused())return reply(423,"Resume Panel on the watch");
    if(!webpanel_record_activity())return reply(423,"Resume Panel on the watch");
    if(!path||body.size()>LAYOUT_MAX_BYTES||body.find('\0')!=std::string::npos)return reply(400,"Invalid request");
    // An already authenticated client may extend its own session without
    // changing access level or interrupting the currently queued data job.
    if(post&&!strcmp(path,"/api/session/extend")){
        if(!body.empty())return reply(400,"Unexpected extension parameters");
        if(!webpanel_extend_session())return reply(409,"Cannot extend session");
        PanelReply r;r.status=200;r.body="{\"session_ms\":"+std::to_string(webpanel_session_remaining_ms())+"}";
        return r;
    }
    if(pin_lock_active()&&strncmp(path,"/api/data/",10)&&
       (post||(strcmp(path,"/api/status")&&strcmp(path,"/api/sd/status"))))
        return reply(403,"Unlock watch for this action");
    if(webpanel_access()==PanelAccess::ViewOnly){
        bool allowed=!post&&(!strcmp(path,"/api/status")||!strcmp(path,"/api/memory")||!strcmp(path,"/api/diagnostics")||!strcmp(path,"/api/logs")||!strncmp(path,"/api/logs/page/",15)||!strcmp(path,"/api/network")||!strcmp(path,"/api/screen/frame")||!strncmp(path,"/api/screen/frame/",18));
        allowed=allowed||(post&&(!strcmp(path,"/api/screen/start")||!strcmp(path,"/api/screen/stop")));
        if(!allowed)return reply(403,"View-only session");
    }
    if(!strncmp(path,"/api/screen/",12))return panel_screen_dispatch(post,path,body);
    if(!strncmp(path,"/api/maps/",10))return panel_maps_dispatch(post,path,body);
    if(!strncmp(path,"/api/data/",10))return panel_data_dispatch(post,path,body);
    unsigned n=0;
    if(!post&&!strcmp(path,"/api/logs"))return log_page(0);
    if(!post&&!strncmp(path,"/api/logs/page/",15)){
        if(!numeric(path+15,UINT32_MAX,n)||!n)return reply(400,"Invalid log cursor");
        return log_page(n);
    }
    if(post&&!strcmp(path,"/api/logs/level")){
        auto split=body.find('=');
        unsigned level;
        if(split==std::string::npos || !numeric(body.substr(0,split),diaglog::Global,n) ||
           !numeric(body.substr(split+1),n==diaglog::Global?5:6,level))return reply(400,"Invalid logging level");
        return diaglog::configure(n,diaglog::Level(level))?reply(200,"Saved"):reply(503,"Logging settings unavailable");
    }
    if(post&&!strcmp(path,"/api/gps/hint")){
        if(body=="clear"){location::clear(location::Source::Panel);return reply(200,"Location cleared");}
        if(!tool_policy_enabled("tool:gps/status"))return reply(403,"GPS Status disabled");
        std::vector<std::string> fields;
        unsigned lat,lon,accuracy,age;
        if(body.size()>48 || !tokens(body,fields,4) || fields.size()!=4 ||
           !numeric(fields[0],180000000,lat) || !numeric(fields[1],360000000,lon) ||
           !numeric(fields[2],100,accuracy) || !accuracy || !numeric(fields[3],10000,age))
            return reply(400,"Invalid location hint");
        if(!location::from_panel({lat/1e6-90,lon/1e6-180,accuracy,age}))
            return reply(409,"Location sharing unavailable");
        return reply(200,"Temporary Maps location received");
    }
    if(post&&!strcmp(path,"/api/gps/manual")){
        if(!tool_policy_enabled("tool:gps/status"))return reply(403,"GPS Status disabled");
        if(body=="1")return reply(gps_manager_acquire(GpsClient::Manual)?200:409,"Manual GPS lease");
        if(body=="0"){gps_manager_release(GpsClient::Manual);return reply(200,"Manual GPS released; other owners unchanged");}
        return reply(400,"Invalid GPS request");
    }
    if(post&&(!strcmp(path,"/api/alarm")||!strncmp(path,"/api/alarm/",11)||!strncmp(path,"/api/timer/",11)||!strncmp(path,"/api/stopwatch/",15)))return time_tool_action(path,body);
    if(post&&!strncmp(path,"/api/profile/",13))return profile_action(path,body);
#ifdef TWATCH_ADDON_SDK
    if(post&&!strncmp(path,"/api/addon/",11))return addon_action(path,body);
#endif
    if(!post){
        if(!strcmp(path,"/api/status"))return status();
        if(!strcmp(path,"/api/time-tools"))return time_tools();
        if(!strcmp(path,"/api/gps/status"))return gps_status();
        if(!strcmp(path,"/api/sd/status"))return tool_policy_enabled("SD Manager")?sd_status():reply(403,"SD Manager disabled");
        if(!strcmp(path,"/api/addons"))return addons();
        if(!strcmp(path,"/api/time"))return time_config();
        if(!strcmp(path,"/api/wifi"))return wifi_config();
        if(!strcmp(path,"/api/mesh"))return mesh_config();
        if(!strcmp(path,"/api/profiles"))return api_profiles();
        if(!strcmp(path,"/api/tools"))return tools();
        if(!strcmp(path,"/api/layout/tools"))return layout_tools();
        if(!strcmp(path,"/api/recent-tools"))return tool_policy_enabled("Recent Tools")?recent_tools():reply(403,"Recent Tools disabled");
        if(!strcmp(path,"/api/tasks"))return tasks();
        if(!strcmp(path,"/api/memory"))return memory();
        if(!strcmp(path,"/api/diagnostics"))return diag();
        if(!strcmp(path,"/api/network"))return activity();
        if(!strcmp(path,"/api/layout/default")){
            size_t size=0;const char* data=layout_embedded_data(size);PanelReply r;r.type="text/plain";r.body.assign(data,size);return r;
        }
        if(!strcmp(path,"/api/layout/status")){
            auto state=layout_status();auto result=layout_remote_result();
            PanelReply r;auto& s=r.body;s="{\"source\":";
            quote(s,state.source==LayoutSource::Internal?"Internal":state.source==LayoutSource::Backup?"Backup":"Embedded");
            flag(s,"flash_ready",state.flash_ready);flag(s,"invalid_internal",state.invalid_internal);
            field(s,"url",layout_remote_url());flag(s,"busy",layout_remote_busy());
            flag(s,"success",result==LayoutRemoteResult::Applied||result==LayoutRemoteResult::Downloaded);
            field(s,"message",layout_remote_message());s+='}';return r;
        }
        if(!strcmp(path,"/api/layout/sd")){
            if(layout_remote_busy())return reply(409,"Layout download running");
            std::vector<std::string> files;auto result=layout_list_sd(files);
            if(result!=LayoutResult::Ok)return reply(409,layout_result_message(result));
            PanelReply r;r.body="[";bool first=true;
            for(const auto& file:files){if(!first)r.body+=',';first=false;quote(r.body,file.c_str());}
            r.body+=']';return r;
        }
        if(!strcmp(path,"/api/layout")){PanelReply r;r.type="text/plain";if(!layout_active_text(r.body))return reply(503,"Layout unavailable");return r;}
    }else{
        if(!strncmp(path,"/api/sd/",8)){
            if(!tool_policy_enabled("SD Manager"))return reply(403,"SD Manager disabled");
            if(!strcmp(path,"/api/sd/eject")&&body=="EJECT SD CARD"){
                storage_release_image_cache();return reply(storage_request_eject()?202:409,"Eject request: wait for the ejected state; if busy, stop SD operations and retry");
            }
            if(!strcmp(path,"/api/sd/mount")&&body.empty())return reply(storage_request_mount()?202:409,"Explicit SD mount request");
            if(!strcmp(path,"/api/sd/refresh")&&body.empty())return reply(storage_request_usage()?202:409,"Storage usage refresh");
            if(!strcmp(path,"/api/sd/format")&&body=="ERASE SD CARD")return reply(sd_approval_request(SdApproval::Format)?202:409,"Confirm format with the physical Watch PIN");
            if(!strcmp(path,"/api/sd/usb/mount")&&body.empty())return reply(sd_approval_request(SdApproval::UsbMount)?202:409,"Confirm USB mount with the physical Watch PIN");
            if(!strcmp(path,"/api/sd/usb/unmount")&&body=="HOST EJECTED"){
                if(usb_sd_host_active())return reply(409,"Host still accessing card; eject safely first");
                usb_sd_stop();sd_panel_message="USB unmount requested; safely eject on computer and wait for remount";return reply(200,sd_panel_message);
            }
            if(body.empty()&&(!strcmp(path,"/api/sd/check")||!strcmp(path,"/api/sd/benchmark")||!strcmp(path,"/api/sd/initialize"))){
                const bool initialize=!strcmp(path,"/api/sd/initialize");
                if(initialize) CALLISTO_LOG(ToolId::Sd, Info, InitPanel);
                if(sd_manager_busy()||sd_approval!=SdApproval::None){
                    if(initialize) CALLISTO_LOG(ToolId::Sd, Warning, InitBusy);
                    return reply(409,"SD maintenance or approval pending");
                }
                sd_panel_job=sd_manager_start(!strcmp(path,"/api/sd/check")?SdAction::Check:!strcmp(path,"/api/sd/benchmark")?SdAction::Benchmark:SdAction::Initialize);
                if(sd_panel_job)sd_panel_message="Maintenance running";
                return reply(sd_panel_job?202:409,sd_panel_job?"Maintenance queued":"SD busy; try again");
            }
            return reply(400,"Invalid SD operation");
        }
        if(!strcmp(path,"/api/backup/create")&&body.empty()){
            std::string name,message;if(!config_backup_create(name,message))return reply(503,message.c_str());
            PanelReply r;r.body="{\"name\":";quote(r.body,name.c_str());r.body+='}';return r;
        }
        if(!strcmp(path,"/api/backup/inspect")){
            std::string message;bool ok=config_backup_inspect(body.c_str(),message);return reply(ok?200:409,message.c_str());
        }
        if(!strcmp(path,"/api/backup/restore")){
            std::string message;
            if(!config_backup_request_restore(body.c_str(),&message))return reply(409,message.c_str());
            return reply(202,"Approve the restore on the watch using its PIN; Panel will disconnect");
        }
        if(!strcmp(path,"/api/settings")){
            auto eq=body.find('=');unsigned value;
            if(eq==body.npos||!numeric(body.substr(eq+1),300000,value))return reply(400,"Invalid setting");
            return reply(settings_panel_set(body.substr(0,eq).c_str(),value)?200:409,"Settings update");
        }
        if(!strcmp(path,"/api/time"))return save_time(body);
        if(!strcmp(path,"/api/time/manual")){
            const auto split=body.find('\n');
            const auto stamp=body.substr(0,split);
            int year,month,day,hour,minute,second;char rest=0;
            if(sscanf(stamp.c_str(),"%d-%d-%dT%d:%d:%d%c",&year,&month,&day,&hour,&minute,&second,&rest)!=6||
                year<2020||year>2060||month<1||month>12||day<1||day>31||hour<0||hour>23||minute<0||minute>59||second<0||second>59)return reply(400,"Invalid local time");
            struct tm local{};local.tm_year=year-1900;local.tm_mon=month-1;local.tm_mday=day;local.tm_hour=hour;local.tm_min=minute;local.tm_sec=second;
            auto c=timezone_config();
            if(split!=body.npos&&(!parse_time_config(body.substr(split+1),c)||c.source!=TimeSource::Manual))return reply(400,"Invalid manual time settings");
            return reply(timezone_set_manual(local,c)?200:409,"Set time");
        }
        if(!strcmp(path,"/api/time/sync")&&body.empty()){bool ok=timezone_sync_now();return reply(ok?200:409,timezone_status());}
        if(!strcmp(path,"/api/wifi/autoconnect")&&(body=="0"||body=="1"))return reply(wifi_creds_set_autoconnect(body=="1",false)?200:503,"Auto-connect preference; current link unchanged");
        if(!strcmp(path,"/api/wifi/scan")&&body.empty())return reply(webpanel_mode()==PanelMode::Lan&&wifi_discovery_start()?200:409,"Scan needs available LAN radio");
        if(!strcmp(path,"/api/weather/refresh")&&body.empty())return reply(weather_fetch_async()?200:409,"Weather refresh requested");
        if(!strcmp(path,"/api/mesh/disable")){
            auto m=mesh_privacy_load();if(body=="identity")m.identity=false;else if(body=="telemetry")m.telemetry=false;else if(body=="position")m.position=false;else return reply(400,"Unknown sharing type");
            if(!mesh_privacy_save(m))return reply(503,"Privacy persistence failed");
            if(body=="identity")meshtastic_set_announce(false,0);else if(body=="telemetry")meshtastic_set_telemetry(false);else meshtastic_set_position_sharing(false,0);
            return reply(200,"Sharing disabled");
        }
        if((!strcmp(path,"/api/layout")||!strncmp(path,"/api/layout/",12)||!strcmp(path,"/api/shortcuts"))&&layout_remote_busy())
            return reply(409,"Layout download running");
        if(!strcmp(path,"/api/layout/sd/import")){
            auto result=layout_import_sd(body.c_str());return reply(result==LayoutResult::Ok?200:400,layout_result_message(result));
        }
        if(!strcmp(path,"/api/layout/sd/export")&&(body=="current"||body=="default")){
            auto result=layout_export_sd(body=="default");return reply(result==LayoutResult::Ok?200:409,layout_result_message(result));
        }
        if(!strcmp(path,"/api/layout/url")){
            if(body.size()>LAYOUT_URL_MAX||(!body.empty()&&!layout_remote_valid_url(body.c_str())))return reply(400,"Invalid source URL");
            return reply(layout_remote_set_url(body.c_str())?200:409,"Layout source URL");
        }
        if(!strcmp(path,"/api/layout/download")&&(body=="sd"||body=="apply")){
            if(webpanel_mode()!=PanelMode::Lan)return reply(409,"URL download needs LAN mode");
            bool ok=layout_remote_start(body=="apply");return reply(ok?202:409,layout_remote_message());
        }
        if(!strcmp(path,"/api/layout")){auto result=layout_save_text(body.data(),body.size());return reply(result==LayoutResult::Ok?200:400,layout_result_message(result));}
        if(!strcmp(path,"/api/shortcuts")){auto result=layout_set_shortcuts(body.c_str());return reply(result==LayoutResult::Ok?200:400,layout_result_message(result));}
        if(!strcmp(path,"/api/brightness")&&numeric(body,255,n)&&n>0){settings_set_brightness(n);return reply(200,"Updated");}
        if(!strcmp(path,"/api/internet")&&(body=="0"||body=="1"))return reply(network_access_set_enabled(body=="1")?200:503,"Internet policy update");
        if(!strcmp(path,"/api/screenoff")&&numeric(body,300000,n)&&(n==0||n==60000||n==300000))return reply(settings_set_idle_timeout(false,n)?200:503,"Screen-off preference");
        if(!strcmp(path,"/api/autolock")&&numeric(body,3600000,n)&&(n==0||n==300000||n==3600000))return reply(settings_set_idle_timeout(true,n)?200:503,"Auto-lock preference");
        if(!strcmp(path,"/api/tools/apply")){
            // id=expected,desired, one line per changed built-in tool.
            if(body.empty()||body.size()>1024)return reply(400,"Invalid tool draft");
            std::vector<std::string> rows;
            if(!tokens(body,rows,TOOL_CATALOG_COUNT))return reply(400,"Too many tool changes");
            std::vector<ToolPolicyChange> changes;changes.reserve(rows.size());
            uint64_t seen=0;
            for(const auto& row:rows){
                auto eq=row.find('=');unsigned id=0;
                if(eq==row.npos||row.size()!=eq+4||!numeric(row.substr(0,eq),TOOL_CATALOG_COUNT-1,id)||
                   row[eq+2]!=','||(row[eq+1]!='0'&&row[eq+1]!='1')||(row[eq+3]!='0'&&row[eq+3]!='1')||
                   (seen&(uint64_t(1)<<id)))return reply(400,"Invalid tool draft");
                seen|=uint64_t(1)<<id;
                auto* t=tool_catalog_entry(id);
                if(!t||tool_policy_protected(t->reference)||!strcmp(t->reference,"Panel")||!strcmp(t->reference,"WiFi"))return reply(403,"Protected tool");
                changes.push_back({t->reference,row[eq+1]=='1',row[eq+3]=='1'});
            }
            switch(tool_policy_apply(changes.data(),changes.size())){
                case ToolPolicyApplyResult::Ok:return reply(200,"Tool changes applied");
                case ToolPolicyApplyResult::Conflict:return reply(409,"Tools changed elsewhere. Refresh before applying.");
                case ToolPolicyApplyResult::SaveFailed:return reply(503,"Could not save tool policy. Nothing applied.");
                default:return reply(400,"Invalid tool draft");
            }
        }
        auto eq=body.find('=');unsigned id=0;
        if(eq!=std::string::npos&&numeric(body.substr(0,eq),TOOL_CATALOG_COUNT,id)){
            auto value=body.substr(eq+1);
            if(!strcmp(path,"/api/radio")&&id<5&&(value=="On"||value=="Off"||value=="Auto"||value=="On-Demand")){
                // Never destroy the live management transport inside a request.
                if(id==0&&value=="Off")return reply(409,"Turn WiFi off on watch after stopping Panel");
                auto m=value=="On"?RadioMode::On:value=="Off"?RadioMode::Off:RadioMode::Auto;
                return reply(radio_control_set_mode(radios[id],m)?200:409,"Radio policy update");
            }
            if(!strcmp(path,"/api/tool")&&id<TOOL_CATALOG_COUNT&&(value=="0"||value=="1")){
                auto* t=tool_catalog_entry(id);if(!t||tool_policy_protected(t->reference)||!strcmp(t->reference,"Panel")||!strcmp(t->reference,"WiFi"))return reply(403,"Protected tool");
                return reply(tool_policy_set(t->reference,value=="1")?200:409,"Tool policy update");
            }
        }
        if(!strcmp(path,"/api/task/stop-others")&&body.empty()){
            task_manager_stop_all(true);return reply(200,"Stop requested for other active tasks");
        }
        if((!strcmp(path,"/api/task/stop-all")||!strcmp(path,"/api/task/radio-off"))&&body.empty()){
            auto r=reply(202,"Shutdown requested; Panel will disconnect");
            r.after_reply=!strcmp(path,"/api/task/radio-off")?PanelAfterReply::RadioOff:PanelAfterReply::StopAll;
            return r;
        }
        if(!strcmp(path,"/api/task/stop")&&numeric(body,task_manager_count(),n)&&n<task_manager_count()){
            if(!task_manager_running(n))return reply(409,"Task is not running");
            if(task_manager_disconnects_panel(n)){
                auto r=reply(202,"Stop requested; Panel will disconnect");
                r.after_reply=!strcmp(task_manager_name(n),"Panel")?PanelAfterReply::StopPanel:PanelAfterReply::StopWifi;
                return r;
            }
            return reply(task_manager_stop(n)?200:409,"Task stop requested");
        }
        if(!strcmp(path,"/api/vault/sync")&&body.empty())return reply(record_mirror::vault_store().request(true)?202:409,record_mirror::vault_store().status());
        if(!strcmp(path,"/api/idwallet/sync")&&body.empty())return reply(record_mirror::wallet_store().request(true)?202:409,record_mirror::wallet_store().status());
        if(!strcmp(path,"/api/vault/lock")&&body.empty())return reply(vault::set_locked()==vault::Result::Ok?200:409,"Vault lock requested");
    }
    return reply(404,"Unknown or invalid operation");
}

PanelReply panel_api_dispatch(bool post,const char* path,const std::string& body){
    const uint32_t started=millis();
    auto r=dispatch_impl(post,path,body);
    if(path && strncmp(path,"/api/logs",9)){
        if(r.status>=500) CALLISTO_LOG(ToolId::Panel, Error, PanelRequest, millis()-started);
        else if(r.status>=400) CALLISTO_LOG(ToolId::Panel, Warning, PanelRequest, millis()-started);
        else CALLISTO_LOG(ToolId::Panel, Debug, PanelRequest, millis()-started);
    }
    if(post&&path&&r.status>=200&&r.status<300&&strncmp(path,"/api/screen/",12)&&
       strcmp(path,"/api/data/browse")&&strncmp(path,"/api/data/read",14)&&
       strncmp(path,"/api/data/upload/chunk",22)&&strcmp(path,"/api/data/vault/list")&&
       strcmp(path,"/api/data/cards")&&strcmp(path,"/api/data/card/read")&&strcmp(path,"/api/data/vault/get-grants"))
        audit_append(path,r.status);
    return r;
}

void panel_api_complete_action(PanelAfterReply action){
    // Transport is already stopped. Never free a mailbox while an HTTP
    // response is still being serialized/sent.
    switch(action){
        case PanelAfterReply::StopWifi:radio_control_set_mode(RadioKind::Wifi,RadioMode::Off);break;
        case PanelAfterReply::StopAll:task_manager_stop_all(false);break;
        case PanelAfterReply::RadioOff:task_manager_radios_off();break;
        default:break;
    }
}

void panel_api_tick(){
    panel_screen_tick();sd_panel_tick();panel_maps_tick();
#ifdef TWATCH_ADDON_SDK
    if(panel_addon_job&&!manager_busy())panel_addon_job=false;
#endif
}
void panel_api_pause(){
    sd_approval=SdApproval::None;
    panel_screen_close();
    panel_maps_close();
    panel_data_pause();
}
void panel_api_close(){
    location::clear(location::Source::Panel);
    audit_count=audit_next=0;sd_approval=SdApproval::None;sd_panel_message="Ready";
    panel_screen_close();panel_maps_close();
#ifdef TWATCH_ADDON_SDK
    if(panel_addon_job&&manager_busy())manager_cancel();
    panel_addon_job=false;
#endif
}

