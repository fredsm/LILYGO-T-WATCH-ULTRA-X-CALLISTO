# GPS and API tools

The GPS radio page and Tools > GPS are the same dashboard. The Tools entry replaces Car and the standalone UDDA tracker. Existing layouts with old tool names simply ignore those names; use GPS and API Tools instead.

## GPS ownership
The main-task GPS manager holds independent leases for Manual, Car Finder, Map, Waypoints, Track Logger, Meshtastic location sharing, and ADS-B. The first lease starts the rail and UART; the last release powers them down. Native consumers use generation-checked snapshots and fresh fixes (under 5 seconds, at least four satellites). GPS OFF (including Quick Controls or Task Manager) stops all leases and revokes mesh position sharing. Screen-off pauses foreground navigation leases until wake and stops track and ADS-B sessions; explicit Manual and opted-in Mesh leases remain active. The add-on SDK continues to read cached samples without acquiring the hardware.

## GPS diagnostics
GPS Status and the radio page share the same UI. GPS Details is a secondary scrollable screen with checksum-validated GGA/GSA/GSV/GST diagnostics, reported visible/used satellites, strongest 16 C/N0 values, HDOP, first GGA fix time and UART counters. Horizontal standard deviation is derived from GST only; unavailable fields are not estimated. This is passive NMEA monitoring; no receiver configuration, assistance, power policy, or network changes. Back returns to the original GPS page. Signal reports are deduplicated within a talker; mixed GN reports can overlap other talkers.

## Persistent location history
The central UI-owned service stores at most ten reliable timestamped locations in a single versioned NVS blob, independent of the SD track logger. The first qualifying fix in each session is saved; movement of at least 100 m and a minimum 60 s write interval add a record; five minutes stationary refreshes the latest record. Shutdown can save a changed reliable fix. Requires fresh coordinates/time, at least four satellites, HDOP <= 5 and no reported 2D/no-fix on hardware. GPS Details > Location History lists records and opens them in Maps. Disable clears persistent records; Clear suppresses writes until the next GPS session. Existing legacy /Meshtastic/last_fix.txt is no longer read or written; it is not automatically deleted or imported. NVS is local, not encrypted by this feature, and does not change the live fix policy. No assistance injection or automatic network sharing.

## GPS tools
* Car Finder saves a parking position and displays distance and direction.
* Maps uses local SD tiles at /map/z/x/y.png and cached location when no live fix exists.
* Waypoints holds up to 12 named positions in /gps_waypoints.csv; save, select, see distance/bearing, open on map, or delete. Names can contain at most 24 characters, excluding commas and line breaks.
* Track Logger starts only on request. It appends a session marker and a fresh GPS sample every five seconds to /gps_tracks.csv; each row contains session-start uptime, elapsed milliseconds, latitude, longitude. Recording stops on exit, screen off, explicit GPS OFF or SD queue failure. Accepted writes drain through the managed SD queue. Files are local; no networking is performed by these GPS tools.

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
MVT type-1 PMTiles with none/gzip compression now load through the same worker as PNG. A bounded software renderer fills polygon rings with even-odd holes, clips lines before rasterizing, and draws POI markers into a 256×256 RGB565 buffer. The built-in style recognizes common OpenMapTiles layer names and road class/highway attributes (including paths). Malformed tile payloads fall back to legacy PNG. Rendering uses fixed scratch allocations and a per-tile work limit. No custom styles, font labels, tile-wide collision resolution, JPEG/WebP or arbitrary vector schema styling yet. Directory caching, attribution extraction, physical-device performance and broader real-world archive compatibility remain to validate.

### Directory cache (Phase 3F)
The map worker retains up to two decoded PMTiles directories (normally root and current leaf), with a combined 512 KiB PSRAM budget. Cache hits avoid SD reads, gzip decompression and directory parsing. Cache identity is the storage media generation and tile request epoch; cancellation releases cache memory after the outstanding job completes, and map reopen/remount invalidates entries. Archive files must remain immutable while a map is open. Replacing an archive requires closing Maps or remounting SD. This is distinct from the decoded RGB565 LRU cache. Direct diagnostic calls should run outside an active map worker session.

Split-file validation now scans all parts once per worker cache session; later requests recheck the manifest and the lengths of each part they actually read. Direct metadata inspection still validates all parts. Directory allocations use the actual encoded entry count instead of the maximum possible count. A cancelled worker releases the directory cache before signaling completion, including when the screen is no longer polling.

