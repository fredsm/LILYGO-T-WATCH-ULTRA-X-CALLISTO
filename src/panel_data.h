#pragma once
#include "panel_api.h"
constexpr size_t panel_frame_max=128u*1024u;
constexpr size_t panel_request_max=panel_frame_max+1024u;
// Reserve contiguous SRAM for the actual reply, not the maximum chunk.
constexpr size_t panel_read_memory_needed(size_t bytes,bool binary){return (binary?bytes:2*bytes)+2048u;}
// UI-owner API. Storage jobs run on the existing SD worker and are tagged
// with the Panel session and media generation. Never wait in the UI loop.
PanelReply panel_data_dispatch(bool post,const char* path,const std::string& body);
void panel_data_close();
void panel_data_pause();
void panel_data_tick();
bool panel_data_busy();

// UI-owner submission consumes the receive allocation, including on failure.
void* panel_binary_allocate(size_t length,char** payload);
void panel_binary_discard(void* buffer);
PanelReply panel_binary_submit(void* buffer);

// Called only by the storage worker, including idle maintenance.
void panel_upload_worker_cleanup();

PanelReply panel_binary_status(bool compact=false);
void panel_binary_receive(uint32_t elapsed,bool ok,uint32_t free_bytes,uint32_t largest);
