# Phase 2 — portable service contracts and firmware adapter plan

This is a compiled/tested portable prototype of stages 2B–2L, not a
production SDK release. No add-on runtime is enabled. Host classes live
under sdk/host and the candidate C interface under sdk/include/twatch.
Exact target ABI remains provisional pending the Phase 1 hardware gate.

## Architecture and ownership

```
 Lua binding / JSON action / C++ wrapper
                |
       versioned C function table
                |
    managed dispatcher + callback owner scope
                |
  owner / typed generation handles / policies
               /|\\
     UI queue  events + timers  requests + snapshots
       |                       |
      UI owner              managed workers
       |                       |
   LVGL/keyboard           existing firmware services
```

The portable composition root is Runtime. OwnerRegistry grants only
requested AND host-approved capabilities. ApiDispatch binds one runtime
and a host monotonic clock; the trusted manager enters/leaves a callback
owner scope. All exported candidate functions check that scope before
service admission; a forged or stale owner is rejected. Lua/JSON bindings
must capture owner identity rather than permit callers to supply one.
Native modules remain trusted code, not isolated processes.

The public header uses fixed-width fields, copied bounded buffers and
generation handles. No LVGL/Arduino/FreeRTOS/STL object crosses the native
ABI. Service-table prefix includes size and version; check member extent
and non-null before calling. No app callback pointer or host context pointer
is passed as a service argument. Native pointer validity still relies on
trusted code and a matching validated ABI. The prototype dispatcher is
single-context and not thread safe; the production adapter must serialize
access using value-only cross-core mailboxes and bounded acknowledgements.
No service function waits for UI rendering, flash, network, sensors or radio.

## 2B — UI

Candidate kinds: screen, container, label, button, toggle, slider, text,
signed integer input, password input. UI uses host-owned flow layout
inside the rounded bezel. No raw coordinates/styles or LVGL objects.
Images/dropdowns/lists and additional layouts are Phase 4 renderer extensions.

- Screen root has no parent; child only uses a live owned screen/container.
- Widget handles have a shared typed resource namespace with timers and
  requests. Reuse increments generation; no wrapping or cross-owner access.
- Text is bounded (160 UTF-8 bytes), explicitly terminated, validated against
  invalid encoding, embedded NULs and controls; label LF allowed.
- Slider values and input lengths validated; password fields cannot be
  prefilled or read through set_text, only explicit submit. Do not log or
  persist input; clear queued input on navigation, lock, stop and destruction.
  Best-effort clearing of value buffers is not cryptographic secure erasure.
- FIFO commands create/update/delete/show/exit. Return TW_BUSY on full queue
  without partially allocating or mutating a resource. Destroy children
  before parent, no active history screen deletion.
- Renderer maintains a handle-to-LVGL lookup on the UI owner only. Logical
  command acceptance is not render success. Apply in FIFO order; failure
  stops/quarantines the tool and clears its scene instead of diverging.
- Scene epoch accompanies SHOW/EXIT; renderer reports the epoch of the
  actually displayed scene with input. Reject old visits even when the
  same screen is later reopened. Host also drains stale input at lock/wake.

## 2C/2D — navigation and input

One foreground owner; 8-screen bounded history, internal navigation only.
An add-on cannot navigate into another add-on or arbitrary built-in screen.
Back within history returns to prior scene; root Back requests host exit.
Physical Back/Power, PIN, screen-off wake and 5-second shutdown/wake are
handled by the host before routing any widget input. Physical root exit and
shutdown must use the queue-independent stop path if a command queue is
full. Lock or screen-off pauses ordinary UI command dispatch.
Input delivered as typed click/change/submit events only if the widget is
valid, visible in the current scene, and owned by the foreground tool.
No raw touch/button ISR, global key intercept or programmatic unlock.
Actual LVGL text fields must use watch_keyboard_create/show/hide (existing
shared rounded-screen keyboard); host lock PIN keypad is not an SDK widget.

## 2E/2F — events and scheduling

Runtime event queue copies input, telemetry, timer and request completion
values. Discrete events preserve FIFO order; value changes and repeat timer
events may coalesce by owner/kind/handle. Reserve event capacity for edges.
Reject saturated edge input rather than evict unrelated events; adapter
reports overflow and does not spin. Each subscriber is permission checked.
Battery, time and GPS notifications signal cached value changes, not hardware
polling. Time/GPS payload is a notification; the typed snapshot is authoritative.
TW_EVENT_BACK is reserved; hardware Back remains host-authoritative.

