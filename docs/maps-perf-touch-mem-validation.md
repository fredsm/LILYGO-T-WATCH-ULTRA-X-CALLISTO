# Maps final refinement and acceptance (PERF-A–C, TOUCH-A–B, MEM-A–B, VAL-A–C)

These changes refine the existing Maps engine. GSI2/RG2 formats, source order,
profiles, Vault/radio policy, storage ownership, Smart Power and USB clock limits
are not changed. Timing, SRAM, PSRAM, battery and physical touchscreen results
must be measured on the actual Ultra. CI alone does not establish those results.

## Implementation checkpoints

| Phase | Changes | Regression targets |
|---|---|---|
| PERF-A | Prompt source/index completion polling; no complete-viewport idle image rebuild; lazy credit scratch; common MVT coordinate conversion and opaque span fast paths | map_raster_decode_and_cancellation, pmtiles_raster_provider, map_vector_tile_parser, map_ui_navigation |
| PERF-B | Reuse LVGL image slots for retained keys across tile grid boundaries; preserve distinct wrapped world copies; coalesce drag updates while retaining total motion and final release | map_raster_decode_and_cancellation, map_geometry_and_direction, original_ui_interactions |
| PERF-C | Retain existing delayed local gap rechecks even if the whole screen is blank; protect visible negative entries; distinguish corrupt from absent tiles; preserve local parent fallback after exact local/cache/remote misses; default empty provider URL is local-only | pmtiles_raster_provider (z6/7/9/10 regional handoffs), map_raster_decode_and_cancellation |
| TOUCH-A | Anchor initial pan to the displayed center; accumulate pre-threshold drag; reset invalid/too-close pinch samples; move midpoint without jitter | map_geometry_and_direction, map_ui_navigation, original_ui_interactions |
| TOUCH-B | Preserve touched coordinate through translating pinch, discrete zoom and double-tap; skip unavailable levels; retain recent zoom tiles in existing bounded cache | map_geometry_and_direction, map_ui_navigation |
| MEM-A | Avoid idle credit scratch; keep static RAM gate; release provider configuration and heap-backed spatial index on final exit after admitted work drains; no extra tile buffers | pmtiles_raster_provider, map_raster_decode_and_cancellation, linked memory report |
| MEM-B | Cancellation/reopen while index/tile work is admitted; independent fresh state; existing SD generation and provider worker ownership | pmtiles_raster_provider, map_ui_navigation, map_onwatch_search_builder, map_simulation_navigation |

Zoom is still discrete; no animation or extra preview tile allocation is imposed
on the display pipeline. Remote transient failures retain existing Retry behavior
rather than permanently caching a lower-detail tile. Local permanent misses use
at most two stationary rechecks, including wholly empty views. Local prefetch
remains forbidden when a provider with a URL is configured. The first open after
a final Maps exit rebuilds the live spatial index from the persistent catalog;
secondary screens retain it. No boot-time scan is introduced.

## VAL-A — Offline Maps, GSI2 and RG2

Use a backed-up card with separate World z0–5, USA z6–8 and North Carolina
z9–15 collections; store known fixture coordinates privately. Start with Internet
Off, Wi-Fi Off, and GPS Auto. Do not use sensitive personal addresses in logs.

1. Boot with and without the card; open Maps and wait for explicit discovery.
   No reset, unsolicited network, or mount-triggered recursive index build.
2. Apply the three collections. Open at a known NC position and repeatedly cross
   z5/6, z8/9 and z9/10. Inspect z6, z7, z9, z10 specifically. Compare coverage
   with a desktop viewer of the same archives. Note exact zoom and whether the
   result is exact, lower detail, missing or unreadable (no GPS coordinates in
   shared diagnostics). A malformed tile must not masquerade as a valid blank;
   valid absence and incomplete data need not be fabricated.
3. Pan 10 times across tile boundaries and back; pinch around a noncentral
   landmark, translate two fingers, lift one finger first, double-tap the
   landmark, and use zoom controls. Check system-edge swipe, destination tapping,
   long press, polar and antimeridian views. No unintended destination/navigation.
