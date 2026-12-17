#pragma once
#include "map_search.h"
#include "map_online_config.h"
namespace maps {
struct RemoteSearchConfig {
    uint8_t version=1;
    Connectivity mode=Connectivity::Offline;
    uint8_t allow_http=0;
    uint16_t timeout_s=20;
    char url[256]{};
    MapAuth auth{};
};
constexpr size_t remote_search_response_limit=32*1024;
struct RemoteSearchResult{SearchHit hits[search_result_limit]{};unsigned count=0;};
enum class RemoteSearchStatus:uint8_t {Idle,Ready,Invalid,Unavailable,Denied,Cancelled,Timeout,Limit,Transport};
const char* remote_search_status_name(RemoteSearchStatus);
bool valid_remote_search_config(const RemoteSearchConfig&);
bool load_remote_search_config(RemoteSearchConfig&);
bool save_remote_search_config(const RemoteSearchConfig&);
bool remote_search_wanted(const RemoteSearchConfig&,const SearchRequest&,const SearchResults&);
bool encode_remote_search_request(const SearchRequest&,char*,size_t);
bool decode_remote_search_response(const SearchRequest&,const char*,size_t,RemoteSearchResult&);
// UI only; worker owns staged result until poll transfers it.
bool remote_search_start(const RemoteSearchConfig&,const SearchRequest&);
bool remote_search_pending();
void remote_search_cancel();
bool remote_search_poll(RemoteSearchStatus&,RemoteSearchResult*&);
#ifdef TWATCH_SIMULATOR
bool remote_search_sim_complete(const char*,size_t);
#endif
}
