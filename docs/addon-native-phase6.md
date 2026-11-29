# Phase 6 — Experimental native C++ ELF engine

**Status: candidate runtime and build-only feasibility gate. Native packages
remain incompatible in production firmware and the normal simulator.** Do not
publish the experimental ABI tag or change the package manager's default
`Compatibility::elf_abi` (empty) until the target measurements below pass.
The Phase 5 Lua and Phase 4 JSON engines are unaffected.

## 6A — Native ABI and trust boundary

The public candidate C header is `sdk/include/twatch/native.h`. A module uses
the existing versioned `tw_sdk_api` table rather than importing firmware,
Arduino, LVGL or RTOS symbols. Phase 6's experimental ABI label is
`twatch-esp32s3-xtensa-idf44-sdk1-native2-exp`; it is deliberately not a
release ABI. The final label must identify the exact compiler, flags, IDF,
loader and SDK layout validated on the target. An ELF machine number by
itself does not distinguish ESP32 variants or prove the calling convention.

The entry receives argc == 2 and argv[1] as a pointer to a synchronous
`tw_native_frame` POD, not a string. Verify magic, size, SDK version and
operation with `tw_native_frame_valid`. The module writes its status into
the frame before returning; Espressif's request function reports loader
success, not the module's entry return value.

| Operation | Meaning |
|---|---|
| START | Create managed SDK widgets/subscriptions and initialize tool state |
| EVENT | Handle one copied SDK event; no raw renderer pointers |
| STOP | Cooperative local cleanup after normal SDK access is revoked; API pointer is null |

All pointers are borrowed for the duration of the callback only. No unmanaged native
background tasks, retained function pointers, ISRs, exceptions across the
boundary, TLS, static constructor/finalizer arrays, raw LVGL, native imports,
direct hardware, or unmanaged allocations. The host accepts only signed,
explicitly trusted compatible packages when future production admission is
enabled. **Machine code shares the host address space; signatures and the
preflight filter are not memory isolation or a sandbox.** Trust publishers
and code review separately.

## 6B — Bounded strict ELF preflight

The portable validator (`sdk/native_runtime/image.cpp`) accepts a deliberately
narrow candidate profile for Espressif's application loader:

- ELF32, little-endian, Xtensa ET_DYN with nonzero entry in .text.
- Maximum 256 KiB file, 16 program headers, 96 section headers, 1024
  relocations. Bounds, alignment, strings and table indices checked.
- Only recognized mapped .text, .rodata, .data, .data.rel.ro, .got.loc,
  .bss sections; total mapped bytes and virtual span must fit the declared
  image budget. Read-only dynamic symbol/string/hash/relocation metadata
  is accepted. The actual IDF 4.4 Xtensa linker also emits a single reserved
  four-byte `.got` word pointing at the stripped, empty dynamic segment.
  Only that exact unmapped marker is accepted; relocations to/from it
  are forbidden. Duplicate/overlapping mapped sections are rejected.
- No interpreter, dependency-loading dynamic section, TLS, external
  undefined symbols (including weak imports), lifecycle arrays or REL
  relocations. The Espressif application build strips .dynamic.
- Xtensa relocation records restricted to RTLD no-op, RELATIVE (original
  word maps inside the image), and GLOB_DAT/JMP_SLOT targeting a defined,
  mapped symbol plus bounded addend. Each entire word must fit a mapped
  section, be aligned and reference a valid symbol-table entry.

The validator never executes the file. The loader independently checks
its structure and relocation bounds again. Until the real toolchain's
output passes, this strict profile is intentionally provisional; do not
weaken bounds checks to accommodate arbitrary ELF files.

Developer preflight:

```sh
cmake -S sdk -B build/sdk -DCMAKE_BUILD_TYPE=Release
cmake --build build/sdk --parallel 2
build/sdk/native_image_check path/to/module.app.elf 256
```

The CLI reports image entry, flags, loaded bytes and relocation count.

## 6C — Managed execution lifecycle

`sdk/native_runtime/engine.cpp` reuses the SDK owner registry, UI queue,
event broker, timers, private request broker, cached read permissions and
`ApiDispatch`. The trusted backend is relocated before session admission.
Phase 7 extends the shared SDK to support explicitly flagged background
timers and worker requests with a granted background permission. Only one
session is admitted by the current watch adapter. Native modules remain
experimental and must rebuild against the SDK 1.1 candidate ABI; they never
touch LVGL directly. See [Phase 7](addon-phase7.md).

