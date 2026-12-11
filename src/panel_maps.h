#pragma once
#include "panel_api.h"
PanelReply panel_maps_dispatch(bool post,const char* path,const std::string& body);
void panel_maps_tick();
void panel_maps_close();
