#ifdef NDEBUG
#undef NDEBUG
#endif
#include "../../src/encryption_sd.h"
#include "../../src/storage_manager.h"
#include <SD.h>
#include <lvgl.h>
#include <cassert>
#include <cstring>
using namespace encryption;
int main(){
    lv_init();
    sim::hardware.sd_ready=true;storage_init(true);
    const uint8_t raw[16]={1,2,3};KeyView key{KeyMode::Raw,raw,16};
    uint8_t bytes[9000];for(size_t i=0;i<sizeof(bytes);++i)bytes[i]=uint8_t(i);
    auto f=SD.open("/plain",FILE_WRITE);assert(f.write(bytes,sizeof(bytes))==sizeof(bytes));f.close();
    assert(encrypt_file("/plain","/plain.tenc",key)==Result::Ok&&SD.exists("/plain"));
    assert(encrypt_file("/plain","/plain.tenc",key)!=Result::Ok);
    uint8_t wrong[16]={2};KeyView wrong_key{KeyMode::Raw,wrong,16};
    assert(decrypt_file("/plain.tenc","/bad",wrong_key)==Result::Authentication&&!SD.exists("/bad")&&!SD.exists("/bad.part"));
    assert(decrypt_file("/plain.tenc","/restored",key)==Result::Ok);
    assert(*sim_sd_files["/plain"]==*sim_sd_files["/restored"]);
    auto gen=storage_stats().media_generation;
    storage_sim_defer(true);
    assert(start_sd_conversion("/plain","/cancelled",key,false,gen));
    storage_media_removed();assert(storage_sim_pump());
    Result rc;assert(poll_sd_conversion(rc)&&rc!=Result::Ok&&!SD.exists("/cancelled"));
    storage_media_inserted();gen=storage_stats().media_generation;
    assert(start_sd_conversion("/plain","/async",key,false,gen));
    assert(storage_sim_pump()&&poll_sd_conversion(rc)&&rc==Result::Ok&&SD.exists("/async"));
    assert(storage_try_usb_claim());assert(!start_sd_conversion("/plain","/blocked",key,false,gen));storage_usb_release();
}
