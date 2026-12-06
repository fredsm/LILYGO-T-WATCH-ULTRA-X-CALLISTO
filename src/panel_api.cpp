#include "panel_api.h"
#include "webpanel.h"
#include "radio_control.h"
#include "network_access.h"
#include "settings_screen.h"
#include "power_manager.h"
#include "pin_lock_screen.h"
#include "tool_policy.h"
#include "shortcut_registry.h"
#include "task_manager.h"
#include "layout_config.h"
#include "diagnostics_manager.h"
#include "status_cache.h"
#include "memory_manager.h"
#include "vault_manager.h"
#include <Arduino.h>
#include <cstdio>
#include <cstring>
#include <cstdlib>
void clock_screen_get_local_time(struct tm*);
namespace {
PanelReply reply(int code,const char* message){PanelReply r;r.status=code;r.body="{\"message\":\"";r.body+=message;r.body+="\"}";return r;}
void quote(std::string& s,const char* p){
    s+='"';for(;p&&*p;++p){unsigned char c=*p;if(c=='"'||c=='\\'){s+='\\';s+=char(c);}
    else if(c<32){char b[7];snprintf(b,sizeof(b),"\\u%04x",unsigned(c));s+=b;}else s+=char(c);}s+='"';
}
void field(std::string& s,const char* key,const char* value){s+=',';quote(s,key);s+=':';quote(s,value);}
void number(std::string& s,const char* key,long v){s+=',';quote(s,key);s+=':';s+=std::to_string(v);}
void flag(std::string& s,const char* key,bool v){s+=',';quote(s,key);s+=v?":true":":false";}
constexpr RadioKind radios[]={RadioKind::Wifi,RadioKind::Bluetooth,RadioKind::Gps,RadioKind::LoRa,RadioKind::Nfc};
const char* names[]={"WiFi","Bluetooth","GPS","LoRa","NFC"};
bool numeric(const std::string& text,unsigned max,unsigned& out){
    if(text.empty()||text.size()>10)return false;unsigned long n=0;
    for(char c:text){if(c<'0'||c>'9'||unsigned(c-'0')>max||n>(max-unsigned(c-'0'))/10ul)return false;n=n*10+unsigned(c-'0');if(n>max)return false;}out=unsigned(n);return true;
}
PanelReply status(){
    PanelReply r;auto& s=r.body;auto d=diagnostics_snapshot();auto c=status_cache_snapshot();
    s="{\"panel\":";quote(s,webpanel_mode()==PanelMode::Lan?"LAN":"AP");
    number(s,"battery",c.battery_percent);flag(s,"charging",c.charging);number(s,"uptime_ms",d.uptime_ms);
    number(s,"heap",d.heap);number(s,"min_heap",d.min_heap);number(s,"largest",d.largest);number(s,"psram",d.psram);
    number(s,"core0",d.core0);number(s,"core1",d.core1);number(s,"cpu",d.cpu_mhz);
    number(s,"brightness",settings_get_brightness());number(s,"screenoff_ms",power_get_screenoff_timeout());
    number(s,"autolock_ms",power_get_autolock_timeout());flag(s,"internet",network_access_enabled());
    flag(s,"vault_configured",vault::configured());number(s,"vault_state",static_cast<int>(vault::state()));
    char clock[24]={};if(c.clock_valid){struct tm local{};clock_screen_get_local_time(&local);strftime(clock,sizeof(clock),"%Y-%m-%dT%H:%M:%S",&local);}
    field(s,"clock_local",clock);s+=",\"radios\":[";
    for(unsigned i=0;i<5;++i){if(i)s+=',';s+="{\"name\":";quote(s,names[i]);field(s,"mode",radio_mode_name(radio_mode(radios[i])));flag(s,"powered",radio_control_powered(radios[i]));s+='}';}s+="]}";return r;
}
PanelReply tools(){
    PanelReply r;auto& s=r.body;s="[";
    for(unsigned i=0;i<TOOL_CATALOG_COUNT;++i){auto* t=tool_catalog_entry(i);if(!tool_catalog_available(i))continue;if(s.size()>1)s+=',';
        s+="{\"id\":"+std::to_string(i);field(s,"name",t->label);field(s,"reference",t->reference);field(s,"parent",t->parent?t->parent:"");
        flag(s,"enabled",tool_policy_configured_enabled(t->reference));flag(s,"effective",tool_policy_enabled(t->reference));flag(s,"protected",tool_policy_protected(t->reference));s+='}';
    }s+=']';return r;
}
PanelReply tasks(){PanelReply r;auto& s=r.body;s="[";for(unsigned i=0;i<task_manager_count();++i){if(i)s+=',';s+="{\"id\":"+std::to_string(i);field(s,"name",task_manager_name(i));flag(s,"running",task_manager_running(i));s+='}';}s+=']';return r;}
PanelReply diag(){PanelReply r;auto& s=r.body;auto d=diagnostics_snapshot();s="{\"reset\":";quote(s,d.reset_reason);number(s,"max_ui_gap_ms",d.max_ui_gap_ms);number(s,"stalls",d.stalls);number(s,"slice_overruns",d.slice_overruns);s+=",\"stages\":[";
    for(unsigned i=0;i<unsigned(DiagStage::Count);++i){if(i)s+=',';s+="{\"name\":";quote(s,diagnostics_stage_name(DiagStage(i)));number(s,"last_ms",d.timings[i].last);number(s,"max_ms",d.timings[i].maximum);number(s,"count",d.timings[i].count);s+='}';}
    s+="]}";
    return r;}
PanelReply memory(){PanelReply r;auto& s=r.body;s="[";for(unsigned i=0;i<unsigned(MemoryOwner::Count);++i){if(i)s+=',';auto owner=MemoryOwner(i);auto d=tw_memory::stats(owner);s+="{\"name\":";quote(s,tw_memory::name(owner));number(s,"bytes",d.bytes);number(s,"peak",d.peak);number(s,"stack",d.stack);number(s,"failures",d.failures);s+='}';}s+=']';return r;}
PanelReply activity(){PanelReply r;auto& s=r.body;s="[";for(size_t i=0;i<network_activity_count()&&i<24;++i){NetworkActivity e{};if(!network_activity_read(i,e))break;if(s.size()>1)s+=',';char t[40]{};network_activity_format_time(e,t,sizeof(t));s+="{\"time\":";quote(s,t);field(s,"tool",e.tool);field(s,"destination",e.destination);field(s,"protocol",e.protocol);flag(s,"allowed",e.allowed);number(s,"count",e.count);s+='}';}s+=']';return r;}
}
PanelReply panel_api_dispatch(bool post,const char* path,const std::string& body){
    if(pin_lock_active()||power_shutting_down()||!webpanel_is_running())return reply(403,"Panel unavailable");
    if(!path||body.size()>LAYOUT_MAX_BYTES||body.find('\0')!=std::string::npos)return reply(400,"Invalid request");
    unsigned n=0;
    if(!post){
        if(!strcmp(path,"/api/status"))return status();
        if(!strcmp(path,"/api/tools"))return tools();
        if(!strcmp(path,"/api/tasks"))return tasks();
        if(!strcmp(path,"/api/memory"))return memory();
        if(!strcmp(path,"/api/diagnostics"))return diag();
        if(!strcmp(path,"/api/network"))return activity();
        if(!strcmp(path,"/api/layout")){PanelReply r;r.type="text/plain";if(!layout_active_text(r.body))return reply(503,"Layout unavailable");return r;}
    }else{
        if(!strcmp(path,"/api/layout")){auto result=layout_save_text(body.data(),body.size());return reply(result==LayoutResult::Ok?200:400,layout_result_message(result));}
        if(!strcmp(path,"/api/shortcuts")){auto result=layout_set_shortcuts(body.c_str());return reply(result==LayoutResult::Ok?200:400,layout_result_message(result));}
        if(!strcmp(path,"/api/brightness")&&numeric(body,255,n)&&n>0){settings_set_brightness(n);return reply(200,"Updated");}
        if(!strcmp(path,"/api/internet")&&(body=="0"||body=="1"))return reply(network_access_set_enabled(body=="1")?200:503,"Internet policy update");
        if(!strcmp(path,"/api/screenoff")&&numeric(body,300000,n)&&(n==0||n==60000||n==300000))return reply(settings_set_idle_timeout(false,n)?200:503,"Screen-off preference");
        if(!strcmp(path,"/api/autolock")&&numeric(body,3600000,n)&&(n==0||n==300000||n==3600000))return reply(settings_set_idle_timeout(true,n)?200:503,"Auto-lock preference");
        auto eq=body.find('=');unsigned id=0;
        if(eq!=std::string::npos&&numeric(body.substr(0,eq),TOOL_CATALOG_COUNT,id)){
            auto value=body.substr(eq+1);
            if(!strcmp(path,"/api/radio")&&id<5&&(value=="On"||value=="Off"||value=="On-Demand")){
                // Never destroy the live management transport inside a request.
                if(id==0&&value=="Off")return reply(409,"Turn WiFi off on watch after stopping Panel");
                auto m=value=="On"?RadioMode::On:value=="Off"?RadioMode::Off:RadioMode::OnDemand;
                return reply(radio_control_set_mode(radios[id],m)?200:409,"Radio policy update");
            }
            if(!strcmp(path,"/api/tool")&&id<TOOL_CATALOG_COUNT&&(value=="0"||value=="1")){
                auto* t=tool_catalog_entry(id);if(!tool_catalog_available(id)||tool_policy_protected(t->reference)||!strcmp(t->reference,"Panel")||!strcmp(t->reference,"WiFi"))return reply(403,"Protected tool");
                return reply(tool_policy_set(t->reference,value=="1")?200:409,"Tool policy update");
            }
        }
        if(!strcmp(path,"/api/task/stop")&&numeric(body,task_manager_count(),n)&&n<task_manager_count()){
            if(!strcmp(task_manager_name(n),"WiFi (STA)")||!strcmp(task_manager_name(n),"Panel"))return reply(409,"Stop transport locally or use Stop Panel");
            return reply(task_manager_stop(n)?200:409,"Task stop requested");
        }
        if(!strcmp(path,"/api/vault/lock")&&body.empty())return reply(vault::set_locked()==vault::Result::Ok?200:409,"Vault lock requested");
    }
    return reply(404,"Unknown or invalid operation");
}
