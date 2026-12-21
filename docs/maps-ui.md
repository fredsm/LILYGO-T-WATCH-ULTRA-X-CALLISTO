# Maps UI refinement (UI-1 through UI-7)

Main map: translucent search and destination at top right, GPS recenter at bottom center, hamburger at bottom right, inset 14 px left and 12 px up from the previous origin. Its 52×52 px touch target has a full translucent circular body and centered hamburger icon, with no concave cutout. Custom line icons. Default zoom controls hidden; enable vertical slider and plus/minus in Map Settings. Pan and double-tap zoom; long press opens location actions. On the Ultra, pinch inward to zoom out and spread to zoom in. Each step selects an available level around the midpoint of the fingers. The temporary zoom badge identifies the archive limits. Pinching switches to manual positioning when the zoom changes. Tap GPS to resume following. Floating backgrounds are 30% opaque (70% transparent). NVS display preferences persist on hardware; simulator NVS is session-only.

Map Manager and Search selectors use an explicit high-contrast dark palette for both the closed dropdown and its open list, including the selected row and arrow.

### GPS tool shortcuts

- Long press a map location to set the destination, save a place, save a waypoint, or manage the car location and live tracker (subject to enabled tools).
- **Save as car location** offers Current location (fresh GPS fix required), Map center, and Pick on map. The saved `CAR` marker and Remove car location action use the same `/car.txt` as Car Finder; saving/removing requires available SD storage. Picking a car location does not start guidance.
- **Start / Stop live tracker** invokes the standalone Track Logger with its selected sample interval. Recording continues independently of Maps. Live Track visibility remains controlled in Layers; stopping publishes the normal track file.
- **Save waypoint** selects or creates a persistent waypoint group in `/maps/mapsdata/Waypoints`, then names the long-pressed coordinate. Auto Name populates the editable field (numeric or alphabetical sequence); Save explicitly writes it. Keep adding to this group skips the group prompt; Ask every time repeats it. End live waypoints closes the editing session and selects the completed group in Map Collections when capacity permits. No GPS lease is added. Layers separates Live Waypoints, Waypoints, Live Track and Tracks. Saved groups and recorded track collections remain independently selectable.

Menu > Route: contextual calculate, preview, start/stop, recalculate, save and clear; Routing Settings contains engine, profile, avoidance, trails, Auto Recalc, graph path and legacy route actions. Delegated provider configuration remains in Map Manager. Saved Routes and Trails are accessible from Route. Destination > Personal search opens the existing personal search filter, not a separate waypoint picker.

Pinning a destination starts direct bearing guidance. The yellow line points toward the pin and can cross obstacles. Tap **Route** to choose a travel profile in Routing Settings, calculate from a fresh GPS fix and start guidance. Offline routing requires a compatible road graph (`.rg2`) under `/maps/index/routing/` for automatic discovery. PMTiles provide the displayed map. A configured routing provider can also calculate routes.

Tap **Cancel** below the guidance banner to stop direct, calculated or imported track guidance and clear the active destination. This keeps Maps open and preserves saved routes, places and track files.

Menu and destination modals preserve map position. Explicit secondary screen launches suspend GPS lease and cancel pending route work while retaining existing geometry, viewport and imported scene. Returning resumes if the same screen, media generation, Vault epoch and power/tool policy are valid. Applying map changes invalidates imported trail selection; calculated routes remain subject to their normal media/epoch checks. Lock/off/abandon cancels and releases retained state. No background guidance on secondary screens.

## UI-A / UI-B: compact menus

- **Maps menu:** Search, Destination (saved places and destination actions), Route (settings, saved routes, trails), Layers, Map Manager, and Map Settings (including Go to map region when coverage is known).
- **Map Manager:** Map Profiles, Map Collections, Providers, Download Map Data, and Index Manager. Providers groups independent Map, Search and Routing providers. Map Provider has an Advanced map settings page for layer priority/order, zoom limits and cache controls; all edits use the same draft and Save action.
- **Search:** Select All sources, Personal, Map data, Imported, or Online only explicitly from a dropdown. Changing the selection repeats the query using the existing provider policy.

Simulator regression exercises visible floating controls, zoom toggle, menu/route/settings, destination pick cancellation, pin/clear and search/back. Manual acceptance: verify icon appearance on 410x502 rounded display, readability over bright tiles, touch hit targets, scroll reachability, long press, guidance/recalc banner, repeated secondary screen visits, lock/off cleanup and actual device gestures. CI pending; physical multitouch capability not verified.

## Map Manager full-screen layout

The header Back and centered footer Cancel remain fixed while the content scrolls. The five manager entries and nested navigation use dark-blue rows with a right arrow; Save/Apply actions use green and destructive actions use red. Back and Cancel leave the current editor, confirmation or submenu before returning to the Maps menu. Busy storage jobs retain their admission and completion handling.

### Map Collections

- **Browse & Select:** starts at `/maps/mapsdata`. Select a folder recursively or an individual supported archive/overlay file. A separate arrow opens folders without selecting them. A checked row may be inherited from a parent; use Manage Files to disable individual inherited files. A partially selected folder shows `[~]`. Selecting the parent consolidates explicit child selections. Up to eight explicit paths are supported.
- **Selected Collections:** review, remove or clear selected paths, then Apply collection settings. Existing legacy paths can still be removed here, but there is no separate legacy-root browser. An unconfigured map starts with no collection selected.
- **Manage Files:** enable/disable files and edit archive role, priority and rendering limits. File preferences save independently (archive move/delete changes still require Apply). The spatial index retains compatible archive metadata, updating eligibility and zoom buckets in RAM when the selection is unchanged and no worker is using it; otherwise a normal asynchronous refresh is needed. No per-tile flash lookup.
- Tracks, Waypoints and car_location_history remain explicit opt-in collections: selecting the entire mapsdata root does not silently load recorded/private location data. They are presented in the same browser but loaded by their existing format-specific readers. File switches affect saved map layers only, not recording, live markers, or the standalone GPS tools.

