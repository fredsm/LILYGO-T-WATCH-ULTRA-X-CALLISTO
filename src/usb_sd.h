#pragma once
#include <stdbool.h>
#include <stdint.h>

// Exposes the microSD card to a host computer as a USB Mass Storage (MSC)
// device over the USB-C port — the watch shows up as a removable drive that
// the host can read and write directly.
//
// The MSC interface has to be registered with the TinyUSB stack before that
// stack starts, so a USBMSC object is constructed at static-init time and
// usb_sd_init() finishes wiring it up during setup(). At runtime the card is
// presented to / hidden from the host by toggling media presence. If the
// host stopped polling empty media, repeat mounts re-enumerate USB once.
//
// Requires the build to be in USB-OTG mode (ARDUINO_USB_MODE=0); this is set
// in boards/lilygo-t-watch-ultra.json.

void usb_sd_init();           // call once in setup(), after the SD card mounts

bool usb_sd_start();          // present the card to the host; false if no card
void usb_sd_stop();           // request safe eject; release only after host detaches/ejects
void usb_sd_confirm_ejected(); // watch user confirms safe eject on computer
bool usb_sd_media_present();   // medium advertised (not merely owned)
bool usb_sd_reconnecting();   // staged USB reconnect in progress
void usb_sd_service();        // UI task: finalize handoff once host is gone and I/O drained
bool usb_sd_stop_pending();
bool usb_sd_preparing(); // boot-sector verification or staged reconnect

bool usb_sd_is_running();     // true while USB owns the card, including handoff
bool usb_sd_host_active();    // true if the host read/wrote within the last ~2 s

uint64_t usb_sd_card_bytes(); // SD card capacity in bytes (0 if no card)

struct UsbSdDiagnostics {
    uint32_t reads,writes,errors;
    const char* fault;
    uint32_t retries,last_failed_sector,clock_hz,boot_lba;
    bool fault_latched;
    uint32_t late_io; // READ/WRITE rejected after eject; not transport errors
    uint32_t ready_ms,first_read_ms; // elapsed since MOUNT, UINT32_MAX until measured
    uint32_t read_kib_s,write_kib_s; // payload / callback service time, not host wall time
    uint32_t cache_hits,batch_reads,batch_fallbacks;
    uint8_t write_token;
    uint32_t write_clock_hz;
    uint32_t batch_clock_hz,batch_failed_sector;
    uint8_t batch_fault,single_fault;
    bool batch_paused;
    uint32_t batch_sectors=0,cached_sectors=0,unused_sectors=0;
};
uint32_t usb_sd_spi_limit_hz();
UsbSdDiagnostics usb_sd_diagnostics(); // lightweight, no SD access
