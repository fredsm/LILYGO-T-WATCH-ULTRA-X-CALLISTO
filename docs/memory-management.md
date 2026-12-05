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

## Manager allocation standard
- Synchronous manager calls share the caller's task stack. A manager is not a
  task by default. Keep only resource ownership, synchronization and small
  control state in SRAM. Immutable lookup tables belong in flash.
- Allocate application-sized buffers in PSRAM explicitly; do not consume
  internal radio heap on an external allocation failure. Use bounded,
  owner-tracked buffers with clear ownership, release on stop or exit, and
  handle allocation failure. Do not place ISR or DMA-specific buffers there
  unless the driver explicitly supports it.
- Vault UI editor/list/confirmation data and pending jobs are lazy PSRAM
  allocations; sensitive memory is scrubbed on release. The access history
  is a lazy 32-entry PSRAM ring retained until reboot. Vault SD operations
  stream authenticated chunks directly; commit readback verifies against the
  original index without a second index or a full ciphertext copy. Existing
  on-card format, alternating slots, authentication and permissions remain.
- Storage keeps its bounded FIFO descriptors in PSRAM; payloads >=1 KiB
  never fall back to internal SRAM. The storage lease and queue lock stay
  internal. Assist uses lazy PSRAM for its request/result data and tracks
  its temporary audio upload buffer. WiFi credential fetches use a short-lived
  scrubbed PSRAM record instead of placing the record on the caller's stack.
- Vault keeps an on-demand 8 KiB worker stack rather than nesting a blocking
  Vault operation inside the SD FIFO worker (which services writes and
  maintenance under different lease rules). Its allocation and active stack
  are visible in Memory Details. Do not reduce crypto/HTTP or hardware task
  stack sizes without target high-water measurements.
- Audio, GPS, radio, Bluetooth, SPI, I2C and NFC managers already keep small
  control state and use their existing driver lifecycles. Preserve hardware
  buffers, critical synchronization and existing long-lived workers.
- Compare linked DRAM and live heap/contiguous-block readings with both
  radios off and individually enabled before changing driver allocations.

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

## Memory Details tool
Open **Tools > Memory Details**, pinned after Add-on Manager (or after Tools
Manager if the SDK is omitted). It also opens from Diagnostics > Memory.
Use the physical Back button to return to the launching management screen.
The tool is part of the compiled layout inventory, supports saved layout
visibility/favorites, and is protected against disabling like Task Manager.

The screen reports actual data-capable internal and PSRAM heap stats, linked
DRAM/IRAM spans where linker symbols are available, known core/worker stack
reservations, and tracked per-owner PSRAM current/peak/worker/failure counters.
Unattributed heap is shown separately, not assigned to radios or services by
guesswork. Capture a baseline, leave the screen, start/stop a tool or radio,
and return to compare signed memory deltas. The baseline is kept in PSRAM
until cleared, replaced, or reboot; measurements include the memory view
itself. Radio controls are recorded for context, not exact driver attribution.
The pinned Arduino runtime does not enable full RTOS task enumeration; the UI
stack watermark and known task reservations are shown instead. Simulator
heap figures are deliberately illustrative and marked simulated.
