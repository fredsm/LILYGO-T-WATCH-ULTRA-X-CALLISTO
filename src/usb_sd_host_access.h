#pragma once
#include <atomic>
#include "storage_manager.h"

// Visibility controls admission only. An accepted USB command retains its
// storage lease until its entire transfer completes, even if eject closes
// the admission gate in the meantime.
enum class UsbSdAdmission { Hidden, Unavailable, Accepted };
class UsbSdHostAccess {
public:
    explicit UsbSdHostAccess(const std::atomic<bool>& visible) {
        if (!visible.load()) return;
        if (!storage_usb_acquire()) {
            state = visible.load() ? UsbSdAdmission::Unavailable : UsbSdAdmission::Hidden;
            return;
        }
        if (!visible.load()) {
            storage_usb_io_release();
            return;
        }
        state = UsbSdAdmission::Accepted;
    }
    ~UsbSdHostAccess() {
        if (state == UsbSdAdmission::Accepted) storage_usb_io_release();
    }
    UsbSdHostAccess(const UsbSdHostAccess&) = delete;
    UsbSdHostAccess& operator=(const UsbSdHostAccess&) = delete;
    UsbSdAdmission admission() const { return state; }
private:
    UsbSdAdmission state = UsbSdAdmission::Hidden;
};