The dedicated dispatcher calls one event at a time. The 10 ms callback
target is **diagnostic/cooperative**; no native instruction preemption.
A returned error, unset result, or over-budget return schedules stop.
On exit/lock/shutdown the dispatcher rejects new work, waits for the
active native callback to return, invokes STOP without the SDK, waits for
the renderer/worker acknowledgement, retires the owner and finally unloads
the image. A caller must retain the engine, backend and dispatcher until
retirement. A hung or crashing native callback cannot be safely killed or
unloaded; retain the image and use controlled recovery. A production host
must implement watchdog/safe boot/quarantine before exposing this path.

`esp_backend.cpp` is the actual Espressif 2.1.0 adapter. It revalidates
bytes, copies the authenticated image to an aligned PSRAM buffer,
relocates through the pinned loader, dispatches through esp_elf_request,
and deinitializes after retirement. It is compiled only by the isolated
ESP-IDF probe, not by the Arduino firmware. The probe disables loader
libc/ESP-IDF/customer symbol tables and dynamic shared-object loading.
There is no desktop execution of downloaded Xtensa ELF files.

## 6D — Developer example

`addons/examples/hello-native/source/hello.cpp` is a freestanding C++
counter using the managed SDK's screen, label, button and permissions.
Its host build is a locally compiled Linux-only trusted module, not a
conversion or emulation of the target binary. The source-only manifest
has an experimental ABI tag and must not be distributed as production.

To create a test archive after obtaining a **validated** module, stage
only the manifest and executable:

```sh
mkdir -p staged/hello-native/bin
cp addons/examples/hello-native/manifest.json staged/hello-native/
cp tools/addons/native/module/build/twatch_native_module.app.elf staged/hello-native/bin/hello.elf
build/sdk/native_image_check staged/hello-native/bin/hello.elf 256
python tools/addons/package_release.py pack staged/hello-native --key /path/to/publisher-private.pem --out release
```

The signed TWP is a development artifact. The existing manager correctly
rejects its ABI until the real device gate and production integration pass.

## 6E — Target feasibility (build + physical tests)

The separate **Native ELF feasibility** Actions workflow uses ESP-IDF
4.4.7 (matching the Arduino 2.0.17 IDF generation) and the pinned 2.1.0
loader. The loader's C11 atomic function pointer is incompatible with
IDF 4.4's atomic header; the isolated projects generate a narrowly patched
build copy of the resolver using sequentially consistent GCC atomic
builtins, leaving managed sources untouched. The patch fails if the
expected source or target changes. Both the freestanding Xtensa module
and isolated probe are built,
the preflight runs on the actual generated .app.elf and the build artifacts
and readelf/map evidence are retained. Compile success is not runtime
proof, nor proof of compatibility with the Arduino package's exact SDK.
The regular firmware workflows never include the native loader.

Local equivalent with the matching ESP-IDF environment:

```sh
cd tools/addons/native/module
idf.py -DIDF_TARGET=esp32s3 build
cd ../../../..
build/sdk/native_image_check tools/addons/native/module/build/twatch_native_module.app.elf 256
cp tools/addons/native/module/build/twatch_native_module.app.elf tools/addons/native/device/main/probe.elf
cd tools/addons/native/device
idf.py -DIDF_TARGET=esp32s3 build
```

Do not flash the isolated probe over production firmware/partitions. Use a
recoverable spare ESP32-S3 with the appropriate PSRAM mode and flash size.
The isolated probe executes only the embedded developer-built image,
checks fresh static state, SDK UI/event handling, permission denial and
retirement across 1,000 cycles, and logs internal/RAM/PSRAM/stack samples.
The dummy renderer is deliberate; this is not a full watch UI test.

### Remaining exit gates (required before enabling native launches)

1. Verify the actual artifact, imports, relocations, exact target ABI layout
   and executable cache/PSRAM allocation on a physical ESP32-S3.
2. Record 1,000 repeated load/execute/stop/unload cycles and memory at
   80/160/240 MHz; verify no memory/stack leak, corruption or watchdog resets.
3. Integrate the exact pinned loader into the real Arduino/PlatformIO
   toolchain, with a dedicated dispatcher (never execute native callbacks
   on the LVGL/UI owner), admission reserves, I/O worker and safe-mode
   quarantine. Validate controlled reset on a native hang/crash; do not
   force-unload a live image.
4. Validate real rounded-screen rendering, lock/off/sleep, radio/flash
   contention, malformed binaries, CPU governor and 24–48 hour soak.
5. Publish an exact ABI tag and expose the native route only in the
   explicitly enabled add-on build after the gates pass.

## Local/CI tests

Portable tests check strict preflight, overflow/truncation, import and
relocation rejection, 10,000 deterministic malformed mutations, actual
trusted host fixture calls, permission enforcement, hidden input, failure
and late return, retained native image until renderer ACK, and 100
load/unload cycles. The isolated target build does not claim physical test
results. Production admission remains fail-closed.
