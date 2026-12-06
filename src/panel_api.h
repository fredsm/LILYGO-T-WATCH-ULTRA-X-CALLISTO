#pragma once
#include <string>
// Only called by the UI owner, after HTTPS, session authentication and
// local-network validation. No command console or arbitrary action dispatch.
struct PanelReply {
    int status=200;
    const char* type="application/json";
    std::string body;
};
PanelReply panel_api_dispatch(bool post,const char* path,const std::string& body);

void panel_api_tick();
void panel_api_close();
