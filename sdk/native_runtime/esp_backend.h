#pragma once
#include "engine.h"
#include "image.h"
#include <esp_elf.h>
namespace twatch::addons::native {
// Compiled ONLY in the isolated ESP-IDF probe, not in production firmware.
class EspBackend final:public Backend {
public:
    tw_status load(const uint8_t* image,size_t bytes,size_t budget);
    tw_status call(tw_native_frame&)override;
    void unload()override;
private:
    esp_elf_t elf_{};
    bool initialized_=false,loaded_=false;
};
}
