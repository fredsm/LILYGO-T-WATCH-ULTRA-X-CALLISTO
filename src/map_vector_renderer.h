#pragma once
#include "map_provider.h"
namespace maps {
// Worker-only, native RGB565 output, free-compatible PSRAM.
TileStatus render_vector(const uint8_t* data,size_t size,int zoom,uint16_t*& pixels);
// Transactional overlay: base is unchanged on malformed data or allocation failure.
TileStatus composite_vector(const uint8_t* data,size_t size,int zoom,uint16_t* base,uint8_t opacity);
void blend_rgb565(uint16_t* base,const uint16_t* overlay,size_t count,uint8_t opacity);
}
