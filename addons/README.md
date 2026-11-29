# Official add-on source

Each package gets its own subdirectory here, containing its manifest, Lua
scripts and/or native C/C++ source, JSON UI and assets. Packages build and
release independently of the watch firmware, using the public ../sdk contract.

## Manual packaging example

The `examples/hello-lua` directory contains a valid v1 package manifest, a
small Lua source file, and a Phase 4 UI document. It is a **runnable Phase 5 example** in the opt-in SDK build.
The [hello-json](examples/hello-json) example runs on the opt-in Phase 4 engine.

From the repository root, with Python, OpenSSL 3 and a signing key matching
the public key enrolled on the watch:

```sh
python -m pip install jsonschema
python tools/addons/package_release.py pack addons/examples/hello-lua --key /path/to/publisher-private.pem --out release
```

This produces `release/net.example.hello-lua-1.2.0.twp` containing the
manifest, Lua source, JSON, and signature. Publish that file at a direct HTTPS
download URL or copy it into `/Addons` on the watch's SD card. Open Add-on
Manager and choose Install from HTTPS URL or Import from SD card. No catalog
or firmware rebuild is required. Native ELF still needs a published ABI.

Keep the private key outside the staged package and source repository.
Reuse the exact signed archive for an unchanged version. Bump the version
before changing any payload file; re-signing even the same version creates
a different artifact hash.

See [manual deployment, trust enrollment and limits](../docs/addon-manager-phase3.md),
[distribution and release design](../docs/addon-repository.md), and
[manifest schema](../config/addons/manifest.v1.schema.json).

For a runnable JSON-only example use `pack addons/examples/hello-json` with the
same signing arguments. See [JSON UI schema and actions](../docs/addon-json-ui-phase4.md).

See [Phase 5 Lua runtime and SDK bindings](../docs/addon-lua-phase5.md).

The [hello-native source fixture](examples/hello-native) is for the isolated
Phase 6 feasibility workflow; native packages are not enabled on production firmware.

The [background-monitor](examples/background-monitor) SDK 1.1 package
demonstrates a user-started Lua background timer, private storage and a
separate declarative help tool. See [Phase 7](../docs/addon-phase7.md) for
permissions, stop behavior and the independent test package workflow.
