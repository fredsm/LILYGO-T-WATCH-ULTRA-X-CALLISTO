#pragma once
#include <cstddef>
#include <cstdint>
namespace twatch::addons::native {
constexpr size_t max_image_bytes=256*1024;
enum class ImageResult:uint8_t { Ok, Header, Bounds, Target, Limit, Section, Symbol, Import, Relocation };
struct ImageInfo {
    uint32_t entry=0,flags=0,loaded_bytes=0,relocations=0;
};
const char* message(ImageResult);
// Strict provisional v1 profile for Xtensa ESP app ELF. It is a preflight
// filter, not proof of safe machine code nor a replacement for loader checks.
ImageResult validate(const uint8_t* data,size_t bytes,size_t image_budget,ImageInfo& out);
}
