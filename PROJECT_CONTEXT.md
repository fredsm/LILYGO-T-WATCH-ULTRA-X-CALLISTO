# TWatchUltra | Project handover

Local check on dev at cef8bf7. Check the current branch and working tree before resuming.

CALLISTO firmware runs on the ESP32-S3 T-Watch Ultra. Read AGENTS.md first. The UI task owns LVGL. Keep simulator and device behavior aligned. Maintain the shared SD owner, radio policy and bounded internal-memory use.

## Last verified repository state

Earlier discussions span SD and power saving, maps and GPS, NFC and UI. The current dev branch focuses on the NimBLE connection manager. A single host owns controller startup and shutdown. Preserve ownership on timeout and retain settings on NVS errors.

### ESP-SR checkout on 2026-12-31

On dev at cef8bf7, the new uncommitted .gitattributes keeps the 26 ESP-SR headers and model_path.c at LF to match extraction. All 27 files matched the index byte for byte and Git reported lib/esp-sr clean. No firmware build ran. Recheck Git status after the next dependency refresh.

### Local checks on 2026-12-30

On dev at 8925f48, an isolated board test reproduced missing standard headers. Restored 774 missing files from a clean copy of the same Xtensa compiler package. The board, partition layout, TinyGPSPlus and map geometry check compiled successfully. Ten selected headless CTest cases passed for GPS icons, map handling, storage, power, display and CPU policy. These results cover the isolated diagnostic and selected simulator targets only. The complete firmware, desktop UI, Android app and physical watch remain unverified.

## What to check next

### Last conversation checkpoint

Code - TwatchUltra - BLE 1 paused before physical gateway validation. Check both firmware and Android CI, then work through BLE-T1 to BLE-T7 with the watch and phone. Confirm Internet access through the phone before expanding features or tuning power.

### Verification

Check the BLE handover and validation docs before continuing. Separate build and simulator results from watch measurements. Check reconnection, Wi-Fi coexistence, radio Off and memory cleanup on the physical device. Avoid manual CI dispatch unless requested.

## Repository references

- AGENTS.md
- docs/ble-architecture.md
- docs/callisto-architecture.md
- docs/phase6-validation.md

## Recent changes

- 45119ec NimBLE connection manager
- 356aab8 connection manager
- 12ada70 NimBLE - smart link manager
- 105bce1 NimBLE - smart link manager
- 7a505b7 NimBLE - L2CAP COC - 2