4. Compare first-visible and complete-viewport timings (Map Debug) for cold open,
   cached pan, reverse pan and zoom thresholds. Use five repetitions per case.
   If a view legitimately lacks data, mark full-fill measurement N/A rather than
   counting it as a success.
5. Build a small GSI2 index from a vector PMTiles archive on the watch, then
   pause/resume, reboot/resume, and test SD handover. Independently install an
   OSM PBF-generated GSI2 file. Test known addresses, partial street names,
   POIs, personal/imported results, missing/no-index and corrupt-index messages.
6. Install a compatible RG2 file, navigate a known road route with GPS Auto and
   Internet Off. Confirm native route vs direct bearing, walk/cycle/drive
   profile, preview, save/load/delete, manual/native auto recalc and arrival.
   Verify missing RG2 yields a useful error without a forced remote request.

## VAL-B — Independent provider integration

Use a controlled LAN/self-hosted server, not a public default service. Configure
Map Provider, Search Provider, Routing Provider and a test Map Profile independently.

1. With local PMTiles selected, configure remote XYZ PNG/MVT or remote PMTiles
   with a verified TLS endpoint. Exercise Offline, Auto and Online, cache enabled
   only with permission, cache clear, local fallback and provider unavailability.
2. Search a known synthetic query using CALLISTO JSON remote search. Confirm
   Offline blocks Online only; Auto prioritizes local results; Online merges
   local and remote results; Personal and Imported remain local. Test timeout,
   malformed response, no results and cancellation.
3. Route against Valhalla's full /route endpoint using synthetic origin/destination
   and via points. Check walking/cycling/driving costing, maneuvers, preview,
   cancel and no route. Repeat with the existing CALLISTO JSON service.
4. Check Wi-Fi Off, Internet Off, denied private HTTP, TLS failure, locked
   Vault, wrong exact-origin reference, and authenticated cache exclusion.
   No silent security fallback or credentials, private locations or queries in logs.
5. Save/switch/reapply a Map Profile, reboot and verify provider choices,
   collections, route engine, preferences and Vault references persist.
6. Repeat with SD absent, private numeric IPv4 local-only policy explicitly
   allowed where applicable, and Wi-Fi Auto. Verify temporary leases release
   after cancellation/exit and the root Maps tool remains the only task row.

## VAL-C — GPS, navigation, resources and long-run acceptance

1. Under the same sky conditions, compare five GPS TTFF/navigation-ready trials
   each with aid on/off and short/long receiver off. Verify last-known location
   appears promptly without falsely indicating a live fix. GPS Off remains off.
2. Navigate a known test route; walk off route, recover, then temporarily lose
   GPS. Verify no stale guidance, preserved route, explicit manual recalc and
   native-only opt-in automatic recalc; cancel must release navigation hold.
3. Repeat open/pan/zoom/search/route/close 20 times. Record free internal DRAM,
   largest internal block, PSRAM free/largest block, worker stack headroom,
   allocation failures, SD queue failures, and resets after workers drain.
   Confirm no monotonic resource loss. Test exits with index, tile, search,
   build and route work pending. Reopen after completion; no stale payload.
4. Test USB handover, SD eject/remount and Panel activity during browsing;
   accepted work drains cooperatively, no concurrent FAT/raw ownership.
5. Exercise Smart Power, screen off/on, lock, manual blank during navigation,
   GPS Auto/Off and ordinary browsing. Record wake latency and receiver state.
   Measure current/energy under matching brightness, radio and GPS conditions
   via a suitable instrument; do not infer battery life from timer periods.
6. Run 30–60 minutes of representative mixed use; compare known data before/after,
   review sanitized diagnostics and crash history. No reset, corruption or
   unexpected network requests; repeat longer before a release claim.

## Recording sheet (one row per test run)

| SHA | Board/build | VAL case | Cold/warm | First tile ms | Full fill ms | Min internal free/largest | Min PSRAM free/largest | SD failures | Result/notes |
|---|---|---|---|---:|---:|---|---|---|---|
| | | | | | | | | | Not run |

