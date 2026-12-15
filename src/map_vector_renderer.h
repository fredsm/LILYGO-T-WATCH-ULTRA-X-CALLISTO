#pragma once
#include "map_provider.h"
namespace maps {
// Shared presentation across all local and online vector sources.
enum VectorGroup : uint32_t {
    Water=1u<<0, Land=1u<<1, Buildings=1u<<2, Boundaries=1u<<3,
    Roads=1u<<4, Streets=1u<<5, Places=1u<<6, Trails=1u<<7, Points=1u<<8,
    AllVectorGroups=(1u<<9)-1
};
uint32_t vector_groups();
void set_vector_groups(uint32_t groups);
// Worker-only, native RGB565 output, free-compatible PSRAM.
TileStatus render_vector(const uint8_t* data,size_t size,int zoom,uint16_t*& pixels);
// Transactional overlay: base is unchanged on malformed data or allocation failure.
TileStatus composite_vector(const uint8_t* data,size_t size,int zoom,uint16_t* base,uint8_t opacity);
void blend_rgb565(uint16_t* base,const uint16_t* overlay,size_t count,uint8_t opacity);
}
