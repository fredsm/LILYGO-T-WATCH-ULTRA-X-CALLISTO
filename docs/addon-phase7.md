# Phase 7 — Integration, managed background services and hardening

SDK 1.1 adds managed background callbacks to both the Lua engine and the
experimental native engine. JSON-only tools remain declarative foreground
tools. The existing opt-in watch/simulator target remains the integration
boundary. No production ELF ABI or native launch route is enabled.

## User-visible behavior

- Install and explicitly grant the tool's requested `background` permission
  in Add-on Manager, alongside each service's own required permission.
- Opening a tool does not automatically start a background service. A tool
  can opt specific timers/requests into background delivery. Screen off
  pauses normal UI/input/foreground callbacks, but approved background work
  may continue while the CPU is awake.
- An explicit **Run in background** action can call the SDK detach operation.
  It returns to the watch face after renderer cleanup acknowledges. The
  same VM/state/owner and flagged work remain alive; foreground timers,
  subscriptions, requests and UI handles are cancelled/released. Back at
  the root screen and normal Exit still stop, not detach.
- Add-on Manager shows **Stop background add-on**. Only one add-on session
  is supported in this initial adapter; stop it before changing installed
  packages or starting any other add-on. Built-in watch tools remain usable.
  Reopening the service UI is a fresh session after stop, not reattachment.
- Lock, PIN, stealth and shutdown stop even a detached owner.
  Light/deep sleep is not an execution environment: until verified suspend
  and wake scheduling exists, the host conservatively vetoes light sleep
  while any add-on is attached. No automatic boot start, hardware wake,
  indefinite native thread or permission elevation.

## Lua SDK 1.1

```lua
local rc, timer = watch.timer(60000, 60000, true)
if rc == watch.OK then
    rc = watch.background()  -- call from visible foreground callback
    if rc ~= watch.OK then watch.cancel_timer(timer) end
end
```

| API | Added behavior |
|---|---|
| `watch.timer(delay[, interval[, background]])` | true requests background timer; 1000 ms minimum delay and repeat |
| `watch.storage_read(path[, background])` | asynchronous private read |
| `watch.storage_write(path, text[, background])` | asynchronous private replace |
| `watch.storage_remove(path[, background])` | asynchronous private remove |
| `watch.https(method, url[, body[, background]])` | still requires host HTTPS allowlist (default deny) |
| `watch.background()` | detach once; permission + foreground required |
| `watch.foreground()` | boolean, UI availability for this owner |
| `watch.exit()` | stop this session, including after detach |

Existing calls default to foreground. Background completion consumption
uses the same `on_event` signature. Ordinary input and subscriptions are
foreground-only. Hidden callbacks may read permitted cached snapshots but
may not issue UI commands or start unflagged I/O/timers. Background I/O
admission is at most one accepted request per owner per second; SDK
`TW_BUSY` must be handled. The existing owner, timer, queue, worker, memory
and Lua instruction/time limits remain in force.

C++ uses the same `TW_TIMER_BACKGROUND`, `TW_REQUEST_BACKGROUND` and
`TW_PERM_BACKGROUND` flags. SDK 1.1 appends `background_detach` and
`session_stop` to the C function table. Check version/member size before
calling. The candidate native ABI tag is now
`twatch-esp32s3-xtensa-idf44-sdk1-native2-exp`; rebuild experimental
modules. Native callbacks remain cooperative, with diagnostic deadlines
rather than a real instruction sandbox. Do not launch arbitrary native
services on the watch until hardware feasibility and recovery gates pass.

## Developer tools and release testing

The mixed-package [Background Monitor](../addons/examples/background-monitor)
has one Lua battery sampler and one JSON help tool. It samples cached
battery percentage once per minute and stores the latest value in private
`battery.txt`. The user must tap Run in background.

The independent **Add-on package build** workflow builds all supported
example packages and a signed catalog with a fresh ephemeral test key.
Artifacts are explicitly TEST ONLY; the catalog uses a non-resolving URL.
No firmware rebuild or GitHub release publication is triggered by this
workflow. For a real publisher, use the existing offline `pack` and
`catalog` commands with your trusted signing key and immutable prior
archives; publish only under the dedicated `addons-vX.Y.Z` tag namespace.
Do not enroll the CI test key on a production watch.

## Remaining physical/release gates

- Run real watch screen-off/lock/stealth/sleep/stop tests and ensure a
  detached service cannot draw UI, consume stale input or survive shutdown.
- Verify battery drain, time budgets, memory, SD/flash contention and
  24–48-hour soak. A live session currently prevents automatic light sleep.
- Validate native 1,000-cycle isolated target probe and integrate exact
  Arduino toolchain watchdog/safe-mode quarantine before exposing ELF.
- A production publisher key, immutable archive retention and real
  catalog hosting are deployment prerequisites; no secrets are provisioned
  by the test workflow.
