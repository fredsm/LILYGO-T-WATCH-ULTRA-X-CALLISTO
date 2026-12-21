# GPS and API tools

The GPS radio page and Tools > GPS are the same dashboard. The Tools entry replaces Car and the standalone UDDA tracker. Existing layouts with old tool names simply ignore those names; use GPS and API Tools instead.

## GPS ownership
The main-task GPS manager holds independent leases for Manual, Car Finder, Map, Waypoints, Track Logger, Meshtastic location sharing, and ADS-B. The first lease starts the rail and UART; the last release powers them down. Native consumers use generation-checked snapshots and fresh fixes (under 5 seconds, at least four satellites). GPS OFF (including Quick Controls or Task Manager) stops all leases and revokes mesh position sharing. Screen-off pauses foreground navigation leases until wake and stops ADS-B sessions; explicit Track Logger, Manual and opted-in Mesh leases remain active. The add-on SDK continues to read cached samples without acquiring the hardware.

## GPS diagnostics
GPS Status and the radio page share the same UI. GPS Details is a secondary scrollable screen with checksum-validated GGA/GSA/GSV/GST diagnostics, reported visible/used satellites, strongest 16 C/N0 values, HDOP, first GGA fix time and UART counters. Horizontal standard deviation is derived from GST only; unavailable fields are not estimated. This is passive NMEA monitoring; no receiver configuration, assistance, power policy, or network changes. Back returns to the original GPS page. Signal reports are deduplicated within a talker; mixed GN reports can overlap other talkers.

The UART parser keeps essential fix-quality, TTFF and accuracy state in
internal RAM. Its optional GSV visibility/signal table is allocated once
in PSRAM before the parser task starts and shared with the exclusive
UI fallback. If that allocation fails, only visible-satellite counts and
signal details become unavailable; fix metadata and navigation remain
operational. No internal-heap fallback is used.

## Persistent location history
The central UI-owned service stores one reliable last-known timestamped location in the existing versioned NVS blob, independent of the SD track logger. Legacy multi-record blobs expose only the newest valid entry and are collapsed on the next successful save. The first qualifying fix in each session is saved; movement of at least 100 m and a minimum 60 s write interval replace the checkpoint; five minutes stationary refreshes it. Shutdown can save a changed reliable fix. Requires fresh coordinates/time, at least four satellites, HDOP <= 5 and no reported 2D/no-fix on hardware. GPS Details > Location History opens the checkpoint in Maps. Disable clears it; Clear suppresses writes until the next GPS session. Existing legacy /Meshtastic/last_fix.txt is no longer read or written; it is not automatically deleted or imported. NVS is local, not encrypted by this feature, and does not change the live fix policy. No continuous history is recorded unless Track Logger is active.

## GPS tools
* Car Finder saves a parking position. Once saved (or restored from history), the normal view is passive and releases the Car GPS lease. Find Car explicitly acquires GPS and displays distance and direction, and Back returns to the saved view. Map retains the existing explicit Maps navigation action; Clear does not start another receiver session. Update on the saved view acquires GPS for an explicit new save without replacing the current location prematurely. Opening the empty parking view still acquires GPS for Save. Other consumers and configured warm retention are unchanged.
* Maps uses local SD tiles at /map/z/x/y.png and cached location when no live fix exists.
* Waypoints holds up to 128 named positions per group under `/maps/mapsdata/Waypoints/*.csv`. Default starts empty until first save; old unidentified files are never imported. Group CSV accepts version 1 and version 2 `#CALLISTO,WAYPOINTS,` metadata rows for numeric/alphabetic sequence counters. Version 2 adds UTC seconds as the fourth field (0 if unavailable); version 1 stays readable, and is upgraded only when a group is successfully saved. Undated locations remain usable in normal Maps but are excluded from future playback. Names remain limited to 24 characters. The active editing session has no independent GPS lease; every point is persisted immediately. Maps can select individual groups or the folder, with a 512-point PSRAM cache, projected coordinates, and density-aware labels. Search streams groups and retains the normal result budget. The shared Waypoints Vault key policy applies to all files; group-wide key changes after creation are blocked rather than allowing a downgrade or stranding plaintext groups.
* Track Logger starts only on request and retains its GPS lease across screen changes, lock and display blanking. The 1/5/15/30 s sampling deadline runs independently of receiver updates on the UI service tick. The newest eligible unrecorded fix can be sampled at the deadline even during a temporary internal fix loss, with its original acquisition time (watch UTC estimated using monotonic fix age; external provider UTC when available). Already recorded fixes are never replayed. Fresh observations less than 3 m from the last stored position are skipped before both the pending SD buffer and the live Maps geometry; the sampling deadline still advances. The first point and actual segment boundaries bypass the movement filter, and gradual movement accumulates against the last stored position. An authorized unpaused Stop likewise captures the most recent eligible unrecorded observation (even below 3 m and before the deadline) with its acquisition timestamp, without redrawing live geometry or duplicating an already recorded fix. No fix is fabricated if none was available. A cached unchanged position is not duplicated at a missed-fix deadline. Pauses, source changes and gaps of at least 15 s between eligible fixes break segments. A bounded 256-entry PSRAM buffer plus eight reserved manual-pause entries and one reserved terminal record receives samples immediately; every 60 s, or when full/stopping, immutable batches of at most 64 records append checksummed blocks to /maps/mapsdata/Tracks/.recording.trk through the storage worker. RAM records are reclaimed only on acknowledged completion. Under queue pressure recording continues until the buffer fills; then it reports the stall and starts a new segment when recording resumes. Stop drains batches before native track publication; controlled shutdown services the same pipeline before storage admission closes. Accepted write failures retain unconfirmed RAM and stop recording; explicit Recover validates the journal identity, acknowledged-prefix checksum and complete ambiguous blocks, publishes the durable portion (recovering only a torn tail), and writes the remaining RAM into a new part. No blind re-append. Sudden power loss can lose uncheckpointed RAM and persistent SD failure prevents a guarantee of final save. If a valid journal cannot be verified, the pending RAM remains blocked for recovery rather than writing duplicates. Each new native part rotates at 8,000 recorded GPS points (pause metadata does not count), with the existing 65,536 wire-entry format limit retained for reading and recovery. Rotation does not end the recording; the saved path remains native and GPX is an explicit export. Parts use unique UTC/undated names and are accessible through Track Logger History and Map Collections. No network access is involved. Legacy /gps_tracks.csv can be converted on desktop using tools/convert_tracks.py (original retained, no fabricated timestamps).
* A local stationary reminder is independent of track samples and SD writes. After 15 minutes of fresh, usable GPS observations within 3 m of a fixed anchor, it offers Pause (resume in Track Logger), Stop (normal asynchronous finalization), or Cancel (continue recording without another reminder for this stationary episode). Movement of at least 3 m, a source change, a gap of at least 15 s, or pause/resume starts a new observation interval. The reminder is deferred while the display is off, locked, in a motion glance, or showing sensitive content, a keyboard, another top-layer modal or active touch; it never wakes or unlocks the watch. A separate stationary anchor, observed from the same GPS fix and UI tick, invokes the normal Stop path after 60 minutes within 10 m. Movement between 3 and 10 m resets only the reminder; movement of at least 10 m, source changes, fix gaps and pause/resume reset the auto-stop episode. Cancel never affects auto-stop. No second scheduled timer, task, or GPS lease is introduced. Finalization uses the existing storage pipeline: the one-time result notice reports success only after acknowledged publication, otherwise it directs the user to Recover. The result defers on the same display/privacy conditions and is retained in RAM until acknowledged. No track format or checkpoint change.
* Track Logger presents a full-width primary Start, Stop, or Recover action according to recorder state. Pause/Resume is shown only while recording; the interval selector is hidden while recording, saving or awaiting known recovery. Start is unavailable while finalizing or when an interrupted journal requires recovery. A bounded, read-only Storage Manager job checks the native and legacy journal paths on tool entry, media change or return to idle; no periodic SD scan is performed. Unconfirmed SD reads expose Retry SD check rather than assuming a journal is missing. Pending RAM recovery remains available even if the media must be remounted. The probe does not acquire GPS or change recorder/Task Manager state.

## Mesh privacy and API tools
Meshtastic Configuration separates identity announcements (default on), device telemetry (default off), and GPS sharing (default off). Old broadcast settings are not migrated to active location sharing. Location sharing acquires GPS only while mesh is active and answers position requests only when opted in with a fresh fix. The Once interval sends a single broadcast and releases its lease; it is not restored at boot.

API Tools groups the existing T-Dongle-C5 LAN client and ADS-B Radar. ADS-B does not start on opening the page: START authorizes the request to opendata.adsb.fi containing the current GPS location. STOP, screen exit, or screen-off stops further polling; an in-flight HTTPS request may finish during cleanup. ADS-B requires a trusted PEM CA certificate (or chain, maximum 4096 bytes) at /adsb_ca.pem on the SD card, a valid clock, and Wi-Fi. The server certificate and hostname must verify; no insecure fallback or redirects. Obtain the appropriate trusted CA from its official source, not from an unverified server response. No certificate is bundled, and live TLS connectivity has not been tested on the watch.

## Offline map packs and direct navigation
Open Tools > GPS > Maps. All images are read directly from SD; there
are no downloads, Wi-Fi requests, or external routing services on the watch.

* The map is north-up. Drag to pan in any direction; +/- selects an installed
  zoom level, and the GPS button follows the live fix. The center crosshair
  marks the exact position used by **Pin center**.
* **Pick point** enables a destination tap. Panning does not choose a point;
  tap the map after panning, or use Pin center. **Clear pin** ends guidance.
  Physical Back returns to GPS; ordinary drags do not leave the map.
* A yellow target marker and straight map line show GPS-to-target guidance.
  The badge shows distance, true-north bearing/cardinal direction, and a
  north-up arrow. Above 3 km/h with valid GPS course it also shows the
  relative turn toward the target. Under 15 m it says Near target; this is
  approximate, not a guarantee of arrival. Without a fresh fix it displays
  Waiting for GPS fix instead of using stale position. The temporary pin stays
  in RAM while browsing/reopening; use named waypoints for permanent storage.
* Opening a saved waypoint or car location on the map also sets the target.
  GPS ownership remains foreground-only, including pause on screen-off.
* This is **direct distance and direction**, not road or trail turn-by-turn
  routing. Maps are visual context; the line does not account for roads,
  access restrictions, terrain, water or obstacles.

### Prepare SD map storage
If you already have licensed/authorized 256x256 PNG XYZ tiles, put them in
`/map/<zoom>/<x>/<y>.png` on the SD card (zoom 0–18). Folder names are
decimal; Y increases southward. Only the currently visible tiles are decoded.
An optional `/map/center.txt` contains latitude,longitude (one line); it
enables the **Region** button for jumping to the installed map even without GPS.
The map skips absent zoom folders and indicates when the view has no tiles.

For an existing local raster PNG MBTiles archive, use the included desktop
Python 3 converter (standard library only):

```sh
python scripts/export_offline_map.py area.mbtiles map --min-zoom 10 --max-zoom 17
```

Copy the generated `map` directory onto the root of the SD card, using USB SD
mode or a card reader. The converter flips standard TMS rows into XYZ, checks
PNG tile headers and checksums, copies source attribution metadata, generates
the region center, and refuses to overwrite an existing output directory.
Specify `--center LAT LON` if the archive lacks a useful center. It accepts
PNG raster MBTiles only, not vector or JPEG packages. Obtain map data from a
provider or generator that permits offline use; keep its required attribution
and license with the map. No map data is bundled or downloaded automatically.

### Maps provider foundation (Phase 1)
The legacy PNG provider owns directory discovery, region metadata, validated XYZ paths and tile existence checks. The UI retains viewport, markers, LVGL image validation and navigation. Provider calls are synchronous and require a caller-held StorageAccess; no new worker, cache or network access is introduced in this phase. Screen unload detaches tile sources; the shared storage manager retains ownership of the LVGL image cache and USB handoff. The stable catalog reference remains `tool:gps/map`.

### Maps asynchronous raster engine (Phase 2)
Visible tiles are loaded through the existing low-priority Storage Manager FIFO. At most one job is outstanding; the UI owns the viewport and a 12-entry LRU of RGB565 buffers (128 KiB per tile, maximum 1.5 MiB). The decoder has a 512 KiB input limit and 2 MiB temporary allocation budget, uses only PSRAM for large hardware allocations, validates PNG chunk CRCs and exact 256x256 dimensions, and composites transparency against black. The pinned stb_image PNG-only decoder has a local stack-to-PSRAM zlib-state patch. No LVGL calls occur on the worker. UI polls completions at 50 ms, prioritizes the center, pins visible tiles, caches missing/invalid tiles, retries transient errors after two seconds, and rejects stale viewport/session/media results. Screen unload, screen-off and media changes detach image sources before dropping cache entries. Existing directory metadata discovery is still synchronous on entry/media changes; tile reading and decoding are asynchronous on hardware. Simulator supports deterministic deferred jobs. An in-flight read/decode may finish before cancellation is observed; no new job starts until it drains. SD job time and stack high-water diagnostics require physical validation, especially with simultaneous Track Logger usage.

### PMTiles raster provider (Phase 3A-C)
Install a standard PMTiles v3 archive at `/map/region.pmtiles`. The watch supports PNG tiles with none/gzip tile compression and none/gzip internal directory compression, at zooms 0–18. The existing XYZ `/map/z/x/y.png` tree remains supported and is consulted when an archive is missing a tile or its archive lookup is invalid/unsupported. The visible zoom range is the union; a valid archive center takes precedence. Archive reads use the existing SD worker and generation guard, and all decoded imagery uses the Phase 2 cache. Directory input/output is limited to 512 KiB, entries to 16,384 and lookup depth to four. Each lookup currently opens the archive and decodes the required directories; directory caching is a future optimization. Gzip accepts a single member with CRC/size validation. The default path is intentionally fixed until Map Manager. JPEG, WebP, vector rendering, metadata attribution UI and split archives are not implemented by this stage.

### Split PMTiles archives (Phase 3D)
Run `python scripts/split_pmtiles.py region.pmtiles /path/to/SD/map` to split a standard archive into 1 GiB parts. Transfer `region.pmtiles.parts` and all numbered `region.pmtiles.000` etc. files together; remove any old unsplit `region.pmtiles` first (the normal file takes priority). The manifest contains `PMTSPLIT1`, the part size and total logical size, one per line. Up to 128 parts are supported. The reader validates lengths and transparently crosses part boundaries using 64-bit logical offsets and FAT32-safe physical seeks. The format does not alter PMTiles bytes. Missing parts cause archive rejection and XYZ fallback. No on-watch splitting or multi-region selection yet.

### Vector tile foundation (Phase 3E, initial)
`map_vector_tile` is a bounded, allocation-free MVT protobuf visitor with borrowed layer/feature spans and validated point, line and polygon command streams. It validates packed tag indexes, coordinate bounds, command counts and polygon closure. It does not yet render vector tiles, resolve style attributes, or enable MVT archives in the Maps provider. Those are separate integration steps.

