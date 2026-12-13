# Maps desktop simulator

## Host folder setup
Launch the SDL desktop simulator with `twatch_desktop.exe --sd-root "D:\WatchSD"` (or use a Linux/macOS path). The explicitly selected root and missing map directories are created on startup. Existing files are not overwritten or deleted. Required directories occupied by files or symlinks cause a startup error.

```
WatchSD/
  map/                 legacy XYZ and PMTiles
  maps/
    mapsdata/          collections, PMTiles and overlays
    index/
      routing/         RGR1 routing graphs
      search/          search indexes
    inbox/
    cache/
    savedplaces/
      import/
      export/
    routes/
```

Host map files are streamed read-only. With --sd-root, newly generated map files (routes, places, indexes and caches) persist beneath the reserved .sim-state directory, using the same logical map paths on the virtual SD. Generated files can be overwritten, appended, renamed and deleted; originals remain protected. An original file with the same logical name takes precedence. Without --sd-root, all SD writes remain volatile. Non-map SD data and internal flash preferences remain session-only. Relaunch to discover added files. Empty folders still require actual map data (or demo fixtures); folder creation does not download maps. No changes to hardware firmware.

## Start a synthetic demo

```powershell
twatch_desktop.exe --maps-demo --sd-root "D:\CallistoSimSD"
```

Use a dedicated empty directory. Demo seeds a bidirectional four-node offline graph, a named calculated route, two saved places if the database is empty, GPX overlay, and repeated synthetic raster tiles at zoom 13–17. It will not replace existing input files. The fixture is not real geographic data. In Maps, open Route > Saved Routes > simulator-demo > Load / details, then Start guidance; F8 starts movement at 5 km/h. Choose Demo Finish from Saved Places to exercise native routing separately. A user-supplied GPX overrides demo playback; --gps sets initial coordinates unless demo/GPX overrides them.

## Real inputs and controls

```powershell
twatch_desktop.exe --maps --sd-root "D:\WatchSD" --gps 35 -80
twatch_desktop.exe --maps --sd-root "D:\WatchSD" --gpx "D:\Trails\walk.gpx"
```

F6 opens the hardware panel. Scroll to Maps GPS controls. F7 toggles fix, F8 plays/pauses, F9 rewinds. Ctrl+arrow moves 25 m in a cardinal direction and pauses playback. Four movement buttons and speed slider (1–120 km/h) are also available in the panel. GPS loss or fewer than four satellites suspends playback. GPX uses first continuous line, up to 8192 points, and simulated speed rather than timestamps. Real online networking, ESP32 RAM pressure, SPI timing and battery behavior are not reproduced. Watch power/lock rules still apply; adjust idle timers in Settings for extended tests.

## Windows build

Run the existing Simulator tests workflow on dev. The desktop-windows job builds the portable executable, runs CTest, checks DLL imports and uploads TWatchUltra-simulator-windows-x64 with maps-demo.cmd. No artifact is available from these source changes until CI succeeds. The new headless navigation test exercises demo graph loading, route guidance, movement, signal loss, off-route qualification and arrival; SDL smoke is screen-open coverage, not exhaustive interaction testing.