### Content-based data identification

File names are discovery hints only. A bounded (4 KiB initial; up to 1 MiB for GeoJSON) content probe selects the native PMTiles, GPX, GeoJSON or KML parser. Ordinary PMTiles can load under other suffixes; the canonical .pmtiles name remains required for split manifests and archive management. Existing CALLISTO Track Logger GPX recordings retain the creator attribute `CALLISTO Track Logger v1`. New recordings use the CTRK2 binary identifier in the Tracks data folder (CTRK1 remains readable); GPX export is optional and does not replace the native file. CTRK2 embeds completed manual pause/resume metadata for proportional playback without increasing individual GPS point size. Waypoint CSV accepts `#CALLISTO,WAYPOINTS,1,` or `#CALLISTO,WAYPOINTS,2,` (version 2 adds UTC seconds); car history CSV requires `#CALLISTO,CAR_HISTORY,1,` as the first-line identifier; no unidentified legacy CSV is imported. Protected GPS files are authenticated through their dataset-specific Vault policy and then type-checked; misplaced private data is skipped rather than opened as a generic overlay. Manage Files shows skipped filenames and reasons using bounded discovery, and Diagnostics records reason codes without logging private paths or coordinates. Geometry loaders independently validate the complete data before publishing results. Unsupported or damaged data is not a recovery/quarantine trigger. No boot or mount scan is introduced.

### Live and saved GPS layers

The Layers menu lists Live Waypoints, Live Car Location and Live Tracker first; Saved Waypoints, Car Location History and Saved Tracker next; then vector groups. Individual file visibility belongs to Map Collections > Manage Files; temporary selective views belong to the GPS history pickers. Layers does not duplicate either list or retain an additional per-file scene menu snapshot. GPS rows use the same color as their map geometry. Live waypoints are yellow individual point markers; saved waypoint markers are purple. Neither waypoint layer draws connecting lines, and waypoint markers are rendered above the live tracker trail. The active group uses the existing revision-checked worker snapshot, independent of saved file visibility. Live tracker is cyan with regularly spaced screen-space dots along the RAM recording snapshot, respecting segment gaps; saved recordings use blue solid geometry. The current car marker is lime green and independently switchable; historical spots are coral with local `mm/dd/yy` labels where space permits (no fabricated date for an undated point). No new location reads run on the draw task. Imported route guidance keeps its own highlight.

If a tile read finds a confirmed missing archive or split part, Maps discards the stale index revision and requests an asynchronous selected-collection refresh. A missing selected file or folder is treated as empty, so stale catalog rows are removed without deleting the user's selection. Genuine media I/O errors are not treated as confirmed deletions. Existing storage-change notifications refresh saved overlays (deferred while a route or layer editor is in use). All index activity remains on demand, never boot or mount.

### Quick access and selective GPS history

The stacked-layer icon below Destination and above Zoom + opens Layers directly. Back from that shortcut returns to the map; the normal Maps menu retains its parent navigation. Apply layers is fixed at the upper right opposite Back.

Track Logger > History and Waypoints > History provide paged, multi-select saved sessions/groups with Refresh, Previous/Next and View on map. Up to eight individual files can be selected across pages. The selected dataset is loaded on the existing SD worker as a temporary history session; it overrides only the GPS/geometry display, not the basemap collection, persistent file enablement, or layer settings. Other GPS history/live overlays are hidden for this view. The recording format identifier is validated on load and protected waypoint groups are read through the existing authorization policy. The viewport fits the loaded points using available map zooms; existing overlay and waypoint capacity limits still apply. A status badge reports loaded records/groups and points. Back returns to the picker with its selection, and leaving the picker discards it. Media/session changes and screen lock cancel the temporary view.

Waypoints displays the active live group or Live: Off and has an explicit Start/End live waypoints toggle. Adding a waypoint continues the existing active-group behavior. Saved Places uses a fixed Back/Refresh header and a scrollable card list, including search, add, import/export and category/favorite details.


## Playback floating controls and scrubber

Play appears at the lower left when the enabled saved map snapshot has
eligible dated samples. Zoom and both coordinates share one centered line
above Search. A separate badge below Search displays GPS acquisition / source
information even when the coordinate and zoom labels are off.
Playback keeps a large red close control at the upper right. A translucent
bottom panel places the track/status label above a wide horizontal scrubber
and the UTC date/time below it. Touch anywhere in that panel, including
either label, to control the scrubber. Pause/resume (Replay on completion)
sits immediately above the panel near the left edge; speed sits near the right edge.
Touching and dragging the scrubber holds the playback clock; releasing
resumes only if playback was playing at the start of the drag. While paused,
seeking stays paused, and seeking after completion rebuilds the bounded
reference index from the already-published snapshot rather than reading
saved files. The slider selects chronological retained sample positions,
not arbitrary interpolated GPS positions. The UTC label updates while
scrubbing; an explicitly selected off-screen position can recenter on
release while preserving zoom. No tile loading is triggered by each drag
step. Replay restarts the animation at the chosen speed and preserves
both zoom and map center; only entry into playback initially fits the trip.
The top red close control is the sole on-screen Stop button; it and all existing lifecycle exits release the timeline.

## Live track playback

Enable Live Tracker and record at least two points in the current part.
The cyan Live play button appears at lower left (above saved Play when
both are eligible). It opens the same map playback controls. X, Pause,
Resume, Replay and the scrubber control only the overview, never the
logger. The snapshot is fixed at entry; close and reopen to include newer
points or the next recording part. Unknown UTC displays as unavailable.