### Built-in MVT rendering (Phase 3E)
MVT type-1 PMTiles with none/gzip compression now load through the same worker as PNG. A bounded software renderer fills polygon rings with even-odd holes, clips lines before rasterizing, and draws POI markers into a 256×256 RGB565 buffer. The built-in style recognizes common OpenMapTiles layer names and road class/highway attributes (including paths). Malformed tile payloads fall back to legacy PNG. Rendering uses fixed scratch allocations and a per-tile work limit. Custom style sheets, JPEG/WebP and arbitrary vector schemas remain unsupported. Directory caching, attribution extraction, physical-device performance and broader real-world archive compatibility remain to validate.

### Directory cache (Phase 3F)
The map worker retains up to six decoded PMTiles directories (including roots and leaves), with a combined 512 KiB PSRAM budget. Cache hits avoid SD reads, gzip decompression and directory parsing. Cache identity is the storage media generation and tile request epoch; cancellation releases cache memory after the outstanding job completes, and map reopen/remount invalidates entries. Archive files must remain immutable while a map is open. Replacing an archive requires closing Maps or remounting SD. This is distinct from the decoded RGB565 LRU cache. Direct diagnostic calls should run outside an active map worker session.

Split-file validation now scans all parts once per worker cache session; later requests recheck the manifest and the lengths of each part they actually read. Direct metadata inspection still validates all parts. Directory allocations use the actual encoded entry count instead of the maximum possible count. A cancelled worker releases the directory cache before signaling completion, including when the screen is no longer polling.

### Layers

Open Maps > menu > Layers to control features within a single PMTiles
archive or across multiple vector sources. Map Manager still controls whole
archives, their priority and overlays. The nine groups cover water, land and
parks, buildings, boundaries, roads and rail, street names, places, trails,
and POI markers. Street labels start at zoom 12. Place markers and their names
share a switch. These switches do not edit raster imagery, route guidance,
track overlays or saved places.

The vector selection is global across map profiles. Apply saves one mask under
maps-ui/vector-groups and drops the displayed tile images once. Back or
Cancel discards the draft. Vector changes need no collection reindex.

The same screen lists GPX, GeoJSON, KML and PMTiles files assigned an overlay
role in the selected collections. Hidden files remain available. The background
overlay scan supplies the names, with six switches per page. Visibility shares
the per-file rule in Map Manager > Map Collections > Manage Files. Applying
geographic changes reloads the overlay scene. A tiled overlay change also
refreshes the spatial index. End active trail guidance before changing overlays
because its line indices refer to the current scene.

The worker recognizes common OpenMapTiles and similar names. It tries
name:en, name_en and name, in that order. Labels use a small uppercase
bitmap alphabet with digits, spaces, dots, apostrophes and hyphens. Unsupported
strings, names over 20 characters and labels crossing a tile edge are skipped.
A tile can contain up to 12 non-overlapping labels. Placement is local to
each tile. Archive-specific schemas may require additional mappings.

### Vector rendering efficiency
The renderer parses and classifies a tile once, then draws the collected feature spans in stable style order instead of reparsing protobuf for each paint pass. The temporary PSRAM draw list is bounded to 16,384 recognized features and sized from the encoded input. Each layer indexes common attribute keys and every sixteenth value in the
polygon scratch buffer. The renderer stores only drawing data and links
features by paint pass. It validates geometry during parsing and streams
validated geometry directly to the painter. Spans borrow the input tile until rendering completes. Over-limit tiles are rejected without publishing partial pixels.

### Map credits
The worker reads top-level PMTiles JSON attribution (including gzip) and legacy `/map/attribution.txt` attribution lines. Credits are combined and displayed in a small scrolling label; HTML tags are stripped, copyright normalized, and output bounded. Credits are cached for a request session and cleared on map close. Other non-ASCII characters and long attributions may be shortened; preserve the complete original metadata and license alongside map packs. No arbitrary HTML rendering or network requests.

### Map catalog (Phase 4A)
The catalog enumerates named `.pmtiles` and `.pmtiles.parts` archives directly under `/map`, deduplicates split manifests and normal files, and records archive size, type, zoom, center and structural header compatibility. The bounded catalog lists up to 32 entries. Archive names are safe basenames, not arbitrary paths. The selection is stored in the `map-catalog` NVS namespace, with `region.pmtiles` as the backward-compatible default and an empty selection reserved for XYZ-only. Catalog scanning is intended for the storage worker; UI and active provider wiring follow in Phase 4B-C.

### Active archive selection (Phase 4B)
The offline provider uses the persisted named archive; XYZ is the fallback for missing tiles and the sole source when selection is empty. Each async request snapshots the archive basename at submission. A completion for an old selection is discarded; directory and attribution caches include archive identity. A UI selection change must clear the decoded viewport cache before refreshing. Missing or unsupported selected packs do not silently choose a different region. Existing default `region.pmtiles` remains supported.

### Folder-based scope (revised Phase 4C-D foundation)
A persisted versioned scope contains one primary `/map` folder, up to seven additional folders, a default Vector basemap preference and configurable overlap ordering. Discovery is bounded to 128 supported file identities, eight nested levels and 2,048 visited folders; split parts are deduplicated by manifest basename. GPX, GeoJSON and KML are discovered as overlay identities only. Root XYZ zoom directories are excluded from folder browsing. Parent/child selection is deduplicated, primary membership retained, and unavailable folders reported. The existing single-archive mode remains active until scoped provider/UI integration is complete. Scan and folder listing APIs require a storage lease and are intended for the worker.

### Folder manager UI
Tap the Maps coordinate badge or long-press Region to open Map Manager. Browse folders using paged child listings and Parent folder; choose primary and additional folders, inspect discovered layers and cycle basemap/overlap preferences. Apply persists the draft; Back discards unapplied edits. All directory listing and recursive discovery runs on the storage worker. The scoped tile provider is not yet connected; existing archive loading remains unchanged until that integration.

### Scoped spatial index
Nested archive paths are validated under `/map`. Header bounds, including wrapped antimeridian bounds, and zoom ranges filter candidate tiles. Unknown/invalid bounds remain eligible rather than incorrectly hiding tiles. Candidates rank by preferred format, configured overlap ordering, priority, primary membership, coverage area and deterministic path. Spatial indexing is a worker-side foundation; tile-worker integration and user-assigned per-layer priorities follow. Root XYZ is eligible only when `/map` is in scope and raster is allowed.

### Per-layer settings (4E)
Layer identities use validated full paths. Sparse NVS rules default to enabled and priority zero; up to 128 overrides are persisted. Manager lists vector/raster archive type from header, and overlay format; lists are paged eight at a time to bound LVGL allocations. Toggle and priority edits are draft settings until Apply. GPX/GeoJSON/KML rendering is deferred to Phase 6. Scope and rule persistence are separate NVS writes; a failed second write may leave rules saved, which should be made transactional in subsequent profile work.

### Scoped tile worker (4F)
Applying scope settings invalidates the viewport and asynchronous index revision. The storage worker builds the selected-folder metadata index once per scope/media generation and publishes a small metadata summary to the UI. Each tile ranks the compatible candidates and tries them in order, including fallback after malformed decode. Strict format modes exclude other formats; root XYZ is only allowed if root is selected and raster permitted. The existing single-archive mode remains the migration fallback before a scope is saved. Obsolete pan requests no longer invalidate the entire directory-cache session. The spatial index is a single bounded PSRAM allocation; multi-archive directory LRU and combined attribution remain follow-up work.

### Transactional settings and profiles
Map Manager Apply writes one checksummed NVS record containing scope and sparse layer rules; old independent records remain migration sources. Four named profile slots store the same record structure. Loading a profile changes the draft, not the active map, until Apply. Profile saves and deletes are independent of active settings. Records are dynamically allocated and bounded; storage capacity failures are surfaced. The multi-archive directory LRU has six slots under the unchanged 512 KiB aggregate payload limit. Visible tile credits are deduplicated by text.

### Map pack management (4H)
`/map/inbox` is a staging directory excluded from recursive root map scans. Import moves a compatible verified archive into a selected existing folder, without copying large files or overwriting. Rename/delete operate on logical PMTiles packs, with exclusive storage ownership. Split rename hides source manifest before moving parts, publishes destination manifest last and attempts rollback on failure. A power loss is not fully transactional; a hidden `.moving` manifest indicates manual recovery is needed. Delete removes the manifest first and then its validated numbered parts. Inspect validates header, component sizes and root directory references, not all leaf directories or tile payloads. Broken/incomplete split packs require manual SD Manager cleanup.

### Phase 4H UI and regression coverage
Archive details are available from the paged layer list. Management jobs use the generation-checked exclusive maintenance queue; inspect uses an ordinary read lease. Delete requires confirmation; rename uses the shared keyboard. Stage compatible packs in `/map/inbox` (create it through SD Manager if missing); import moves into the draft primary folder. Folder selections cannot target the inbox through the manager. After filesystem edits the map index is invalidated; renamed draft layer rules are transferred and saved on Apply. Existing saved profiles retain their original paths and may need editing after file changes. Regression coverage includes normal and split import, no-overwrite, inspection, rename and deletion. Full payload validation, power-loss recovery of partial moves and physical SD performance remain outside this phase.

## Phase 5A — Connectivity foundation
Offline is the default, Auto will prefer selected local maps, Online will prefer configured remote tiles with local fallback. Connectivity is global, independent of folder profiles. The first online provider contract is explicit HTTPS XYZ PNG with configured attribution and zoom bounds; there is no built-in external endpoint. URL templates require exactly one each of {z}, {x}, {y}; credentials, query strings, redirects (transport phase), and insecure protocols are excluded. Map Manager saves connectivity separately from folder settings. This phase introduces configuration and tests only, not network requests.

### Phase 5B — HTTPS tile transport
One optional background task retrieves compressed PNG bytes, never calls SD or the shared image decoder, and transfers ownership through a release/acquire completion mailbox. The task uses RadioJob::Maps and a temporary Wi-Fi lease, checks global network/radio policy before connection and throughout transfer, logs destination metadata through network_access_url, and uses the platform verified TLS bundle with redirects disabled. HTTP 200 requires known content length 45–524288 bytes and PNG signature; full PNG verification/decoding remains the existing serialized decoder's responsibility. HTTP 404/410 are missing, 429/5xx retryable. Per-I/O timeout 3s, transfer deadline 15s (blocking calls and Wi-Fi connection can extend actual completion). Cancellation is cooperative, and results are discarded if policy is revoked before polling. Simulator does not contact external servers. Integration into viewport, rate limiting and persistent cache follow in 5C–5E.

### Phase 5C — source coordinator and SD-independent online viewport
The source coordinator retains one logical in-flight tile, orders offline/online attempts by connectivity mode, and tries the other eligible source once after failure. Network denial falls back locally; transient failures remain retryable. Online raster is excluded by Vector-only and None. Online zoom coverage extends the local zoom mask and works without SD. The HTTPS worker optionally decodes after closing its Wi-Fi lease using the existing PNG decoder's new nonblocking atomic lease, shared with gzip decoding on the SD worker. This replaces the earlier plan to decode on the SD queue, which cannot run without mounted media. No decoder concurrency or duplicate scratch arenas. Cancellation drains stale results and cache resets on media/policy changes. Persistent cache and more complete network lifecycle optimization remain for 5D–5E.

### Phase 5D — persistent downloaded tile cache
Opt-in cache permission is stored with provider settings (old settings migrate disabled). `/map-cache` contains at most 256 fixed hash slots and a temporary file, independent of installed archive folders. Each slot includes full provider template, attribution, coordinates and payload length, so hash collisions replace entries rather than serving wrong tiles. Writes occur only after successful PNG decoding, through the generation-checked SD worker; temporary write/rename prevents partially written entries being read. Auto uses local then cache then network; Online uses cache then network then local; Offline uses local then cache without network. Cache requires a configured provider and raster permitted; disabling cache also disables reads. Strict conservative HTTP policy persists only responses without explicit Cache-Control/Pragma/Expires/Vary metadata; freshness/revalidation for those headers is deferred. This is a direct-mapped replacement cache, not LRU; max payload 128 MiB plus headers and one temporary tile. Manual clearing API is available; UI maintenance and end-to-end tests follow.

Map Connectivity exposes a confirmed Clear downloaded tile cache operation, using the exclusive generation-checked maintenance queue. This removes only the fixed cache slots and temporary file, not PMTiles. Regression tests exercise opt-in persistence, provider/attribution/coordinate isolation, oversize rejection, offline cache rendering, strict raster exclusion, cancellation and clearing. Cache writes are best-effort; failed persistence does not prevent displaying a fetched tile.

### Phase 5E — bounded network sessions
The HTTPS worker owns one temporary Wi-Fi lease and reuses an ESP HTTP client across consecutive requests to the configured provider. Session limits: 2.5 seconds idle, 45 seconds elapsed between requests, or 12 requests; active blocking calls can extend cleanup. One outstanding tile remains the limit. Failed HTTP/transport requests close the client and lease. Full source cancellation stops the session; pan cancellation only cancels the obsolete tile. Screen unload, lock, screen off and policy revocation stop or drain network work; no background prefetch. An atomic admission gate serializes task retirement with UI publication. Network policy is checked per request, and the verified TLS configuration remains mandatory. HTTP connection reuse is best effort, dependent on server keep-alive. Live device and session stress testing remain required.

## Phase 6 — overlays and lightweight route following
6A: compact route geometry and distance/progress primitives. 6B: bounded streaming GPX track/route/waypoint import. 6C: GeoJSON and KML overlays. 6D: asynchronous overlay discovery/load and clipped viewport rendering independent of basemap. 6E: route selection, forward/reverse guidance, progress, off-route warning and return-to-trail direction. 6F: memory, malformed-input and device validation. Phase 8 retains graph-based automatic path calculation; imported route following never needs Internet. Route geometry uses E7 coordinates, explicit segment breaks, caller-owned cumulative distances, a maximum of 8192 points per route, wrapped longitude, nearest-segment projection and configurable lookahead. Initial progress uses global nearest segment; loop-aware progress continuity and off-route hysteresis are deferred to guidance integration. No disconnected segment is treated as a traversable path.

### Phase 6B — GPX parser
Streaming GPX reader uses a 1 KiB read buffer, bounded XML depth 24, maximum input 8 MiB, up to 8192 points, 32 tracks/routes and 128 waypoints per file. Distinct tracks and track segments preserve breaks. Coordinates are validated and names bounded to 63 printable ASCII characters; common XML entities decoded, non-ASCII names and unsupported entities simplified. DTDs, external entities and CDATA are rejected. Invalid or oversized input publishes no partial route. Caller owns the PSRAM point/output buffers; the parser allocates its own bounded PSRAM state. SD file wrapper uses a storage lifecycle lease; scheduling, scope selection and rendering follow in 6D. Elevation, timestamps and extensions are not retained yet. Oversized routes require desktop simplification.

