#pragma once
#include "map_online_config.h"
namespace maps {
struct OnlineResult {
    TileKey key{};
    uint32_t revision=0;
    TileStatus status=TileStatus::Cancelled;
    uint8_t* data=nullptr;
    size_t bytes=0;
    int http=0;
    uint16_t* pixels=nullptr;
    bool cacheable=false;
    uint32_t cache_ttl=0,cache_stored=0;
};
// UI task only. One request outstanding; poll transfers compressed bytes.
// Optional decoded result uses the shared nonblocking decoder lease; no SD calls.
bool online_request(const OnlineConfig& config,TileKey key,uint32_t revision,bool raster_allowed,bool decode=false,uint16_t* overlay_base=nullptr);
bool online_poll(OnlineResult& result);
bool online_pending();
void online_cancel();
// Full lifecycle stop, distinct from cancellation of an obsolete tile.
void online_close_session();
bool online_session_active();
constexpr uint32_t online_idle_ms=2500,online_session_ms=45000;
constexpr unsigned online_session_tiles=12;
bool online_session_expired(uint32_t now,uint32_t started,uint32_t last,unsigned served);
#ifdef TWATCH_SIMULATOR
// Deterministic transport completion, no sockets. Payload is copied on completion.
bool online_sim_complete(TileStatus status,const uint8_t* data=nullptr,size_t bytes=0,int http=0);
void online_sim_defer(bool defer);
#endif
// Transport policy helpers, also exercised in simulator tests.
TileStatus online_http_status(int code,int64_t content_length);
}
