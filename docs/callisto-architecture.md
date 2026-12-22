# CALLISTO architecture and Phase 6 handover

Status: P6A–P6K implementation committed; user reported CI green through K on 2026-12-12. Hardware performance, power and long-run stability remain unverified after these changes. This document describes the current design, not a certification of hardware reliability. Source code is authoritative if a contract and implementation differ; resolve discrepancies explicitly.

## System overview

LILYGO T-Watch Ultra, ESP32-S3, Arduino/PlatformIO, LVGL, FAT microSD, PSRAM, SX1262 (board/module dependent), GPS, NFC, Wi-Fi and BLE. The dev branch is the active development branch. The standard environment is twatch_ultra; keep simulator builds and add-on contracts aligned.

| Layer | Main entry points | Responsibilities |
|---|---|---|
| UI and display | main.cpp, qspi_display.cpp, screen_owner, task_policy.h | LVGL single owner, gesture/navigation, display transfers |
| Tool lifecycle | tool_policy, task_manager, layout_manager | Root tool identity, enablement, stop hooks and layout |
| Power | power_manager.cpp, cpu_governor.h | CPU preference, sleep/wake, cooperative drain |
| Radio and network | connectivity_manager, radio_manager, radio_control, network_access | Gateway selection, admission, leases, coexistence, Internet policy |
| Memory | memory_manager.h | PSRAM ownership counters, peak/failures, stack headroom |
| Storage | storage_manager.h/.cpp, sd_manager, usb_sd | FAT lifecycle, bounded queue, leases, raw USB export |
| Maps | map_screen, map_source_loader, map_tile_loader, map_pmtiles_provider | Viewport, source coordination, local/remote tiles, indexes |
| Panel | webpanel, panel_api, panel_data, panel_screen_share | HTTPS auth, remote management, transfers, privacy |
| Security | vault_manager, pin_lock_screen, encryption_manager | PIN and passphrase, grants, sensitive data handling |
| Recovery | crash_history, diagnostics_screen | Persistent fault evidence and runtime telemetry |

## Ownership and scheduling

UI owns LVGL on core 1. Background tasks created through task_policy use priority 1 and no affinity; UI priority 3. Do not use a worker to access UI objects or unguarded I2C. Shared buses need the established ownership guards. Main loop services input/power/render before bounded cooperative jobs; delays are 2 ms interacting/Panel, 4 ms idle display, 5 ms blank display. Eligible screen-off Smart Power passes use interruptible waits capped at 20 ms or 50 ms for a quiet connected Wi-Fi station. Deadlines shorten those waits. See [background scheduling](power-save.md) for eligibility and measurement guidance.

Storage is a shared worker, not a Task Manager tool per request. Queue capacity 12; ordinary jobs use at most 10 slots, with 2 reserved for settings; payload budget 2 MiB with 8 KiB reserved for settings. Worker stack is 8 KiB. Owned job payloads are consumed on success and rejection. Completion invoked for accepted jobs only. Four priorities: Background, Normal, Interactive, Critical; max two consecutive overtakes. Protect same path and ancestor dependencies, FAT case-insensitivity, maintenance barriers and opaque root operations (existing critical-settings exception). Avoid coalescing across a dependent operation. Never assume a running job can be preempted.

StorageAccess is a lifecycle lease, not a filesystem mutex. Keep it for the lifetime of each File and close before releasing. Exclusive maintenance requires idle handles; upload control uses its reserved ownership. During handover, reject new work but allow accepted worker operations and generation-bound upload recovery cleanup. During shutdown, drain accepted work. Hold active ownership through completion. Do not wait synchronously for UI in worker callbacks.

## Storage lifecycle

Ready → Draining/ejecting → Ejected (explicit mount) or USB export → USB remount → Ready. Physical removal invalidates generation and cancels obsolete jobs. Do not unmount while a local lease, USB callback, queued work or upload reservation remains. USB export uses persistent internal NVS recovery marker until safe FAT remount. Failed/abnormal mount or maintenance can quarantine the SD; explicit recovery action only. Bootloader timeout must not detach a still-usable FAT mount before other blockers clear. Final shutdown detach occurs at commit point.

