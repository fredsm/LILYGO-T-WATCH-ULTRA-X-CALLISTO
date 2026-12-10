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
};
// UI task only. One request outstanding; poll transfers compressed bytes.
// Optional decoded result uses the shared nonblocking decoder lease; no SD calls.
bool online_request(const OnlineConfig& config,TileKey key,uint32_t revision,bool raster_allowed,bool decode=false);
bool online_poll(OnlineResult& result);
bool online_pending();
void online_cancel();
// Full lifecycle stop, distinct from cancellation of an obsolete tile.
void online_close_session();
bool online_session_active();
// Transport policy helpers, also exercised in simulator tests.
TileStatus online_http_status(int code,int64_t content_length);
}
