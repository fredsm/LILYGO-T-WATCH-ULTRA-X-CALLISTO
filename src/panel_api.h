#pragma once
#include <string>
#include "panel_screen_share.h"
// Only called by the UI owner, after HTTPS, session authentication and
// local-network validation. No command console or arbitrary action dispatch.
enum class PanelAfterReply { None, StopPanel, StopWifi, StopAll, RadioOff };
struct PanelReply {
    int status=200;
    const char* type="application/json";
    std::string body;
    std::unique_ptr<PanelFrame> frame;
    PanelAfterReply after_reply=PanelAfterReply::None;
};
PanelReply panel_api_dispatch(bool post,const char* path,const std::string& body);

// Called by the UI owner only after the HTTPS response has drained.
void panel_api_complete_action(PanelAfterReply action);
void panel_api_tick();
void panel_api_pause();
void panel_api_close();