Timers use host monotonic milliseconds, never wall clock. One-shot minimum
50 ms, repeating minimum 250 ms, maximum delay/interval 24 hours. Max 8
timers per owner; next-deadline API allows worker blocking (no polling).
No catch-up storm after sleep; overdue repeating timer schedules one event
then the next interval from now. Full event queue retries with 100 ms
backoff. One-shot handle retires when its event is queued; cancellation
after that point is too late. Repeating cancel purges queued events.
Background timers require explicit permission AND timer flag; SDK 1.1 requires at least 1000 ms delay/interval for background timers. Runtime
event delivery admits only explicitly background-tagged work when another
owner is foreground or screen is unavailable. No automatic wake source.
Phase 7 keeps the conservative sleep veto while a session is alive, and allows opted-in background work through lock while stopping all sessions on shutdown. No add-on wake source is installed.

## 2G/2H — storage and networking

Managed request broker, one in-flight request initially, up to 4 accepted
requests including retained results. Host copies request and identity,
dispatches asynchronously, and acknowledges completion; no app waits or
owns File, TLS context, Wi-Fi/SD driver, or raw socket.

- Private read (bounded offset/length), replace small file atomically,
  remove private file. Canonical lowercase relative paths (128 bytes,
  component max 64); reject absolute paths, dot segments, aliases, FAT
  reserved names, separators and traversal. Physical path is derived by the
  trusted backend from owner identity at dispatch. Recheck filesystem
  containment/aliasing, quotas and free space there. Keep data outside
  install image, use existing FFat mount, no auto-format; no arbitrary SD
  access. Atomic replace implementation, filesystem quotas, migration and
  recovery are backend/admission requirements, not implemented by broker.
- HTTPS request (GET/POST/PUT/PATCH/DELETE), 512-byte URL, explicit read
  limit and 1 KiB body/results initial bounds. No credentials in URLs,
  userinfo, fragments, raw headers, raw sockets, malformed/encoded controls,
  IPv6 literals or redirects in initial SDK transport. Endpoint allowlist
  host/port defaults deny; check permission and host policy at submission
  and again at worker dispatch. Backend checks resolved destination, TLS
  server identity/CA and time, total deadlines and exact response bounds;
  no silent truncation. Host-approved credential alias and streaming/large
  payloads are later versioned extensions. Repository downloader has its
  own signed-catalog/redirect contract, not the general add-on HTTPS API.
  SDK 1.4 implements bounded headers and origin-bound Vault references as a
  separate API entry point; see [HTTPS headers](sdk-https-headers.md).
- Completion retains its result if event queue is full; next event take or
  result release retries notification. Request result is retrieved once;
  handle retires, no duplicate completion. Queue-full submission has no
  side effects. Cancelling queued/ready work releases it; in-flight cancel
  only requests cancellation, does not free job or allow unload until ACK.
  Worker must observe cancellation, report deadline/IO failures and return
  an ACK even if owner stops. No guarantee of undoing an already committed
  remote request or local write.

## 2I/2J/2K — hardware, power and diagnostics

Read-only, freshness-checked snapshots for battery/charging/CPU/screen
state, UTC time, GPS fix, accelerometer and diagnostic counters. A host
adapter publishes typed copies from existing caches; invalid/stale/absent
samples are explicit unavailable (GPS valid flag, CPU load -1), never
synthetic readings. Reads do not enable hardware or change CPU frequency.
PowerManager remains sole owner of screen, lock, sleep and clock governor.
No SDK wake locks, deep sleep calls, register access, GPIO, raw bus reads,
radio power toggles or arbitrary driver creation. Bluetooth/LoRa/audio
managed operations and notifications require dedicated bounded job/capability
adapters and hardware tests; permission vocabulary exists, these operations
are not exposed in the candidate service table yet. Diagnostics read requires
diagnostics.read permission (added to the manifest).

## 2L — resource admission and teardown

| Portable candidate limit | Value |
|---|---:|
| Owner slots | 8 (initial runtime policy: one foreground) |
| Resource handles | 80 global / 64 per owner |
| Foreground widgets | 48 |
| UI FIFO | 24 commands |
| Event FIFO | 32 global / 12 per owner |
| Timer slots | 16 global / 8 per owner |
| Request slots | 4 global, 1 in-flight |
| Navigation depth | 8 |
| Text / payload | 160 / 1,024 bytes |

