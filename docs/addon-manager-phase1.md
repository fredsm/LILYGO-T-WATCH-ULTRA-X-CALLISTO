# Add-on Manager — Phase 1 design baseline

Status: architecture baseline and host-side feasibility checks implemented.
Manifest tests and isolated Lua/native host probes pass; ESP32-S3 device
probe prepared but not target-compiled or flashed. Runtime implementation,
package verification and native hardware feasibility are not complete. This document is the design baseline for Phase 2, not a promise
that the current firmware already supports these capabilities.

## 1A. Extension types

Each package contains one or more independently enableable tools. Each tool
selects **exactly one** runtime:

- `json`: declarative UI plus allowlisted SDK actions; no script engine.
- `lua`: Lua source plus JSON UI. Separate VM state per active tool, no
  shared Lua globals across tools. No arbitrary native libraries or bytecode.
- `elf`: native target-specific binary. Optional JSON UI or managed SDK
  UI construction; no direct LVGL pointers. Trusted/signed packages only.

A single package can contain any combination of the tool types. There is
one foreground tool at a time initially; no cross-runtime calls or arbitrary
dependency loading in v1. Package version, tool ID and permissions are
separate concepts.

## 1B. Package contract

The machine-readable draft is
[manifest.v1.schema.json](../config/addons/manifest.v1.schema.json).
The manifest is UTF-8 JSON, maximum 16 KiB, no duplicate keys, unknown fields
or implicit runtime selection. Package IDs are lowercase reverse-DNS names;
tool IDs are lowercase within that package. Versions are three numeric
components. Tool IDs are unique within a package and may not be recycled
for a different tool. SDK major must match, minor is the minimum required
minor version; actual compatibility negotiation belongs to Phase 2.
Native tools additionally require an exact generated ABI tag, not just an
SDK version, and the esp32s3 target. The example ABI tag is illustrative.

All file references are canonical lowercase relative paths, with no empty,
dot, dot-dot, absolute, backslash, drive, or trailing-dot components. The
installer must reject reserved FAT names, aliases, duplicate/case-colliding
archive entries, links and file/directory conflicts before extraction.
Compressed archive format, file integrity index, signature envelope and
atomic install journal are Phase 3 implementation contracts; the manifest
does not assert its own trust. Verify the signature over an exact canonical
package inventory and content hashes, including the manifest. Unknown
publishers cannot grant themselves native trust.

Proposed internal layout (paths owned by the future manager):

```
/Addons/
  catalog.json             # installed/enabled state, not supplied by packages
  packages/<package-id>/<version>/manifest.json
  packages/<package-id>/<version>/ui/...
  packages/<package-id>/<version>/scripts/...
  packages/<package-id>/<version>/bin/...
  data/<package-id>/<tool-id>/...
  staging/                 # not executable
```

No code is executed during discovery, validation, extraction or installation.
An example multi-runtime manifest is in
[fixtures](../simulator/tests/fixtures/addons/mixed-manifest.json). It is a
contract fixture, **not** an installable or executable package.

### Co-located source, independent releases

The existing firmware Git repository houses official C/C++ source, Lua
scripts, JSON UI and assets under addons/ and the public SDK under sdk/.
Add-ons have separate build targets and never link into firmware merely by
being in the same repository. A dedicated add-on release publishes a signed
discovery catalog and individual immutable package archives with independent
versions, separate from firmware releases.
The watch refreshes the catalog from a configured HTTPS URL, offers new
packages for installation and upgrades of already installed compatible
packages, and retains local enabled state and data on update. See
[release distribution and upgrade contract](addon-repository.md).

## 1C. Lifecycle

Keep installation state independent of execution state.

- Package: absent -> staged -> validated -> installed -> removing/absent.
  Failure leaves the previous committed version intact; a staging entry is
  never visible to navigation. Install/update/remove run off the UI task.
- Tool: disabled -> enabled (eligible, not running) -> loading -> running.
  Running may transition to suspended -> running or stopping -> unloaded.
  Load failure and runtime fault -> quarantined/disabled; the manager
  reports the reason. No automatic retry loop.
- Each activation receives an owner ID and monotonically changing generation
  token. Jobs, events, UI commands and handles carry that identity; stale
  completions are dropped. No raw borrowed buffer or callback survives an
  owner's lifetime.
- Stop invalidates new work, cancels/retires existing work, disposes UI on
  the UI owner, releases subscriptions and handles, then destroys the Lua
  state or unloads ELF. Never free executable code with a live stack,
  function pointer or destructor outstanding. If cooperative native stop
  fails, quarantine and request controlled reset instead of unsafe unload.