### Phase 6C — GeoJSON and KML
Shared GPX geometry gains a boundary flag: polygon rings are outline-only and not navigable. GeoJSON supports Point, MultiPoint, LineString, MultiLineString, Polygon, MultiPolygon, Feature, FeatureCollection and GeometryCollection; coordinates are longitude/latitude, optional extra numeric dimensions ignored. KML supports Placemark Point, LineString, Polygon rings and MultiGeometry within Document/Folder; names can follow geometry. No external links, DTD, KMZ, gx:Track, CDATA, styles or HTML descriptions are loaded. GeoJSON/KML input capped at 1 MiB in PSRAM, unlike streaming GPX (8 MiB); geometry retains common 8192 points, 32 lines/rings and 128 waypoints limits. Unsupported GeoJSON geometry fails; unsupported KML elements are ignored. Polygon outlines require closed rings; no fill or topology validation yet. No partial output on detected malformed/limit errors. Overlay worker/UI integration follows in 6D.

### Phase 6D–6F — shared overlay scene and route guidance
Enabled GPX/GeoJSON/KML layers in the selected scope are loaded through a generation-checked storage job, primary folder first. The shared PSRAM scene is bounded to 16384 points, 64 lines/rings and 256 waypoints. A viewport draw pass clips wrapped line segments and emits at most 2048 visible segments, prioritizing the selected route. Waypoints are initially colored dots, boundaries outline-only. Trails picker selects navigable lines (not polygon rings), supports reverse/stop and highlights the active route. Guidance uses fresh GPS, a 30m lookahead, 35m/3-sample off-route and 20m/2-sample return hysteresis, and endpoint arrival checks; discontinuous routes do not announce arrival. Off-route bearing points to the nearest route position, not a computed traversable path. Scene and route selection are cleared on screen exit, lock/off and media changes. Overlay load errors are bounded and retries delayed. Simulator regression covers scoped layers, disabled overlays, clipped rendering, route hysteresis, arrival, reverse and stale generation cancellation. Limits are initial engineering choices. Real hardware frame-time, GPS accuracy, complex loop continuity, waypoint labels/selection, route persistence, graph routing and turn-by-turn instructions remain future work.

## Phase 7 — native map library and persistent indexes
7A introduces `/maps/mapsdata` as the user-managed collection root, `/maps/index`, `/maps/cache`, `/maps/inbox` as reserved managed locations, with existing `/map` archives, XYZ and overlays still readable. No automatic relocation/deletion; legacy scopes/profiles remain valid. Map Manager can browse both roots and select folders from either. 7B will replace primary/additional UI with collection multi-selection; 7C–7E persistent catalog and selection-specific index, incremental refresh; 7F zoom buckets; 7G diagnostics; 7H validation. The existing cache location `/map-cache` remains readable until a later cache migration. Optional desktop utilities never required for standard compatible files.

### Phase 7B — peer map collections
Scope version 2 preserves the version 1 binary layout for existing settings and profiles, but all selected folders are peers (up to 8), including a valid empty selection. Existing version 1 selections retain legacy semantics until edited. Folder rows toggle selection independently, browse rows allow descendants, and selected paths are removable directly. Recursive inclusion and de-duplication remain in scan_scope; selection itself never moves files. Legacy XYZ remains eligible only when /map is selected. Explicit apply atomically persists selection and layer rules; existing profiles remain readable. The next stages add persistent catalog and active index. Layer grouping, hybrid composition, virtual Online providers, remote PMTiles range access and full resumable downloads remain planned for 7H–7O.

### Phase 7C and 7D — single catalog and RAM selection

The only persistent archive catalog is `/maps/index/catalog.bin`. Older
`active.bin` files are ignored and left untouched. The storage worker
builds a RAM selection from the catalog, enabled collections and current
layer rules. Applying settings requires a successful RAM build. Legacy XYZ
metadata is refreshed separately. A full refresh covers both map roots.
A successful, complete scoped scan merges just the selected rows into the
catalog, retaining unrelated entries. Truncated scoped results never replace
the catalog. Direct discovery remains available on allocation failure.

### Maps performance and validation

The storage worker keeps three header slots, six decoded directory slots
within 512 KiB, and at most one extra tile payload of 64 KiB in PSRAM.
Directory eviction prefers leaves before roots. A nearby visible tile in
either direction can use the same open archive when the directory is cached
and storage and memory guards allow it. For two IDs sharing an identical
byte range, a small decoded payload can be copied without another SD read
or gzip decompression.
No open archive survives a job. A view/session or media change drops cached
data. Successful Panel and SD Manager map mutations signal the Maps UI to
invalidate its selection, without initiating a scan while Maps is closed.

When no configured online base covers a request and local exact matches
miss, the viewer can enlarge a parent up to three zoom levels away. Local
overlays are rendered at the requested zoom. Parent tiles carry a lower
detail credit. Archive Details checks up to three root branches, following
leaf pointers and parsing MVT or decoding PNG. Samples cannot prove that
every tile is intact. The Index Manager displays cumulative local timings.
Map Debug events include first visible and fully populated viewport time
measured from a change in the visible tile set, excluding startup discovery.

### Phase 7E — incremental discovery
Catalog v3 refresh rescans bounded directory names and checks ordinary file size, first/last 128 bytes and FAT modification timestamp (hardware). Unchanged metadata is reused, additions/replacements are inspected, removed paths disappear, unchanged catalogs are not rewritten. Split archives are fully rechecked for part presence and size on refresh. Force refresh bypasses metadata reuse. Sample fingerprint is not a cryptographic full-file identity: same-size internal changes with preserved timestamps/samples may require force refresh; map session/media generation still invalidates tile caches. No archive files are modified. Stats report reused/inspected/removed and elapsed time.

### Phase 7F — zoom buckets and geographic lookup
Runtime spatial index derives 19 zoom bitsets (304 bytes for 128 sources), iterates only set candidate bits and computes tile bounds once per request. Geographic and antimeridian filtering, type preference, priority, specificity and fallback order are unchanged. Buckets are rebuilt from the in-memory selection, never stored as authoritative state. Existing direct ranking callers remain supported without buckets. Regression compares bucketed and linear results and invalid tile coordinates.

### Phase 7G — Index Manager
Map Manager exposes a worker-backed Index Manager showing library and active draft counts, invalid/unsupported records, overlays, possible duplicate headers, reuse/inspection/removal counts, elapsed refresh and active build/load time, representative lookup microseconds, index byte sizes and zoom candidate counts. File detail list is paginated. Refresh and force rebuild never modify source files; temporary report is PSRAM and released when leaving. Duplicate detection is advisory only (size/header/type), never automatic suppression or deletion. Full PMTiles root validation remains available via existing Archive details / Validate again. Index results use draft selection and returning to Maps invalidates runtime index, which reloads saved selection. Physical performance measurements remain outstanding.

### Phase 7H — source rules and layer-aware index
Persistent v2 source rules add role (automatic/basemap/vector overlay/raster overlay), group 0 additive for overlays or 1–4 exclusive, opacity, order and display zoom limits. Legacy rule records migrate in memory; profiles retain their original selection. Active and catalog caches version-bump and rebuild. Alternative basemaps still choose one candidate per tile; matching bounds or partial fingerprints never prove duplicate content. Role-specific ranking allows complementary sources without duplicating basemap rendering. Hybrid preference is added for the next compositor stage.

### Phase 7I — map layer settings
Manage Files retains per-file enable controls for all supported formats. Expand File details on a tiled source to adjust role, priority, overlay group (0 additive, 1–4 exclusive), opacity steps, order and display zoom limits. Hybrid is available as a basemap preset. Changes remain draft until Apply, persist with collection/profile settings, and invalidate active index and tile cache through the existing manager return. Geographic files retain independent visibility; per-feature styles and opacity are not implemented for GPX/GeoJSON/KML in this stage.

### Phase 7J — bounded local hybrid compositor
Local scoped tile worker chooses one base source, prefers raster in Hybrid and adds one vector basemap as transparent features. Explicit raster/vector overlays compose in role/order sequence with opacity and exclusive groups. Maximum eight explicit successful overlays per tile. Vector overlay draws line/point passes only (no opaque land/water/building polygons), transactionally into one temporary tile. Raster blending uses decoded RGB565 (PNG alpha currently flattened against black, not true per-pixel alpha). Final tiles use existing cache; GPX/GeoJSON/KML remain viewport overlays and manager return reloads their visibility. Credits combined within bounded result buffer. Online tiles are not yet composited with local sources; 7K–7M will extend provider pipeline. Physical rendering performance and retry policy require validation. No new full per-layer cache.

### Phase 7K — online provider configuration
Two persistent provider slots, selected flags, XYZ PNG/MVT or remote PMTiles HTTPS URLs, attribution and zoom range. Slot 1 legacy configuration migrates without requiring re-entry. Provider 2 initially disabled. No URL credentials or redirects. Network access remains opt-in through connectivity policy. Runtime multi-provider fallback and remote transport follow in 7L–7M.

### Phase 7L — remote PMTiles range reads
Bounded remote reader reuses PMTiles header/directory parsing, gzip decoding and Hilbert lookup. HTTPS transport demands exact 206 Content-Range, content length, identity encoding and consistent strong ETag/total with If-Match; a server returning 200 is rejected before reading body. Maximum four directory levels and bounded per-section allocations. No remote directory cache yet; repeated tiles may repeat range requests. Server must provide strong ETags and support Range. Simulator tests exercise range grammar, hardware transport pending CI/device validation.

### Phase 7M — multi-provider retrieval
Source coordinator loads two slots, uses slot 1 connectivity as global mode, tries selected eligible providers in slot order, and falls back to local maps. XYZ MVT raw/gzip decoding and remote PMTiles use existing renderer. PNG cache remains format/URL/attribution isolated; MVT/PMTiles caching is deferred pending freshness/identity design. Online sources remain alternative basemaps, not hybrid overlays. PMTiles with unknown remote type requires both raster/vector allowed. No remote credentials or automatic provider probing.

### Phase 7N — map downloads
Background HTTPS worker downloads to a managed temporary file in 4 KiB chunks, checks free space, global Internet/Wi-Fi policy and media generation, rejects redirects/chunked/unknown length, validates PMTiles header/root or bounded overlay parser before publishing into a user-selected collection path. No overwrite. UI shows progress and supports pausing. Initial single-file limit 2 GiB; resumable transfer and split publication follow. Simulator does not open network connections.

### Phase 7O — resumable transfers and split archives
One managed pending transfer persists URL/destination/strong ETag/total in a sidecar. Resume derives offset from staged lengths, requires exact 206 range and matching ETag, and refuses changed or mismatched requests without discarding data. Files above 1 GiB stream directly into 1 GiB PMTiles parts (max 128), validated and moved by existing manifest-last pack import. Complete publication refreshes the library catalog; runtime index refresh follows on manager return. Progress uses 64-bit values via bounded atomic snapshots. Discard clears managed staging only. No automatic recovery of a power loss during final multi-file rename; manual SD recovery may be necessary. No history or credential headers yet.

### Phase 7P — regression and release checkpoint
Review hardens destination collision checks (including split components), reserves download-specific staging under inbox, uses exclusive storage ownership for final publication, confirms discard, and isolates provider retry backoff. Regression additions cover remote provider persistence, vector-only eligibility, URL/path validation and 64-bit Content-Range. CI and physical-device validation are still required. The remote cache is PNG-only; hybrid across remote/local sources, true raster alpha, full download history, Vault auth, robust power-loss publication recovery and end-to-end remote range fixtures remain follow-ups. No CI workflow configuration changed.

### Phase 7Q — shared XYZ PNG/MVT disk cache
Version 2 tile records isolate format, URL, attribution and tile key, and add payload checksum, stored UTC time and TTL. Raw or gzip MVT remains in original transport encoding; decode uses bounded gzip/render pipeline. Explicit opt-in, default freshness 24h without HTTP cache directives, max-age capped at 7 days, Age deducted, no-store/no-cache/private/Vary/Pragma/Set-Cookie reject admission. Expires-only responses conservatively not cached. Expired entries and invalid/backward UTC clock are misses even offline. Old cache format is disposable and ignored; 256 shared slots still bound data to roughly 128 MiB plus headers. No conditional revalidation or configurable budget yet; authenticated cache isolation follows 7V–7W. Tests cover policy, expiry, vector cache and decode. CI checkpoint remains end of 7U.

### Phase 7R — remote PMTiles range cache
First header range always establishes live strong ETag and total size. Subsequent root/leaf/tile ranges use bounded 64-slot disk cache (32 MiB maximum payload) and one 512 KiB PSRAM hot entry, keyed by URL/ETag/size/offset/length with checksum and freshness. Cache opt-in and response cache directives enforced. Clear cache removes range files as well. Header is deliberately revalidated every tile; offline PMTiles tile reuse requires a future archive identity manifest or tile-level record. Range cache is owned by network worker; memory released when session closes. CI/device testing pending.

### Phase 7S — common source configuration
Online slots use the same SourceRole and group/priority/opacity/order semantics as local packs, with existing provider zoom range and selection. Persisted provider records migrate by prefix; default Auto remains basemap, equal priority preserves slot order. PNG/MVT cannot be assigned incompatible overlay roles; remote PMTiles explicit overlay roles require matching actual encoding. Connectivity is global (slot 1). Base resolver ranks eligible remote base sources by priority and excludes overlay-only sources. Overlay rendering is deliberately deferred to 7T; settings are global provider settings, not collection profiles. No additional full tile cache. CI pending end of 7U.

### Phase 7T — cross-source composition
Coordinator transfers ownership of one decoded base to existing storage or network worker for overlay passes. Remote explicit overlays can augment local/remote basemaps; scoped local overlays can augment remote basemap, and Hybrid can add local vector features to remote PNG or remote MVT features to local base. Cache misses fall back to network when permitted. No LVGL work in workers. Composition is sequential per tile; no progressive partial publication, no global cross-source group/ordering arbitration yet. Hardware/CI unverified. Alpha correction follows 7U.

### Phase 7U — alpha-aware raster overlays
Shared PNG compositor validates and decodes full RGBA in existing bounded PSRAM scratch, then blends straight RGB with per-pixel alpha multiplied by layer opacity into RGB565 destination. Transparent pixels preserve underlying tile exactly; no intermediate RGB565 overlay allocation. Local PMTiles, network and cached PNG overlays use identical path; simulator overlay completion uses same compositor. Opaque basemap decode retains existing black-background behavior. Regression includes transparent/opaque/partial alpha and layer opacity pixel cases. CI pending.

### Phase 7V — Vault reference configuration
Providers and download requests carry only a nonsecret Vault reference (opaque ID or structured reference). API record user is `maps`, detail is exact HTTPS origin, secret holds the full Authorization value (Basic or Bearer), and up to three custom fields hold additional HTTP header names/values. No inline secret UI. Reference validation and managed-header denylist shared. Provider records migrate by prefix; old pending download journals require discard/restart due to record layout change. Auth transport follows 7W. Authenticated caches will be disabled initially to prevent credential-scope mixing. CI pending.

