#pragma once
#include "map_provider.h"
namespace maps {
constexpr size_t tile_pixels=256u*256u;
constexpr size_t tile_bytes=tile_pixels*sizeof(uint16_t);
// RGB565 native endian, alpha composited against black. No LVGL calls.
// Input remains owned by caller; output is free-compatible PSRAM on hardware.
TileStatus decode_png(const uint8_t* data,size_t size,uint16_t*& pixels);
}
