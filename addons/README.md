# Official add-on source

Each package gets its own subdirectory here, containing its manifest, Lua
scripts and/or native C/C++ source, JSON UI and assets. Packages build and
release independently of the watch firmware, using the public ../sdk contract.

This directory is reserved for the upcoming add-on build system. No installable
packages or runtime implementation are present yet. See
[distribution and release design](../docs/addon-repository.md) and
[manifest schema](../config/addons/manifest.v1.schema.json).
