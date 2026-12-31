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

## New chats

At the start of each new Codex chat in this repository, read the entire PROJECT_CONTEXT.md at the repository root before answering the first request or making changes. Use it as historical context. Check current files and Git state before relying on a recorded checkpoint. If the file is missing or unreadable, mention that briefly and continue with the available information.

## Keep the project handover current

Before the final reply of every development turn, update the repository-root PROJECT_CONTEXT.md if the work changed code, configuration, documentation, verified findings, decisions or next steps. Do this even when the work is partial or blocked. During longer tasks, save a checkpoint after each substantial milestone. Skip casual discussion, unchanged results and requests that prohibit edits.

- Re-read the latest handover and inspect the current branch, HEAD and working tree. Merge concurrent edits and preserve unrelated work. Create the file if missing.
- Refresh the current state and next steps in place. Record the date, branch, relevant commit or uncommitted work, what changed and why, tests actually run and their results, unverified items, blockers and the next concrete step. Separate proposed work from completed work.
- Keep the handover concise. Retain durable decisions and useful references, reconcile stale items and avoid duplicate entries. Omit secrets, private data and raw chat or tool output.
- Verify the saved content. If the update cannot be saved, report that and provide a brief handover in the reply. This instruction alone does not authorize staging, committing or pushing files.
