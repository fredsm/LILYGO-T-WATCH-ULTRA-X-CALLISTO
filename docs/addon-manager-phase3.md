# Phase 3 — Add-on Manager

The manager is **opt-in** with `twatch_ultra_addon_sdk` / simulator
`-DTWATCH_ADDON_SDK=ON`. Standard firmware and the default simulator do
not change. In Phase 3 the manager does not start a Lua VM, JSON renderer or ELF loader.
Phase 4 adds a declarative renderer; see [Phase 4](addon-json-ui-phase4.md). ELF packages remain incompatible until
a real target ABI is published after physical feasibility testing.

## Stages

| Stage | Implementation |
|---|---|
| 3A | Bounded catalog and manifest parsing, P-256 signature verification, immutable content-addressed packages |
| 3B | Installed catalog, two checksummed journal slots, interrupted write recovery and quarantine, package updates/rollback/removal |
| 3C | Independent pack and catalog signing tools, bounded HTTPS download worker with explicit refresh |
| 3D | Add-on Manager in Settings and Tools, explicit publisher trust enrollment, source URL, install/update/rollback/remove, per-tool enable and permission review |
| 3E | Dynamic enabled-tool inventory and layout ordering/hiding/dormant shortcuts |
| 3F | Host real-crypto tests, FFat/mock integration tests, opt-in device and simulator CI builds |

## Signed wire format v1

Instead of ZIP, v1 uses an uncompressed, bounded, immutable container.
This avoids decompressors, extraction directories, zip bombs and partially
extracted versions. Files are accessed as verified byte views.
Both `.twp` and `.twc` are:

- magic: four ASCII bytes (`TWP1` package or `TWC1` catalog)
- payload length: little-endian unsigned 32-bit
- payload bytes
- signature length: little-endian unsigned 16-bit
- DER ECDSA P-256 signature over SHA-256 of magic + length + payload

Package payload: little-endian 16-bit file count followed by records:
16-bit path length, 32-bit file size, lowercase ASCII slash-delimited
canonical path, file bytes. A nonempty valid `manifest.json` and every
referenced entry/UI/icon file are required. No duplicate paths, file/directory
collisions, traversal, symlinks or reserved FAT names.
Catalog payload: strict UTF-8 JSON object as documented in
[repository distribution](addon-repository.md). No duplicate/unknown
keys, unsupported versions, duplicate packages or invalid URL/ABI.
An artifact SHA-256 is over the **entire signed package**, not its payload.
Release versions must be immutable; randomized ECDSA signatures mean
unchanged artifacts must be reused byte-for-byte, not re-signed every release.

| Limit | Value |
|---|---:|
| Complete signed catalog | 32 KiB |
| Complete signed package | 512 KiB |
| Manifest | 16 KiB |
| Remote catalog packages | 32 |
| Installed packages | 30 (raised in Phase 4) |
| Tools per package / enabled globally | 16 / 48 (raised in Phase 4) |
| Package files | 64 |
| Names | 48 UTF-8 bytes |
| Path / component | 192 / 64 ASCII bytes |
| Manager storage budget / reserved flash headroom | 3 MiB / 256 KiB |
| Redirect hops / total download deadline | 3 / 30 seconds |

This is a conservative first set of limits, subject to real-device resource
measurements. Both catalog and selected archive are independently signed by
the same explicitly trusted key. SDK minor compatibility and exact native
ABI are checked before installation. Signature authentication is not a
sandbox or proof that a native binary is safe.

## Publisher enrollment and operation

Generate a signing key on a trusted development machine (not the watch):

```sh
openssl genpkey -algorithm EC -pkeyopt ec_paramgen_curve:P-256 -out publisher-private.pem
openssl pkey -in publisher-private.pem -pubout -out addons-publisher.pem
openssl pkey -pubin -in addons-publisher.pem -outform DER | openssl dgst -sha256
```

Keep the private key offline and outside the repository. Only the public PEM
is copied temporarily to SD at `/Settings/addons-publisher.pem`. Open
Settings → Add-on Manager → Open (or Tools → Add-on Manager), Inspect public key, compare
the presented SHA-256 fingerprint with the independently obtained value,
then explicitly trust the fingerprint. NVS stores the verified public key and
source URL. Trust replacement/rotation is not implemented; an enrolled key
cannot be silently replaced by changing the SD file or catalog URL.
The SD is not used for installed packages or discovery cache; it is only
import media for explicitly selected signed packages and publisher enrollment.

Package a clean staged runtime payload directory (not a source/build tree):

```sh
python -m pip install jsonschema
python tools/addons/package_release.py pack staged/calculator --key publisher-private.pem --out release
python tools/addons/package_release.py catalog release/net.example.calculator-1.0.0.twp --repository-id net.example.watch-addons --release 1.0.0 --sequence 1 --base-url https://example.org/addons-v1.0.0 --key publisher-private.pem --out release/repository.twc
```

Upload immutable package assets first, then publish the signed catalog.
Set the catalog source URL in the manager and Refresh repository with Wi-Fi
connected. The proposed GitHub default isn't published as part of Phase 3.
TLS verification is mandatory; redirects are limited to the same HTTPS
authority or GitHub's recognized asset hosts. Simulator downloads require
explicit fixtures and never use live network. Refresh alone never installs
or runs a package.