### Phase 7W — authenticated HTTPS transport
Map worker resolves API record using trusted ToolId::Map and ordinary Vault permissions, checks exact HTTPS origin and maps identity, validates all header names/values and duplicates, applies headers only to fresh verified TLS clients. No redirects or cross-request client reuse. Full-lock/epoch changes stop active body reads and range requests. Raw record is zeroized on every return. Authenticated provider disk/range cache is deliberately disabled (including lookup) rather than storing private data under public identities. Download journal stores reference only and requires same reference on resume. TLS library owns internal header copies until client cleanup. Physical and CI testing pending.

### Phase 7X — security review and CI checkpoint
Reviewed credential scope, private cache read/write exclusion (including raw PMTiles ranges), request epoch validation during and after network reads, and decoded viewport invalidation when Vault epoch changes. Added regression checks for reference persistence, exact origin extraction, origin userinfo rejection, case-insensitive managed header blocking, CRLF rejection and private cache isolation. Tests are committed, not run in this environment. Authenticated HTTP and Vault ACL integration still require physical testing; private cache intentionally disabled. Existing downloaded map files are ordinary offline files, not encrypted Vault attachments. Phase 7T sequential composition and cross-source ordering limitations remain. No CI configuration or memory limit changes.

## Phase 8A — Saved Places shared geographic foundation
`/maps/savedplaces/places.db`, `places.bak`, and temporary `places.tmp` are independent of map collections/index/cache. 500 fixed bounded records (name/address/category/tags/notes, E7 coordinates, optional altitude and accuracy, favorites, timestamps). Stable monotonic IDs, common GeographicLocation for future search/routing, PSRAM snapshots and ASCII case-insensitive ranked search. Versioned checksummed snapshots, validated temp before rotation, previous valid backup recovery, revision conflicts reject stale writes. Worker-only API with caller-held StorageAccess, single storage FIFO writer required. No UI, import/export, encryption or internal essential-place mirror yet. SD unavailable means saved places unavailable. Tests cover CRUD, search, persistence, stale revision, invalid coordinates and backup recovery; CI pending.

### 8B — Saved Places manager
GPS child tool `tool:gps/savedplaces`; paginated ranked search, add/edit/delete with confirmation, name/address/category/tags/notes/coordinates/favorite, current fresh GPS capture (does not independently power GPS), map focus/direct guidance. SD work uses generation-checked FIFO; UI never holds a file handle. PSRAM snapshots freed on exit after outstanding job drains. CI pending 8C. Registry/layout inventory and simulator navigation need validation.

### 8C — Saved Places exchange and Maps entry points
Maps Places opens the shared manager; long press Pin center saves selected target or map center. Fixed files `/maps/savedplaces/import/places.<format>` and `/maps/savedplaces/export/places.<format>` support CSV, versioned JSON, GPX, GeoJSON, KML. CSV/JSON preserve descriptive fields and coordinates; GPX/GeoJSON/KML exchange names and points only. Imports use bounded 1 MiB inputs and append unique name/coordinate pairs in a staged snapshot; invalid input does not commit. Existing exports are never overwritten. Existing parser limits apply (128 geographic points per file). No file picker yet; SD Manager/USB can rename files. CI pending.

### 8D — offline search sidecar foundation
The original GSI1 sidecar is retired. GSI2-A replaces it with a portable indexed `.gsi2` file in `/maps/index/search/`, generated from WGS84 CSV by `scripts/build_map_search_index.py`. See [GSI2 format and rollout](gsi2.md). GSI2-B supports desktop extraction from vector PMTiles (including split archives); GSI2-C adds explicit resumable SD-backed construction in Index Manager. GSI2-D supports desktop OSM PBF snapshot extraction with explicit address tags and node/way/direct relation geometry. The same watch reader consumes all three desktop output sources.

### 8E — unified search
Maps Search screen merges Saved Places, permission-controlled Waypoints, Car Finder, GPS History, active imported point snapshot, direct lat/lon and up to 16 regional GSI2 files. Personal results rank above ordinary map hits; distance tie-break; filters All/Personal/Map data/Imported; 32 result budget. SD work uses FIFO, cancellation and generation/Vault epoch guards. Search result opens existing direct guidance destination, not calculated routing. Imported points snapshot taken before Maps unload. Car cache read currently UI-side through existing Car Finder API; GSI2 bounds candidate work and supports cancellation. Remote search, independent provider modes and Valhalla routing now have explicit contracts in [Maps providers](map-providers.md); CI and physical endpoint validation pending.

### 8F — provider-neutral routing contract
RoutingRequest (numeric request ID, origin/destination, up to 8 via points, hiking/walking/cycling/driving, options), CalculatedRoute (4096 contiguous E7 points, 256 maneuvers, duration/distance), shared status and provider function contract. JSON v1 POST contains coordinates only; response parser validates correlation, coordinate ranges, endpoint snap within 1 km, ordered maneuver indexes, geometry and resource limits (256 KiB). Unknown maneuver types map to Continue; escaped Unicode currently becomes '?'. This is a foundation, not native route calculation; via adherence/geometry distance consistency and actual guidance integration remain later work. CI pending.

### 8G — delegated routing transport
Map Manager Routing Provider saves nonsecret endpoint, enable, timeout 5–120 seconds, Vault reference and explicit private HTTP opt-in in map-routing NVS. HTTPS uses verified TLS, no redirects, exact origin Vault ACL and custom headers. HTTP limited to numeric RFC1918 addresses (optional port) without authentication; existing network egress policy applies. Worker POST JSON v1 with bounded Content-Length response, identity encoding only, cancellation, WiFi temporary lease, SRAM guard and ownership transfer by poll. Simulator deterministic completion hook, config/contract tests. No chunked/compressed responses, HTTPS custom ports currently unsupported. Provider UI configuration and transport API exist; destination-to-calculation UI, route display, persistence and auto selection remain 8K–8M. Physical network test not run; CI pending.

### 8H through 8J - RG2 offline routing

See [RG2 format, generation and limits](rg2.md). The worker holds a storage lease and reads spatially indexed graph cells on demand. Directed profile masks, highway avoidance and trail costs apply both to local roads and to precomputed transit paths. The bounded search returns a limit error on exhaustion.

### 8K — route request UI and background coordinator
Maps Route opens a scrollable request panel using the selected map destination (including search and saved place focus), fresh GPS origin, four profiles, avoid highways/prefer trails, explicit native or delegated engine. Native graph path defaults to /maps/index/routing/region.rg2 and is editable in the session. Native calculation uses the generation-checked storage FIFO with its own PSRAM result, delegated uses the existing network worker. One outstanding request, cancel/drain on exit, lock/off, GPS loss, storage generation or Vault epoch changes as applicable. Results show distance/duration/point count; drawing and active guidance follow 8L. No automatic external request or silent fallback, no graph browser or persistent selection yet. Physical UI and CI unverified.

### 8L — calculated route preview and active guidance
Calculated native/delegated route geometry draws independently of GPX/GeoJSON/KML scene availability, clipped to the wrapped viewport (maximum 4095 segments). Preview purple, active orange. Route panel offers Start/Stop guidance and Clear calculated route; imported trail selection remains separate and stops calculated guidance. Shared guidance provides one-second fresh GPS updates, arrival, off-route hysteresis and nearest-route return bearing. Remaining distance and ETA scale engine totals by geometric progress; delegated maneuver text is shown for next maneuver, suppressed off-route/arrival; native routes have generic follow-route guidance (no generated turn instructions). No automatic rerouting or reverse guidance for calculated routes. Cumulative distance buffer at most 16 KiB, freed with route on exit, lock/off, target change and applicable media/Vault changes. Regression covers progress, ETA, maneuver selection, off-route/arrival and invalid geometry. CI and hardware validation pending.

### 8M — native-first engine selection and explicit route persistence
Route panel defaults to Auto, tries up to eight lexically ordered valid regional RG2 paths under /maps/index/routing (directory scan capped at 256 entries), sequentially, first successful route wins. Manual native path and explicit delegated remain available. Remote fallback defaults OFF, session-only opt-in; when enabled and Calculate is pressed, Auto can use configured delegated provider after native NoRoute/Unavailable/Limit or native admission failure. Never falls back on cancellation or invalid graph response; existing radio/network/Vault/TLS controls remain. No graph stitching, shortest-route comparison across graphs, online map-derived graph creation or automatic rerouting. Save/Load/Delete one explicit local plaintext route snapshot under /maps/routes/last.route, RTE1 little-endian versioned header, E7 points and maneuvers, FNV checksum, temp read-back and previous-copy backup recovery. No automatic save, no credentials or location names. Save/Load/Delete use the storage worker; cancellation cannot roll back a write already in progress. Load restores preview and snapped destination, not automatic active guidance. Session settings not persisted. CI checkpoint 8M; tests cover discovery, snapshot roundtrip and job save/load/delete, hardware testing pending.

### 8M CI correction
Run 48802736883: Auto discovery submitted an empty queue path, rejected by StorageManager's absolute-path contract. The queue now receives the routing root for discovery while the worker payload retains its empty discovery sentinel. The static fallback RoutingRequest is replaced by an optional PSRAM-owned request allocated only for explicit delegated fallback, zeroized and freed on cancellation, rejection or completion. No static RAM budget or workflow changes. Deferred simulator discovery regression exercises queue admission and completion. CI revalidation pending.

## Phase 9 — Maps integration and extensibility
Single Maps screen owns visualization/navigation; callers primarily submit intent and geographic data, secondary bounded extraction APIs later. 9A shared contract; 9B caller-aware presentation; 9C transient overlays; 9D navigation requests; 9E extraction/source queries; 9F Lua/native SDK; 9G Panel HTTP; 9H lifecycle/security/regression. Phase 10 reserved for lightweight maneuvers, rerouting and named saved routes.

### 9A — internal presentation request contract
Version 1 internal C++ MapLaunchRequest with Open, ShowLocation, Navigate intent, trusted built-in caller enum, E7 coordinate, validation and explicit status. No ABI exposure to add-ons/HTTP yet; adapters must authenticate and derive caller identity rather than trust supplied identity. No radio or storage work in contract validator. Simulator regression for enum/coordinate/segment rejection. Presentation implementation follows 9B. CI pending.

### 9B — caller-aware presentation
Trusted UI callers submit validated Open/ShowLocation/Navigate requests to the existing screen. Car Finder, Waypoints and standalone Saved Places now launch through the service; Back returns to the corresponding tool. Search and Places opened from Maps preserve the existing navigation context. ShowLocation uses a supplied-location pin without acquiring a Map GPS lease; normal configured basemap policy still applies. Service entry denies locked/off/shutting-down state and disabled Maps, and rejects concurrent route work. Vault epoch changes invalidate the session. No arbitrary callbacks or external caller identities. CI pending.

### 9C — transient external presentation
MapPresentation accepts up to 32 markers and 2048 polyline points (including segment breaks), validates coordinates, bounded labels and pointer/count pairs, copies to PSRAM and renders as a separate green overlay independent of installed/imported layers. No caller-owned pointers retained, no SD writes. Session layer cleared on map unload, replacement, lock/off, and Vault epoch change. Markers currently render dots only; labels are validated but not drawn; GPX/GeoJSON callers must supply decoded geometry. CI pending.

### 9D — destination and navigation requests
MapNavigationRequest wraps the caller-aware Navigate intent, profile/preferences and explicit Direct or CalculateOffline mode. Direct opens existing destination guidance; CalculateOffline opens the Route panel and waits up to 120 seconds for fresh GPS before requesting native graph discovery on the storage worker. No delegated fallback or automatic network route request; preview requires explicit Start guidance. Pending wait clears on cancellation, exit, lock/off, new destination and Vault epoch change. Existing direct guidance remains if offline calculation cannot start. Regression validates mode/profile/intent. CI checkpoint 9D; firmware and simulator execution pending.

### 9E — bounded geographic data extraction
Trusted UI/main-task callers can retrieve fresh or last-in-boot GPS snapshot without acquiring a radio, measure distance/bearing, and submit ticket-bound asynchronous offline search, saved-place lookup, compatible archive source list, approximate archive coverage and native offline route calculations. Single service query in flight, existing storage worker, no Maps UI launch or delegated route request. Search includes coordinates and SD sources only (no UI imported/history/car snapshot). Sources/coverage read existing library cache only, not active layer selection, legacy XYZ or online availability; bounds are estimates, not tile guarantees. Maximum 16 source summaries; explicit partial/unavailable states. Query result transfer requires caller release; cancel, media/Vault change and policy checks prevent stale result publication. Adapters in 9F/9G must authorize data categories, manage abandoned tickets and poll/cancel on lifecycle transitions. No untrusted ABI exposed yet. CI pending.

### 9F.1 — SDK 1.5 permissions
Append-only permission bits 12–14 for maps.open, maps.read, maps.personal.read. Existing bit assignments preserved. Manifest checker and firmware package parser require SDK 1.5 for these grants; manager approval displays all three. No Maps capability exposed yet. CI pending.

### 9F.2–9F.4b — add-on SDK presentation and extraction
Append-only SDK 1.5 native table and Lua bindings, owner/foreground authorization, copied presentation command, Maps handoff and Back restoration. Firmware JSON/Lua sessions install an owner-bound MapsQueryBridge using 9E's single worker query, bounded JSON result (1024 bytes), separate personal permission, cancellation on visibility loss/session stop and stale-ticket rejection. Native portable dispatch supports the same hooks; production native loading remains unchanged and requires a composition root to install a bridge. Extraction is limited to map/personal search, saved place lookup, sources and coverage; full calculated route and external overlay arrays not exposed by SDK yet. Tests cover missing grants and table version; runtime and physical tests pending CI.

### 10A — Native geometric maneuvers
Native graph results generate Start, Arrive and conservative geometry-derived left/right, slight turns and doubles-back cues in the existing maneuver array. Anchor search uses up to 64 vertices each side, 15 m target separation and minimum 8 m; turns below 35 degrees omitted, 65 degrees full turn, 150 degrees doubles-back; same-direction candidates within 20 m merged by strongest angle. Coincident points suppressed, antimeridian handled, cancellation checked, arrival slot reserved at 256 total. No extra heap or persistent index, no graph format change, existing RTE1 saves include maneuvers. Delegated provider instructions unchanged. Geometry alone cannot establish intersections, legal U-turns, street names, roundabouts or lane guidance. Long curves and closely spaced junctions may be missed or approximated; when the cap is reached later turns omitted but arrival retained. Dedicated contract and routing/storage regression tests added; CI pending. 10B will improve display and next-turn distance.

