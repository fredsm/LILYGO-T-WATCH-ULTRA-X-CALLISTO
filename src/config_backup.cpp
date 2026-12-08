#include "config_backup.h"
#include "firmware_version.h"
#include "layout_config.h"
#include "settings_screen.h"
#include "power_manager.h"
#include "network_access.h"
#include "radio_control.h"
#include "tool_policy.h"
#include "wifi_creds.h"
#include "timezone.h"
#include "storage_manager.h"
#include "webpanel.h"
#include "memory_manager.h"
#include <Arduino.h>
#include <SD.h>
#include <LilyGoLib.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <new>
namespace {
constexpr const char* dir="/Backups";
struct BackupGuard {
    bool armed;
    explicit BackupGuard(StorageRisk risk):armed(storage_recovery_start(risk)){}
    ~BackupGuard(){if(armed)storage_recovery_finish();}
    explicit operator bool()const{return armed;}
};
bool acquire_message(const StorageExclusiveAccess& lease,std::string& why){
    if(lease)return true;
    why=storage_recovery_blocked()?storage_recovery_reason():"SD busy/unavailable; try again";
    return false;
}
bool memory_ok(bool restore,std::string& why){
#ifndef TWATCH_SIMULATOR
    if(tw_memory::largest_internal()<CONFIG_BACKUP_MAX+4096||
       heap_caps_get_free_size(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT)<(restore?56:40)*1024){
        why="Not enough free memory; stop other tools and retry";return false;
    }
#endif
    return true;
}
const char* keys[]={"analog_face","format_12h","show_ampm","show_secs","matrix","show_day","show_date","vibrate","motion_wake","screenshot","dim_timeout","dim_brightness","cpu_preference"};
constexpr unsigned count=sizeof(keys)/sizeof(*keys);
struct Snapshot{
    uint32_t preferences[count]{},brightness=0,screenoff=0,autolock=0,internet=0,autoconnect=0;
    uint8_t radios[RADIO_KIND_COUNT]{};
    bool tools[TOOL_CATALOG_COUNT]{};
    DateTimeConfig time;
    std::string layout;
};
bool capture(Snapshot& s){
    s.brightness=settings_get_brightness();s.screenoff=power_get_screenoff_timeout();s.autolock=power_get_autolock_timeout();
    s.internet=network_access_enabled();s.autoconnect=wifi_creds_autoconnect_enabled();
    for(unsigned i=0;i<count;++i)if(!settings_panel_get(keys[i],s.preferences[i]))return false;
    for(unsigned i=0;i<RADIO_KIND_COUNT;++i)s.radios[i]=uint8_t(radio_mode(RadioKind(i)));
    for(unsigned i=0;i<TOOL_CATALOG_COUNT;++i)s.tools[i]=tool_policy_configured_enabled(tool_catalog_entry(i)->reference);
    s.time=timezone_config();return layout_active_text(s.layout);
}
uint32_t crc(const std::string& s,size_t from=0){
    uint32_t c=0xffffffffu;for(size_t i=from;i<s.size();++i){c^=uint8_t(s[i]);for(unsigned bit=0;bit<8;++bit)c=(c>>1)^(0xedb88320u&uint32_t(0-int(c&1)));}return ~c;
}
void line(std::string& s,long n){s+=std::to_string(n);s+='\n';}
std::string encode(const Snapshot& s){
    std::string p;
    line(p,s.brightness);line(p,s.screenoff);line(p,s.autolock);line(p,s.internet);line(p,s.autoconnect);
    for(auto n:s.preferences)line(p,n);
    for(auto n:s.radios)line(p,n);
    for(auto n:s.tools)p+=n?'1':'0';p+='\n';
    line(p,unsigned(s.time.source));line(p,unsigned(s.time.interval));line(p,unsigned(s.time.zone));line(p,s.time.offset_minutes);line(p,s.time.daylight);
    p+=s.time.primary;p+='\n';p+=s.time.secondary;p+='\n';p+=s.layout;
    std::string out="TWATCH-BACKUP 1\n" TWATCH_FW_VERSION "\n" TWATCH_FW_EDITION "\n" TWATCH_BUILD_ID "\n";
    line(out,p.size());out+=std::to_string(crc(p));out+='\n';out+=p;return out;
}
bool next(const std::string& f,size_t& pos,std::string& s,size_t max){
    auto end=f.find('\n',pos);if(end==f.npos||end-pos>max)return false;
    s=f.substr(pos,end-pos);pos=end+1;return true;
}
bool num(const std::string& f,size_t& pos,uint32_t max,uint32_t& n){
    std::string b;if(!next(f,pos,b,10)||b.empty())return false;uint64_t v=0;
    for(char c:b){if(c<'0'||c>'9')return false;v=v*10+(c-'0');if(v>max)return false;}n=uint32_t(v);return true;
}
bool one_of(uint32_t n,std::initializer_list<uint32_t> allowed){for(auto x:allowed)if(n==x)return true;return false;}
bool decode(const std::string& f,Snapshot& s,std::string& why){
    size_t p=0;std::string v;uint32_t n=0,bytes=0,checksum=0;
    why="Invalid backup format";
    if(f.empty()||f.size()>CONFIG_BACKUP_MAX||f.find('\0')!=f.npos||!next(f,p,v,32)||v!="TWATCH-BACKUP 1")return false;
    if(!next(f,p,v,32)||v!=TWATCH_FW_VERSION){why="Firmware version mismatch";return false;}
    if(!next(f,p,v,16)||v!=TWATCH_FW_EDITION){why="Firmware edition mismatch";return false;}
    if(!next(f,p,v,64)||v!=TWATCH_BUILD_ID){why="Firmware build mismatch";return false;}
#ifndef TWATCH_SIMULATOR
    if(v=="unversioned"){why="Firmware build identity unavailable";return false;}
#endif
    if(!num(f,p,CONFIG_BACKUP_MAX,bytes)||!num(f,p,UINT32_MAX,checksum)||bytes!=f.size()-p||crc(f,p)!=checksum){why="Backup length or checksum mismatch";return false;}
    why="Invalid configuration values";
    if(!num(f,p,DEVICE_MAX_BRIGHTNESS_LEVEL,s.brightness)||!s.brightness||
       !num(f,p,300000,s.screenoff)||!one_of(s.screenoff,{0,60000,300000})||
       !num(f,p,3600000,s.autolock)||!one_of(s.autolock,{0,300000,3600000})||
       !num(f,p,1,s.internet)||!num(f,p,1,s.autoconnect))return false;
    for(unsigned i=0;i<count;++i)if(!num(f,p,i<10?1:i==10?300000:i==11?DEVICE_MAX_BRIGHTNESS_LEVEL:240,s.preferences[i]))return false;
    if(!one_of(s.preferences[10],{0,5000,30000,60000,300000})||!s.preferences[11]||!one_of(s.preferences[12],{0,80,160,240}))return false;
    for(auto& r:s.radios){if(!num(f,p,unsigned(RadioMode::Off),n))return false;r=uint8_t(n);}
    if(!next(f,p,v,TOOL_CATALOG_COUNT)||v.size()!=TOOL_CATALOG_COUNT)return false;
    for(unsigned i=0;i<TOOL_CATALOG_COUNT;++i){
        if(v[i]!='0'&&v[i]!='1')return false;s.tools[i]=v[i]=='1';
        if(tool_policy_protected(tool_catalog_entry(i)->reference)&&!s.tools[i])return false;
    }
    if(!num(f,p,unsigned(TimeSource::Ntp),n))return false;s.time.source=TimeSource(n);
    if(!num(f,p,unsigned(TimeInterval::Daily),n))return false;s.time.interval=TimeInterval(n);
    if(!num(f,p,unsigned(TimeZoneMode::Count)-1,n))return false;s.time.zone=TimeZoneMode(n);
    if(!next(f,p,v,5)||v.empty())return false;
    char* end=nullptr;long offset=strtol(v.c_str(),&end,10);if(*end||offset<-720||offset>840||offset%15)return false;s.time.offset_minutes=offset;
    if(!num(f,p,1,n))return false;s.time.daylight=n;
    if(!next(f,p,v,95))return false;snprintf(s.time.primary,sizeof(s.time.primary),"%s",v.c_str());
    if(!next(f,p,v,95))return false;snprintf(s.time.secondary,sizeof(s.time.secondary),"%s",v.c_str());
    if(!timezone_config_valid(s.time))return false;
    s.layout=f.substr(p);if(s.layout.empty()||s.layout.size()>LAYOUT_MAX_BYTES)return false;
    auto* cfg_mem=storage_allocate(sizeof(LayoutConfig));if(!cfg_mem){why="Not enough memory";return false;}
    auto cfg=std::unique_ptr<LayoutConfig,decltype(&free)>(new(cfg_mem) LayoutConfig,&free);
    auto* text=static_cast<char*>(storage_allocate(s.layout.size()+1));if(!text){why="Not enough memory";return false;}
    memcpy(text,s.layout.c_str(),s.layout.size()+1);bool valid=layout_parse(text,s.layout.size(),*cfg);free(text);
    if(!valid){why="Invalid layout";return false;}
    why="Compatible backup";return true;
}
std::string path(const char* name){return std::string(dir)+"/"+name;}
bool read_file(const char* name,std::string& f,std::string& why){
    if(!config_backup_name_valid(name)){why="Invalid backup name";return false;}
    StorageAccess lease;if(!lease){why="SD unavailable";return false;}
    auto file=SD.open(path(name).c_str(),FILE_READ);
    if(!file||!file.size()||file.size()>CONFIG_BACKUP_MAX){why="Backup missing or too large";return false;}
    f.resize(file.size());bool ok=true;
    for(size_t i=0;ok&&i<f.size();i+=512){
        size_t n=std::min(size_t(512),f.size()-i);
        ok=file.read(reinterpret_cast<uint8_t*>(&f[i]),n)==n;
#ifndef TWATCH_SIMULATOR
        delay(1);
#endif
    }
    file.close();
    if(!ok)why="Backup read failed";return ok;
}
bool write_file(const Snapshot& s,std::string& name,bool recovery,std::string& why){
    auto data=encode(s);if(data.size()>CONFIG_BACKUP_MAX){why="Backup too large";return false;}
    StorageAccess lease;if(!lease){why="SD unavailable";return false;}
    if(!SD.exists(dir)&&!SD.mkdir(dir)){why="Cannot create backup folder";return false;}
    char n[64];bool found=false;
    for(unsigned i=0;i<100;++i){snprintf(n,sizeof(n),"%s-%s-%lu-%u.twb",recovery?"recovery":"config",TWATCH_FW_VERSION,(unsigned long)millis(),i);if(!SD.exists(path(n).c_str())){found=true;break;}}
    if(!found){why="Backup name limit";return false;}
    auto dest=path(n);std::string tmp=dest+".tmp";
    SD.remove(tmp.c_str());auto file=SD.open(tmp.c_str(),FILE_WRITE);
    if(!file){why="Backup write failed";return false;}
    bool ok=true;
    for(size_t i=0;ok&&i<data.size();i+=512){
        size_t n=std::min(size_t(512),data.size()-i);
        ok=file.write(reinterpret_cast<const uint8_t*>(data.data()+i),n)==n;
#ifndef TWATCH_SIMULATOR
        delay(1);
#endif
    }
    if(ok)file.flush();file.close();
    if(ok){
        auto read=SD.open(tmp.c_str(),FILE_READ);ok=read&&read.size()==data.size();
        uint8_t buf[256];for(size_t i=0;ok&&i<data.size();i+=sizeof(buf)){size_t n=std::min(sizeof(buf),data.size()-i);ok=read.read(buf,n)==n&&!memcmp(buf,data.data()+i,n);}
        read.close();
    }
    if(ok&&!SD.exists(dest.c_str()))ok=SD.rename(tmp.c_str(),dest.c_str());else ok=false;
    if(!ok){SD.remove(tmp.c_str());why="Backup publish failed";return false;}
    name=n;why="Saved "+name;return true;
}
bool apply(const Snapshot& s){
    bool ok=true;
    // All writes are attempted, including rollback; do not skip after one failure.
    settings_backup_begin();
    settings_set_brightness(s.brightness);
    for(unsigned i=0;i<count;++i){uint32_t old=0;if(!settings_panel_get(keys[i],old)||(old!=s.preferences[i]&&!settings_panel_set(keys[i],s.preferences[i])))ok=false;}
    if(!settings_set_idle_timeout(false,s.screenoff))ok=false;
    if(!settings_set_idle_timeout(true,s.autolock))ok=false;
    if(!settings_backup_end())ok=false;
    if(!timezone_save(s.time))ok=false;
    if(!network_access_set_enabled(s.internet))ok=false;
    if(!wifi_creds_set_autoconnect(s.autoconnect,false))ok=false;
    if(layout_save_text(s.layout.data(),s.layout.size())!=LayoutResult::Ok)ok=false;
    for(unsigned i=0;i<TOOL_CATALOG_COUNT;++i){auto* ref=tool_catalog_entry(i)->reference;if(!tool_policy_protected(ref)&&tool_policy_configured_enabled(ref)!=s.tools[i]&&!tool_policy_set(ref,s.tools[i]))ok=false;}
    for(unsigned i=0;i<RADIO_KIND_COUNT;++i)if(radio_mode(RadioKind(i))!=RadioMode(s.radios[i])&&!radio_control_set_mode(RadioKind(i),RadioMode(s.radios[i])))ok=false;
    return ok;
}
}
bool config_backup_name_valid(const char* n){
    if(!n)return false;size_t len=strlen(n);if(len<5||len>64||strcmp(n+len-4,".twb"))return false;
    for(size_t i=0;i<len-4;++i){char c=n[i];if(!((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='-'||c=='_'||c=='.'))return false;}
    return n[0]!='.'&&!strstr(n,"..");
}
bool config_backup_list(std::vector<std::string>& names,unsigned page,bool* more){
    names.clear();if(more)*more=false;if(page>10000)return false;
    StorageAccess lease;if(!lease)return false;
    if(!SD.exists(dir))return true;
    size_t skip=size_t(page)*32;
    auto add=[&](const char* n){if(!config_backup_name_valid(n))return true;if(skip){--skip;return true;}if(names.size()>=32){if(more)*more=true;return false;}names.emplace_back(n);return true;};
#ifdef TWATCH_SIMULATOR
    for(const auto& item:sim_sd_files){const std::string prefix="/Backups/";if(item.first.compare(0,prefix.size(),prefix)==0&&!add(item.first.c_str()+prefix.size()))break;}
#else
    auto f=SD.open(dir,FILE_READ);if(!f||!f.isDirectory())return false;
    for(auto file=f.openNextFile();file;file=f.openNextFile()){const char* name=file.name();auto slash=strrchr(name,'/');if(slash)name=slash+1;bool next=file.isDirectory()||add(name);file.close();if(!next)break;}
    f.close();
#endif
    std::sort(names.begin(),names.end());return true;
}
bool config_backup_create(std::string& name,std::string& why){
    if(!memory_ok(false,why))return false;
    StorageExclusiveAccess lease;if(!acquire_message(lease,why))return false;
    BackupGuard guard(StorageRisk::BackupCreate);if(!guard){why="Cannot arm SD recovery guard";return false;}
    Snapshot s;if(!capture(s)){why="Configuration unavailable";return false;}return write_file(s,name,false,why);
}
bool config_backup_inspect(const char* name,std::string& why){
    if(!memory_ok(false,why))return false;
    StorageExclusiveAccess lease;if(!acquire_message(lease,why))return false;
    BackupGuard guard(StorageRisk::BackupInspect);if(!guard){why="Cannot arm SD recovery guard";return false;}
    std::string data;Snapshot s;return read_file(name,data,why)&&decode(data,s,why);
}
bool config_backup_restore(const char* name,std::string& why){
    if(webpanel_is_running()){why="Stop Panel before restoring";return false;}
    if(!memory_ok(true,why))return false;
    StorageExclusiveAccess lease;if(!acquire_message(lease,why))return false;
    BackupGuard guard(StorageRisk::BackupRestore);if(!guard){why="Cannot arm SD recovery guard";return false;}
    std::string data;Snapshot desired,previous;
    if(!read_file(name,data,why)||!decode(data,desired,why))return false;
    std::string().swap(data);
    if(!capture(previous)){why="Current configuration unavailable";return false;}
    std::string recovery;if(!write_file(previous,recovery,true,why))return false;
    if(!apply(desired)){bool rolled=apply(previous);why=std::string(rolled?"Restore failed; previous configuration reapplied. ":"Restore incomplete; rollback also failed. ")+ "Recovery: "+recovery;return false;}
    why="Restored. Recovery: "+recovery;return true;
}
