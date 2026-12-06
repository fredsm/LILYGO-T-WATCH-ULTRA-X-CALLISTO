# Public T-Watch extension SDK

Reserved for versioned public headers, ABI metadata, C++ convenience wrappers
and build contracts for add-ons. The host-side service implementation stays
in ../src; extensions must not depend on firmware-private headers.

Phase 2 contains portable candidate C service-table contracts, a host-side
owner registry, UI/navigation/input/events/timers, storage/HTTPS broker,
read-only snapshots and lifecycle/permission tests. No production SDK
bindings or native entry point yet.
The target ABI will be finalized after the Phase 1 hardware feasibility
gate. See [Phase 2 SDK contract](../docs/addon-sdk-phase2.md). See
[architecture](../docs/addon-manager-phase1.md) and
[release design](../docs/addon-repository.md).

See [service contracts and integration map](../docs/addon-sdk-services.md).

Phase 5 adds the restricted Lua VM and SDK bindings. See the [Lua runtime](../docs/addon-lua-phase5.md).

Phase 6 provides the [experimental native ABI, validator and isolated loader probe](../docs/addon-native-phase6.md). Native package admission remains disabled.

### SDK 1.3 optional encryption

The shared Encryption Manager adds bounded raw-key authenticated payload
operations to the candidate C API and Lua `watch` table. Add-ons with private
storage permission can encrypt a payload before using normal storage requests.
See [Encryption Manager](../docs/encryption-manager.md) for the format, exact
APIs, limits, key ownership and desktop interoperability.

### SDK 1.4 HTTPS origins and custom headers

Add-ons can declare up to four exact HTTPS origins in a signed manifest.
The existing Add-on Manager permission review shows each origin before
granting `network.https`. New origins on update or rollback require fresh
approval. Legacy manifests with no declared origins remain network-denied.

See [HTTPS headers and Cloudflare Access](../docs/sdk-https-headers.md) for
Lua and native contract examples, Vault configuration and bounds.
