# Shared Watch SDK — Phase 2A initial portable contract

Status: candidate header and isolated host-side lifecycle/identity prototype.
No SDK service is wired into the watch, no ELF entrypoint is published,
and the Xtensa binary ABI is **not frozen** until Phase 1 target validation.

## Stages

| Stage | Service | Status |
|---|---|---|
| 2A | Version, identity, owner lifetime, stable status types | Portable prototype + host tests |
| 2B | UI | Pending |
| 2C | Navigation | Pending |
| 2D | Input | Pending |
| 2E | Events | Pending |
| 2F | Tasks/timers | Pending |
| 2G | Storage | Pending |
| 2H | Networking | Pending |
| 2I | Hardware | Pending |
| 2J | Power | Pending |
| 2K | Diagnostics | Pending |
| 2L | Permissions and validation | Pending (2A includes permission-mask groundwork) |

## 2A design

Public contract: [sdk.h](../sdk/include/twatch/sdk.h).
C-facing fixed-width integers/status codes, C99-compatible header,
major/minor/byte-size prefix for future append-only function tables.
A major mismatch, insufficient minor version or too-short table fails
negotiation before use. The header checker receives an already-readable,
trusted memory extent; it is not a pointer validator. Native machine ABI
match is a separate requirement.

Opaque values: owner (slot, generation) and future resource handle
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
this prototype does not cancel native tasks or manage resource handles.
Slot generations cannot wrap; exhausted slots are retired for that boot.
Tokens are never persisted across reboot. Resource-handle allocation and
validation will be implemented as the services are added.

The actual SDK implementation will adapt existing firmware managers, not
duplicate drivers or replace the power/event/UI architecture. Build a
versioned service table and C++/Lua wrappers after compatibility checks.
No native ABI compatibility claim based on desktop struct layout or Linux
shared object tests. Exact ABI tag, function table layout, calling
convention and toolchain are contingent on the target proof.

## Build/test

```sh
cmake -S sdk -B build/sdk -DCMAKE_BUILD_TYPE=Release
cmake --build build/sdk --parallel 2
ctest --test-dir build/sdk --output-on-failure
```

The independent Add-on contracts workflow checks manifest validation,
C/C++ SDK contracts, host-native fixture and Lua resource probe. The sdk/
project is not linked into the existing firmware/simulator builds yet.
The local workspace lacks CMake and target compiler; equivalent direct
GCC/G++ test builds passed with warnings treated as errors. CI execution
is separate from these local results.