### Vector rendering efficiency
The renderer parses and classifies a tile once, then draws the collected feature spans in stable style order instead of reparsing protobuf for each paint pass. The temporary PSRAM draw list is bounded to 16,384 recognized features and sized from the encoded input. Spans borrow the input tile until rendering completes. Over-limit tiles are rejected without publishing partial pixels.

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

### Phase 7C — persistent library catalog
Versioned bounded catalog `/maps/index/catalog.bin` includes local PMTiles and geographic overlays across new and legacy roots regardless of selection. Records include path, logical size, header/sample fingerprint, archive part count, compression, format, geographic bounds, zoom and header compatibility. Maximum 256 records (128 per root); no full tile or geometry scans. Checksummed cache, bounded reads and temporary-file publication; cache loss/read-only media do not prevent map use. 7C provides the catalog API; 7D integrates it with active index builds. Incremental metadata reuse and stronger change detection follow in 7E; current refresh reads headers for all archives, not full archives. Header compatibility is not full archive validation.

### Phase 7D — selection-specific active index
`/maps/index/active.bin` stores only eligible basemap archive metadata for selected collections and enabled layer rules. The selection fingerprint includes scope version, selected paths, basemap/overlap policy and selected catalog identities, status and rules. Valid cache hits reuse spatial records; mismatch/corruption triggers reconstruction and best-effort persistence. Legacy XYZ metadata is refreshed separately. The storage worker uses the new catalog and active cache, falling back to direct scoped discovery if the full catalog is truncated or allocation fails. Overlay records remain in the library catalog; overlay worker integration and layer-group expansion follow later. Current catalog refresh still scans headers; 7E incremental detection will reduce repeated reads. Tests cover cache roundtrip, selection, disabled files, empty selection, corruption and regeneration.

### Phase 7E — incremental discovery
Catalog v2 refresh rescans bounded directory names and checks ordinary file size, first/last 128 bytes and FAT modification timestamp (hardware). Unchanged metadata is reused, additions/replacements are inspected, removed paths disappear, unchanged catalogs are not rewritten. Split archives are fully rechecked for part presence and size on refresh. Force refresh bypasses metadata reuse. Sample fingerprint is not a cryptographic full-file identity: same-size internal changes with preserved timestamps/samples may require force refresh; map session/media generation still invalidates tile caches. No archive files are modified. Stats report reused/inspected/removed and elapsed time.

### Phase 7F — zoom buckets and geographic lookup
Runtime spatial index derives 19 zoom bitsets (304 bytes for 128 sources), iterates only set candidate bits and computes tile bounds once per request. Geographic and antimeridian filtering, type preference, priority, specificity and fallback order are unchanged. Buckets are rebuilt from persisted active records, never stored as authoritative state. Existing direct ranking callers remain supported without buckets. Regression compares bucketed and linear results and invalid tile coordinates.

### Phase 7G — Index Manager
Map Manager exposes a worker-backed Index Manager showing library and active draft counts, invalid/unsupported records, overlays, possible duplicate headers, reuse/inspection/removal counts, elapsed refresh and active build/load time, representative lookup microseconds, index byte sizes and zoom candidate counts. File detail list is paginated. Refresh and force rebuild never modify source files; temporary report is PSRAM and released when leaving. Duplicate detection is advisory only (size/header/type), never automatic suppression or deletion. Full PMTiles root validation remains available via existing Archive details / Validate again. Index results use draft selection and returning to Maps invalidates runtime index, which reloads saved selection. Physical performance measurements remain outstanding.

### Phase 7H — source rules and layer-aware index
Persistent v2 source rules add role (automatic/basemap/vector overlay/raster overlay), group 0 additive for overlays or 1–4 exclusive, opacity, order and display zoom limits. Legacy rule records migrate in memory; profiles retain their original selection. Active and catalog caches version-bump and rebuild. Alternative basemaps still choose one candidate per tile; matching bounds or partial fingerprints never prove duplicate content. Role-specific ranking allows complementary sources without duplicating basemap rendering. Hybrid preference is added for the next compositor stage.

### Phase 7I — map layer settings
Map Layers retains per-file enable controls for all supported formats. Tiled sources expose role, priority, overlay group (0 additive, 1–4 exclusive), opacity steps, order and display zoom limits. Hybrid is available as a basemap preset. Changes remain draft until Apply, persist with collection/profile settings, and invalidate active index and tile cache through the existing manager return. Geographic files retain independent visibility; per-feature styles and opacity are not implemented for GPX/GeoJSON/KML in this stage.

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
