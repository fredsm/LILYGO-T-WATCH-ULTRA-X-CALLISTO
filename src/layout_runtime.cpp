#include "edge_navigation.h"
#ifdef TWATCH_ADDON_SDK
#include "manager_screen.h"
#endif
#include "internal_flash_gate.h"
#include "record_mirror.h"
#include "layout_config.h"
#include "fault_recovery.h"
#include "crash_history.h"
#include "memory_manager.h"
#include "storage_manager.h"
#include "power_manager.h"
#include "pin_lock_screen.h"
#include "time_screen.h"
#include "meshtastic.h"
#include "meshtastic_screen.h"
#include "tools_screen.h"
#include "quick_controls_screen.h"
#include "settings_screen.h"
#include "gps_screen.h"
#include "lora_screen.h"
#include "wifi_radio_screen.h"
#include "bluetooth_screen.h"
#include "nfc_screen.h"
#include "calendar_screen.h"
#include "stopwatch_screen.h"
#include "timer_screen.h"
#include "alarm_screen.h"
#include "diagnostics_screen.h"
#include "task_manager.h"
#include <FFat.h>
#include <Preferences.h>
#include <SD.h>
#include <string.h>
#include <stdlib.h>
#include <new>
#include <string>
#include <algorithm>
void clock_screen_show();

