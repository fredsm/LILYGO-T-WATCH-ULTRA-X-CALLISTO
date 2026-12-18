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
