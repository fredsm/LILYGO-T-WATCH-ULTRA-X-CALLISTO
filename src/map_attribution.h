#pragma once
#include <cstdint>
#include <cstddef>
namespace maps {
// Extract a top-level JSON string attribution as plain text. No heap allocation.
bool extract_attribution(const uint8_t* data,size_t size,char* output,size_t capacity);
}
