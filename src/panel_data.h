#pragma once
#include "panel_api.h"
// UI-owner API. Storage jobs run on the existing SD worker and are tagged
// with the Panel session and media generation. Never wait in the UI loop.
PanelReply panel_data_dispatch(bool post,const char* path,const std::string& body);
void panel_data_close();
void panel_data_tick();
