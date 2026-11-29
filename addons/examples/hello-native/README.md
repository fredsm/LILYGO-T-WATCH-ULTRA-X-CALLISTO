# Experimental native developer fixture

Source-only example, not a deployable package. Build the ESP32-S3 ELF via
the isolated Phase 6 module project, validate the output, then copy only
manifest.json and the validated executable as bin/hello.elf into a staging
directory. The experimental ABI tag is deliberately not published by the
watch's production package manager. The CPU target, calling convention,
loader and hardware feasibility must be verified before deployment.

See [Phase 6 native engine](../../../docs/addon-native-phase6.md).
