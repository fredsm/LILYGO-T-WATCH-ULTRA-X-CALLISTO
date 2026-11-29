# Phase 2M–2Q — optional firmware SDK integration

Phase 2 adds firmware adapters behind an explicit build option. **No engine,
extension package, task, timer, worker or Transport allocation is started at
normal boot.** The existing default firmware and mock do not enable the SDK.
The candidate public ABI remains provisional until the Phase 1 Xtensa device
probe and the later engine integration pass.

| Stage | Implemented | Remaining validation |
|---|---|---|
| 2M | Cache-only PMU/RTC/GPS/power/diagnostics samples; monotonic freshness, unknown values | Device sample integrity; accelerometer publishing when a motion-cache owner exists |
| 2N | UI-owner LVGL flow renderer, scoped objects, central keyboard, scene/visibility epochs, host Back/Power navigation | Full simulator and target UI validation |
| 2O | Worker-only FFat per-tool transactional store; TLS HTTPS via radio admission | Target FFat power-cut, TLS and cancellation timing |
| 2P | Lock/off visibility gating, acknowledged stop, retained cleanup, deep-sleep barrier, light-sleep admission | Device sleep/wake, runtime scheduler quiescence |
| 2Q | New portable, storage mock and simulator adapter suites; opt-in CI | CI results and watch soak testing |

## Ownership and data flow

The trusted future manager constructs one Transport, FirmwareIo and
LvglRenderer only when needed. Allocate the Transport outside the task stack:
desktop sizeof(Transport) = 40,192 bytes, target measurement pending; prefer
PSRAM after testing its atomic/mailbox access and internal worker stack budget.
No per-installed-package runtime allocation.

- Dispatcher exclusively owns Runtime, OwnerRegistry, Resource registry,
  API enter/leave, queues and deadlines. Activate an owner and call
  Transport::start; roll back rejected activation. Call dispatch(now) on
  wake/deadline, not a tight polling loop. Phase 3/4 must supply its event-driven
  task notifications, callback budgets and join policy; no new task here.
- UI task owns attach/detach, LVGL renderer, cached publication, gate and
  back routing. The attachment pointer is UI-owned. It is not a shared
  pointer read by workers. UI only takes one renderer command per poll;
  in-flight command retained by dispatcher until matching ACK.
- Worker owns FirmwareIo (one request at a time). Bounded SPSC mailboxes
  carry copied values, never references. Worker always acknowledges
  completion, including cancellation. Default policy denies HTTPS.
- See Transport::callbacks_allowed and Runtime::take_event before callback
  delivery; a hidden foreground cannot receive input/timers; only explicitly
  granted background work can continue. No callback may begin after the
  manager observes shutdown/stop. A running callback must cooperatively
  unwind (or be subject to its future engine budget). Native code must never
  be unloaded while executing.

## UI, cache and power guarantees

Host Back/Power short clicks go through SDK navigation only while an add-on
foreground exists and the lock/wake path permits navigation. SDK root exit
returns to a trusted firmware home route. Host lock/duress/navigation away
requests foreground teardown; screen-off alone hides keyboard and clears
passwords, defers UI commands and rejects stale input. Scene and visibility
epochs distinguish old taps from new visits. Keyboard submission is typed,
password fields emit only submit events, not incremental changes. The
firmware retains the PIN lock and long-press power paths.

Cached samples are copied no more than once per second when attached;
no I2C operation, new GPS session or radio activation is triggered by
a read. Missing sensor/TLS capabilities return unavailable. Existing
CPU governor remains authoritative.

Shutdown is sticky for the attached instance. Stopping stage now includes
BlockAddon while the owner, UI cleanup or I/O/engine work remains live;
no forced unmount or deep sleep on timeout. Dispatcher must drain the
worker/UI ACKs and the manager must explicitly retire the owner only after
the engine has joined. For now an active add-on prevents light sleep
(conservative); a later engine suspend/resume protocol may relax that.
Detach only once all owners are retired and dispatcher/worker joined.
Simulator cold reboot must detach and reconstruct any previously attached
runtime, because native deep sleep clears its volatile state.

## Private internal storage

Protected nonblocking FFat admission shared with layout_runtime. No automatic
format. Files are **not** installed on SD. Private records are stored inside
/AddonData/<package-id>/<tool-id>.dat (keys include canonical relative paths
but are never filesystem paths). Maximum 32 KiB encoded bytes and 64 records
per tool, at most 1,024 bytes per record. Package-level installation quotas
and aggregate partition reserve belong to Phase 3. Store uses a bounded
worker allocation; verify staged data, preserve a backup, publish by rename,
recover backup if the primary is absent/invalid. Refuse to overwrite an
unrecoverably corrupt store. Existing explicit format confirmation in layout
settings may erase **all** internal files, including add-on data; manager UI
must make this clear before extensions are enabled. FAT power-loss behavior
is not proven by the virtual filesystem.

HTTPS permits only host-approved canonical HTTPS authorities and methods;
checks policy again at adapter, certificate bundle and hostname verification,
no redirects, no arbitrary headers, no association/provisioning, no implicit
credentials. Request/response buffers bounded; per-call timeout, outer
deadline between socket operations, cooperative cancel plus radio suspend.
Blocking ESP-IDF DNS/TLS/socket calls may take until their driver timeout;
do not force-kill the worker. Host allowlist is not IP pinning; endpoint
policy must trust approved DNS hosts and their destinations. No live
networking in simulator. Actual TLS verification and worker timing need
target tests.

## Validation and build

```sh
cmake -S sdk -B build/sdk -DCMAKE_BUILD_TYPE=Release
cmake --build build/sdk --parallel 2
ctest --test-dir build/sdk --output-on-failure

cmake -S simulator -B build/sdk-simulator -DTWATCH_ADDON_SDK=ON
cmake --build build/sdk-simulator --parallel 2
ctest --test-dir build/sdk-simulator --output-on-failure

pio run -e twatch_ultra_addon_sdk
```

Locally: host C/C++ suites, threaded 100,000-value mailbox ordering and
shutdown/cleanup, cache freshness/UTC/wrap tests, and real backend against
the virtual FFat mock pass. The latter used a minimal mock clock declaration
in lieu of LVGL (no rendering claim). The full simulator adapter test and
ESP32 build are explicitly enabled in the Add-on contracts workflow; local
environment has neither CMake, LVGL nor Xtensa/PlatformIO.
Do not call Phase 2 target-validated until CI and physical device tests pass.

Still outside Phase 2: installed package manager and extension catalog,
runtime task creation/scheduling, JSON/Lua VM binding, ELF loader/ABI freeze,
notifications and managed BLE/LoRa/audio jobs, credential aliases, package
signature verification and install/upgrade policy. No raw hardware access
in the SDK; native modules are trusted, not sandboxed.
