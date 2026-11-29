#include "esp_backend.h"
#include <esp_heap_caps.h>
#include <cstring>
namespace twatch::addons::native {
tw_status EspBackend::load(const uint8_t* image,size_t bytes,size_t budget){
    if(initialized_)return TW_BUSY;
    ImageInfo info{};
    if(validate(image,bytes,budget,info)!=ImageResult::Ok)return TW_INVALID;
    // SDK and ELF loader require an aligned immutable input buffer.
    auto* copy=static_cast<uint8_t*>(heap_caps_malloc(bytes,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
    if(!copy)return TW_LIMIT;
    std::memcpy(copy,image,bytes);
    if(esp_elf_init(&elf_)!=0){heap_caps_free(copy);return TW_IO_ERROR;}
    initialized_=true;
    auto rc=esp_elf_relocate(&elf_,copy,bytes);heap_caps_free(copy);
    if(rc!=0){unload();return TW_IO_ERROR;}
    loaded_=true;return TW_OK;
}
tw_status EspBackend::call(tw_native_frame& frame){
    if(!loaded_)return TW_UNAVAILABLE;
    // argv[1] points to a synchronous POD call frame, not a C string.
    char label[]="twatch-native";
    char* argv[]={label,reinterpret_cast<char*>(&frame),nullptr};
    return esp_elf_request(&elf_,0,2,argv)==0?TW_OK:TW_IO_ERROR;
}
void EspBackend::unload(){
    if(initialized_){esp_elf_deinit(&elf_);initialized_=false;loaded_=false;elf_={};}
}
}
