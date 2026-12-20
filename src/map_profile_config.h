#pragma once
#include "map_online_config.h"
#include "map_delegated_route.h"
#include "map_download.h"
#include "map_remote_search.h"
#include "storage_manager.h"
#include <memory>
#include <cstdlib>
#include <new>
#include <type_traits>
namespace maps {
// Large configuration records must not live in nested LVGL call frames.
// storage_allocate is PSRAM-only on firmware; construction is in place.
template<class T> auto map_config_scratch(){
    static_assert(std::is_trivially_destructible<T>::value,"Scratch record must be free-compatible");
    auto* p=storage_allocate(sizeof(T));
    return std::unique_ptr<T,decltype(&std::free)>(p?new(p) T{}:nullptr,&std::free);
}
struct MapProfileConfig {
    uint32_t version=2;
    OnlineConfig online{};
    DelegatedRouteConfig routing{};
    DownloadRequest download{};
    uint8_t engine=0,travel=0,avoid=0,trails=1,fallback=0,auto_recalc=0;
    uint8_t zoom=0,coords=0,level=0,search=1,dest=1,recenter=1,doubletap=1,follow=1;
    char graph[scope_path_capacity]="/maps/index/routing/region.rg2";
    RemoteSearchConfig remote_search{};
};
bool valid_profile_config(const MapProfileConfig&);
bool load_active_profile_config(MapProfileConfig&);
// Legacy provider keys are only eligible when no full active profile exists.
bool map_active_config_fallback_allowed();
bool save_active_profile_config(const MapProfileConfig&);
bool load_full_map_profile(unsigned,char*,Scope&,LayerRules&,MapProfileConfig&,bool& legacy);
bool save_full_map_profile(unsigned,const char*,const Scope&,const LayerRules&,const MapProfileConfig&);
bool apply_full_map_profile(const Scope&,const LayerRules&,const MapProfileConfig&);
bool rename_full_map_profile(unsigned,const char*);
void map_profile_current(MapProfileConfig&);
}
