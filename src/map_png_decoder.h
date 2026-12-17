#pragma once
#include "map_provider.h"
namespace maps {
constexpr size_t tile_pixels=256u*256u;
constexpr size_t tile_bytes=tile_pixels*sizeof(uint16_t);
// RGB565 native endian, alpha composited against black. No LVGL calls.
// Input remains owned by caller; output is free-compatible PSRAM on hardware.
// Single-member gzip, validated CRC and length; caller frees output.
// Worker only: shares the PNG decoder scratch allocator.
TileStatus inflate_gzip(const uint8_t* data,size_t size,size_t limit,uint8_t*& out,size_t& bytes,bool allow_empty=false);
// Transactional alpha blend into existing RGB565 tile. No base modification on decode failure.
TileStatus composite_png(const uint8_t* data,size_t size,uint16_t* base,uint8_t opacity);
uint16_t blend_png_pixel(uint16_t base,uint8_t r,uint8_t g,uint8_t b,uint8_t alpha,uint8_t opacity);
TileStatus decode_png(const uint8_t* data,size_t size,uint16_t*& pixels);
}
