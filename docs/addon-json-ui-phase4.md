# Phase 4 — Declarative JSON UI engine

Phase 4 adds the first runnable add-on type to the opt-in
`twatch_ultra_addon_sdk` firmware and `-DTWATCH_ADDON_SDK=ON` simulator.
The standard build remains unchanged. Phase 5 now extends this renderer with
[Lua execution](addon-lua-phase5.md); native ELF remains disabled.

## Implementation stages

| Stage | Implementation |
|---|---|
| 4A | Versioned strict JSON UI schema, bounded parser, semantic references |
| 4B | SDK-created screens, flow containers and widgets via the existing LVGL renderer |
| 4C | Bounded native action dispatch, SDK event validation and shared keyboard |
| 4D | Authenticated selected-entry load on manager worker, owner/handle lifetime, navigation and power gates |
| 4E | JSON-only demo, preflight tooling, parser/engine tests and opt-in simulator integration |

A verified enabled tool with runtime `json` claims a Tools tile, Manager Open
button or configured Home shortcut. If the installed inventory has not yet
been loaded, a first Home shortcut access restores it asynchronously and
uses the built-in fallback; subsequent accesses can open the add-on.
A missing/disabled tool or incompatible package never claims a route.
Lua uses this same route in Phase 5; ELF remains disabled. No runtime starts simply because a package is installed.

## Document format v1

```json
{
  "ui_version": 1,
  "start": "main",
  "screens": [
    {
      "id": "main",
      "title": "Example",
      "widgets": [
        {"id": "status", "type": "label", "text": "Ready"},
        {"id": "tap", "type": "button", "text": "Tap me",
         "on_click": {"action": "set_text", "target": "status", "text": "Hello"}}
      ]
    }
  ]
}
```

Each screen and widget has a unique document-wide ID (lowercase ASCII,
starts with a letter, then letters/numbers/hyphen/underscore; 32 bytes).
Widgets are listed in vertical flow order. Optional `parent` names an
earlier container in the same screen (default is the screen). No raw
coordinates, colors/style overrides, LVGL pointers, or arbitrary callbacks.
One single action per relevant event; no chains, loops, expressions,
scripts, URL fetches, hardware writes or background execution.

| Widget | Parameters and events |
|---|---|
| container | optional parent; no text/events |
| label | text (may contain newline) |
| button | text, on_click |
| toggle | text caption, value 0/1, on_change |
| slider | text caption, required integer min/max/value, on_change |
| text | initial text, input_limit, on_change/on_submit |
| number | optional numeric initial text, input_limit, on_change/on_submit |
| password | never initial text, input_limit, on_submit (cannot copy password) |

Input fields use the existing centrally positioned watch keyboard. Hardware
Back dismisses an open keyboard first, then navigates the SDK page stack,
then returns to the built-in clock. Password fields are cleared on
submission, keyboard cancel/back, lock and screen off.

| Action | Arguments | Effect |
|---|---|---|
| set_text | target label, text | replace label text |
| set_value | target toggle/slider, integer value | change control within bounds |
| copy_text | target label | copy submitted/change normal text or number input |
| show_value | target label | show originating toggle/slider value |
| navigate | target screen | push screen onto the SDK navigation stack |
| back | none | pop stack, or close root |
| exit | none | stop the foreground tool |
| read_battery | target label | cached battery percent, power.read |
| read_cpu | target label | cached CPU MHz, power.read |
| read_utc | target label | cached UTC HH:MM:SS, time.read |

Read actions use SDK-owned cached samples with a 5-second freshness bound;
unavailable/stale or denied readings are shown as such. They never turn on
a radio, alter hardware, issue I/O, or change CPU frequency. An explicit
permission grant is required.

## Limits and security

- UI document: 16 KiB; total screen + widget nodes: 48.
- Screens: 8; parent depth: 4; ID: 32 ASCII bytes; text: 160 UTF-8 bytes.
- Input length: 1–160 bytes (default 64); slider integers bounded to
  +/-1,000,000 with range at most 1,000,000.
- Reject unknown/duplicate fields, malformed UTF-8 or escapes, bad
  signed-integer forms, missing references, duplicate IDs, invalid
  parent/event/action/target combinations, and out-of-range values.
- Every signed package is reauthenticated and looked up by committed
  package/tool identity. The selected file is parsed on the storage
  worker; only a bounded copied document crosses to the UI owner.
- Session/transport allocation is on demand; watch heap guards are
  conservative and need physical validation. JSON-only launches do not allocate a Lua VM or native loader.
- The host dispatcher runs on the UI owner for this bounded pure state
  machine: max two creation commands and one event per turn, no blocking
  work. LVGL uses SDK command/ACK mailboxes and owner/scene/visibility
  epochs. All widgets are built before the first screen is shown.
- Screen-off hides keyboard, clears sensitive input and pauses scriptless
  UI events; wake retains the scene. Lock, external navigation, renderer
  failure or deep sleep stop/clear/retire the owner. Package management is
  blocked until the runtime has retired. Light sleep conservatively waits
  while a foreground add-on is alive. No worker is spawned by JSON actions.
- Hardware/target measurements, full build regression and real watch
  keyboard/latency/heap/lock/shutdown tests are the remaining exit gates.

Phase 3 packages with provisional JSON documents can still be installed
and recovered, but malformed/unversioned UI will fail cleanly on activation.
New packages are preflight-validated by the packer; the device parser is
independently authoritative. Lua can reuse this UI document in Phase 5,
when bindings and lifecycle/event callback contracts will be defined.

## Developer workflow

```sh
python -m pip install jsonschema
python scripts/check_addon_ui.py addons/examples/hello-json/ui/main.json
python tools/addons/package_release.py pack addons/examples/hello-json --key /path/to/publisher-private.pem --out release
```

The signed output is `net.example.hello-json-1.0.0.twp`. With the matching
public key enrolled, install via repository, direct HTTPS, or SD /Addons.
Enable the tool, optionally grant power/time read permissions, then open
from Tools or its manager details. The demo exercises button, text input,
slider, toggle, multi-screen navigation and cached read actions.

See [UI schema](../config/addons/ui.v1.schema.json), [sample](../addons/examples/hello-json),
and [package manager](addon-manager-phase3.md).

## Package capacity adjustment

Installed packages increased from 8 to **30**, and enabled tools from 24 to
48, for one-tool-per-package workflows. Individual package size stays
512 KiB, global manager quota 3 MiB and reserved flash headroom 256 KiB;
30 very large packages will not fit. The 32 KiB index remains sufficient
for the worst-case 30 packages × 16 choices (compile-time bound), and tests
install and restore all 30 independent packages. Layout still supports 16
explicit add-on references (other enabled tools append automatically).