## Direct package deployment (no catalog required)

All three acquisition paths use the same signed-package validation and
transactional installer. Direct sources authenticate the entire package
with the enrolled P-256 public key, even without a signed repository catalog.
The installed journal supports sequence zero with an empty repository ID
and catalog digest, and later repository discovery works without reinstalling.

- **Repository:** configure a catalog URL, refresh, then select a package.
- **Direct HTTPS:** select **Install from HTTPS URL** and enter the URL of
  a signed `.twp` download. The same TLS/redirect, size and timeout limits
  apply. It does not change the configured catalog source URL.
- **SD:** copy signed `.twp` files into the SD card's `/Addons` directory,
  then choose **Import from SD card**. Select a file or explicitly confirm
  **Import all shown**. The scan is nonrecursive, limited to 128 directory
  entries and 32 package filenames (lowercase ASCII letters, numbers, dots,
  hyphens, underscores; length up to 128 bytes). The importer is read-only
  on SD. It installs each selected file independently into FFat; a batch
  can partly succeed, and the UI reports changed, unchanged and failed
  files. A failed package does not remove earlier successful imports.
  Shutdown requests cancel reads/downloads or the remaining batch between
  transactions; an already-started durable transaction completes first.

Same version and exact hash is a no-op across all deployment methods.
Same version with a different hash (including a freshly re-signed archive)
is rejected if it conflicts with the active/retained or cached signed
repository version. Older versions cannot replace active newer versions;
explicit rollback is separate. New tools remain disabled pending approval
and existing grants follow the same update rules.

To build a manually written Lua + JSON add-on, copy the
[hello-lua example](../addons/examples/hello-lua) and edit the
manifest, scripts and UI. The packaging command is:

```sh
python tools/addons/package_release.py pack addons/examples/hello-lua --key /path/to/publisher-private.pem --out release
```

The signer must match the one enrolled publisher on the watch. For personal
development, enroll your own public key on an unenrolled watch; arbitrary
unsigned packages and packages signed by other keys are not accepted.
The Lua sample now executes in the opt-in Phase 5 build; see [Lua runtime](addon-lua-phase5.md). See also the [JSON-only example](addon-json-ui-phase4.md).

## Storage and power integration

Internal FFat, no automatic formatting:
`/Addons/p-<SHA256>.twp`, `/Addons/c-<payload-SHA256>.twc`,
`/Addons/index0.bin`, `/Addons/index1.bin`.
The manager holds the existing nonblocking flash lease during each worker
operation, including download/commit. Package/private storage namespaces are
separate. A complete signed object is written/read back before publication
of a new installed-index generation. The old journal slot is not modified
during publication. Recovery validates slots, picks the latest valid
generation and re-authenticates its active packages. Missing/corrupt active
content is quarantined instead of reviving deleted state. Garbage collection
only removes manager-generated objects unreferenced by either valid slot.
Rollback selects the retained previous authenticated package version;
removal preserves private data under `/AddonData`. New tools start disabled.
Existing choices are retained only for stable identity/runtime/ABI; new
permission requests disable the affected tool pending review. An explicit
grant is required, and disabling revokes grants in the current UI.

A UI-owned mailbox publishes worker results with acquire/release ordering.
The real worker performs TLS, FFat and signature verification outside the UI
task; the simulator pumps deterministic jobs. Light/deep sleep use the SDK
power gates while a worker is active; radio suspension cancels transfers
before publication. No polling/download at boot. Tools entry may restore
local inventory; manager entry reloads local state.

## Layout

In the opt-in build, use canonical references such as
`addon:net.example.calculator/main`:

```ini
tools.order=Time,addon:net.example.calculator/main,Mouse
tools.hide=addon:net.example.calculator/advanced
home.power=addon:net.example.calculator/main
```

Known built-in screens continue to use the default layout. Up to 16 distinct
add-on references (1536 total string bytes) can be stored in a layout.
Enabled verified tools can appear at configured positions; unlisted enabled
tools append in stable ID order. Missing/disabled references are dormant,
not a parse error. Home routes fall back to the existing built-in assignment
until a runtime is available. Tools show a runtime-pending indicator.
The built-in Add-on Manager tile is pinned beside Layout Manager, outside configurable tool order.
The manager uses full-screen vertical scrolling and the physical Back button.
The standard non-opt-in build has its original parser and rejects add-on
references; use an add-on-enabled build for these layouts.

## Verification / remaining gates

Host tests generate real ephemeral ECDSA P-256 keys and exercise parser,
signatures, catalog replay, update, permissions, package hash/path checks,
interrupted commits, rollback, removal and limits. Simulator integration tests
exercise the actual FFat mocks, key enrollment, fixture downloads, registry
and dormant layout parsing. Full target/desktop CI and physical resource,
FAT power-loss, TLS redirect, display/keyboard and shutdown tests are
required before considering the add-on manager production-ready.
Independent release CI, trust rotation, batch update UX, JSON UI, Lua and
ELF execution remain later work. Do not flash as production until the
opt-in device build and on-watch tests pass.