The Linux prototype composition measures ~28.2 KiB (28,832 bytes in the
initial test); target layout differs. All storage is bounded; production
must allocate the runtime model on demand, prefer PSRAM and reserve internal
SRAM for stacks/locks/drivers. No fixed per-installed-package memory cost.
The limits are provisional until resource/latency tests on hardware.

Stop checks owner token, changes to stopping, rejects all new SDK work,
cancels timers/requests, purges events and ordinary UI commands, and issues
a separate guaranteed UI cleanup handshake. UI owner disposes scene,
keyboard and callbacks and reports completion; worker acknowledges
cancellation. Only after both UI and request ACKs, plus externally verified
runtime quiescence, retire resource handles and owner token. Never unload
ELF with active code on stack or unretired callbacks. Generation never wraps.
The queue-independent cleanup path is available even with screen off or UI
FIFO saturated. Cross-core value mailboxes and ACKs are implemented in the opt-in adapter; the engine scheduler and crash recovery remain later runtime work.

## Firmware binding map (opt-in integration; see adapter notes)

| Candidate service | Existing firmware owner/adapter |
|---|---|
| UI | dedicated UI task / LVGL / existing keyboard_manager |
| Navigation | layout_runtime / Tools registry (Phase 3) |
| Input | existing input routing and PowerManager gate |
| Events | event_manager mailboxes, owner-stamped dispatcher events |
| Timers | managed worker / existing power lifecycle deadlines |
| Private storage | internal FFat lifecycle; asynchronous storage manager adaptation (existing queue is SD-oriented) |
| HTTPS | existing radio_manager admission, new Addon job classification, HTTPS/TLS worker |
| Battery/time | status_cache |
| GPS | gps_snapshot / gps_service |
| Sensors | UI-owned cached I2C snapshots; no new raw bus calls |
| Bluetooth/LoRa/audio | existing radio/audio managers with new service-specific admission |
| Power | power_manager / power_lifecycle, authoritative |
| Diagnostics | diagnostics_snapshot / CPU governor |
| Cleanup | UI owner ACK + managed worker completion + power lifecycle |

The opt-in integration implements the guarded UI/worker bridges and read-only cache adapters. Do not touch production
boot, layout parser, driver ownership, or power behavior merely by including
the SDK header. The candidate service table can be exercised in desktop tests
now; the actual C++ ELF entry point/ABI and Lua binding happen only after
hardware feasibility and the runtime implementation phases.

## Tests

Three new suites exercise UI/navigation/input/timer semantics, asynchronous
service/ownership/permission guards, and actual candidate function-table
dispatch/callback owner scope. Existing C header and owner tests and
manifest schema checks remain. `build - sdk - addons` workflow compiles these via
sdk/CMakeLists.txt. Host model tests are not the 60-screen simulator or
ESP32-S3 firmware build, and do not establish real-time latency or target ABI.

See [Phase 2 adapter integration](addon-sdk-integration.md) for precise build and validation status.

## SDK 1.5 Maps
Manifest permissions: maps.open (presentation), maps.read (measure/map data), maps.personal.read (additional grant for personal queries). Lua: watch.maps_open(), watch.maps_show_location(lat,lon), watch.maps_navigate(lat,lon,"walking",true), watch.maps_measure(lat1,lon1,lat2,lon2). Coordinates in degrees for Lua, E7 native. Native members appended to SDK table. Open returns queue admission, not display completion. Back restores a live foreground scene; lock retires it.
Lua watch.maps_query(kind,arg,...) returns status,ticket; kind 0 map search(query), 1 personal search(query), 2 saved place(id), 3 sources(), 4 coverage(lat,lon,zoom). watch.maps_poll(ticket) returns TW_BUSY while pending or TW_OK, JSON string on completion. watch.maps_cancel(ticket) cancels. Results bounded to 1024 bytes, partial flag indicates truncation or incomplete sources. No full route geometry extraction or overlay-array SDK binding yet. Native probe hosts without firmware bridge return unavailable. No implicit GPS/network use. Session owns ticket and cancels on foreground loss, lock, stop or permission/policy change.
