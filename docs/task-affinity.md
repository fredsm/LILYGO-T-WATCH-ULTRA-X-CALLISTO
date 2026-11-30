# UI-priority dual-core scheduling

ESP32-S3 uses the Arduino-ESP32 / ESP-IDF SMP FreeRTOS scheduler. The
board keeps the Arduino setup/loop task (LVGL, touch, navigation, and
UI-owned driver coordination) pinned to Core 1. After initialization it
is promoted from priority 1 to 3. The loop always blocks for at least one
RTOS tick after a completed pass, giving low-priority work and idle task
cleanup a real scheduling opportunity.

## Task policy

| Service | Affinity | Priority |
|---|---|---|
| Arduino loop / LVGL / touch | Core 1 | 3 |
| SD queue worker | Either | 1 |
| Weather, time sync, remote layout, voice upload, ADS-B | Either | 1 |
| Add-on catalog and Lua private storage/HTTPS worker | Either | 1 |
| Diagnostic telemetry (memory and USB reporting) | Either | 1 |
| GPS UART, audio capture/writer, WakeNet, alarm, radio/interrupt-sensitive tasks | Existing fixed core | Existing priority |
| Diagnostic heartbeat and CPU governor | Core 0 and Core 1 respectively | Existing priority 5 and 8 |
| Legacy tools with unreviewed shared state, including port/ping scans | Existing fixed core | Existing priority |

Eligible workers use `watch_tasks::start_background`, which explicitly
requests `tskNO_AFFINITY` at priority 1. This is not a second worker
or a new stack: the existing task can run on either eligible core so
long as the scheduler permits it. SDK/system tasks keep their own
affinity and priorities. ESP-IDF 4.4's lazy FPU context switching can
automatically pin a task after hardware floating-point use, so no
affinity does not guarantee continuous migration for every worker.

## Safety boundaries

- LVGL and UI-owned HAL lifecycle remain single-owner; no background
  worker gains direct UI or driver-lifecycle access. Existing event
  mailboxes, radio admission, SD filesystem/transaction locks, internal
  flash gate and shutdown/drain checks remain in place.
- SDK add-on I/O can run on either core at low priority. The bounded
  JSON/Lua interpreter dispatch itself still runs on the UI owner;
  its Runtime state is single-dispatcher-owned and the firmware's
  renderer/lifecycle paths directly access it. Moving detached Lua
  callbacks to a separate task requires a distinct dispatcher-ownership
  change; native background execution is not enabled by this policy.
- Legacy synchronous UI jobs still execute on the loop and can block
  input. Raising loop priority only changes task scheduling, not
  shared-bus latency. Existing priority-inheriting mutexes must remain.
- Task stack sizes and number of workers are unchanged; no extra
  internal RAM is allocated merely to support flexible scheduling.

## Verification

The host task policy test validates the actual creation wrapper's
no-affinity argument, low priority, stack size, failure handling and
UI priority. Existing storage/radio/power/add-on contract and simulator
tests remain applicable to lifecycle and UI behavior. True cross-core
placement and touch latency require hardware testing: exercise a
storage queue or network/add-on I/O while watching Diagnostics CPU
load, UI stalls and max LVGL gap; then interact continuously, verify
background progress and shutdown/lock behavior.