Run existing firmware and simulator workflows including addon SDK memory
checks; verify normal and SDK firmware separately when those workflows are
enabled. Regression baseline 3eb979d had green addon-contracts workflow; these
new changes require a fresh build. Local desktop PMTiles/OSM conversion tests
can run independently. No physical watch acceptance or performance gain is
claimed until measurements are recorded.

## Recovery after a Maps initialization panic

The storage owner initializes folders at mount or on explicit SD Manager
request; opening Maps no longer repeats that repair. The viewer starts the
index only after initial UI construction. Track/waypoint collection selections
are excluded from the basemap index, and an empty track collection needs no
published overlay geometry buffer.

- From Diagnostics → Crash History → Maps recovery, confirm **Deselect Tracks**
  with SD unavailable. Reboot, mount SD, open Maps and verify other selections
  and provider settings remain. Confirm no GPX or waypoint files were removed.
- If necessary, repeat with **Deselect all collections**. Re-select a known
  working basemap first, then an empty Tracks folder, then a small valid GPX.
- Reopen after removal of the last GPX while its parent collection is selected.
  Check Diagnostics for a panic, and verify clean SD eject/remount. Record the
  UI and storage breadcrumbs and UI stack high-water mark if a panic recurs.

### Overlay scan isolation

Collection discovery uses one read-only directory iterator on the mounted SD
drive (rather than opening every file) and a lazy PSRAM worklist. The scan
retains the eight-level/2048-directory limits, adds a 32768-entry bound, and
marks incomplete results as truncated. Archive headers are inspected only
after directory discovery has finished. No extra task or larger task stack
is reserved. Cancellation and generation checks stop overlay work promptly.

If opening Maps still panics, select **Pause overlay scan** in Diagnostics →
Crash History → Maps recovery, reboot, mount SD if necessary, and open the
existing basemap selection. This is a persistent diagnostic switch, not a
reset of the collection selections; live track, waypoint groups, basemap tile
loading and recordings are unaffected. After the basemap test, select
**Resume overlay scan** and repeat with an empty Tracks folder and a small GPX.
Check both the UI and storage stack readings and the new storage stage name
after any abnormal reset. Do not infer a confirmed cause from a breadcrumb.

### Saved waypoint collection isolation

An empty selected Waypoints root must load without reading the editor-only
virtual Default group. A real committed Default, its recoverable backup, or
legacy waypoint dataset remains visible. The viewer snapshots its collection
and live-group selection into a storage job; only the UI publishes projected
points from that job, after matching collection revision, media generation,
Vault epoch and cancellation token. Leaving Maps or locking cancels the job and
clears private point buffers. No new task is created.

Test map tiles alone, then Tracks, then an empty Waypoints root; repeat with one
saved group, a Vault-protected group and an active editing group. Use the new
**Deselect Waypoints** recovery action if necessary without losing tracks or
basemap choices. Verify ordinary standalone Default editing still works.


### Download Map Data page and startup recovery

A panic reported in Map Manager while opening Download Map Data showed idle
storage and 1368 bytes of recorded UI stack headroom. The full profile and
collection scratch records in the nested LVGL paths are now PSRAM-backed,
including profile save/apply/details and provider settings. This is a
stack-risk correction, not a confirmed backtrace diagnosis or hardware result.
The Download page records entry and render checkpoints before loading
preferences or constructing widgets. A specifically attributed page panic
quarantines the download operation rather than the whole Maps tool.

On a backed-up card, open the Download page repeatedly before configuring a
URL (with and without mounted SD), edit then cancel fields, return to the Map
Manager, and repeat after saving a valid test configuration. Confirm opening
does not start a radio or initiate a transfer. Check profile details, apply,
and provider edits; verify existing collection selections and file rules are
preserved. Test an explicitly started transfer separately under the existing
network and SD policies. Record UI stack headroom and crash history.
If an early boot panic persists, capture the latest startup-stage breadcrumb
and serial exception/backtrace. Do not repeatedly retry a quarantined page.
