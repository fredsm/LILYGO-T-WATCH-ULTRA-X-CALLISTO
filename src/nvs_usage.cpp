#include "nvs_usage.h"
#include <cstring>
#include <algorithm>
#ifdef TWATCH_SIMULATOR
#include <Preferences.h>
#else
#include <nvs.h>
#endif
namespace nvs_usage {
namespace {
void add(Report& r,const char* ns,size_t bytes){
    unsigned i=0;for(;i<r.count;++i)if(!strcmp(r.rows[i].name,ns))break;
    if(i==r.count){if(i==max_namespaces){r.truncated=true;return;}++r.count;std::strncpy(r.rows[i].name,ns,sizeof(r.rows[i].name)-1);}
    ++r.rows[i].keys;r.rows[i].bytes+=uint32_t(bytes);
}
}
bool snapshot(Report& r){
    r.count=r.used=r.free=r.total=0;r.truncated=r.entry_stats=false;for(auto& row:r.rows)row=Row{};
#ifdef TWATCH_SIMULATOR
    Preferences::visitMetadata([&](const char* ns,size_t bytes){add(r,ns,bytes);});
#else
    nvs_stats_t stats{};if(nvs_get_stats(nullptr,&stats)!=ESP_OK)return false;
    r.entry_stats=true;r.used=stats.used_entries;r.free=stats.free_entries;r.total=stats.total_entries;
    for(nvs_iterator_t it=nvs_entry_find("nvs",nullptr,NVS_TYPE_ANY);it;it=nvs_entry_next(it)){
        nvs_entry_info_t info{};nvs_entry_info(it,&info);size_t bytes=0;
        switch(info.type){
            case NVS_TYPE_U8:case NVS_TYPE_I8:bytes=1;break;
            case NVS_TYPE_U16:case NVS_TYPE_I16:bytes=2;break;
            case NVS_TYPE_U32:case NVS_TYPE_I32:bytes=4;break;
            case NVS_TYPE_U64:case NVS_TYPE_I64:bytes=8;break;
            case NVS_TYPE_STR:case NVS_TYPE_BLOB:{nvs_handle_t h;if(nvs_open(info.namespace_name,NVS_READONLY,&h)==ESP_OK){auto e=info.type==NVS_TYPE_STR?nvs_get_str(h,info.key,nullptr,&bytes):nvs_get_blob(h,info.key,nullptr,&bytes);if(e!=ESP_OK){bytes=0;r.truncated=true;}nvs_close(h);}else r.truncated=true;break;}
            default:r.truncated=true;break;
        }
        add(r,info.namespace_name,bytes);
    }
#endif
    std::sort(r.rows,r.rows+r.count,[](const Row& a,const Row& b){return a.bytes>b.bytes||(a.bytes==b.bytes&&strcmp(a.name,b.name)<0);});return true;
}
}
