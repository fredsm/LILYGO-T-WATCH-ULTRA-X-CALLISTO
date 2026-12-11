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

Host map files are streamed read-only; newly generated routes, places, caches and other writes are session-only virtual SD data. This is not a persistent host SD mount. Relaunch to discover added files. Empty folders still require actual map data (or demo fixtures); folder creation does not download maps. GPS playback and extended controls are not yet implemented. No changes to hardware firmware.
