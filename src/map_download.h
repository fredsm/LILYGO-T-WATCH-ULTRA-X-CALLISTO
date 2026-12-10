#pragma once
#include "map_scope.h"
#include "map_auth.h"
#include <cstdint>
namespace maps {
enum class DownloadState:uint8_t {Idle,Connecting,Downloading,Validating,Complete,Paused,Failed};
struct DownloadRequest {char url[256]{};char destination[scope_path_capacity]{};MapAuth auth;};
struct DownloadProgress {DownloadState state=DownloadState::Idle;uint64_t received=0,total=0;char message[96]{};};
bool valid_download_request(const DownloadRequest& request);
bool map_download_start(const DownloadRequest& request);
void map_download_pause();
// Discard only the managed pending transfer, not installed maps.
bool map_download_discard();
DownloadProgress map_download_progress();
bool map_download_busy();
}
