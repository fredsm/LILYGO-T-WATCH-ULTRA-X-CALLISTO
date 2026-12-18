#pragma once
#include <lvgl.h>

// GPS-specific immutable artwork. Other catalog identities return nullptr.
const lv_image_dsc_t* gps_tool_icon_descriptor(unsigned id, bool compact);
lv_obj_t* gps_tool_icon_create(lv_obj_t* parent, unsigned id, bool compact);