### 10B — Next maneuver guidance badge
Calculated route guidance reports geometric along-route distance to the next maneuver, clamped to zero during the existing 3 m passed-turn tolerance. Existing badge shows next-turn distance and concise instruction on the first line, remaining engine-scaled distance and ETA on the second. Reuses the existing LVGL line arrow for relative straight, left/right, slight and doubles-back diagrams, with a seven-point persistent buffer. No invented roundabout exits or arrival arrows. Off-route, arrival, missing fresh GPS and missing maneuver states suppress turn graphics and distances. Native and delegated instructions share the display; provider text is shortened to 32 bytes for the badge. Tests extend existing guidance contract for upcoming distance, passage tolerance and clearing on off-route/arrival. No new tasks, heap buffers or routing requests; CI and watch layout testing pending. Manual recalculation remains 10C.

### 10C — Explicit off-route recalculation
Existing off-route detection remains 35 m / 3 samples with 20 m return hysteresis. Recalc offer requires valid off-route progress at least 50 m from the geometry for 10 seconds measured by fresh GPS fix timestamps, restarting on gaps over 5 seconds or return below threshold. The Route button becomes Recalc, and Cancel during the job. Explicit tap only. Route replacement is transactional: old geometry and cumulative distances survive failure/cancellation/allocation rejection; successful result resumes active guidance. Reuses successful engine and profile; native uses discovery without remote fallback, delegated uses existing policy-controlled provider on explicit tap. Current-session avoid/prefer options retained, loaded routes use defaults because RTE1 does not store these settings. No extra worker, no automatic retry, temporary extra route and cumulative buffer while replacing. Tests cover timing, repeated timestamps, gaps, return below threshold, and invalid GPS. CI and hardware verification pending. Automatic recalculation is separate 10D.

### 10D — Opt-in automatic recalculation
Auto Recalc defaults OFF, persisted in NVS map-routing/auto-recalc. Only native calculated guidance can automatically submit a replacement; delegated/online routes require explicit manual action. Uses 10C qualification (50 m for 10 seconds of fresh fixes), one shared route job, 60-second attempt cooldown measured monotonically and surviving route replacement; manual attempts also start the automatic cooldown. Admission failures are rate-limited. No automatic submission while route/configuration picker is open, GPS unavailable, locked/off, policy denied, stale access/media, or arrival. Native discovery has remote fallback disabled. Old route retained on failed replacement; Cancel remains available. Existing worker and transactional replacement reused. Portable tests cover disabled/remote/stale/busy/arrival states, cooldown and timer wrap. CI pending, hardware behavior unverified. No new worker or large static buffer.

### 10E — Named route storage and asynchronous jobs
Named RTE1 files under /maps/routes, canonical lowercase identifiers 1–48 characters, letters/digits/hyphens, reserved legacy last slot. List bounded to 64 names and 256 directory entries, deduplicates recoverable .tmp/.bak copies, lexicographic order. Save verifies temporary file before publish, duplicate names denied unless replace explicitly set. Rename publishes a verified new name before deleting old copies (interruption can leave duplicates). Named save/load/list/rename/delete share existing single-flight route worker and media/Vault generation guard; list uses PSRAM only and transfers ownership via three-argument poll. Old two-argument poll frees unclaimed list. Save copies route snapshot before admission, no borrowed pointers; cancellation before worker starts prevents mutation, in-flight filesystem writes may finish and cannot be rolled back. Existing legacy API preserved. Added simulator regression cases for isolation, duplicate names, sorting, rename collision, cancellation, load and delete. No UI wiring until 10F; plaintext SD, CI pending.

### 10F — Saved Routes Manager
Maps > Route > Saved Routes opens an embedded, paged manager (six names per page) using the existing calculation panel and worker. Save current route under normalized name, list/refresh, select/load details, preview or start guidance, rename, delete and explicit replace confirmation. Legacy last-route actions remain separate. List ownership released on close/unload and stale/cancelled worker results discarded. Named load prepares cumulative distances before replacing active geometry; failure retains current route. Names are lowercase canonical identifiers, plaintext SD, no new background task. Details are shown after loading, not via separate full-directory metadata scan. CI and physical watch layout testing pending.

### 10G — Final hardening and acceptance
Streaming RTE1 verification removes a full route allocation during save. Session close discards abandoned results; saved-route lists invalidate on Vault/media changes; GPS loss suspends active guidance without releasing geometry while Maps remains active. Added named-route regression test for maximum geometry/maneuvers, checksum fallback, sole temporary copy recovery, full catalog, replacement/rename at capacity, repeated async listing/loading, queued cancellation and cancellation after completion. Physical-watch checklist: docs/maps-phase10-acceptance.md. Final CI and hardware validation pending; no memory budget changes.

## GPS-F3 snapshot quality policy
Live snapshots include receiver GGA quality, GSA dimension, HDOP and GST horizontal standard deviation when available. Fix metadata expires after five seconds; visible-satellite diagnostics retain their independent ten-second window. Explicit no-fix and invalid coordinates are rejected by freshness checks. Navigation uses a fresh position and at least four used satellites; weak fixes remain usable under this existing navigation policy, while history requires acceptable HDOP and no known 2D fix. Weather deliberately accepts fresh coordinates without requiring a satellite count. Quality labels are informational, not an accuracy guarantee. TTFF denotes the first receiver GGA fix in the session, not necessarily the first navigation-ready fix. Firmware and hardware validation remain required.

## GPS-F6 receiver assistance (experimental)

Historical initial implementation; the later AGA and OFA sections supersede its eligibility/transport limits.
The Ultra documentation identifies u-blox MIA-M10Q. Pinned LilyGoLib b3df890 maps main GNSS power to BLDO1 and backup to LDO1/VRTC; POWER_GPS toggles BLDO1, not the backup rail. Actual backup retention across sleep/shutdown requires measurement. GPS Details offers Offline aid, enabled by default unless the user saved Off. On a new powered session, after one second and with an owner, the manager attempts one bounded MGA-INI UTC frame only for the model identified by LilyGoLib, using a GPS/NTP sync no older than six hours and 30 s uncertainty. It optionally sends a position hint from enabled GPS history no older than 15 minutes with a conservative uncertainty estimate of 1 km plus 100 m per second of age. If synchronized UTC or UART capacity is unavailable before transmission, the manager checks again at one-second intervals during the first ten seconds. It never repeats a partially sent frame. No network, reset, config writes or additional lease. UART sends are unconfirmed, not evidence of receiver acceptance. No host ephemeris export/import or online orbit download yet. Compare first fix and navigation-ready time over at least five trials each: retained session, short main-rail off, long off, aid off/on, same sky view. Never call a rail cycle a cold start without verifying backup data loss. Check OFF, lock and deep sleep; compare current draw and fix quality. References: LilyGoLib b3df890 src/GPS.cpp and src/LilyGoWatchUltra.cpp; u-blox M10 SPG interface description UBX-MGA-INI; MIA-M10Q integration manual UBX-21028173.

## AGA-A / AGA-B: bounded receiver assistance transport

The earlier GPS-F6 time and position delivery is superseded by one bounded
MGA transaction at a time. The LilyGoLib model is checked once per new
receiver session before writing M10-specific commands. Enable
CFG-NAVSPG-ACKAIDING in the live RAM layer (0x10110025), then send local UTC
and optional recent LLH frames through the existing GPS UART mutex. No
reset, receiver flash writes, or additional task/radio lease. RAM configuration
transactions are kept separate from autonomous-orbit readback. A data ACK is
matched to the current physical session, transaction, MGA message ID and
first four payload bytes; the streaming parser checks frame length,
checksum, version and result without allocating space for unrelated UBX
frames. A successful ACK confirms acceptance, not whether aiding was used
for a fix. A missing ACK is explicitly unconfirmed. A negative time ACK
stops this attempt; a partially transmitted frame is never replayed.
The position hint gets independent UART admission retries. Each ACK wait
is at most two seconds and the entire startup attempt is capped at 15s;
fix acquisition continues in parallel. GPS Off/session end cancels the
transaction. The current time and position eligibility policies are in OFA-A�C below;
manual time is not sent and saved position requires opted-in history. GPS Details separates receiver
TTFF and time to first navigation-ready fix (one-second sampling).

References: u-blox M10 SPG 5.10 interface description UBX-21035062,
UBX-MGA-ACK-DATA0 and CFG-NAVSPG-ACKAIDING. Added simulator protocol vectors
for matching, corrupt, stale, embedded and rejected acknowledgments. No
internet/provider changes yet. CI and watch validation pending.

## PM9 autonomous orbit prediction

**GPS Details > Orbit prediction** controls AssistNow Autonomous on identified
MIA-M10Q receivers. It defaults on unless the user saved Off. The watch stores the preference under
gps-power/orbit in NVS. It works independently of Offline aid, location history,
the phone, internet access and the Smart Power switch.

The watch sets CFG-ANA-USE_ANA in receiver RAM only, then reads the same key
back in the current session. It never changes the receiver's orbit error
threshold or writes its flash. The receiver learns from broadcast ephemerides
during ordinary GPS use. The first session with no learned data may see no
benefit. A confirmed ON indicates the setting only. Orbit availability, use
and retention across BLDO1 power cycles are separate hardware questions.

The manager waits at least one second after startup or an active toggle.
It retries a busy UART at most once a second within a ten-second window.
A partial write ends the attempt. The normal GPS reader checks the UBX
response, including key, layer, value and checksum. After three seconds
without a reply the status becomes unconfirmed. No extra radio claim or
synthetic fix is introduced.

### PM9E1 through PM9E6

While prediction is requested on the M10Q, the watch polls UBX-NAV-AOPSTATUS
every three seconds. A fresh busy report permits up to 15 seconds of extra
time before Smart Power cuts GPS. During this grace period status is checked
each second. Two consecutive idle reports end it early. Unknown or stale
status alone cannot initiate a delay. Explicit GPS Off and shutdown bypass
the wait. A new owner cancels pending idle suspension.

The GPS reader streams UBX-NAV-ORB without allocating a full response.
It checks the checksum, version, length and satellite count. Only autonomous
entries with known, unexpired usability count. The query runs on startup,
again after calculation finishes, and roughly once per minute. While waiting
for an initial valid response the retry interval is five seconds.

GPS Details shows receiver activity, usable satellites, the previous session's
count and how many satellite identities also appear during the first 15 seconds
of the next session. Only a sample less than 90 seconds old qualifies as the
previous baseline. A dash means unknown. Matching IDs provide evidence of
continuity but cannot establish that the exact same orbit data was used.
The comparison stays in RAM and resets on reboot. No host orbit backup is
written to flash.

### Active navigation

Foreground Maps guidance holds the screen, dimming and automatic PIN timers
while it owns GPS, including while acquiring or temporarily losing a fix.
This covers direct bearings, calculated guidance and following an imported
trail. Car Finder also holds the timers while guiding to a saved car.
Arrival, cancelling, leaving the guidance screen or losing the GPS claim ends the
hold. Previews, browsing, and track logging alone retain ordinary timeouts.
Manual blanking can leave guidance running, with normal automatic PIN lock
while blank. Explicit Lock, GPS Off and shutdown remain available.

### Watch validation

1. Enable prediction with GPS Off. Confirm no power or ownership change.
2. Set GPS On outdoors. Verify receiver confirmation in GPS Details, then
   toggle off and on and verify both readbacks. Check that NMEA updates
   continue and that the backlog and checksum error counts remain stable.
3. Allow ordinary open-sky reception before comparing repeated starts.
   Keep Offline aid, location, sky view and time off consistent. Record both
   time to first fix and navigation readiness, satellite count and current.
4. Exercise Smart Power suspension, motion glance, explicit wake, and GPS
   Off during readback. Verify confirmation resets on a new physical session
   and explicit Off is immediate even during an orbit calculation. Check
   busy-to-idle completion, the 15-second cap and the matched satellite
   count after restoration. Repeat after reboot with a fresh baseline.
5. Compare several matched runs with prediction disabled and enabled. Check
   backup-rail retention independently before attributing a faster start to
   predicted orbits.

References include the MIA-M10Q integration manual UBX-21028173 section
3.12.4 and the M10 SPG 5.10 interface description UBX-21035062 sections
3.10.4, 3.10.5, 3.15.1 and 3.15.7.

## PM9 GPS power saving

The Smart Power details screen and Panel share the default-on save_gps
option. While saving, a Manual claim alone can suspend the main receiver
rail after 120 seconds of consecutive good 3D fixes. Samples must have HDOP
at most 2, speed at most 1.5 km/h and displacement within 15 m of a fixed
anchor. Reported accuracy must be within 15 m when available. Missing or
weak samples and gaps of 5 seconds reset the window. Five minutes without
a navigation-ready fix is a separate acquisition timeout, never evidence
that the watch is stationary. The anchor stays in RAM.

All active tool leases veto suspension. A suspended Manual claim preserves
On and the receiver stays off during a wrist glance. User interaction,
leaving Smart Power or a fresh allowed tool request restores it. There is
no periodic GPS wake to test movement. Use Track Logger for continuous
positions. Off cancels all claims and pending restoration.

Before the Smart Power deadline, Auto Maps may finish its initial acquisition
after screen blanking for up to 120 seconds from receiver start. A usable
fix starts the existing warm retention timer (60 seconds by default). With
a live fix on blanking the timer starts immediately. Reopening Maps reuses
the live session. Exit, PIN lock, Smart Power activation, disabled retention
or a blocked tool ends this exception. No location is treated as live across
a power cycle. Both M10 aids default on and preserve saved opt-outs. Diagnostics counts
suspensions and restorations and retains the time to the last successful
navigation-ready fix without storing coordinates.

### Watch and companion locations

Maps starts its GPS lease before building the viewer. Live watch GPS takes priority.
While acquiring, follow mode can use a temporary companion centre, then the last
watch position from RAM or enabled history. A companion reading never enters
the GPS snapshot, navigation, track log, Weather or receiver startup hints.
Manual pan and explicit map targets retain control. A BLE session check exists
for a future opted-in tether transport. No BLE location client runs yet.

Weather can reuse a watch fix less than 60 seconds old with at least four
satellites and usable quality. Known speed must be at most 30 km/h and known
accuracy within 100 m. This avoids a second GPS lease for a regional forecast.

On hardware, compare Maps time to first displayed centre and time to navigation
readiness separately. Test GPS Off, lock, Panel stop, hint expiry, manual pan,
and the transition to watch GPS. Check Weather ownership before and after 60 s.


### TRK-G — Live Track overlay

