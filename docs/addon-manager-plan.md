# Add-on platform — frozen architecture and rollout

Target: T-Watch Ultra, dev branch. Design baseline v1, not a shipped SDK.
We are adding one extension platform and two execution engines, not a second
firmware or a general-purpose OS. MicroPython is outside this plan.

## Architecture

```
Settings / Add-on Manager / Tools / configurable navigation
                        |
             Catalog + runtime manager
                 /              \\
       JSON UI + Lua        Native C/C++ ELF
                 \\              /
             versioned Watch SDK
                        |
  UI owner / events / power / radio / storage / sensors / diagnostics
                        |
                     ESP32-S3
```

JSON-only tools run without a VM. Lua + JSON is the preferred general-purpose
extension; native ELF is an advanced, trusted extension type, with JSON UI
or managed SDK UI commands. The Lua bindings and native ABI share the same
SDK services. The UI task alone owns LVGL. Existing power and navigation
safety paths remain authoritative. No interpreter or loader is active solely
because an extension is installed.

All official extensions will live in the existing firmware source repository
under addons/, alongside the public versioned SDK under sdk/. An independent
add-on build/release workflow publishes versioned packages and a signed
repository catalog without rebuilding or releasing firmware. The watch discovers new
packages and updates to installed packages by refreshing one configured
catalog URL. See [extension repository and release distribution](addon-repository.md).

## Seven-phase rollout

| Phase | Deliverables | Exit gate |
|---|---|---|
| 1 — Architecture | Extension types, package format, lifecycle, tool identity, security, budgets, compatibility, recovery, storage, desktop strategy, early Lua/ELF feasibility probes | Contract reviewed; manifest examples/test vectors pass; real-watch feasibility measurements recorded before making native support a production requirement |
| 2 — Shared SDK | Versioning and ABI, handles, UI, navigation, input, events, workers, storage, network, hardware, power, diagnostics, permissions and validation | Contract tests; binding-independent API; no direct LVGL ownership or blocking work on UI task; existing firmware/mocks regressions pass |
| 3 — Add-on Manager | Repository discovery and refresh, installed catalog, package installation/update/removal, validation, enable/disable each tool, storage transactions, tool registration, layout integration | Install and recover from interrupted transactions; no auto-run; disabled/missing tools cannot launch; existing layout remains valid |
| 4 — JSON UI | Bounded parser, widget renderer, safe actions, keyboard integration and native UI event dispatch | JSON-only demo works in simulator and firmware; malformed UI rejected; rounded display and navigation tests pass |
| 5 — Lua runtime | Pinned Lua 5.4, selected libraries, bindings, PSRAM allocator, instruction/time budgets, events and cleanup | Resource and fault tests; screen/sleep lifecycle; UI latency on physical watch at 80/160/240 MHz |
| 6 — Native ELF runtime | Compatible pinned loader, SDK C ABI, restricted imports, package trust, cooperative lifecycle, native build tooling | Phase 1 feasibility gate passed; binary validation, repeated load/unload, sleep, radio contention, watchdog/safe-boot recovery validated on hardware |
| 7 — Integration and hardening | Independent add-on build/release workflow in the same repo, sample multi-tool packages, simulator adapters, developer documentation, diagnostics, compatibility, performance and release testing | Desktop regression suite and hardware soak tests; flash/RAM/PSRAM/CPU and battery comparison with baseline |

Desktop contract tests and simulator support accompany every phase. Phase 7
is final integration, not the first time the simulator is tested. Each phase
is incremental; do not enable an incomplete runtime in production builds.

## Phase 1 status

See [Phase 1 architecture](addon-manager-phase1.md) for the detailed
design contracts and substage gates. The initial repository changes add the
manifest schema, illustrative fixture and host-side contract checker/tests.
They do not execute add-ons or modify firmware/simulator behavior.

Phase 1 host feasibility has passed and an isolated ESP32-S3 probe is
prepared; real-device validation is still pending. See
[feasibility probes and results](../tools/addons/feasibility/README.md).
Phase 2 portable contracts and opt-in firmware adapters are implemented;
host validation and the Phase 2 simulator/target CI builds passed. See
[SDK contract](addon-sdk-phase2.md) and [integration notes](addon-sdk-integration.md).
The native ELF feasibility gate is intentionally early, before freezing the
actual SDK binary ABI. Lua/ELF resource numbers are planning targets until
measured with the existing toolchain and physical hardware. The currently
discussed budgets are documented in the Phase 1 contract.

Phase 3 implements the opt-in signed package manager and layout registry.
See [Phase 3 implementation and validation gates](addon-manager-phase3.md).
Production enablement and physical watch tests remain pending.

Phase 4 implements the opt-in declarative JSON UI engine with bounded native
actions, permission-checked cached reads, shared keyboard and SDK-owned
foreground lifecycle. See [Phase 4](addon-json-ui-phase4.md). Full CI and
physical-watch validation remain exit gates.

Phase 5 implements the opt-in Lua 5.4.9 foreground engine, bounded callbacks,
JSON UI/SDK bindings and asynchronous private storage. HTTPS policy remains
default-deny; physical-watch resource and lifecycle measurements remain an
exit gate. See [Phase 5 runtime](addon-lua-phase5.md). Native ELF is still
Phase 6 and depends on target feasibility.

Phase 6 now has a candidate native ABI, strict Xtensa image preflight,
managed callback lifecycle, actual isolated Espressif 2.1.0 backend and
separate target feasibility workflow. Production native admission remains
disabled pending physical measurements and Arduino integration. See
[Phase 6 native engine](addon-native-phase6.md).

Phase 7 starts integration and hardening with SDK 1.1 managed background
callbacks, global/per-tool stop controls, limited concurrent services and opt-in auto-start, a mixed JSON/Lua sample package and
an independent test packaging workflow. See [Phase 7](addon-phase7.md).
Native production launch, real-device sleep/power measurements, recovery
and publisher release gates remain pending.
