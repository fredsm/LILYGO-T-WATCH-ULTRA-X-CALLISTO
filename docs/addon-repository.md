# Extension source repository and release distribution

Design decision: keep the firmware, shared SDK and official add-ons in
the existing T-Watch firmware Git repository, with separate build targets
and independently versioned release artifacts. This supersedes the earlier
two-repository proposal. Co-location makes SDK development, native ABI
checks and cross-runtime regression testing simpler. Add-ons consume only
the versioned public SDK contract, not firmware-private headers; co-location
does not remove compatibility checks. No compilation or git client is
required on the watch.

## Proposed source tree

```
LILYGO-T-WATCH-ULTRA-X-CALLISTO/
  src/                        # core firmware and SDK service implementation
  sdk/                        # public versioned API, ABI and build contract
  addons/
    homeagents/
      manifest.json
      scripts/main.lua
      ui/dashboard.json
      assets/icon.png
    calculator/
      manifest.json
      ui/calculator.json
    signal-analyzer/
      manifest.json
      src/analyzer.cpp
      ui/analyzer.json
      CMakeLists.txt
  tools/addons/               # validate, build, package, catalog, sign
  .github/workflows/
    build.yml                 # existing firmware release
    addons-release.yml        # proposed independent add-on release
```

Each package can have mixed-runtime tools. Firmware PlatformIO sources stay
under src/; add-on C++ source lives under addons/ and builds separately.
No extension is linked into the firmware merely because it is in the same
Git repository. The SDK contract must be exported/versioned and the native
build must target an ABI actually published by firmware, not just whichever
SDK headers happen to be at HEAD. Keep the source/build tree separate from
the distributable payload. The CI pipeline validates every manifest,
checks JSON UI and Lua source syntax, builds native extensions for the
supported target and exact SDK ABI, stages only declared runtime files and
assets, creates independent versioned package archives, generates content
hashes/signatures and publishes a release catalog. No C++ sources, SDK
headers, debug symbols or compiler toolchain need to be sent to the watch.
Lua stays as UTF-8 source; JSON-only tools are packaged without an interpreter.
Keep native debug artifacts separately for crash decoding.

## Versioning

| Field | Meaning |
|---|---|
| Add-on release/tag | A published catalog snapshot, e.g. addons-v1.4.0 |
| Firmware release/tag | Existing independent firmware tags v* |
| Package ID | Stable reverse-DNS identity, e.g. net.example.homeagents |
| Package version | Independent numeric version, e.g. 1.2.0 |
| Tool ID | Stable ID within package; preserves layout and enable state |
| SDK major/minor | Host service compatibility |
| Native ABI tag | Exact binary target/toolchain/SDK ABI compatibility |
| Artifact digest | Identity of exact released bytes |

Increment the package version only when its distributable contents or
compatibility contract change. A released version is immutable: do not
replace an existing package version with different bytes. Reuse unchanged
artifacts across catalog releases; do not force a package reinstall because
the catalog tag changed. If a native rebuild for another ABI changes the
artifact, publish a new version (v1 uses one target/ABI per native package).
Retain the previous artifacts so pinned releases and rollback are usable.

## Proposed release output

```
release addons-v1.4.0/
  repository.twc
  net.example.homeagents-1.2.0.twp
  net.example.calculator-1.0.0.twp
  net.example.signal-analyzer-2.1.0.twp
```

Phase 3 uses a bounded uncompressed signed container (TWP1). Each package
contains its manifest, runtime files and assets in a signed file inventory.
The signed catalog (TWC1) contains the JSON records. See
[Phase 3 format and tools](addon-manager-phase3.md). The watch
downloads the catalog first, and only selected package archives thereafter.
It does not download the source tree or every release asset.

Use a single configured HTTPS catalog URL in Add-on Manager. The shared
repository has firmware releases as well, so do not use the repository-wide
`releases/latest` endpoint for add-on discovery. Proposed fixed add-on
channel URL (not yet published):

```
https://github.com/fredsm/LILYGO-T-WATCH-ULTRA-X-CALLISTO/releases/download/addons-latest/repository.twc
```

