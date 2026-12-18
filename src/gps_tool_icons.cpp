#include "gps_tool_icons.h"
#include "shortcut_registry.h"

namespace {
#include "gps_tool_icon_masks.inc"

struct Icon {
    const lv_image_dsc_t* full;
    const lv_image_dsc_t* compact;
    uint32_t color;
};

Icon icon_for(unsigned id) {
    switch (static_cast<ToolId>(id)) {
        case ToolId::Gps:         return {&compass_64, &compass_36, 0x54D9E8};
        case ToolId::GpsStatus:   return {&satellite_64, &satellite_36, 0x82BFFF};
        case ToolId::Car:         return {&car_64, &car_36, 0xFFC068};
        case ToolId::Map:         return {&maps_64, &maps_36, 0x77E2B0};
        case ToolId::Waypoints:   return {&waypoint_64, &waypoint_36, 0xB8A3FF};
        case ToolId::Track:       return {&track_64, &track_36, 0xFF9872};
        case ToolId::SavedPlaces: return {&saved_64, &saved_36, 0xF5D66D};
        default:                  return {nullptr, nullptr, 0};
    }
}
}

const lv_image_dsc_t* gps_tool_icon_descriptor(unsigned id, bool compact) {
    const auto art = icon_for(id);
    return compact ? art.compact : art.full;
}

lv_obj_t* gps_tool_icon_create(lv_obj_t* parent, unsigned id, bool compact) {
    const auto art = icon_for(id);
    const auto* src = compact ? art.compact : art.full;
    if (!src) return nullptr;
    auto* icon = lv_image_create(parent);
    if (!icon) return nullptr;
    lv_image_set_src(icon, src);
    lv_obj_set_style_image_recolor(icon, lv_color_hex(art.color), 0);
    lv_obj_set_style_image_recolor_opa(icon, LV_OPA_COVER, 0);
    lv_obj_clear_flag(icon, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(icon, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_align(icon, LV_ALIGN_TOP_MID, 0, compact ? 5 : 9);
    return icon;
}