The UI-owned recorder optionally reserves a bounded, tagged PSRAM array of 8000 compact RoutePoints (96,000 bytes on ESP32-S3) while preserving the Maps decode reserve. Accepted RAM samples append immediately, without waiting for SD, with an optional parallel 32,000-byte UTC array (zero is unknown). The arrays are reused for the next native part at the 8,000-point boundary; the old live trail is cleared on first admission to the next part or acknowledged rotation, whichever comes first. Full-resolution older files remain available through the existing saved-track history/collection loader, not automatically reloaded into the live layer; storage workers never access it or LVGL. Maps borrows the view only for its draw callback, with a revision for redraws even when the viewport is static. The cyan layer is independent of scope/collections and its visibility defaults to on; Layers > Live Tracker > Apply layers persists a global maps-ui preference. The option is always shown, even when idle, and indicates an unavailable buffer if allocation failed. The four independent choices are Live Tracker, Saved Tracker, Live Waypoints and Saved Waypoints, in that order. Hiding does not change recording or GPS lease ownership. Pauses/fix gaps break lines, subpixel points are aggregated, clipping follows existing wrapped map geometry, and at most 1024 visible segments are emitted per draw with recent segments prioritized. The latest recorded point is marked. Stop/failure frees the buffer immediately, and finalized GPX follows ordinary collection selection. No active journal is parsed by Maps. Collection-only changes persist in a compact, checksummed flash record without rewriting the full provider/profile record. Track and waypoint selection changes alone skip basemap-index validation; file rules and actual basemap changes keep the existing validation path. Full profile applies supersede the collection override. Hardware latency/power still need measurement.


## CLH-A�F � Car Location History

Car Finder and Maps share a small active-location NVS record; a legacy `/car.txt` is read on first access and migrated without inventing a history entry. Clear writes a durable empty record, so an old SD file cannot resurrect it. Current save/restore/clear remains available without SD. A newly saved position queues a separate generation-checked history job; if storage, Vault or admission fails, the active position remains saved and the history status reports the failure. Restore never appends a duplicate.

History lives in `/maps/mapsdata/car_location_history/`, grouped as UTC `YYYY-MM-0000.csv` (incrementing shard as 32 entries fill; `undated-0000.csv` if no trustworthy clock). Records store ID, UTC timestamp, coordinates, accuracy when available, source and optional name. The 4 KiB per-file limit bounds secure parsing; committed versions use existing secure replacement/recovery, with interrupted first-write partials ignored. Vault has a separate optional Car History key policy, using the Car Finder tool grant; configure before storing history. No plaintext downgrade. Raw Panel access to this folder and screen capture while viewing history are blocked. USB copies remain subject to the selected encryption policy.

Select the root or individual monthly shards in Map Collections; listing enumerates filenames only and works without reading protected content. History paths never enter the basemap/library index or generic overlay parser, and collection-only changes use the compact flash save. The ordinary mapsdata root does not implicitly select car history. The independent Car Location History layer follows Saved Waypoints. A generation/epoch-bound background reader uses PSRAM, validates file bounds and coordinates, skips damaged or inaccessible files with a partial status, and exposes a maximum of 512 records on Maps. Root reads examine at most 192 monthly shards per request; individual older shards remain selectable. Projected coordinates are reused for drawing. No boot scanning, radio claim or new background task. On lock, screen exit, media/epoch change or toggle off, cancel and wipe the view. GFR separately quarantines the Maps history read operation.

Car Finder offers paged newer/older entries, navigate, restore, delete and confirmed clear. Clear authenticates each file before deleting it, processes a bounded batch per job and continues only while the history UI remains active. If interrupted, retry Clear to finish; the active location is unaffected. Individual delete rewrites just one shard. No location content is logged. Hardware tests must cover missing SD, Vault denied reads, corrupted/empty history, selecting the folder and individual file, independent layer visibility, reboot, rapid exit/reopen, media changes and queue pressure.

## AGA-C–I: Internet predictive assistance (experimental, opt-in)

The existing GPS rail owner and MGA acknowledgement service remain authoritative.
Internet assistance is independent of Autonomous prediction (receiver-learned
data) and defaults to disabled. It does not run at SD mount or at boot without an
owned M10 GPS session. Configure under GPS Status → GPS Details → Internet GPS
Assistance, then save. A manual refresh may use the normal temporary Wi-Fi lease;
automatic refresh only accepts an already-connected station, while GPS is owned
and the screen is awake and unlocked. It does not schedule a wake or claim GPS.
The global Internet Access switch, Wi-Fi OFF, radio contention, Vault grants,
TLS verification, and Smart Power still apply.

Providers:
- Registered u-blox AssistNow: select the preset HTTPS endpoint. Create a Vault
  API record with user 'gps-aga-chipcode', detail
  'https://assistnow.services.u-blox.com', and the registered base64 chipcode in
  the secret field. Grant GPS access to that record and enter its reference.
  The watch requests uporb_3 for GPS/Galileo/GLONASS (MIA-M10Q predictive support). The expanded request URL
  exists only in the HTTPS worker; no coordinates are included. This requires
  a valid provider registration and compatible service entitlement.
- Custom HTTPS provider / Conflux: GET endpoint returns raw complete UBX
  MGA-ANO frames, no JSON, gzip, redirects, query parameters, or additional UBX
  commands. Optional Vault API record: user 'gps-aga', detail exactly its HTTPS
  origin, Bearer/Basic secret or permitted custom headers, GPS grant. No
  credentials are saved in the provider preferences.

The cache is independent of Maps and stored in /GPS/orbit.ano, with a staged
file and a previous committed copy for interrupted-write recovery. It is
provider-bound, length/checksum checked and restricted to complete 84-byte
MGA-ANO frames for GPS, Galileo, BeiDou and GLONASS. Maximum response is 42 KiB;
large buffers are allocated in PSRAM only. Cache reads and writes use owned,
generation-checked SD jobs. An unsuccessful refresh does not replace the old
cache. With no SD, downloaded data is usable only within an active GPS session.
The cache stores public predictive orbits, never a receiver database or
personal coordinates. A checksum detects corruption, not malicious forgery;
provider origin and SD contents must be trusted.

Injection requires the existing AGA-B accepted UTC assistance and trusted
GPS/NTP RTC time (see OFA-A�C below). Only receiver-supported, matching UTC-day frames
are sent, once per satellite, one outstanding ACK at a time. Stop on missing or
negative ACK, fix, GPS release, power saving, lock or 60-second session window.
A successful automatic refresh retries no sooner than six hours; failures
back off for 15 minutes, with no extra wake. It does not refresh while the
cache contains current-day data. A normal cold boot without trusted UTC may
require NTP or a GPS fix before internet or cached assistance can be used.
The cache may be saved even if no GPS consumer is active, using manual refresh.

AGA-H originally provided only DBD frame-validation groundwork. OFA-D-F below
adds the guarded receiver-private backup and restore path. Never feed DBD from
an Internet endpoint or copy one receiver database to another.

Hardware validation (AGA-I, pending):
1. Confirm default-off behaviour, GPS radio Auto/On/Off and no SD boot scan.
2. With trusted UTC, download from the registered provider or a controlled
   HTTPS endpoint; verify accepted cache, Vault-denied and Internet-off cases.
3. Test absent SD, corrupt/truncated cache, interrupted save and USB eject.
4. Restart GPS with valid cached UTC-day data and compare cold/warm TTFF and
   receiver ACKs against assistance disabled. Verify no injection with stale
   date, missing trusted UTC, unrecognized receiver or after navigation fix.
5. Confirm automatic refresh does not power Wi-Fi on, does not run in Smart
   Power or lock, and releases Wi-Fi, task stack and PSRAM after completion.
6. Confirm provider failure, GPS OFF and no ACK leave normal GPS acquisition
   functional. No performance or battery improvement is claimed until measured.

## EGP-A-F: External GPS Provider

GPS Details > Location Provider stores the mode, GET endpoint, format,
poll interval, read timeout, maximum age and optional Vault reference in
NVS ('gps-external'). Default is Internal. No new phone app, BLE transport,
Panel sharing feature or permanent task is required.

- Internal: existing native GPS behavior.
- External: Maps, Car Finder, Waypoints, Track Logger and GPS Status use the
  configured provider; they don't claim the physical GPS rail in Auto.
  Explicit radio On and native-only consumers retain their physical leases.
- Hybrid: native navigation-ready fix wins; poll for external data while
  the native receiver acquires or loses its fix. No synthetic satellite
  count is added. The external sample never enters the native UART snapshot.
  GPS history, RTC synchronization, Weather, Mesh/ADS-B, wireless surveys
  and existing add-on/Maps service APIs retain native-only location semantics.

The endpoint returns a single bounded (2 KiB) response, not a streaming
connection. Example (substitute a current UTC timestamp at response time):

    {"version":1,"latitude":35.5,"longitude":-80.8,"accuracy_m":4.2,
     "timestamp":"2026-12-18T14:30:00Z","valid":true,
     "altitude_m":245.5,"speed_mps":0.0,"heading_deg":90.0}

The first six fields are required; remaining fields optional. UTC uses
YYYY-MM-DDTHH:MM:SSZ (whole seconds). The watch must have a plausible and
reasonably accurate UTC clock; it does not set the RTC from the network
provider. Reject malformed, oversized, duplicate required fields, out-of-range
coordinates, stale timestamps and results more than two seconds in the future.
Repeated timestamps do not extend the last sample lifetime. JSON uses reported
accuracy (at most 100 m for navigation); NMEA requires one checksum-valid RMC
and matching GGA from the same UTC second and location, optionally GST for
accuracy. NMEA HDOP is not represented as distance accuracy. A healthy NMEA
fix requires four satellites and HDOP <= 5. No invented satellite count.

Use an already-connected Wi-Fi station for repeated polls: no automatic radio
wake or reconnect on each poll. Manual Test may temporarily open Wi-Fi, then
releases it. HTTP is restricted to numeric local addresses by network policy;
HTTPS verifies certificates, rejects redirects and supports an origin-bound
Vault API record (user 'gps-external', detail exact HTTPS origin, GPS grant,
Bearer/Basic or supported custom fields). No query-string credentials. For
authenticated providers, the current shared Vault origin validator requires a
DNS-name HTTPS origin with default port. Location content is not logged.
Network/Vault/power/owner changes cancel or invalidate pending work.

One request at a time, bounded 8 KiB temporary worker stack and 2 KiB PSRAM
response; poll interval is a minimum delay after completion, not a real-time
guarantee. Failure backoff up to 64 seconds. Smart Power/lock pauses foreground
polls; explicitly running Track Logger can continue with an existing Wi-Fi
connection, subject to radio/sleep admission. The last sample expires rather
than maintaining live positioning without a successful update. GPS OFF blocks
all provider use, including manual Test. Configuration editing pauses automatic
requests; test results never publish a live position.

Opt-in Assist internal GPS uses a fresh accurate external position as the
existing AGA-B conservative MGA-INI-POS aid during its normal startup window,
in Hybrid mode only. Existing synchronized GPS/NTP UTC requirements remain.
No proprietary assistance download or phone-derived RTC write is required.
Maps and standalone tools identify external fixes; car history identifies the
external source; Track Logger starts a new segment at source switches and
writes GPX src provenance. Existing six-field recovery journal entries are
still accepted. No new persistent location cache or SD scans.

Validation checklist (pending hardware):
- Default Internal and existing Maps/Car/Waypoints/Track/GPS history regressions.
- External with GPS Auto and connected phone hotspot; no GPS rail for those
  tools; explicit GPS On still powers it, GPS Off stops provider and owners.
- Hybrid with native fix acquisition/loss, source labels, route following,
  logger segment boundaries; AGA position ACK if recent synced UTC available.
- Valid JSON, valid RMC/GGA, bad checksums, stale/duplicate/future timestamps,
  no fix, malformed/incomplete/oversize response, timeout, disconnected Wi-Fi.
- Local HTTP with Internet Off, remote denial, HTTPS TLS verification, Vault
  denial/revocation and source preference persistence/reboot.
- Foreground lock/Smart Power, background Track, rapid config save/test/cancel,
  radio conflict, shutdown and repeated worker memory release.
- Existing centralized recovery can quarantine the external provider screen;
  ordinary polling failures back off without restarting the device.

## GNM — smooth GPS presentation (A–G, J)

Maps owns one small in-memory motion filter (bounded by a 160-byte assertion),
and one reusable heading chevron. It consumes the already-selected live
internal/External GPS snapshot. Internal map presentation accepts a valid
location with at least three satellites; external fixes retain the existing
provider accuracy and expiry gates. Guidance retains its navigation-ready gate.
No new radio lease, task, timer, SD writes, network polls or GNSS configuration
changes. The existing 50 ms tile timer admits marker work at most every 100 ms
while moving; settled stationary fixes use the normal one-second refresh.
Camera animation is limited to a 250 ms cadence and two-pixel movement gate;
retained tile slots and existing tile cache are reused, with geographic
overlays repositioned together. Normal user pan/zoom and refresh still run.

Stationary fixes suppress small accuracy-scale wander; walking and driving
use different interpolation profiles and speed hysteresis. Valid speed/course
may extrapolate up to 750 ms (at most 37.5 m at the capped 50 m/s), never
indefinitely. Heading uses the shortest circular path and is hidden while
stationary or when course is unavailable. Source switches, invalid/expired
fixes, large jumps and screen/tool exits reset presentation continuity.
Manual pan leaves the camera under user control. A phone view hint never
creates a GPS marker. Navigation, GPX, car location, waypoints and
history still use actual fixes, not predicted coordinates.

The internal GPS marker keeps the last accepted raw position in RAM. It is
solid red through seven seconds since the accepted fix (while GPS is active),
hollow red afterward or when the receiver is off, and hollow grey immediately
on an explicit receiver no-fix report. Without a known position it is hidden.
Existing flash GPS history seeds a hollow marker after reboot; no additional
flash writes or history admission changes are introduced. Hollow markers
show the position age when known and older than one minute. Motion prediction
retains its original 750 ms bound and five-second freshness limit, and stops
on an invalid sample. External provider expiry/authentication is not extended
by the internal GPS grace period.

Map Settings > Smooth GPS movement is enabled by default and persisted across
reboots and map profile changes. OFF bypasses the motion filter and animation,
showing the original live position on the existing one-second refresh.
Toggling resets the filter so no previous predicted position carries over.
Test ON/OFF with both live GPS sources, manual pan, restart and profile changes.

GNM-H map matching and GNM-I IMU/dead reckoning are intentionally deferred.
GNM-J regression coverage lives in the map geometry simulator test. Hardware
validation: stand still outdoors, walk then stop, drive then stop (passenger
testing), pan/pinch/recenter, follow at several zooms, lose/reacquire GPS,
switch internal/external sources, lock/wake and exit/re-enter Maps. Compare
recorded GPX and power/memory diagnostics against the existing behavior.

### Maps menu navigation and recenter

Back and Cancel in Maps modal menus now return to the preceding menu using a
bounded UI-owned trail. The hamburger remains a close-all toggle. Opening a
secondary screen from a menu saves the trail only for the current validated
Maps session; lock, screen-off, tool exit, media/Vault changes discard the
return context. Canceling a direct Save Place returns to its originating menu.
Search's Saved Places manager returns to the search form, retaining the query
and filter but not stale search results. Successful map-picking/navigation
still returns to the viewport.

The first GPS recenter from a displaced viewport retains zoom. At an already
centered GPS/last-known position, another press selects the highest available
indexed zoom covering that coordinate. Legacy XYZ/remote sources have only
advertised zoom ranges; PMTiles coverage is based on archive bounds, not a
guarantee that every individual tile exists. No SD probe or additional network
request is performed by the recenter decision itself.

