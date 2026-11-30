# SRAM and PSRAM management

The ESP32-S3 needs internal memory for radio control, kernel task stacks,
DMA and cache-independent code. The Arduino 2.0.17 qio_qspi heap prefers
internal RAM for small allocations (4 KiB threshold); the firmware does not
globally override that policy or move DMA/ISR data into PSRAM.

## Changes
- `src/memory_manager.h` supplies explicit PSRAM-only, zeroed, owner-tagged
  allocation and release. No internal fallback. `psram_table.h` is the
  typed interface for trivial fixed-size data. Results intentionally remain
  available after stopping if a UI or another tool reads them.
- APRS, network detection, aircraft snapshots, Meta, BT analyzer, custom
  messages, WiFi scan results, reputation/familiarity and FFT scratch have
  moved out of permanent internal static storage. ESP-NOW callback staging
  and synchronization remain internal. ESP-NOW history was already external.
- Scanner, BLE Audit, Wardriver and camera RF mailboxes use FreeRTOS static
  queue control blocks in internal memory and PSRAM payloads. The UI owner
  opens/closes, callbacks only try-send; close disallows new access and waits
  for existing zero-wait queue calls before releasing storage. These queues
  are not usable from ISRs. Shared detector/log queues are retained where
  scanner/wardriver can still produce or an SD consumer needs to drain them.
- Wardriver releases the large working table after its final snapshot is
  handed to Storage Manager, or SD removal. The queued snapshot is a copy.
  FFT scratch is released at stop. Task stacks remain internal and workers
  self-delete after cleanup; camera LAN startup now checks spawn failure
  and prevents overlap with a retiring worker.
- The existing BLE controller admission guard uses the manager's 40 KiB
  contiguous target. Optional SDK I/O and Wake Word worker admission
  preserves this target when both controllers are off. This is an
  admission check, not a hard reserved heap pool; driver/system allocations
  can still fragment SRAM. WiFi startup keeps its existing driver checks.
- Diagnostics > Tool Memory (Tracked) shows owner-tagged PSRAM current/peak,
  tracked active worker stack reservations and allocation failures. It does
  not claim to attribute every allocation from the framework, LVGL, or all
  C++ libraries. Task exit accounting precedes the idle task reclaim.
- The firmware, development validation and SDK firmware CI jobs publish
  the linker map and a static section/symbol memory report; these exclude
  runtime allocation and must be compared with actual watch diagnostics.

## Shared SDK 1.2
The function table is append-only. Existing 1.0/1.1 packages remain valid.
A session can allocate zeroed PSRAM buffers through memory_alloc, memory_read,
memory_write and memory_free. Limit: 32 KiB/session, 16 KiB/buffer, 16 slots
per runtime, up to 1024 bytes per read/write. Handles are checked for
owner/generation/type; stopping rejects calls and frees buffers at quiescent
retirement. Lua uses the same operations via `watch.memory_alloc(bytes)`,
`watch.memory_read(handle, offset, count)`, `watch.memory_write(handle,
offset, bytes)`, and `watch.memory_free(handle)`. Lua's normal VM heap is
separate and remains bounded by its existing package quota. The native ELF
device execution feasibility gate is unchanged.

## Physical watch validation
After a clean boot with both radios off, record Diagnostics internal free,
largest block, minimum and PSRAM. Repeat with Bluetooth alone, WiFi alone,
after a tool is stopped, and after disabling a tool. Check repeated start/stop
and radio toggles, compare memory-report artifacts between builds. Keep the
BLE safety guard until device measurements justify a change.
