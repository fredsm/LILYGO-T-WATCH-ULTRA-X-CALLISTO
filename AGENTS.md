# CALLISTO development instructions

Scope: entire repository, unless a nested AGENTS.md specifies a narrower contract.

## Workflow
- Work on the user-selected branch (normally dev); inspect current HEAD and existing code before editing. Do not overwrite concurrent changes.
- Keep changes in coherent, reviewable batches. Preserve simulator/firmware parity and add regression coverage for behavior changes.
- Do not manually dispatch CI unless requested. Existing push-triggered workflows may run automatically. Report actual commit IDs, executed tests and remaining hardware validation; never equate compilation with device validation.
- Read [architecture and handover](docs/callisto-architecture.md), [hardware validation](docs/phase6-validation.md), and relevant subsystem docs before changing ownership, power, radio, Panel or Maps code.

## Non-negotiable contracts
- LVGL and UI-owned hardware coordination stay on the UI task. Background workers publish bounded results; never manipulate LVGL objects from workers. Check allocation and admission failures, cancel cooperatively, and release buffers/leases on every exit.
- Every screen except watch face and lock screen belongs to a tool. Preserve navigation origin (Tools, Shortcuts, or watch face). Task Manager shows root tools (Panel, Maps), not a separate row for each upload, indexing operation or worker.
- Preserve radio Auto / On / Off policy and separate actual radio state. Off blocks consumers; Auto releases temporary claims. Do not bypass Wi-Fi/BLE coexistence or internal SRAM guards.
- Internet Access is independent of Wi-Fi. Preserve destination policy, TLS certificate verification, Vault grants, PIN checks, session/media generation checks and sensitive-screen capture restrictions.
- Shared SD lifecycle is owned by storage_manager; do not create an alternative filesystem owner. Take StorageAccess for live file handles, use bounded owned jobs for async operations, and honor USB handover, eject, maintenance, shutdown and crash recovery.
- Owned storage submission consumes its payload even on rejection. Completion callbacks only run for accepted jobs, including cancellation. Keep callbacks short and nonblocking.
- Use PSRAM for eligible large/optional buffers, not fallback internal memory. Maintain bounded queue/cache sizes, worker stack accounting and cleanup on exit.
- Keep USB read maximum 8 MHz and write maximum 4 MHz unless user explicitly approves a hardware experiment. Do not acknowledge unsynchronized writes, retry ambiguous writes or unmount an active raw handle.
- No automatic recursive Maps indexing at boot or mount. Folder initialization is idempotent and non-destructive. Do not make RGB565 pre-rendered files a required map format.
- Never log credentials, PINs, Vault contents, auth headers, private location data or upload contents. Never weaken authorization for speed.

## Build and test
- Firmware: `pio run -e twatch_ultra`.
- Use the repository's simulator CMake/CTest workflow and add tests to existing targets where appropriate. Consult current workflows for exact dependencies and build flags.
- Verify hardware-only behavior on the watch using the validation checklist; do not fabricate throughput or power measurements.
