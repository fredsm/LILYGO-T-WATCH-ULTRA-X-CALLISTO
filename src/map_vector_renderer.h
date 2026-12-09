#pragma once
#include "map_provider.h"
namespace maps {
// Worker-only, native RGB565 output, free-compatible PSRAM.
TileStatus render_vector(const uint8_t* data,size_t size,int zoom,uint16_t*& pixels);
}
