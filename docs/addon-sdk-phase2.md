# Shared Watch SDK — Phase 2 portable contracts

Status: portable service contracts and opt-in firmware adapters implemented.
Host tests passed; full LVGL and ESP32-S3 integration builds are pending CI.
No add-on engine or manager starts at boot, no ELF entrypoint is published,
and the Xtensa binary ABI is **not frozen** until Phase 1 target validation.

## Stages

| Stage | Service | Status |
|---|---|---|
| 2A | Version, identity, owner lifetime, stable status types | Portable prototype + host tests |
| 2B | UI | Bounded widget model + commands; opt-in LVGL renderer |
| 2C | Navigation | Owned history / scene epochs; host Back/Power route; Tools registration later |
| 2D | Input | Typed input / lock gate; central keyboard adapter |
| 2E | Events | FIFO/coalescing/subscriptions; SPSC mailbox bridge |
| 2F | Tasks/timers | bounded timers/deadline, request broker; worker bridge; actual scheduler later |
| 2G | Storage | path validation / request broker; bounded FFat backend |
| 2H | Networking | HTTPS admission/job/ACK; managed TLS backend; target test pending |
| 2I | Hardware | GPS/sensor snapshots; managed radio/audio adapters pending |
| 2J | Power | read-only snapshot and visibility gate; shutdown + visibility bridge |
| 2K | Diagnostics | permission/freshness-checked snapshot; cache-only bridge |
| 2L | Permissions and validation | admission, ownership, bounds, teardown tests; target integration pending |

## 2A design

Public contract: [sdk.h](../sdk/include/twatch/sdk.h).
C-facing fixed-width integers/status codes, C99-compatible header,
major/minor/byte-size prefix for future append-only function tables.
A major mismatch, insufficient minor version or too-short table fails
negotiation before use. The header checker receives an already-readable,
trusted memory extent; it is not a pointer validator. Native machine ABI
match is a separate requirement.

Opaque values: owner (slot, generation) and resource handle
(slot, generation). Never expose firmware object pointers or rely on an
untrusted client-provided permission mask. Owner identity is bound to
canonical package/tool IDs. Grant only the intersection of requested and
host-approved capabilities; unknown bits rejected. Permissions in the
public header correspond to the currently proposed manifest vocabulary.
Future host adapters must verify owner lifetime and permission before
dispatch, enforce resource ownership/scope and perform final revalidation
when accepting async work. Tokens are lifetime guards, not security
isolation of arbitrary native code.

The portable [owner registry](../sdk/host/owner_registry.h) is a fixed
8-slot candidate prototype, separate from the production firmware.
One active foreground app remains the initial runtime policy; the registry
capacity is not a promise of eight concurrent execution engines.
Registry mutation/lookup is serialized by a single owning task in the
future runtime. Tests exercise immediate stop rejection, no duplicate
activation, stale generation rejection, grants not requested, denial,
capacity and repeated reuse. Retire after external work is quiescent;
the owner registry alone does not cancel native tasks or release resources;
the portable Runtime coordinates resource cleanup with UI/worker ACKs.
Slot generations cannot wrap; exhausted slots are retired for that boot.
Tokens are never persisted across reboot. The shared typed resource registry
now guards widget, timer and request handles.

The actual SDK implementation will adapt existing firmware managers, not
duplicate drivers or replace the power/event/UI architecture. The candidate versioned service table is host-tested;
finalize the native ABI and C++/Lua bindings after compatibility checks.
No native ABI compatibility claim based on desktop struct layout or Linux
shared object tests. Exact ABI tag, function table layout, calling
convention and toolchain are contingent on the target proof.

## 2B–2L service design and integration map

See [portable service contracts and firmware adapter plan](addon-sdk-services.md).
The candidate function table in [api.h](../sdk/include/twatch/api.h) is
exercised through the portable ApiDispatch adapter. Neither production UI
nor target workers invoke it yet. No major/ABI release is claimed.

## Build/test

```sh
cmake -S sdk -B build/sdk -DCMAKE_BUILD_TYPE=Release
cmake --build build/sdk --parallel 2
ctest --test-dir build/sdk --output-on-failure
```

The independent `build - sdk - addons` workflow checks manifests, C/C++ SDK
contracts, host-native fixture and Lua resource probe. It also builds the
opt-in simulator and firmware adapters. The default simulator and firmware
remain free of the SDK runtime. See [integration notes](addon-sdk-integration.md)
for the 2M–2Q implementation, validation gates and remaining runtime work.