Initialize missing folders idempotently. Modern Maps root: /maps/mapsdata, /maps/index, /maps/index/routing, /maps/index/search, /maps/cache, /maps/inbox, /maps/savedplaces, /maps/savedplaces/import, /maps/savedplaces/export, /maps/routes. Legacy /map remains supported. Existing user data is not formatted or deleted by folder repair.

## Memory constraints and budgets

| Resource | Current policy |
|---|---|
| Internal SRAM | Preserve contiguous radio headroom; optional stack policy uses 40 KiB radio-block target when radios idle |
| storage_allocate | PSRAM-only on firmware; requests up to 2 MiB; free-compatible, allocation failure counter |
| tw_memory | Tagged PSRAM allocations, matched allocate/release sizes; stack reservation and min headroom |
| Map decoded tile | 256 × 256 RGB565, 128 KiB; up to 12 cache entries, visible entries pinned |
| PMTiles directories | 512 KiB, 6 slots; pressure eviction |
| Map memory reserve | 384 KiB contiguous target for tile decoding/composition; prefetch uses 512 KiB threshold |
| Map attribution | Up to 8 archive entries per worker session |
| PNG/GZIP scratch | Bounded 2 MiB decoder arena accounting; CRC validation retained |
| Panel | 8 KiB download/copy blocks, 16 KiB verification blocks, upload frame up to 128 KiB, memory checks |
| Screen Share | Full snapshot allocation even for half scale; 64 KiB extra contiguous PSRAM headroom; protected screen exclusions |
| USB | 512 B sectors, 2–4 read-ahead sectors, synchronous writes |

These are per-component limits, not a global reservation. Check total and largest free block, failures and min stack headroom. Avoid persistent buffer growth; release on stop, cancellation and session change. Do not move radio controller allocations to PSRAM.

## Maps

See [GPS architecture](gps-architecture.md). Sources include local PMTiles (MVT/PNG), legacy XYZ PNG, configured online providers/cache and GPX/GeoJSON overlays. Scope selection controls index and layer composition. No automatic whole-card recursive scan at startup. Local direct routing and delegated routing have separate contracts; do not silently change route semantics.

Visible tiles take priority. At most one source request in flight. Pixel-equivalent movement avoids viewport rebuild; stale results are discarded by media generation, epoch and scope revision. Attribution and directory caches are scoped to sessions. Prefetch is intentionally conservative: one directional candidate when visible work drains, SD idle and memory sufficient; local only, no configured online providers. It is not guaranteed to predict correctly. Preserve attribution and overlay ordering, CRC validation and vector work bounds.

## Panel and USB

Panel is a root tool. HTTPS authentication and local-network restrictions precede API dispatch; sensitive content requires watch approval/PIN and Vault grants. Session, media generation, timeouts and access mode constrain transfers. Persistent staging/checkpoints support interrupted upload recovery; CRC protects frame and final verification. Do not overwrite unrelated staging or recovery files. Binary download is bounded to 8 KiB and uses a response string; protect internal SRAM. Screen Share uses half/full resolution and optional RLE, rejects sensitive screens and low-memory captures, no persistent snapshot reservation.

USB raw export is mutually exclusive with FAT. Preserve 8 MHz read and 4 MHz write ceilings. Adaptive read-ahead 2–4 sectors, fallback to single-sector path, tail guard and write invalidation. All writes synchronized; do not introduce unsafe write-back. Late host callbacks must not touch detached storage. Host OS eject and physical watch unmount are distinct lifecycle steps.

## Security and user experience

See [radio modes](radio-control-policy.md) and [Internet policy](network-access-policy.md). Auto / On / Off separate configured permission from actual state. Wi-Fi and BLE cannot run together in current firmware. Internet switch independent; preserve local-only networking and TLS verification. Vault tool grants and PIN gating remain intact. Mesh GPS/identity/telemetry sharing requires explicit policy. Keep screens mapped to tools except home/lock, and preserve origin-aware Back navigation. No extra Task Manager rows for individual background operations.

## Next development

Phase 6L provides this handover; run the [hardware validation checklist](phase6-validation.md) before claiming speed or reliability gains. Outstanding candidates: measure USB throughput before increasing clock/batch limits; profile Panel TLS internal SRAM and capture latency; validate memory-pressure eviction and prefetch hit rate; quantify CPU/power effects; review cancellation during long indexing/verification. No speculative feature additions or unsafe policy relaxation without user approval.