Hardware checks: repeat recenter at world/street zoom, with and without a live
fix; verify the 90px slider does not overlap its buttons; exercise long-press
location > Car > Cancel/Back, waypoint group/session/name > Back, Save Place
> Cancel, Maps Menu > Layers/Settings/Destination/Route/Manager > Back,
including lock/wake and saved profile changes. Confirm unsaved drafts are
discarded and successful actions still return to the viewport.

### OFA-A�C: offline first-fix foundation

GPS/NTP clock updates establish an eight-byte UTC/source anchor in internal
NVS after verifying the PCF85063 RTC readback. GPS assistance and daily
provider prediction selection share the trusted RTC clock. The ordinary Date
& Time source, local offset, and this-boot synchronization UI remain separate.
On reboot the anchor is eligible only when RTC integrity/running state and
calendar are valid and age is at most 30 days. Uncertainty is five seconds
plus 100 ppm of elapsed age (rounded up). A clock jump, oscillator failure,
expired anchor, or manual clock setting invalidates assistance trust. Failed
I2C reads suspend assistance; normal acquisition remains available. Active
trust is sampled at most every 30 seconds (failed samples may retry after one
second), not at each GPS tick. Manual clock writes require removal of the
old anchor first; otherwise the edit reports failure rather than creating a
misleading trusted clock. Daily provider selection skips uncertain midnight
boundaries. Existing firmware installations acquire an anchor on their next
successful GPS/NTP clock sync.

The existing last-known location checkpoint is only a coarse acquisition
hint. Its eligibility has a 24-hour absolute ceiling, a 1 km minimum initial
position error, a 300 m/s unknown-travel allowance (including clock
uncertainty), and a 3,000 km uncertainty ceiling. Reject rather than clamp
positions beyond that ceiling; without movement evidence this effectively
limits reuse to about 2 h 46 min. External GPS keeps its existing freshness
and accuracy checks. These estimates are policy allowances, not guaranteed
bounds or replacements for measured fixes. No new location history, SD
writes, or change to navigation/Maps acceptance is involved.

The existing UART parser reads MON-VER and SEC-UNIQID v2 using bounded,
read-only polls during the first 15 seconds of an eligible M10 receiver
session. A firmware/hardware fingerprint and six-byte chip ID are held in
RAM. The GPS Details registration section described below displays the live
identity on demand; no automatic external transmission occurs. On a normal
receiver stop, the freshest observed autonomous-orbit satellite bitset is
saved as a compact (at most 56-byte) identity-bound NVS checkpoint when
changed. GPS Details displays verified/partial/unverified identity, usable
orbit count, startup count (first observation within 15 seconds), previous
checkpoint count, intersection only when live identity matches, and trusted
UTC age/uncertainty. A boot checkpoint is marked as such; write failure leaves
RAM evidence available. Overlap is evidence only, not proof that orbit
predictions survived shutdown (the receiver can learn new data). The
checkpoint is not the receiver orbit database.

No tasks, libraries, stack allocation changes, or new radio leases were
added. Receiver database capture/restore, its age/compatibility policy and
SD backup remain subsequent OFA work. No receiver reset or flash configuration
writes are introduced. Validate on hardware with a successful initial GPS
clock sync, GPS off/on, reboot and full shutdown, and compare startup orbit
counts and time/position ACKs against the first navigation-ready time.


### OFA-D-F: receiver database backup and restore

The receiver remains responsible for autonomous orbit generation, validity
and battery-backed RAM retention. The watch does not calculate or modify
the orbit records. UBX-MGA-DBD snapshots are opaque, receiver-private data;
Internet MGA-ANO assistance remains a separate cache and injection path.

GPS Details > Receiver backup controls SD backup and restore (default ON).
Offline aid and Orbit prediction must also be enabled. Vault controls only
optional encryption: create an Encryption Key, grant it to GPS, and select
Protect: GPS receiver backup. With no key configured, GPS stores checksummed
plaintext and never accesses Vault for the backup. An unreadable policy or a
configured but unavailable key blocks the optional backup instead of silently
writing plaintext. Permitted Lock supports an explicitly granted key.
Disable encryption in Vault > Data protection settings; the GPS backup switch
is unaffected. Missing SD, USB ownership, or unverified receiver also prevent
backup without preventing ordinary acquisition.

Capture is attempted only during an existing awake receiver session, after
at least 60 seconds, a live fix and a recent idle orbit report with usable
satellite data (autonomous predictions, provider predictions or sufficiently
current ephemeris). The receiver decides which records are exported in its
opaque dump. Each DBD frame is checked, and the receiver's final
ACK must confirm the entire received message count. Incomplete, oversized or
rejected dumps are not saved. A failed capture is not repeatedly retried in
the same session. Successful saves are spaced at least 30 minutes apart.
There is no new GPS lease, shutdown delay, task, or forced wake.

The existing storage worker saves snapshots to `/GPS/receiver-a.dbd` and
`/GPS/receiver-b.dbd`. The secure-storage boundary chooses the encoding:
Vault-authenticated TENC when encryption is configured, or a GDP1 envelope
with a checksum over the entire plaintext snapshot (not authentication).
GPS writes `/GPS/receiver.part`, verifies it, and publishes the inactive
slot. Reads recover a valid staged file after interrupted publication.
Policy changes do not reinterpret old files as plaintext: GPS regenerates a
snapshot under the new policy, verifies publication, then removes the obsolete
other-policy snapshot. This is file replacement, not secure FAT erasure.
Until a new capture succeeds, previous-policy backups may remain on SD but
are not eligible for restore. Disabling backup itself does not delete files.
Media generation, GPS lifecycle changes and encryption policy revisions
invalidate pending work; Vault lock/grant changes matter only for encrypted
mode. The bounded dump is 48 KiB plus a 64-byte header; optional PSRAM buffers
remain limited to two during a save. Queue payloads are cleared when released.

Restore requires matching verified physical chip ID and firmware, trusted UTC,
and a successful receiver time-aid ACK. The host allows a maximum snapshot
age of 72 hours including both clock uncertainty estimates; this is a
conservative restore policy, not a promise that every orbit is valid for 72
hours. The receiver independently assesses its records. Skip restore if the
receiver already reports usable orbits for the saved satellite coverage,
a fix arrives, the storage read exceeds five seconds, or the 60-second startup
window closes.
Send one validated DBD frame at a time, require its ACK, and stop on failure.
GPS Details shows the current backup/restore outcome. Hardware TTFF and
receiver ACK verification remain necessary before treating this as proven.


### AssistNow device registration export

GPS Details exposes live, checksum-verified MON-VER software and hardware
strings, optional FWVER, PROTVER and MOD extensions, and SEC-UNIQID v2 chip ID
in hexadecimal. Missing information is shown as unavailable; no guessed
versions are used. The original two UBX response frames are retained in RAM
for the active physical receiver session. Identity backup/checkpoint layout
is unchanged.

With internal GPS active, Offline aid and Orbit prediction enabled, and SD
mounted, select Export AssistNow registration. The existing SD worker writes
/gps-assistnow-registration.json with the exact two full hexadecimal UBX
messages and a YOUR_ZTP_TOKEN placeholder. Replace the placeholder on the
computer, not on the watch, and submit to the official Thingstream ZTP API.
This explicit export contains the receiver identifier, not location history
or any actual provisioning token. Do not share the file publicly. Delete it
when no longer necessary. No automatic network request or on-device ZTP
credential handling is added here.


### OFA-G-I: internet predictions, coordination and diagnostic evidence