The rolling `addons-latest` release holds only the signed discovery catalog;
package URLs point at immutable, versioned `addons-vX.Y.Z` releases. Publish
and verify package assets first, then update the rolling signed catalog as one asset.
If verification fails, keep the previous verified index. Pinned catalog release URLs also work.
Add-on release tags use `addons-v*`, not firmware's `v*`; do not mark
add-on releases as GitHub's latest firmware release. Existing firmware
rolling release/tag stays unchanged. CI trigger and release configuration
will be implemented in Phase 7; this is not an active release workflow.
See [GitHub linking to releases](https://docs.github.com/en/repositories/releasing-projects-on-github/linking-to-releases).
Account for GitHub's asset redirects using a bounded HTTPS-only redirect
policy, validating destination, certificate and hostname for each hop and
never forwarding credentials to another origin. Do not reuse the existing
layout downloader's redirect-rejecting policy unchanged. No credentials
or permanent access tokens should be embedded in firmware or published URLs.
CALLISTO is private. Configure a fine-grained GitHub personal access token
limited to CALLISTO with repository Contents: Read-only. Store the raw token
in an unlocked Vault API Secret record (never in the URL, code, SD plaintext,
or Preferences):

| Field | Value |
|---|---|
| Title | CALLISTO add-ons |
| Username | Authorization |
| Secret | Your raw GitHub token (without Bearer) |
| Detail | fredsm/LILYGO-T-WATCH-ULTRA-X-CALLISTO |
| Reference | addon-github-fredsm%2FLILYGO-T-WATCH-ULTRA-X-CALLISTO |
| Grant | Add-on Manager |

The grant is required even while Vault is unlocked. Permitted Lock allows
downloads; Full Lock blocks private authentication. GitHub release download
URLs resolve to the release by tag, locate the exact asset name (bounded
128 KiB JSON / 64 assets) and fetch the numeric asset ID via the authenticated
REST endpoint using Accept: application/octet-stream. The token goes only
to the exact api.github.com repository endpoint; signed CDN redirects are
followed without Authorization. Direct API asset URLs also work. Public
HTTPS downloads and offline SD imports remain supported. TLS, Internet
Access policy, catalog signatures, hashes and publisher trust remain enforced.

Only the previous built-in CALMATI catalog source is migrated automatically;
custom sources are retained. A new signed catalog and actual release assets
must be published in CALLISTO before the default URL can succeed. Do not
reuse a signed catalog with CALMATI package URLs; regenerate and sign it.

## Standalone and offline package delivery

A repository is optional. The watch also accepts a direct HTTPS URL to a
signed `.twp` or an explicitly selected `.twp` in the SD card's
`/Addons` folder (single file or confirmed batch). The same trusted
publisher, compatibility checks and immutable-version rules apply.
These imports neither change the repository URL nor create a catalog.
Installed bytes and journal still live exclusively in internal FFat.
See [manual packaging and deployment](addon-manager-phase3.md#direct-package-deployment-no-catalog-required).

## Repository catalog versus installed catalog

The remote signed repository catalog is a discovery index, not the watch's
authoritative installed state. Catalog JSON payload shape:

```json
{
  "catalog_version": 1,
  "repository_id": "net.example.watch-addons",
  "release": "1.4.0",
  "sequence": 14,
  "packages": [
    {
      "id": "net.example.homeagents",
      "name": "HomeAgents",
      "version": "1.2.0",
      "sdk": {"major": 1, "minor": 0},
      "runtimes": ["lua"],
      "artifact": "https://example.invalid/releases/v1.4.0/homeagents-1.2.0.twp",
      "bytes": 24576,
      "sha256": "<64 hexadecimal characters>"
    }
  ]
}
```

Catalog records include native target and ABI requirements when relevant.
For mixed packages the complete set of tool runtime requirements must be
represented, with authoritative verification against the downloaded manifest.
Catalog bytes, package count, strings, artifact sizes and download time
must be bounded. Verify signed catalog before publishing discovery entries;
pin the publisher key to the configured source (with explicit trust
enrollment/rotation); verify selected archive size/hash, package signature,
identity/version and SDK compatibility again before installation. A signature
authenticates the publisher, not native code safety. Reject accidental
downgrades/replayed catalog sequences; a manual rollback is a separate
explicit operation with compatibility and trust checks. The v1 signing envelope, archive format and bounds are specified in
[Phase 3](addon-manager-phase3.md).

Local FFat installed catalog stores selected version, enabled tools, granted
permissions and previous valid version. The cached remote catalog is separate
and can be stale/offline without affecting installed apps. Package data
remains in its existing namespaced directory, outside replaceable version
directories.

## Refresh and upgrades

User-initiated **Refresh repository** downloads and verifies the catalog;
compare package IDs and numeric versions with local state:

| Remote versus local | Result |
|---|---|
| ID not installed | Available to install (no auto-install) |
| Same version and digest | Installed, up to date |
| Newer compatible version | Update available |
| Newer incompatible version | Update blocked; keep existing version |
| Same version, different digest | Reject publication/version conflict |
| Older version | Keep installed version; no silent downgrade |
| Removed from remote catalog | Keep installed package; show no longer listed |

Offer **Update installed** (all eligible packages) and per-package Update /
Install. Refresh alone does not execute extensions or alter installed state.
Installation/updates run off the UI task and are transactional per package.
Download and verify one archive at a time, stage on internal storage, check
headroom, retire any running tool safely, then atomically switch the installed
version pointer. Failed updates leave the previous version and data intact;
do not activate partially written packages. Avoid forced updates while an
extension is running: defer until it stops or request explicit close.

Preserve existing tool IDs, enable/disable choices, layout shortcuts and
granted permissions that are still requested. Newly added tools remain
disabled until selected. Newly requested permissions or a runtime/trust
change require approval; do not grant them implicitly. Removed tools become
unavailable and their layout references dormant. Do not erase package data
on update. Versioned data migrations (if needed) require separate rollback
design before production releases. No automatic removal, installation, or
network polling at boot.

## Implementation placement

Phase 1: distribution and version contracts (this document).
Phase 2: SDK release artifacts and native ABI.
Phase 3: repository URL configuration, signed catalog refresh, discovery,
selection, per-package install/update/rollback and offline catalog behavior.
Phases 4–6: runtime-specific build/validation toolchain.
Phase 7: independent add-on CI/release workflow within the existing repository
and sample packages. Use the dedicated tag namespace and prevent add-on
release jobs from publishing firmware artifacts or changing the firmware
latest-release pointer.
