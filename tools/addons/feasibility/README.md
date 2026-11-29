# Isolated Phase 1 feasibility probes

These probes do not alter platformio.ini, firmware startup, the partition
table, existing screens or simulator. They are **not production runtime
implementations**. Neither native ABI support nor physical-watch performance
has been validated.

## Host checks

Linux with a system Lua 5.4 shared library:

```sh
python tools/addons/feasibility/lua_host_probe.py --cycles 1000
cmake -S sdk -B build/sdk -DCMAKE_BUILD_TYPE=Release
cmake --build build/sdk --parallel 2
ctest --test-dir build/sdk --output-on-failure
```

The Lua probe initializes a real Lua 5.4 VM with no standard libraries opened,
compiles and evaluates a small arithmetic loop, exercises protected OOM
at 128 KiB, closes each VM, and verifies every tracked allocation was freed.
The input is fixed, trusted test code. Python allocator bookkeeping is
outside the VM quota; host timing includes compilation and Python/C
callbacks. It does not predict ESP32 CPU usage or total extension memory.
The native host check loads only the locally compiled Linux shared object,
tests data/BSS reset and marker output, and unloads it 1,000 times. It does
not parse or execute any ESP32 ELF or test Espressif's loader.

Initial workspace results (x86-64 Linux):
- Lua: 1,000 cycles, empty VM 4,987 B, peak including OOM 131,025 B,
  2 denied allocations and 0 remaining tracked bytes after close.
  Mean compile/run ~79 microseconds in this run (not device timing).
- Native: 1,000 cycles with correct marker and fresh static data on each
  load, ~26 ms cumulative on this host.
- Manifest: 23 tests passed; C/C++ SDK contract checks passed.

## Isolated ESP32-S3 build (not yet compiled or flashed)

The workspace has no ESP-IDF/PlatformIO cross-compiler or attached watch.
The following project is intentionally isolated and needs an ESP-IDF
development installation with the same IDF/toolchain generation as the
watch, then a matching PlatformIO/Arduino integration probe. Use a spare
ESP32-S3 development board first, with suitable flash/PSRAM hardware.
Do not flash this standalone project over the watch's production firmware
or partition table; first arrange a recoverable test image and backup.
The probe does not use the watch's screen, radios or power manager.

1. Install the matching Xtensa ESP-IDF toolchain. Start with IDF 4.4.x for
   compatibility assessment (the selected official loader 2.1.0 declares
   >=4.4.3). If IDF component-manager or loader configuration is incompatible,
   record the failure; do not silently change the production toolchain.
2. Fetch official Lua 5.4.9 source from https://www.lua.org/ftp/lua-5.4.9.tar.gz.
   Verify SHA-256
   `2335b6c582a52654f94612bf10d2f4672805d05329aa6568b1d8cd9e5c6fb8e6`
   before extracting; use the absolute path to its src/ directory.
3. Build the freestanding C++ fixture using the loader's documented
   project_elf integration. Inspect the result using the target readelf/nm
   tools: target, executable/data sections, relocations, and undefined imports.
   No C++ exception, RTTI or external runtime imports are intended.

   ```sh
   cd tools/addons/feasibility/module
   idf.py set-target esp32s3
   idf.py build
   cp build/twatch_probe_module.app.elf ../device/main/probe.elf
   ```

4. Configure the isolated host project using the verified source:

   ```sh
   cd ../device
   idf.py -D LUA_SOURCE_DIR=/absolute/path/lua-5.4.9/src set-target esp32s3
   idf.py -D LUA_SOURCE_DIR=/absolute/path/lua-5.4.9/src menuconfig
   idf.py -D LUA_SOURCE_DIR=/absolute/path/lua-5.4.9/src build
   ```

   Enable PSRAM and quad-SPI PSRAM mode appropriate to the actual board,
   official ELF loader, ELF PSRAM loading, and ELF argument support where
   required. Use the appropriate flash size and CPU frequency setting.
   Record sdkconfig, dependency lock, compiler version and map files.
   If any IDF release requires different option names, inspect its Kconfig.
   Validate the aligned embedded binary symbols and loader C API against
   the pinned component. These recipes are based on documented APIs but
   have not yet been target-compiled here.

5. After verifying an authorized spare-device flash target and backup,
   run the probe and capture serial output. Repeat with 80, 160 and 240 MHz.
   The worker runs Lua with a PSRAM allocator, checks instruction hook on
   an infinite loop, checks protected OOM, rejects a truncated ELF, tests
   C++ code/data/BSS by calling an embedded trusted module, and performs
   1,000 repeated load/run/unload cycles. Record heap, largest free block,
   minimum heap, PSRAM, worker stack high-water and timings. Compare the
   ELF/VM loaded and unloaded snapshots against the baseline.
   No dynamic downloading or execution of untrusted packages is involved.

## Remaining target gate (required before promoting native ABI)

- Compile with the actual production Arduino/PlatformIO toolchain; check
  exact artifact and linker-map growth versus a clean baseline.
- Confirm executable PSRAM placement, relocation/cache synchronization,
  callback ABI, constructor/destructor behavior, malformed relocations and
  import allowlisting. This fixture exercises C++ local objects, not global
  constructors/destructors or general C++ dynamic-link compatibility.
- Validate dual-core load with UI, flash writes, Wi-Fi/BLE, lock and power
  lifecycle in a guarded test build; 24–48 hour soak, watchdog/safe boot,
  sleep/wake and idle battery checks. No standalone probe can prove these.
- Compare UI gaps, internal SRAM reserves and PSRAM across frequencies.
  Record evidence and adjust budget limits before Phase 6 production use.
- If the loader cannot work safely on our current toolchain, retain the
  native runtime as a disabled capability pending a separate decision.

No hardware result is implied by a host PASS.
