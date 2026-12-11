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
    inbox/
    cache/
    savedplaces/
    routes/
```

Host map files are streamed read-only. With --sd-root, newly generated map files (routes, places, indexes and caches) persist beneath the reserved .sim-state directory, using the same logical map paths on the virtual SD. Generated files can be overwritten, appended, renamed and deleted; originals remain protected. An original file with the same logical name takes precedence. Without --sd-root, all SD writes remain volatile. Non-map SD data and internal flash preferences remain session-only. Relaunch to discover added files. Empty folders still require actual map data (or demo fixtures); folder creation does not download maps. GPS playback and extended controls are not yet implemented. No changes to hardware firmware.
