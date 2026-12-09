#include "tool_policy.h"
#include "../../usb_sd.h"
#include "../../usb_sd_transfer.h"
#include "../../storage_manager.h"
#include "../../radio_control.h"
#include <lvgl.h>
void usb_sd_init(){}
bool usb_sd_start(){
    if(!tool_policy_enabled("SD Manager"))return false;
    if(storage_usb_owned())return true;
    storage_release_image_cache();
    if(!radio_control_usb_pause())return false;
    if(!storage_recovery_start(StorageRisk::UsbExport)){radio_control_usb_resume();return false;}
    if(!storage_try_usb_claim()){storage_recovery_finish(true);radio_control_usb_resume();return false;}
    return true;}
void usb_sd_stop(){storage_usb_release();if(storage_needs_remount()&&storage_idle()&&storage_recovery_start_remount()){storage_media_inserted();storage_recovery_finish(true);}if(!storage_usb_owned())radio_control_usb_resume();}
void usb_sd_confirm_ejected(){usb_sd_stop();}
bool usb_sd_media_present(){return storage_usb_owned();}
bool usb_sd_reconnecting(){return false;}
void usb_sd_service(){}
bool usb_sd_stop_pending(){return false;}
bool usb_sd_preparing(){return false;}
bool usb_sd_is_running(){return storage_usb_owned();}
bool usb_sd_host_active(){return false;}
uint64_t usb_sd_card_bytes(){return storage_stats().media?32000000000ULL:0;}
uint32_t usb_sd_spi_limit_hz(){return USB_SD_START_CLOCK_HZ;}
UsbSdDiagnostics usb_sd_diagnostics(){return {0,0,0,nullptr,0,UINT32_MAX,USB_SD_START_CLOCK_HZ,UINT32_MAX,false,0,UINT32_MAX,UINT32_MAX,0,0,0,0,0,0xff,0,USB_SD_START_CLOCK_HZ,UINT32_MAX,0,0,false};}