- Enabled does not mean launched at boot. No autostart or persistent
  background execution by default.

## 1D. Tool registry and layout

Stable public ID: `addon:<package-id>/<tool-id>`. Labels and icons can
change without changing this ID. Each tool appears independently in the
Tools screen if enabled and compatible. Native built-in screen IDs and
legacy tool labels keep existing semantics. Proposed future layout extension:
accept the stable public ID in Tools order/hide and Home targets.
Unlisted enabled tools are appended in deterministic ID order, after
configured tools. Unknown or disabled add-on references are dormant (never
execute/fetch); preserve them for future reinstall and use the embedded
built-in destination for unresolved Home mappings. Do not lock users out of
Settings, lock screen, wake handling, shutdown, or recovery. Catalog
registration and navigation publication occur atomically on the UI task.

The existing layout parser uses a fixed enum and static tool list. Phase 3
must explicitly extend it to a bounded registry rather than casting extension
IDs to built-in enum values. No changes to layout files in Phase 1.

## 1E. Trust and capabilities

Permissions are per tool, requested in the manifest and granted by the host
at install/enable time. Declaring a permission is not approval. No granted
permission means no SDK service. Reconfirm new permissions on update.
Default deny; host-owned input, PIN, power, and recovery paths are never
exposed as arbitrary controls. JSON/Lua actions expose only documented
functions. Lua load is text-only, selected safe libraries, no debug, OS, I/O,
arbitrary module loading or native FFI. Instruction hooks and allocator
quotas require careful integration with protected calls and coroutine
creation. SDK calls must be bounded/asynchronous; hooks cannot interrupt
blocking native code.

Native ELF shares the firmware address space. An SDK import allowlist and
managed allocators reduce accidental misuse but cannot isolate malicious
machine code. Only trusted signed native packages, with an explicit host
trust policy. Do not expose arbitrary firmware symbols, FreeRTOS or hardware
register access in the public SDK. A signature authenticates the trusted
publisher/content; it does not establish that the code is safe.

## 1F. Resource planning

Physical target: dual core ESP32-S3, 512 KiB chip SRAM (not all usable as
heap), 8 MiB PSRAM, 16 MiB flash. Current partition table: 6 MiB application,
9.375 MiB FFat. Preserve existing storage and partitions in Phase 1.

| Budget | Initial target; not measured or guaranteed |
|---|---|
| Lua runtime growth including bindings/management | <=450 KiB firmware |
| ELF loader/bindings/management growth | <=280 KiB firmware |
| Lua heap default / maximum request | 128 / 512 KiB PSRAM |
| Native managed heap default / maximum request | 128 / 512 KiB PSRAM |
| Native executable + static data maximum request | 256 KiB |
| Shared extension worker stack | 12 KiB internal RAM, tune high-water mark |
| Concurrent foreground tools | 1 |
| Background execution | off by default |
| Manifest / tool count | 16 KiB / 16 per package |
| JSON runtime heap request default | 128 KiB for owned model data |

Executable code placement in PSRAM is conditional on real platform support.
Staging memory, UI objects, assets, queues, network buffers, SDK allocations,
and fragmentation are separate costs. Admission must check free internal heap,
largest contiguous heap block, PSRAM, per-owner and global resource ceilings,
plus a measured reserve for radio/display/sleep. Never assume installed
capacity equals free capacity. No fixed memory reservation for every
installed package; execution memory is allocated on demand.

Prefer one managed worker, bounded queues and timers, coalesced telemetry,
no polling engine. Script budget enforcement with instruction hooks,
elapsed-time checks, and managed allocator; native callback deadlines are
cooperative/diagnostic, not enforceable isolation. No CPU-frequency override:
existing 80/160/240 MHz governor and invalid-sample behavior stay unchanged.
Do not schedule background work merely to maintain runtime state.

## 1G. Compatibility

Common SDK ABI: versioned C function table with sizes and fixed-width POD
types, opaque generation-checked handles, explicit ownership and status codes.
C++ wrapper is source-level convenience; no STL, exceptions, compiler-specific
object layouts or LVGL pointers crossing the ABI. Native exceptions/RTTI off
initially, validate constructors/destructors and required relocation types.
Reject wrong target, ABI tag, SDK major/minor, unsupported relocation/imports
or incompatible binary format before entry. Do not assume general ESP32
binaries built for arbitrary toolchains are usable.