The registered Chipcode uses the existing GPS-scoped Vault API record
(user: gps-aga-chipcode, detail: https://assistnow.services.u-blox.com).
The direct HTTPS request asks for uporb_3 and gps,gal,glo. Almanac,
Live Orbits and arbitrary receiver commands are intentionally not requested:
the cache accepts only complete, valid UBX-MGA-ANO records. A custom HTTPS
provider continues to use the same dated format. The maximum cache is 42 KiB
in optional PSRAM (including space for BeiDou records from custom providers).
Only today's MIA-M10Q-supported GPS/Galileo/GLONASS records are transmitted; UTC
uncertainty crossing midnight prevents selection. Cached data is retained
over offline sessions. Loading checks an eligible previous or validated
staged replacement if the primary is stale or damaged.

Direct u-blox requests are conservatively limited to two admissions each
trusted UTC day, including manual requests and ambiguous network failures.
Provider configuration (enable, auto refresh, endpoint and Vault reference)
and the daily reservation share a 392-byte internal FFat record. Two verified
alternating slots under `/Settings/gps-aga-*.bin` retain the committed state
through interrupted publication. On first access, valid legacy `gps-aga/provider`
and `gps-aga/quota` NVS values are copied and verified before use; the original
NVS keys remain unchanged. No subsequent assistance settings or quota writes use
NVS. Other NVS namespaces, Vault secrets and SD caches are unaffected. Neither
FFat nor NVS is automatically formatted. Missing or damaged committed records
fail closed rather than restoring a stale quota. Full manual FFat erase is
outside this recovery guarantee.
The reservation survives reboots and cannot reopen an earlier
quota on a clock rollback. The reservation is made on the existing worker
immediately before the HTTPS request, after local network/Vault checks.
An unavailable quota store prevents direct requests, not normal GPS.
Automatic refresh is opportunistic (connected Wi-Fi, active GPS, awake),
uses a six-hour retry interval for the vendor and can refresh on the last
cached day. Custom providers keep the existing 15-minute failure retry.
No credential, query-expanded URL, or position is logged or exported.

Offline aid is the master gate for database restore and predictive orbit
injection; disabling it cancels transactions and clears time-aid ACK
eligibility. Explicit internet downloads remain available independently.
Orbit prediction controls native AssistNow Autonomous. Receiver backup has
its own GPS setting; Vault controls only its optional encryption. The internet
switch controls the provider cache. They
share one acknowledged UART transport. Database restoration has priority,
then NAV-ORB is requested and given at most two seconds to report updated
coverage. The provider skips satellites with fresh, known usable predicted
or autonomous orbits or sufficiently current ephemeris. Unknown or expired
records do not suppress injection. No extra radio leases, sleep overrides or
receiver resets are used; the physical startup window remains 60 seconds.
Natural navigation-ready fixes stop injection immediately. A 512-byte TX
ring is admitted only with the active GPS UART because the pinned ESP32-S3
driver otherwise exposes only its 128-byte FIFO, smaller than a DBD frame.

GPS Details now reports separate time and position aids, sent uncertainty,
position age, validated backup age at read, receiver database frame
counts, current-day internet cache count, accepted, retained, rejected and
unconfirmed messages. These values are diagnostic evidence, not proof of a
particular TTFF improvement. The same exclusive UART parser is reused in
the one-time UI fallback, avoiding a duplicated raw-registration buffer.

### OFA-J: hardware validation checklist

Run firmware build and simulator CI on the combined OFA batch; inspect the
linked memory report (no baseline or budget changes). Flash on the watch
only after successful build. No guarantee of TTFF is asserted before
hardware measurements. Record GPS Details and the assistance outcomes.

1. With a clear sky, establish a trusted RTC and record a baseline with
   Offline aid, Orbit prediction and Internet GPS Assistance disabled.
2. Enable Offline aid alone, cycle GPS, and verify time/position ACKs, age
   and uncertainty. A manual RTC change must remove trust until GPS/NTP sync.
3. Enable Orbit prediction and keep GPS active/awake long enough to collect
   usable autonomous orbits. Verify unencrypted SD backup first; then configure the optional GPS backup
   Vault key and verify encrypted backup. Cycle GPS, reboot, and test overnight power-off.
   Compare initial coverage, backup eligibility and DBD ACK counts.
4. Register the receiver with the exported UBX frames; configure the
   Chipcode in Vault. Download once, inspect provider status and cache, then
   cycle GPS with Wi-Fi off. Compare retained, accepted and rejected frames.
   Confirm quota persists across reboot and the third direct request is
   refused. Verify no current-day injection near an uncertain UTC boundary.
5. Exercise denied grant, full Vault lock, missing/ejected SD, corrupt
   backup/cache, stale RTC, radio OFF, and interrupted transfer. Ordinary
   acquisition must remain possible without restart or quarantine.
6. Repeat outdoor walking/driving (passenger testing) with Maps and Track
   Logger. Compare first navigation-ready time; record UI stack headroom,
   internal RAM and PSRAM. Verify normal navigation and tracker recording
   are unchanged. Compare repeated trials, not a single TTFF observation.

### NVS-A-G storage update

Maps configuration, layer rules, collection selections, named profiles and provider
records now use internal FFat, independent of SD. The former NVS keys are
verified one-time migration sources; map schemas and storage/index policy are
unchanged. External GPS config uses the same bounded internal store. GPS
last-known location saves a compact 56-byte checkpoint in NVS, preserving the
newest valid legacy location. See `internal-record-storage.md` for the
migration and cleanup contract.


### TRP-A-G: compact recording and bounded track display

TRP-A-G originally introduced a canonical, little-endian CTRK1 recording (new sessions now use CTRK2; see PLY-I/M below)
in `/maps/mapsdata/Tracks` with extension `.trk`. A 24-byte checksummed
header records the session UTC, filename suffix and selected interval.
Each point uses 16 bytes: signed E7 latitude/longitude, UTC seconds (zero
if unknown), and signed centimetre altitude with altitude-valid,
segment-break and external-source flags. A 32-byte block header carries
the first ordinal, point count, coordinate bounds and CRC32 over the
header and points. A block contains at most 64 points. The existing
sampling contract and one-minute asynchronous checkpoint are retained;
the 256-point pending RAM buffer is not discarded on admission failure.

The hidden `.recording.trk` is already the native format. A checkpoint
acknowledges only a verified complete block. Stop validates the journal
and publishes by same-directory rename rather than constructing XML.
The recorder rotates at 65,536 wire entries per file (not 8,000). Explicit
Recover validates confirmed prefix and ambiguous batch identity; a torn
tail can be copied to a verified recovery file before publication.
Complete corrupted blocks are rejected, not silently dropped. Legacy
`.recording` journals can still be recovered to GPX, and saved GPX
files remain readable without conversion. New tracks are not encrypted
by this format; CRC is for integrity, not authentication.

Track History and Map Collections accept recorded GPX and both CTRK1 and CTRK2.
History offers **Export GPX** for one selected native track, streaming
verified points to `/GPS/TrackExports` without changing the original.
Existing exports are not overwritten.

The TRP baseline used eight-byte world coordinates, 64-point block envelopes
and up to 65,536 projected points per scene. PLY-C/D supersedes that
display allocation with a bounded timestamped sampling budget (below). Raw route geometry remains within the existing route
budget; simplified overviews are not offered as precise navigation
routes. Rendering rejects off-screen blocks, simplifies within the
viewport, retains discontinuities and reuses clipped draw commands
across partial LVGL invalidations. The display budget is 768 saved-track
segments and 512 live dots; exceptionally dense views may be limited.
Existing GPS/radio, SD leasing, sampling, layer controls and navigation
ownership are unchanged.

Simulator regression: four hours of valid synthetic fixes at a five-second
interval produced 2,881 cadence samples and 53,800 bytes before the
forced Stop endpoint refinement; with one additional endpoint it produced
2,882 points and 53,848 bytes. The previous isolated
GPX baseline was 291,192 bytes for the same point count. The largest
reported field-test GPX size was corrected to about 64 KiB; actual field
sample counts differ from the continuous-fix simulator baseline.
See the hardware checklist for actual size, map frame time and memory tests.

### PLY-A/B - Shared Map Sampling and Playback Sampling foundation

`map_sampling.h` provides a 16-byte timestamped projected point and a 4-byte reference to an immutable visualization snapshot. The same caller-buffered streaming sampler can thin points from validated source blocks (Map Sampling) or references into already retained points (Playback Sampling). Candidate budgets are 4096 map points, 400 playback target/512 maximum; allocation of per-source quotas reserves endpoints and prioritizes discrete waypoint/car events before distributing remaining capacity proportionally. These budgets are design defaults, not yet applied to Maps rendering. Adjacent ordinal buckets merge in place and double their interval at pressure, retaining stronger direction/chord-deviation candidates and propagating discarded segment breaks. Endpoints are retained when the quota is at least two; a quota of one retains the first point. Direction scoring uses wrapped projected coordinates and a latitude-band minimum leg threshold to reduce GPS-jitter bias. Reassessing the coarser neighborhood and carrying prior scores helps preserve broad bends. Sampling is approximate: fine features can be lost when the cap is exceeded. The sampler does not allocate, read SD, manipulate LVGL, or alter source files. PLY-C/D will integrate it into existing loaders; existing render and guidance paths are unchanged in this batch. PLY-E/F will add chronological reference selection and UI. Undated records (UTC=0) are valid map points but will not enter the playback timeline.

### PLY-C/D - Map Sampling integration

Saved native tracks stream validated blocks into the existing route overview and the same direction-aware map sampler in one read. The 4096-point shared display budget replaces the old 65,536-point projected cache (maximum 64 KiB for sampled coordinates/time/flags, plus block envelopes; route storage and render caches remain separate). A metadata-size estimate assigns per-file quotas, and unused allocations are redistributed to subsequent files. Small tracks stay complete when their quota permits; ordinary GPX/KML/GeoJSON geometry and the pre-existing navigation overview are unchanged. Recorded GPX times are parsed only for the sampled display path using bounded UTC scratch; timestamps without an explicit valid ISO-8601 UTC/offset remain undated. Hidden saved tracks retain route metadata but no display sample cache; disabling releases it without SD reads, enabling can rebuild it. In-use guidance defers a rebuild. Sampled versus incomplete scenes are reported separately.

Saved waypoints and car history embed the same 16-byte point in the existing source-specific display record (rather than duplicating the coordinates). The existing 512-point caps remain; live waypoint records retain priority and are not thinned. Discrete saved records share a bounded ordered stream within each layer; group/file endpoints receive higher importance, and small selections stay complete. Waypoints examine up to 128 group candidates within the selected scope; car history uses the existing bounded monthly-file traversal. Limits, failed reads and sampling are reported. Map-only car-history requests sample the full admitted selection rather than truncating to the newest page; standalone history pagination, editing, restore/navigation details, Vault grants and source files are unchanged. Source IDs are per-recorded-track and per discrete layer stream; original names and car file/entry IDs stay with retained records. All samples are actual saved locations, and no sampled geometry is used for route guidance or GPX export. Playback remains unimplemented until PLY-E/F.

Validation: compare small and multi-day track memory and viewport quality before/after, confirm saved layer switches and existing guidance behave the same, test grouped/car history over the display cap and verify raw data remains intact. Sampled display may omit fine geometry, particularly at street zoom; check on hardware before tuning the point budget. Metadata scanning and direction scoring add one-time loader work, not work at every frame. No hardware performance measurements yet.

### PLY-E/F - Chronological reference playback

Maps offers **Play** when its enabled saved layers contain at least one
valid, dated map sample and their loaders have settled. Existing temporary
Track Logger and Waypoints history selections use the same entry point;
ordinary imported routes, live tracks, live waypoints, the current car
location and undated saved data are excluded. Temporary Car Finder history
selection is integrated in PLY-G/H below.

Playback borrows the existing map-sampled track, saved waypoint and car
history buffers. It allocates a single PSRAM timeline (at most 8 KiB with timing scratch,
including 512 four-byte references and up to 66 source spans). The
second-level direction-aware sampler uses effective selected-file travel time and
available dated sample count to choose its budget; the original
400-point target and 512-point hard cap still apply. Discrete saved events
retain priority; up to half the budget is reserved for track samples if
events would otherwise exhaust it. See the duration policy below.
The sampled references are sorted once by UTC, with source/ordinal order
as a stable tie breaker. No copied geometry, interpolated positions,
recording modifications, SD parsing or new worker are required.

The initial overview fits the eligible dated map samples using the
existing map zoom levels; the underlying saved geometry is dimmed and
the single moving marker uses its source-layer color and a white ring.
The panel shows UTC, source type and sample progress. Pause/Resume, speed
(0.5x/1x/2x), Stop and Replay controls use the existing Maps UI timer,
without a separate playback timer. Each tick advances at most one actual
reference; gaps within the same file consume proportional time, while
manual pauses and inter-file gaps are compressed (PLY-I/M). Tile loading occurs only through normal viewport behavior, not
as a consequence of every playback step. Pan/zoom remain available;
GPS following is suspended by the manual overview (GPS ownership and
recording are unchanged). Stop/Back releases the timeline and keeps the
overview visible. On completion the reference allocation is released
immediately; only the final marker and progress remain until Stop/Back
or Replay. Source/selection revision, media generation, Vault epoch,
tool policy, recovery, screen lock/off and unload invalidate playback.
Normal saved geometry returns at completion; the normal map controls return on Stop or Back. The
reference list does not outlive its map snapshot.

Validation: pure timeline tests cover UTC ordering, stable ties,
undated exclusion, endpoint/turn retention, mixed-source quotas, bounded
storage, unchanged source points, and pause/speed/finish including
millisecond wraparound. The map UI regression exercises temporary
selected track playback, speed/pause/resume, Stop/Back, unchanged scene
revision during playback, and cancellation when a waypoint selection
snapshot changes. Actual device display performance, tap comfort and
PSRAM usage need hardware validation.
### PLY-G/H - Car Finder entry point and playback lifecycle

Car Finder retains the existing entry-by-entry history, restore, navigation
and deletion actions. History > **Select files for map** opens a separate
temporary selection of canonical monthly history shards (up to eight,
matching the Track Logger and Waypoint selectors). The newest bounded
24-file page is listed through the existing storage worker, with
cooperative cancellation, fixed View/Back and page controls, and scrollable
large file rows. Subsequent pages retain the selection. Pending/cancelled
results never touch LVGL from the storage worker; closing the picker
invalidates and releases its page/selection. No file or collection setting
is changed by the selector.

A selected-file map contains only those car-history locations, independent
of the persistent Car Location History layer toggle or per-file display
rules. It still uses the existing secure car-history reader and Vault
permissions; an unavailable, missing or unauthenticated selected file is
reported as partial, not replaced with other records. A temporary shard
selection allocates no more than 32 map records per selected file (256
maximum for eight), versus the normal root-view cap of 512. The map fits
the selected locations, reports file/location counts and offers the same
Play controls for dated samples. The playback allocation remains bounded
at 8 KiB and borrows the same published samples without another SD read.
The temporary view is protected by the existing sensitive car-history
screen policy even when the persistent layer is off.

Back first stops playback; Back again restores the selected filenames in
Car Finder's picker. Back from the picker returns to ordinary history.
SD generation, Vault epoch, tool enablement, recovery and map-source
revision checks guard both the map and the playback timeline; the
file-list worker also rejects stale tokens, media, Vault and selection
source revisions. No change to the active parking coordinate, GPS
logging, persisted file format or general Maps settings.

Simulator coverage includes multi-file/page selection, a deliberately
disabled persistent car layer and file rule, unchanged collection and
file settings after a round trip, denied encrypted reads, invalid
paths, missing selected files, late picker completion after leaving,
tool disablement, mixed saved track/waypoint/car playback through
completion, Replay and SD removal. Hardware validation is still required.


### Dynamic playback duration (separate from speed)

The normal-speed overview duration is determined from the retained
second-level reference count, not the original travel time or a real-time
playback multiplier. One reference takes 2 seconds; the target grows
linearly to 30 seconds at 400 references and stays capped at 30 seconds
through the 512-reference hard limit. A dense short trip must not inherit
a lengthy animation simply because the recorder sampled frequently, so
the timeline also applies an effective-trip-time-based reference budget, interpolated
between these points:

| Effective track time | Reference budget | 1x duration at budget |
|---|---:|---:|
| 5 minutes | 32 | 4.2 s |
| 30 minutes | 64 | 6.4 s |
| 1 hour | 96 | 8.7 s |
| 2 hours | 144 | 12.0 s |
| 4 hours | 224 | 17.6 s |
| 10 hours | 400 | 30 s |
| 24 hours or longer | 512 hard limit / 400 target | 30 s |

Sparse or more heavily thinned selections finish sooner. Per-source
endpoint quotas can raise the span-based budget within the existing hard
limits when many sources are combined. Undated locations remain excluded
from playback. If only discrete events or zero-duration tracks are selected,
use the point-count budget rather than elapsed UTC span. The original 0.5x/1x/2x controls multiply animation speed
independently (nominal half, original or double speed, not recorded
travel speed). For example, a 30-second normal overview targets 60 or
15 seconds at 0.5x or 2x. Pause and severe UI stalls may extend elapsed
wall time. The clock distributes millisecond rounding across all samples,
anchors normal deadlines to the scheduled cadence, and shows at most
one new marker per tick without catch-up bursts after a stall. The
existing map timer polls more closely only during dense/fast playback;
there is no new timer, worker, allocation or SD read.

Simulator coverage checks a 361-point half-hour trip, sparse/400/512-point
duration limits at each animation speed with 20 ms scheduler granularity,
rollover, pause/resume, speed changes and long UI stalls.


### PLY-I/M - Time-proportional playback and manual pause metadata

**Storage.** New native recordings use the 24-byte CTRK2 header, with the
same point layout, 32-byte CRC-protected block headers and maximum 64
wire entries per block. The reader accepts CTRK1, CTRK2 and existing
recorded GPX; old firmware cannot open CTRK2 (even without pause entries).
No existing files are rewritten. An actual completed manual pause adds
one typed 16-byte entry: impossible latitude `0x80000000`, start UTC,
resume UTC and `PUS1` type tag. The block CRC, sequence, length and
acknowledged-prefix digest include these entries. Block spatial bounds,
point counts, live geometry, distance, exported GPX points and track
sampling exclude them. The 8,000-point rotation threshold excludes metadata; the 65,536 wire-entry hard limit includes it;
ordinary GPS points remain exactly 16 bytes. GPX export retains ordinary
segment boundaries, not CALLISTO-specific manual-pause interval metadata.

Pause metadata is enqueued only on a completed pause/resume with reliable
UTC (same timestamp source as recording where available, sanity-checked
against monotonic duration). When the clock is unknown or changed, do not
invent the interval. A stop while paused requires no event beyond the
last recorded observation. A rare completed pause requests an ordinary
asynchronous checkpoint; no synchronous SD write or new timer. Eight
extra PSRAM queue slots reserve space for pause entries, with the existing
terminal point reserve preserved. If even that reserve fills because of
SD failure, resume waits for queue space instead of silently losing a
known pause. Recovery retains verified entries and refuses a corrupt
complete block, preserving the existing ambiguous-write contract and
old disk-only recovery. Metadata-only parts contain no usable coordinates
and are discarded instead of publishing empty tracks.

**Map Sampling.** The existing loader records each file's actual dated
first/last UTC and known manual-pause intervals during its normal read,
before geometry thinning. Multiple recorded GPX tracks in one file share
that file's UTC span. Pause ranges are clipped and merged; allocate a
small PSRAM list only for v2 files containing metadata, up to 64 intervals
(512 bytes per file, grown in small steps). Allocation failure or overflow
keeps valid geometry and already known intervals, and displays **Timing
limited** rather than inventing or silently assuming full coverage.
Legacy files cannot distinguish GPS interruption from historical manual
pause, so their gaps are included. Long ORIGINAL timestamp gaps prioritize
the actual preceding/following coordinates in the first sampler; the
second sampler inherits those scores without inferring stops from sampling.

**Playback.** Merge dated points globally in chronological order. Build a
union of active per-file intervals (first to last timestamp minus known
manual pauses). Overlap contributes once: a pause in one file is not
removed when a different selected file covers that same time. GPS loss,
traffic, parked periods and other gaps within a file remain elapsed time.
Between files, time outside all selected tracks is compressed to a brief
200 ms requested transition at normal speed; timestamped waypoints and
car events are inserted chronologically, including outside travel spans.
When no active track time exists, use uniform point-count-based playback.
Scale intervals proportionally to active UTC coverage and keep the global
2�30 second target at 1x. A 40 ms minimum normal marker interval protects
UI cadence at 2x; transition extras are collectively capped at one fifth
of the duration, so the exact requested ratio may be adjusted for dense
selections and many transitions. Weighted minimum allocation distributes
millisecond rounding within the total target. The final marker remains
visible. User pauses and serious UI stalls can extend wall-clock duration.

One optional bounded timeline allocation (<=8 KiB including four-byte
references, interval scratch and per-source cursors) borrows the sampled
geometry and pause metadata; no second track copy, additional storage
read, background worker or timer. The same snapshot/session/media/policy
invalidation rules apply. Release all timeline memory after completion or
stop and all per-file metadata with the overlay snapshot.

Validation includes v1/v2 CRC and journal recovery, actual pause/resume
metadata with ambiguous acknowledgement, torn v2 tails, native map load
and GPX export, seven separate daily trips, overlap and clipping, long
within-file gaps, 300 reference-model comparisons, speed and duration
limits, and map/UI/storage regression tests. Physical watch validation
remains required.

### Live playback — isolated current-part snapshot

Live playback samples the current in-memory recorder part on the UI task,
in append order, using the existing direction-aware sampler. At most
400 16-byte points plus bounds and count are held in a Maps-owned
PSRAM allocation (under 6.5 KiB); no saved timeline, sort, SD track file
read, or storage job is needed. UTC is used only for the label, not pacing.
Uniform point-count-based timing uses the existing overview clock.
The snapshot survives recorder buffer reuse and part rotation, and is
retained for replay/scrubbing until the playback view closes. Live trace
updates do not invalidate the frozen playback overlay. Vault session,
media and UI lifecycle controls still close and clear the snapshot.
Normal map tile/overlay loading and the recorder's existing asynchronous
write/checkpoint pipeline remain independent.
