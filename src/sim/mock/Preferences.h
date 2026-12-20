#pragma once
#include "Arduino.h"
#include <map>
#include <string>
#include <cstdlib>
// Session-only NVS for firmware settings. Never writes user data to disk.
inline bool sim_preferences_fail_vault_anchor=false;
inline bool sim_preferences_fail_diaglog=false;
inline bool sim_preferences_fail_gfr=false;
inline size_t sim_preferences_gfr_max_bytes=SIZE_MAX;
inline bool sim_preferences_fail_startup_trace=false;
inline bool sim_preferences_fail_map_settings=false;
inline bool sim_preferences_fail_map_collections=false;
inline bool sim_preferences_fail_map_collections_remove=false;
inline bool sim_preferences_fail_gps_aga_settings=false;
class Preferences {
    std::string ns;
    bool readonly=true;
    inline static std::map<std::string,std::string> values;
public:
    template<class Visit> static void visitMetadata(Visit visit){for(auto& item:values){auto pos=item.first.find('/');auto name=item.first.substr(0,pos);visit(name.c_str(),item.second.size());}}
    bool begin(const char* name,bool ro=false){ns=name;readonly=ro;return true;}
    void end(){ns.clear();readonly=true;}
    String getString(const char* key,const char* fallback="")const{auto it=values.find(ns+"/"+key);return it==values.end()?String(fallback):String(it->second);}
    size_t getBytesLength(const char* key)const{auto it=values.find(ns+"/"+key);return it==values.end()?0:it->second.size();}
    size_t getBytes(const char* key,void* dest,size_t n)const{auto it=values.find(ns+"/"+key);if(it==values.end()||n<it->second.size())return 0;memcpy(dest,it->second.data(),it->second.size());return it->second.size();}
    size_t putBytes(const char* key,const void* src,size_t n){if(readonly||ns.empty()||(ns=="diaglog"&&sim_preferences_fail_diaglog)||(ns=="gfr"&&(sim_preferences_fail_gfr||n>sim_preferences_gfr_max_bytes))||(ns=="startup-trace"&&sim_preferences_fail_startup_trace)||(ns=="gps-aga"&&!strcmp(key,"provider")&&sim_preferences_fail_gps_aga_settings)||(ns=="map-catalog"&&((!strcmp(key,"settings")&&sim_preferences_fail_map_settings)||(!strcmp(key,"collections")&&sim_preferences_fail_map_collections))))return 0;values[ns+"/"+key]=std::string(static_cast<const char*>(src),n);return n;}
    bool isKey(const char* key)const{return values.count(ns+"/"+key)!=0;}
    bool remove(const char* key){return !readonly&&!(ns=="gfr"&&sim_preferences_fail_gfr)&&!(ns=="map-catalog"&&!strcmp(key,"collections")&&sim_preferences_fail_map_collections_remove)&&values.erase(ns+"/"+key)>0;}
    bool getBool(const char* key,bool fallback=false)const{
        auto it=values.find(ns+"/"+key);return it==values.end()?fallback:it->second=="1";
    }
    uint32_t getUInt(const char* key,uint32_t fallback=0)const{
        auto it=values.find(ns+"/"+key);
        if(it==values.end())return fallback;
        char* end=nullptr;
        unsigned long long v=std::strtoull(it->second.c_str(),&end,10);
        return end!=it->second.c_str() && *end=='\0' && v<=UINT32_MAX ? static_cast<uint32_t>(v) : fallback;
    }
    size_t putUInt(const char* key,uint32_t value){
        if(readonly||ns.empty())return 0;
        values[ns+"/"+key]=std::to_string(value);return sizeof(uint32_t);
    }
    size_t putBool(const char* key,bool value){return putString(key,value?"1":"0");}
    size_t putString(const char* key,const char* value){
        if(readonly||ns.empty())return 0;
        if(sim_preferences_fail_vault_anchor&&ns=="vault_v1"&&!strcmp(key,"anchor")){sim_preferences_fail_vault_anchor=false;return 0;}
        values[ns+"/"+key]=value;return std::strlen(value);
    }
};