Phase 1 feasibility gate: evaluate pinned Lua 5.4 and official Espressif
elf_loader on the current PlatformIO espressif32@6.10.0 / Arduino / IDF 4.4.x
toolchain. The current Espressif 2.1.0 component declares IDF >=4.4.3 and
ESP32-S3 PSRAM execution support, but Arduino integration, cache configuration
and actual ABI must be verified. The published loader changelog records an
S3 multicore PSRAM relocation deadlock fix. Test compatible patched versions;
do not migrate the whole firmware framework without a separate decision.

References: [Lua 5.4 manual](https://www.lua.org/manual/5.4/),
[Espressif ELF loader 2.1.0](https://components.espressif.com/components/espressif/elf_loader/versions/2.1.0/readme),
[dependencies](https://components.espressif.com/components/espressif/elf_loader/versions/2.1.0/dependencies),
[changelog](https://components.espressif.com/components/espressif/elf_loader/changelog).

## 1H. Failure recovery

Protected Lua calls report errors to the manager; failed tool state is
destroyed after owned resources are retired. For native, validate before
mapping, log owner/version and load address before entry, and use existing
crash records/reset reason to attribute a crash when possible. Keep a
small durable activation/failure journal, without writing flash on each
callback. Interrupted activation is not sufficient evidence of malicious
behavior (power loss also possible). Prevent automatic relaunch following a
suspected native crash. Safe boot bypasses all add-ons and keeps Settings /
Add-on Manager available. The watchdog is a last-resort recovery mechanism,
not containment. No package may block the physical power-off path.

## 1I. Storage and power

Internal FFat is authoritative; SD is explicit transfer workspace, or
optional approved large-asset storage, never an executable boot source.
No automatic format. Use staging, verify full payload, commit catalog
atomically, retain last working version until commit/recovery succeeds.
Crash recovery must not delete user data or the layout configuration.
Reserve free space for both staged and existing versions and journal.
Package files are read-only at runtime; user data is separately namespaced,
quota controlled. Do not allow writes to arbitrary filesystem paths.
Online retrieval uses explicit user action, verified HTTPS and content
integrity; no arbitrary remote source execution.

Integrate with existing PowerManager and lifecycle coordinator:
screen lock protects touch/button routing, screen-off suspends nonessential UI
events, light sleep waits for managed jobs to quiesce, deep sleep retires
runtime state. No add-on may create unmanaged wake sources or bypass the PIN
or 5-second power button rules. Persistent state is explicit SDK storage,
not a VM snapshot.

## 1J. Simulator and measurement gate

Host manifest and lifecycle contract tests run without a watch. Simulator
uses the same UI/event/SDK contracts; Lua uses the same selected library and
limits where practical. For ELF, a host-native adapter/test module is not
evidence of Xtensa binary compatibility. Only the real device validates
executable PSRAM, loader relocations, dual-core scheduling and power.
Do not execute downloaded ESP32 binaries on the desktop.

Before Phase 2 ABI finalization, create isolated feasibility probes:
- Compare baseline and Lua/ELF link map and firmware partition headroom.
- Record internal heap, minimum heap, largest free block, PSRAM, worker
  stack high-water, loaded/peak/unloaded memory and allocation failures.
- Measure callbacks and GC/load latency at 80, 160, 240 MHz without changing
  normal governor policy. Record UI gaps and diagnostics under concurrent
  Wi-Fi/BLE/display traffic and flash operations.
- Test malformed binary, unsupported imports/relocations, repeated
  load/unload (1,000 iterations), lock, light/deep sleep, power-off, update
  rollback, and 24–48 h soak. Fail closed if native execution cannot retire
  safely or is unstable.
- Measure idle CPU and battery versus baseline, including no installed tool
  vs installed-but-inactive. Publish actual measurements and revise budgets.

Initial manifest contract check (development-only, no firmware dependencies):
```sh
python -m pip install jsonschema
python scripts/check_addon_manifest.py simulator/tests/fixtures/addons/mixed-manifest.json
python -m unittest discover -s simulator/tests -p 'addon_manifest_test.py'
```

See [feasibility probes](../tools/addons/feasibility/README.md) for runnable
host tests, recorded results and the isolated target-build protocol.
Phase 1 architecture and host work are complete for the current checkpoint.
The hardware feasibility gate remains open; no target toolchain or watch is
available in this workspace. The portable [Phase 2A SDK candidate](addon-sdk-phase2.md)
can proceed without freezing the Xtensa ABI. Phase 3 packaging and Phase 6
production ELF integration remain gated by their own tests.
