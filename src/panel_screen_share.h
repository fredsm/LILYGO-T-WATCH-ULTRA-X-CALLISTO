#pragma once
#include <lvgl.h>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
struct PanelReply;
// Owned by the HTTP reply, freed immediately after sending (including errors).
struct PanelFrame {
    void* allocation=nullptr;
    size_t allocated=0;
    uint8_t* pixels=nullptr;
    size_t bytes=0;
    unsigned width=0,height=0,stride=0,id=0,capture_ms=0;
    bool packed=false; // lossless RGB565 packets in spare native allocation
    ~PanelFrame();
    PanelFrame()=default;
    PanelFrame(const PanelFrame&)=delete;
    PanelFrame& operator=(const PanelFrame&)=delete;
};
PanelReply panel_screen_dispatch(bool post,const char* path,const std::string& body);
void panel_screen_close();
void panel_screen_tick();
void panel_screen_physical_input();
// Called only from the existing watch pointer callback, before edge handling.
void panel_screen_pointer(lv_indev_t* input,lv_indev_data_t* data);
void panel_screen_button(char button); // same navigation handlers as hardware

// Shared privacy policy for physical screenshots and remote snapshots.
bool panel_screen_content_safe();