namespace {
constexpr const char* backup_path="/Settings/layout.bak";
constexpr const char* temp_path="/Settings/layout.tmp";
LayoutConfig* current=nullptr; // UI-owned, allocated after hardware/PSRAM initialization
LayoutStatus status{LayoutSource::Embedded,false,false};
enum class ReadResult { Missing, Invalid, Loaded };
struct LayoutScratch {
    LayoutConfig* p=static_cast<LayoutConfig*>(tw_memory::allocate(MemoryOwner::Layout,sizeof(LayoutConfig)));
    LayoutScratch(){if(p)new(p) LayoutConfig{};}
    ~LayoutScratch(){tw_memory::release(MemoryOwner::Layout,p,sizeof(LayoutConfig));}
};
struct Text {
    char* data=nullptr;
    size_t size=0;
    Text()=default;
    ~Text(){free(data);}
    Text(const Text&)=delete;
    Text& operator=(const Text&)=delete;
};
template<class FS> ReadResult read_text(FS& fs,const char* path,Text& text){
    if(!fs.exists(path))return ReadResult::Missing;
    auto f=fs.open(path,FILE_READ);
    if(!f)return ReadResult::Invalid;
#ifndef TWATCH_SIMULATOR
    if(f.isDirectory()){f.close();return ReadResult::Invalid;}
#endif
    const size_t n=f.size();
    if(n>LAYOUT_MAX_BYTES){f.close();return ReadResult::Invalid;}
    text.data=static_cast<char*>(storage_allocate(n+1));
    if(!text.data){f.close();return ReadResult::Invalid;}
    const auto got=f.read(reinterpret_cast<uint8_t*>(text.data),n);
    f.close();
    if(got!=n)return ReadResult::Invalid;
    text.size=n;text.data[n]=0;
    return ReadResult::Loaded;
}
bool validate(const Text& text,LayoutConfig& config){
    auto* copy=static_cast<char*>(storage_allocate(text.size+1));
    if(!copy)return false;
    memcpy(copy,text.data,text.size+1);
    const bool ok=layout_parse(copy,text.size,config);
    free(copy);return ok;
}
template<class FS> ReadResult read_valid(FS& fs,const char* path,Text& text,LayoutConfig& config){
    auto result=read_text(fs,path,text);
    if(result==ReadResult::Loaded&&!validate(text,config))return ReadResult::Invalid;
    return result;
}
template<class FS> bool remove_if_present(FS& fs,const char* path){
    return !fs.exists(path)||fs.remove(path);
}
template<class FS> bool stage(FS& fs,const char* path,const char* data,size_t len){
    if(!remove_if_present(fs,path))return false;
    auto f=fs.open(path,FILE_WRITE);
    if(!f)return false;
    const bool written=f.write(reinterpret_cast<const uint8_t*>(data),len)==len;
    f.flush();f.close();
    if(!written)return false;
    Text verify;
    return read_text(fs,path,verify)==ReadResult::Loaded&&verify.size==len&&
        memcmp(verify.data,data,len)==0;
}
bool mount_flash(LayoutStatus& state,bool initialize=false){
    // No automatic format. Only the explicit Settings confirmation may request it.
    state.flash_ready=FFat.begin(initialize,"/fs");
    return state.flash_ready;
}
bool settings_dir(){
    return FFat.exists("/Settings")||FFat.mkdir("/Settings");
}
bool persist(const char* text,size_t size,LayoutStatus& state){
    if(!settings_dir()||!stage(FFat,temp_path,text,size))return false;
    LayoutScratch previous;Text old;if(!previous.p)return false;
    const bool primary_valid=read_valid(FFat,LAYOUT_PATH,old,*previous.p)==ReadResult::Loaded;
    if(state.source==LayoutSource::Internal&&!primary_valid)return false;
    if(primary_valid){
        // Preserve the last known good file across a failed rename or power loss.
        if(!remove_if_present(FFat,backup_path)||!FFat.rename(LAYOUT_PATH,backup_path))return false;
    }else if(!remove_if_present(FFat,LAYOUT_PATH)){
        return false; // retain any existing good backup
    }
    if(!FFat.rename(temp_path,LAYOUT_PATH)){
        if(primary_valid&&!FFat.exists(LAYOUT_PATH)&&!FFat.rename(backup_path,LAYOUT_PATH))
            state.source=LayoutSource::Backup;
        return false;
    }
    return true;
}
// A one-time upgrade of the former GPS default on the installed profile.
// Future explicit choices, including home.power=gps, are still valid.
bool power_order_migrated(){
    Preferences p;if(!p.begin("layout_nav",true))return false;
    bool done=p.getBool("power_v2",false);p.end();return done;
}
void mark_power_order_migrated(){
    if(power_order_migrated())return;
    Preferences p;if(p.begin("layout_nav",false)){p.putBool("power_v2",true);p.end();}
}
void apply(){
    layout_stack_reset();
    tools_screen_apply_layout();
    quick_controls_screen_apply_layout();
}

// Write and verify a temporary file before replacing the SD editing copy.
// If an old file exists, preserve one backup rather than truncating it.
bool export_file(const char* path,const char* temp,const char* backup,const char* data,size_t len){
    if(!SD.exists(LAYOUT_SD_DIR)&&!SD.mkdir(LAYOUT_SD_DIR))return false;
    if(!stage(SD,temp,data,len))return false;
    if(SD.exists(path)){
        if(!remove_if_present(SD,backup)||!SD.rename(path,backup))return false;
    }
    if(!SD.rename(temp,path)){
        if(!SD.exists(path)&&SD.exists(backup))SD.rename(backup,path);
        return false;
    }
    return true;
}

}
bool layout_prepare(){
    if(current)return true;
    auto* mem=tw_memory::allocate(MemoryOwner::Layout,sizeof(LayoutConfig));
    if(!mem)return false;
    current=new(mem) LayoutConfig(layout_default_config());
    return true;
}
const LayoutConfig& layout_config(){return current?*current:layout_default_config();}
LayoutStatus layout_status(){return status;}
static void load_flash_locked(){
    status={LayoutSource::Embedded,false,false};
    if(!layout_prepare())return;
    *current=layout_default_config();
    if(!mount_flash(status))return;
    const bool migrate_power=!power_order_migrated();
    auto upgrade_loaded=[&](const Text& file){
        std::string upgraded;bool factory=false;
        if(layout_upgrade_text(file.data,file.size,upgraded,&factory,migrate_power)&&factory){
            Text copy;copy.data=static_cast<char*>(storage_allocate(upgraded.size()+1));
            if(!copy.data)return;
            memcpy(copy.data,upgraded.c_str(),upgraded.size()+1);
            LayoutScratch migrated;if(!migrated.p||!layout_parse(copy.data,upgraded.size(),*migrated.p))return;
            std::string canonical;
            if(!layout_canonical_text(upgraded.data(),upgraded.size(),*migrated.p,canonical))return;
            if(!persist(canonical.data(),canonical.size(),status))return;
            *current=*migrated.p;status.source=LayoutSource::Internal;
        }
        // Oversized legacy text cannot be expanded safely; leave the marker
        // unset rather than claiming the Power target was migrated.
        if(migrate_power&&current->home[static_cast<unsigned>(HomeInput::Power)]!=HomeTarget::Gps)
            mark_power_order_migrated();
    };
    Text primary;
    const auto result=read_valid(FFat,LAYOUT_PATH,primary,*current);
    if(result==ReadResult::Loaded){
        status.source=LayoutSource::Internal;
        upgrade_loaded(primary);
        return;
    }
    Text backup;
    const auto previous=read_valid(FFat,backup_path,backup,*current);
    status.invalid_internal=result==ReadResult::Invalid||previous==ReadResult::Invalid;
    if(previous==ReadResult::Loaded){
        status.source=LayoutSource::Backup;
        if(migrate_power){
            if(current->home[static_cast<unsigned>(HomeInput::Power)]==HomeTarget::Gps)upgrade_loaded(backup);
            else mark_power_order_migrated();
        }
    }else if(migrate_power&&result==ReadResult::Missing&&previous==ReadResult::Missing)mark_power_order_migrated();
}
void layout_load(){
    InternalFlashLease lease;if(lease)load_flash_locked();
}
LayoutResult layout_save_text(const char* text,size_t length){
    if(!text||length>LAYOUT_MAX_BYTES||memchr(text,0,length))return LayoutResult::InvalidFile;
    Text clean;clean.data=static_cast<char*>(storage_allocate(length+1));
    if(!clean.data)return LayoutResult::WriteFailed;
    memcpy(clean.data,text,length);clean.data[length]=0;
    LayoutScratch parsed;
    if(!parsed.p)return LayoutResult::WriteFailed;
    if(!layout_parse(clean.data,length,*parsed.p))return LayoutResult::InvalidFile;
    free(clean.data);clean.data=nullptr;
    std::string canonical;
    if(!layout_canonical_text(text,length,*parsed.p,canonical))return LayoutResult::InvalidFile;
    InternalFlashLease lease;if(!lease)return LayoutResult::FlashUnavailable;
    if(!mount_flash(status))return LayoutResult::FlashUnavailable;
    if(!layout_prepare()||!persist(canonical.data(),canonical.size(),status))return LayoutResult::WriteFailed;
    *current=*parsed.p;status={LayoutSource::Internal,true,false};mark_power_order_migrated();apply();
    return LayoutResult::Ok;
}
// Worker-only transaction. The caller reserves the layout manager until the
// result is consumed by the UI. Never touches current or LVGL from this task.
LayoutResult layout_store_download(const char* text,size_t length,bool activate,
                                   LayoutStatus& state,LayoutConfig& parsed){
    if(!text||!length||length>LAYOUT_MAX_BYTES||memchr(text,0,length))return LayoutResult::InvalidFile;
    Text clean;clean.data=static_cast<char*>(storage_allocate(length+1));
    if(!clean.data)return LayoutResult::WriteFailed;
    memcpy(clean.data,text,length);clean.data[length]=0;
    if(!layout_parse(clean.data,length,parsed))return LayoutResult::InvalidFile;
    free(clean.data);clean.data=nullptr;
    std::string canonical;
    if(!layout_canonical_text(text,length,parsed,canonical))return LayoutResult::InvalidFile;
    StorageAccess access;
    if(!access)return LayoutResult::NoSd;
    if(!export_file(LAYOUT_SD_PATH,"/Layouts/layout_export.tmp","/Layouts/layout_export.bak",canonical.data(),canonical.size()))
        return LayoutResult::WriteFailed;
    if(!activate)return LayoutResult::Ok;
    InternalFlashLease lease;if(!lease)return LayoutResult::FlashUnavailable;
    if(!mount_flash(state))return LayoutResult::FlashUnavailable;
    if(!persist(canonical.data(),canonical.size(),state))return LayoutResult::FlashWriteFailed;
    state={LayoutSource::Internal,true,false};
    return LayoutResult::Ok;
}
void layout_finish_download(LayoutResult result,bool activate,const LayoutStatus& state,const LayoutConfig& parsed){
    if(!activate)return;
    // Remote start reserves the live snapshot before the worker can persist.
    if(!current)return;
    status=state;
    if(result==LayoutResult::Ok){*current=parsed;mark_power_order_migrated();apply();}
}
namespace {
bool layout_filename(const std::string& name){
    if(name.size()<5||name.size()>LAYOUT_SD_MAX_NAME||name.front()=='.'||
       name.find('/')!=name.npos||name.find('\\')!=name.npos||name.find(':')!=name.npos)return false;
    for(unsigned char c:name)if(c<32||c==127)return false;
    auto ext=name.substr(name.size()-4);
    for(auto& c:ext)if(c>='A'&&c<='Z')c=char(c-'A'+'a');
    return ext==".txt";
}
}
LayoutResult layout_list_sd(std::vector<std::string>& names){
    names.clear();
    StorageAccess access;if(!access)return LayoutResult::NoSd;
    if(!SD.exists(LAYOUT_SD_DIR)&&!SD.mkdir(LAYOUT_SD_DIR))return LayoutResult::WriteFailed;
    unsigned visited=0;
    auto add=[&](const std::string& name,bool directory){
        if(++visited>512)return false;
        if(directory||!layout_filename(name))return true;
        if(names.size()>=LAYOUT_SD_MAX_FILES)return false;
        names.push_back(name);return true;
    };
#ifdef TWATCH_SIMULATOR
    if(!sim::hardware.sd_ready)return LayoutResult::NoSd;
    if(!sim_sd_dirs.count(LAYOUT_SD_DIR))return LayoutResult::InvalidFile;
    const std::string prefix=std::string(LAYOUT_SD_DIR)+"/";
    for(const auto& f:sim_sd_files)if(f.first.compare(0,prefix.size(),prefix)==0){
        const auto name=f.first.substr(prefix.size());
        if(name.find('/')==name.npos&&!add(name,false)){names.clear();return LayoutResult::ListLimit;}
    }
#else
    auto dir=SD.open(LAYOUT_SD_DIR,FILE_READ);
    if(!dir||!dir.isDirectory())return LayoutResult::InvalidFile;
    for(auto f=dir.openNextFile();f;f=dir.openNextFile()){
        std::string name=f.name();auto slash=name.find_last_of('/');
        if(slash!=name.npos)name.erase(0,slash+1);
        if(!add(name,f.isDirectory())){f.close();dir.close();names.clear();return LayoutResult::ListLimit;}
        f.close();
    }
    dir.close();
#endif
    std::sort(names.begin(),names.end());
    // Older cards retain an explicit, separately labeled migration route.
    if(SD.exists(LAYOUT_PATH))names.push_back(LAYOUT_PATH);
    return LayoutResult::Ok;
}
LayoutResult layout_import_sd(const char* name){
    if(!name)return LayoutResult::InvalidFile;
    const bool legacy=strcmp(name,LAYOUT_PATH)==0;
    if(!legacy&&!layout_filename(name))return LayoutResult::InvalidFile;
    const std::string path=legacy?name:std::string(LAYOUT_SD_DIR)+"/"+name;
    Text text;
    {
        StorageAccess access;
        if(!access)return LayoutResult::NoSd;
        const auto result=read_text(SD,path.c_str(),text);
        if(result==ReadResult::Missing)return LayoutResult::MissingFile;
        if(result!=ReadResult::Loaded)return LayoutResult::InvalidFile;
    }
    return layout_save_text(text.data,text.size);
}
LayoutResult layout_export_sd(bool defaults){
    StorageAccess access;
    if(!access)return LayoutResult::NoSd;
    size_t len=0;const char* data=layout_embedded_data(len);
    Text active;std::string canonical,upgraded;
    if(!defaults&&status.source!=LayoutSource::Embedded){
        InternalFlashLease lease;if(!lease)return LayoutResult::FlashUnavailable;
        if(!mount_flash(status))return LayoutResult::FlashUnavailable;
        LayoutScratch parsed;if(!parsed.p)return LayoutResult::WriteFailed;
        const char* path=status.source==LayoutSource::Backup?backup_path:LAYOUT_PATH;
        if(read_valid(FFat,path,active,*parsed.p)!=ReadResult::Loaded)return LayoutResult::InvalidFile;
        if(!layout_canonical_text(active.data,active.size,*parsed.p,canonical))return LayoutResult::InvalidFile;
        data=canonical.data();len=canonical.size();
        if(layout_upgrade_text(data,len,upgraded)){data=upgraded.data();len=upgraded.size();}
    }
    const bool ok=defaults?
        export_file(LAYOUT_SD_DEFAULT_PATH,"/Layouts/layout_default.tmp","/Layouts/layout_default.bak",data,len):
        export_file(LAYOUT_SD_PATH,"/Layouts/layout_export.tmp","/Layouts/layout_export.bak",data,len);
    return ok?LayoutResult::Ok:LayoutResult::WriteFailed;
}
LayoutResult layout_restore_defaults(){
    InternalFlashLease lease;if(!lease)return LayoutResult::FlashUnavailable;
    if(!mount_flash(status))return LayoutResult::FlashUnavailable;
    if(!layout_prepare())return LayoutResult::WriteFailed;
    // Remove only files owned by the layout manager, never the filesystem.
    if(!remove_if_present(FFat,temp_path)||!remove_if_present(FFat,backup_path)||
       !remove_if_present(FFat,LAYOUT_PATH))return LayoutResult::WriteFailed;
    *current=layout_default_config();status={LayoutSource::Embedded,true,false};apply();
    return LayoutResult::Ok;
}
bool layout_initialize_flash(){
    InternalFlashLease lease;if(!lease)return false;
    if(!mount_flash(status)){
        if(record_mirror::flash_contains_records())return false;
        if(!mount_flash(status,true))return false;
    }
    load_flash_locked();apply();return status.flash_ready;
}
const char* layout_result_message(LayoutResult result){
    switch(result){
        case LayoutResult::Ok:return "Done";
        case LayoutResult::NoSd:return "SD unavailable or owned by USB";
        case LayoutResult::MissingFile:return "Selected layout file is missing";
        case LayoutResult::ListLimit:return "Too many layout files; keep at most 64 TXT files in /Layouts";
        case LayoutResult::InvalidFile:return "Invalid layout; unchanged";
        case LayoutResult::FlashUnavailable:return "Internal storage unavailable";
        case LayoutResult::WriteFailed:return "Write failed; check storage";
        case LayoutResult::FlashWriteFailed:return "Internal write failed";
    }
    return "Unknown error";
}
bool layout_active_text(std::string& out){
    Text active;size_t len=0;const char* data=layout_embedded_data(len);
    if(status.source!=LayoutSource::Embedded){
        InternalFlashLease lease;if(!lease)return false;
        LayoutScratch parsed;if(!parsed.p)return false;
        if(read_valid(FFat,status.source==LayoutSource::Backup?backup_path:LAYOUT_PATH,active,*parsed.p)!=ReadResult::Loaded)return false;
        return layout_canonical_text(active.data,active.size,*parsed.p,out);
    }
    out.assign(data,len);return true;
}
// Update only the favorites key, keeping the rest of the active file intact.
LayoutResult layout_set_shortcuts(const char* list){
    if(!list||strpbrk(list,"\r\n#="))return LayoutResult::InvalidFile;
    Text active; size_t len=0; const char* data=layout_embedded_data(len);
    if(status.source!=LayoutSource::Embedded){
        InternalFlashLease lease;if(!lease)return LayoutResult::FlashUnavailable;
        LayoutScratch parsed;if(!parsed.p)return LayoutResult::WriteFailed;
        if(read_valid(FFat,status.source==LayoutSource::Backup?backup_path:LAYOUT_PATH,active,*parsed.p)!=ReadResult::Loaded)
            return LayoutResult::InvalidFile;
        data=active.data;len=active.size;
    }
    std::string text(data,len),line=std::string("shortcuts.tools = ")+list;
    bool replaced=false;
    for(size_t pos=0;pos<text.size();){
        size_t end=text.find('\n',pos);if(end==std::string::npos)end=text.size();
        size_t start=text.find_first_not_of(" \t",pos==0&&text.compare(0,3,"\xef\xbb\xbf")==0?3:pos);
        if(start<end&&text.compare(start,15,"shortcuts.tools")==0){
            size_t eq=text.find('=',start+15);
            if(eq<end&&text.find_first_not_of(" \t",start+15)==eq){
                text.replace(start,end-start,line);replaced=true;break;
            }
        }
        pos=end+1;
    }
    if(!replaced){if(!text.empty()&&text.back()!='\n')text+='\n';text+=line+"\n";}
    return layout_save_text(text.c_str(),text.size());
}
bool layout_radio_step(bool forward){
    if(layout_stack_step(forward))return true;
    if(gps_tools_back())return true;
    if((tool_launch_from_tools()||tool_launch_home_root())&&(wifi_radio_screen_is_active()||gps_screen_is_active()||
       lora_screen_is_active()||bluetooth_screen_is_active()||nfc_screen_is_active())){
        if(!forward)tools_screen_show();
        return true;
    }
    int pos=wifi_radio_screen_is_active()?0:gps_screen_is_active()?1:lora_screen_is_active()?2:
        bluetooth_screen_is_active()?3:nfc_screen_is_active()?4:-1;
    if(pos<0)return false;
    static const char* const refs[]={"WiFi","GPS","LoRa Radio","Bluetooth","NFC"};
    static void(*const open[])()={wifi_radio_screen_show,gps_screen_show,lora_screen_show,bluetooth_screen_show,nfc_screen_show};
    int delta=forward?1:-1;
    for(pos+=delta;pos>=0&&pos<5;pos+=delta){
        if(!recovery_tool_allowed(refs[pos]))continue;
        crash_mark(CrashLane::UI,refs[pos],refs[pos],"Launch radio page");
        open[pos]();return true;
    }
    clock_screen_show();
    return true;
}
void layout_radio_gesture(lv_event_t* e){
    auto* input=lv_event_get_indev(e);if(!input)return;
    auto dir=lv_indev_get_gesture_dir(input);
    if(dir==LV_DIR_LEFT||dir==LV_DIR_RIGHT){
        edge_navigation_consume_gesture(e);if(!layout_stack_swipe(dir==LV_DIR_LEFT))layout_radio_step(dir==LV_DIR_RIGHT);
    }
}
namespace {
int stack_index=-1,stack_pos=-1;
lv_obj_t* stack_root=nullptr;
// Only actual registered tool destinations count; generic radio/status pages
// and moving backward through a Home stack are not new tool launches.
void note_home_tool(HomeTarget target){
    switch(target){
        case HomeTarget::Time:recent_tools_note(unsigned(ToolId::Time));break;
        case HomeTarget::Meshtastic:recent_tools_note(unsigned(ToolId::Meshtastic));break;
        case HomeTarget::Calendar:recent_tools_note(unsigned(ToolId::Calendar));break;
        case HomeTarget::Stopwatch:recent_tools_note(unsigned(ToolId::Stopwatch));break;
        case HomeTarget::Timer:recent_tools_note(unsigned(ToolId::Timer));break;
        case HomeTarget::Alarm:recent_tools_note(unsigned(ToolId::Alarm));break;
        case HomeTarget::TaskManager:recent_tools_note(unsigned(ToolId::TaskManager));break;
        default:break;
    }
}
const char* recovery_ref(HomeTarget target){
    switch(target){
        case HomeTarget::Time:return "Time Tools";
        case HomeTarget::Meshtastic:return "Meshtastic";
        case HomeTarget::Gps:return "GPS";
        case HomeTarget::LoRa:return "LoRa Radio";
        case HomeTarget::WifiRadio:return "WiFi";
        case HomeTarget::Bluetooth:return "Bluetooth";
        case HomeTarget::Nfc:return "NFC";
        case HomeTarget::Calendar:return "tool:time/calendar";
        case HomeTarget::Stopwatch:return "tool:time/stopwatch";
        case HomeTarget::Timer:return "tool:time/timer";
        case HomeTarget::Alarm:return "tool:time/alarm";
        case HomeTarget::Diagnostics:return "Diagnostics";
        case HomeTarget::TaskManager:return "Task Manager";
        default:return nullptr;
    }
}
void open_target(HomeTarget target,HomeInput input,bool custom){
    const char* ref=recovery_ref(target);
    if(ref&&!recovery_tool_allowed(ref))return;
    if(ref)crash_mark(CrashLane::UI,ref,ref,"Launch Home target");
    // Power's radio chain and the original horizontal Time/Mesh stacks remain intact.
    // Tools is a launcher, not a launched child. Its show routine consumes
    // Home/Shortcuts origins as a return request, so setting Home before
    // entering it would jump straight back to the watch face.
    const bool direct=(custom&&target!=HomeTarget::Tools&&target!=HomeTarget::Shortcuts)||target==HomeTarget::Calendar||target==HomeTarget::Stopwatch||target==HomeTarget::Timer||target==HomeTarget::Alarm||target==HomeTarget::Diagnostics||target==HomeTarget::TaskManager||
        (input!=HomeInput::Power&&(target==HomeTarget::Gps||target==HomeTarget::LoRa||target==HomeTarget::WifiRadio||target==HomeTarget::Bluetooth||target==HomeTarget::Nfc));
    if(direct)tool_launch_set_origin(ToolLaunchOrigin::Home);
    switch(target){
        case HomeTarget::None:break;
        case HomeTarget::RecentApps:recent_tools_cycle_start();break;
        case HomeTarget::Time:if(custom||input!=HomeInput::SwipeLeft||!tool_shortcuts_show_first())time_screen_show_from_clock();break;
        case HomeTarget::Meshtastic:meshtastic_mark_read();meshtastic_screen_show();break;
        case HomeTarget::Tools:tools_screen_show();break;
        case HomeTarget::QuickControls:quick_controls_screen_show();break;
        case HomeTarget::Settings:settings_screen_launch();break;
        case HomeTarget::Gps:gps_screen_show();break;
        case HomeTarget::LoRa:lora_screen_show();break;
        case HomeTarget::WifiRadio:wifi_radio_screen_show();break;
        case HomeTarget::Bluetooth:bluetooth_screen_show();break;
        case HomeTarget::Nfc:nfc_screen_show();break;
        case HomeTarget::Calendar:calendar_screen_show();break;
        case HomeTarget::Stopwatch:stopwatch_screen_show();break;
        case HomeTarget::Timer:timer_screen_show();break;
        case HomeTarget::Alarm:alarm_screen_show();break;
        case HomeTarget::Diagnostics:diagnostics_screen_show();break;
        case HomeTarget::TaskManager:task_manager_show();break;
        case HomeTarget::Shortcuts:tool_shortcuts_show_explicit(false,input!=HomeInput::SwipeRight&&input!=HomeInput::Power);break;
    }
    if(direct)tool_launch_capture_root();
}

}
void layout_stack_reset(){stack_index=-1;stack_pos=-1;stack_root=nullptr;}
bool layout_stack_active(){return stack_index>=0&&stack_root&&lv_screen_active()==stack_root;}
namespace {
bool open_stack(int index,int position,int direction){
    const auto& stack=layout_config().stacks[index];
    for(;position>=0&&position<stack.count;position+=direction){
        auto* previous=lv_screen_active();
        tool_launch_clear();
        const unsigned id=stack.targets[position];
#ifdef TWATCH_ADDON_SDK
        if(id>=LAYOUT_STACK_ADDON_BASE){
            const auto& cfg=layout_config();const unsigned a=id-LAYOUT_STACK_ADDON_BASE;
            if(a>=cfg.addon_count||!recovery_tool_allowed(cfg.addon_pool+cfg.addon_offsets[a])||!addon_manager_launch(cfg.addon_pool+cfg.addon_offsets[a]))continue;
            // Do not traverse away from an active SDK session before its own cleanup.
            layout_stack_reset();return true;
        }else
#endif
        if(static_cast<HomeTarget>(id)==HomeTarget::Shortcuts){
            // One logical entry expands to all visible pages; reverse entry starts at the end.
            if(!tool_shortcuts_show_explicit(direction<0,index==0))continue;
        }else open_target(static_cast<HomeTarget>(id),HomeInput::Power,true);
        auto* active=lv_screen_active();
        if(active!=previous){
            if(direction>0)note_home_tool(static_cast<HomeTarget>(id));
            stack_index=index;stack_pos=position;stack_root=active;
            return true;
        }
    }
    layout_stack_reset();clock_screen_show();return true;
}
}
bool layout_stack_step(bool forward){
    if(!layout_stack_active()||power_screen_off()||power_shutting_down()||pin_lock_active())return false;
    if(tool_shortcuts_active()&&tool_shortcuts_page_step(forward))return true;
    return open_stack(stack_index,stack_pos+(forward?1:-1),forward?1:-1);
}
bool layout_stack_swipe(bool left){
    if(!layout_stack_active())return false;
    // Left/right stacks advance in their initiating direction; power follows
    // the existing radio convention (right advances).
    return layout_stack_step(left==(stack_index==0));
}
void layout_open_home(HomeInput input){
    if(power_screen_off()||power_shutting_down()||pin_lock_active())return;
    const unsigned i=static_cast<unsigned>(input);
    if(i>=static_cast<unsigned>(HomeInput::Count))return;
    layout_stack_reset();
    tool_launch_clear();
    const auto& current=layout_config();
    int index=layout_stack_index(input);
    if(index>=0&&current.stacks[index].configured){
        if(current.stacks[index].count)open_stack(index,0,1);
        return;
    }
#ifdef TWATCH_ADDON_SDK
    if(current.addon_home[i]&&recovery_tool_allowed(current.addon_pool+current.addon_offsets[current.addon_home[i]-1])&&addon_manager_launch(current.addon_pool+current.addon_offsets[current.addon_home[i]-1]))return;
#endif
    // Upgrade the former factory Settings shortcut without invalidating the
    // explicit mappings in imported layouts, including Settings-only recovery.
    if(input==HomeInput::Back&&(current.home[i]==HomeTarget::RecentApps||
       (current.home[i]==HomeTarget::Settings&&layout_settings_reachable_without_back(current)))){
        recent_tools_cycle_start();return;
    }
    auto* before=lv_screen_active();
    open_target(current.home[i],input,false);
    if(lv_screen_active()!=before&&!tool_shortcuts_active())note_home_tool(current.home[i]);
}

