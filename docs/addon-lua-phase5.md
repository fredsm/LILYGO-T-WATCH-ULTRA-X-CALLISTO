# Phase 5 — Lua execution engine

Phase 5 runs signed Lua + JSON tools in the existing **opt-in** SDK firmware
(`twatch_ultra_addon_sdk`) and simulator (`-DTWATCH_ADDON_SDK=ON`).
JSON-only tools still run without a VM. Normal firmware and the default
simulator are unchanged. Native ELF remains disabled.

## Runtime and scope

- Pinned Lua 5.4.9, official source archive and SHA-256 verification in
  both CMake and PlatformIO. Only the core, auxiliary, base and math
  implementation are built. The C stack call limit is compiled to 40.
- One VM per open Lua tool; fresh globals on every launch. VM allocations
  use PSRAM on the watch, with a strict manifest heap quota (32–512 KiB,
  default 128 KiB). Host-side SDK objects, renderer and staging buffers
  are separate from this quota. RAM admission guards are provisional.
- Only an authenticated committed package's selected `entry` is read;
  nonempty text, at most 8 KiB, no NUL bytes or binary chunks. JSON UI
  is validated with the same Phase 4 parser. A Lua package can contain
  assets but there is no runtime module/file loader.
- A bounded foreground dispatcher invokes the VM only after the first
  JSON scene is acknowledged, then at most one event per turn. Each
  protected callback has an instruction-count budget of 12,000, elapsed
  target of 4 ms (30 ms for initialization and compilation), and 32 SDK
  calls maximum. Hook checks every 100 VM instructions. No script
  scheduling while hidden, locked, closing or shutting down.
- Lua VM operations execute on the owner thread; the SDK owns UI objects,
  navigation, handles, validation and permission checks. Storage requests
  run through the existing bounded broker on a notification-driven 12 KiB
  managed I/O worker, created only for Lua tools with an I/O grant.
  Simulator I/O uses deterministic mock storage; no live network.
- Screen-off hides the UI and pauses callbacks; wake retains the scene.
  Lock, external navigation, root Back, exit, shutdown or script
  failure stop the owner, close the VM, drain worker/UI acknowledgments,
  join the I/O worker, and detach. Package management stays blocked
  until retirement. Phase 5 was foreground-only; Phase 7 adds managed background work, not arbitrary hardware control.

This is a restricted scripting environment, not isolation from firmware
bugs. Instruction hooks do not preempt native Lua C functions or parser/GC
work; source, call-depth and heap quotas bound these separately, and elapsed
checks reject callbacks that return late. Device measurements at 80/160/240
MHz, internal stack high-water, PSRAM fragmentation, flash growth, UI
latency and power/sleep soak tests remain required before production use.
The existing CPU governor is unchanged.

## Authoring a tool

A Lua tool has runtime `lua`, entry `scripts/main.lua`, UI
`ui/main.json`, requested permissions and optional `resources.heap_kib`.
Use the existing JSON v1 screen/label/button/toggle/slider/input schema.
JSON actions continue to work; they run before the Lua event handler.
Use stable JSON widget IDs rather than raw UI handles.

```lua
local count = 0

function on_start()
    assert(watch.set_text("result", "Ready") == watch.OK)
end

function on_event(kind, id, value, text, token, status)
    if kind == "click" and id == "tap" then
        count = count + 1
        watch.set_text("result", "Count: " .. count)
    end
end
```

Both callbacks are optional. Top-level code runs once, before `on_start`.
The event handler receives copied values:

| Field | Meaning |
|---|---|
| kind | click, change, submit, timer, battery, time, gps, storage, https |
| id | JSON widget ID for input; nil for other events |
| value | control value or completion detail; otherwise host event value |
| text | input text or successful I/O response bytes; nil for password input |
| token | opaque 64-bit SDK timer/request handle |
| status | SDK completion status |

Treat returned SDK status as authoritative: 0 success, -1 invalid,
-3 unavailable, -4 denied, -5 stale, -6 busy, -7 limit, -8 cancelled.
The host never displays arbitrary script error text (it may contain
private information). A fault closes the add-on and reports a generic
startup or callback error to the manager. It does not reboot the watch.

### Public `watch` functions

| Function | Return / purpose |
|---|---|
| set_text(id,text), set_value(id,integer) | status; SDK validates IDs, lengths and control types |
| show(screen_id), back(), exit() | status; managed navigation and teardown |
| battery(), cpu_mhz() | status, cached percent or MHz; power.read |
| utc() | status, cached UTC epoch seconds; time.read |
| gps() | status, latitude/longitude in E7; gps.read |
| acceleration() | status, x/y/z milligravity; sensors.read |
| diagnostics() | status, internal free bytes, PSRAM free bytes, max UI gap ms; diagnostics.read |
| timer(delay_ms[,interval_ms]) | status, opaque timer token; foreground by default (SDK 1.1 adds optional background flag) |
| cancel_timer(token) | status |
| subscribe("battery"/"time"/"gps", enabled) | status; corresponding read permission |
| storage_read(path) | status, request token; asynchronous read up to 1024 bytes |
| storage_write(path,bytes) | status, request token; asynchronous transactional replace |
| storage_remove(path) | status, request token; asynchronous remove |
| https(method,url[,body[,background[,headers]]]) | status, request token; HTTPS permission **and host authority policy** |
| cancel_request(token) | status; cooperative cancellation |

Cached readings have a 5-second freshness limit. Missing permission or
stale data is reported, never fabricated. Private storage is scoped by
package and tool; the path is an SDK key, not an arbitrary filesystem
path. HTTPS remains **default denied** even with the manifest grant:
SDK 1.4 requires exact signed manifest HTTPS origins approved in Add-on Manager.
Bounded custom headers and Vault references are supported; see [HTTPS headers](sdk-https-headers.md).
No raw sockets, native FFI or radio control.

Allowed language primitives include basic Lua functions and math; no
`io`, `os`, `debug`, `package`, `coroutine`, arbitrary dynamic code,
module imports, bytecode, metatable manipulation, GC controls, script
`pcall`/`xpcall`, or full string/table libraries. This prevents a script
from catching and looping past the host budget exception. Prefer
short callbacks and timers rather than loops or sleeps.

## Build a signed sample

```sh
python -m pip install jsonschema
python tools/addons/package_release.py pack addons/examples/hello-lua --key /path/to/publisher-private.pem --out release
```

The artifact is `net.example.hello-lua-1.2.0.twp`. Install through the
catalog, direct HTTPS or SD card using the previously enrolled matching
publisher key. Enable it, optionally grant power and private storage
permissions, open from the manager or Tools, and test Count, Battery,
Save/Load, Reset and Exit. Package release versions remain immutable.

## Validation

- Portable test uses actual Lua 5.4.9 and SDK Transport, covering fresh
  VM, startup and input callbacks, timer, async storage, missing
  permissions, disabled libraries, password withholding, invisible input,
  syntax failure, runaway loop, deep calls, OOM, bytecode rejection, cleanup
  and repeated open/close.
- Opt-in simulator test extends the signed package + LVGL integration
  with Lua installation, runtime-change approval, button callback, hide/
  wake, reopening, root Back and runaway cleanup.
- Add-on Contracts CI builds the real opt-in firmware and simulator, and
  runs portable contracts. The usual simulator and standard firmware
  workflows continue running independently.
- Hardware measurements and native ELF feasibility remain exit gates.

For SDK 1.1 managed background timers, requests and detach, see [Phase 7](addon-phase7.md).
