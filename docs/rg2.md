# Offline routing with RG2

The watch reads one self-contained regional graph per calculation. Keep the existing PMTiles for display. RG2 has its own internal spatial directory and needs no companion files. Rebuild older graphs from source. Existing saved routes and custom JSON providers are independent.

## Generate a trial area

Use 64-bit Python 3.10 or newer on a computer. For OpenStreetMap input install pyosmium and start with a small extract covering both endpoints and likely detours. These example bounds cover part of Charlotte.

```powershell
python -m pip install "osmium>=4"
python scripts/build_routing_graph.py north-carolina-latest.osm.pbf charlotte.rg2 --bbox -80.90 35.18 -80.78 35.28
```

Omit the bounding box for the whole input. The bounding box clips at nodes and breaks paths that leave it. The desktop program still processes the input file and holds a location index plus the selected graph in RAM. Statewide data can require several GB of desktop memory. The output path must be new. Keep the original extract and observe OpenStreetMap attribution and license obligations when distributing derived data.

**Experimental routing.** The importer uses shared OSM node IDs, road types, common one-way and access tags and approximate distances. It omits turn restriction relations, barriers, conditional permissions, lane instructions, live conditions and detailed local access rules. Verify routes independently. Geometry-based turns and fixed-speed ETAs are approximate. A snap can move an endpoint up to 1 km to an eligible node. Check both endpoints and the preview.

For prepared data, no Python dependency is needed. Supply nodes with columns `id,lat,lon` and directed edges with `source,target,distance_cm,flags` plus optional `name`. Supply both directions when permitted. Sum profile bits for hiking (1), walking (2), cycling (4), driving (8), with optional highway (16) and trail (32) flags.

```powershell
python scripts/build_routing_graph.py nodes.csv edges.csv region.rg2
```

## Use on the watch

1. Copy the file to `/maps/index/routing/` on the SD card. Use letters, digits, hyphens or underscores in the base name. Safely eject USB storage before opening Maps.
2. Pin a destination inside the region. Open **Route** and **Routing Settings**. Choose Auto for discovery, or Offline native and edit the graph path. The default explicit path is `/maps/index/routing/region.rg2`.
3. Choose a travel profile and calculate from a fresh GPS fix. Inspect the preview before starting guidance. Direct bearing remains a straight line.
4. For timing enable Debug for Maps in Diagnostics. Events contain outcome and elapsed worker time, without coordinates or street names.

Auto considers up to eight eligible files in lexical order. A route can cross many cells within a file. It cannot join separate files. Keep network fallback off for offline tests.

## File contract

All integers are little-endian. CRC32 uses the zlib convention. Offsets and lengths are bytes. The maximum file length is 4,294,967,295 bytes.

* The 4,096-byte header has magic RGR2, then seven u32 fields for version 2, exact length, directory entry count, node count, edge count, conservative A* cost scale in thousandths of a centimetre per metre and shortcut table count. Four signed E7 bounds follow in south, west, north, east order. CRC32 of the first 4,092 bytes is stored at the end.
* The directory is a median-split spatial tree in preorder. Each 4,096-byte page has a u32 page number, 127 entries of 32 bytes, padding and the same page CRC convention. Each entry contains four signed E7 bounds and four u32 fields for absolute cell offset, cell length, CRC32 and first entry after this subtree. An offset of zero identifies a branch. A miss skips the complete subtree. A node address packs the directory entry index into the upper 23 bits and the slot into the lower 9 bits.
* Each cell is at most 65,536 bytes. Three u32 fields give node count, edge count and shortcut byte count. Nodes store signed E7 latitude and longitude, first outgoing edge and access bits (incoming modes, incoming non-highway modes shifted by four and boundary bit 8). Edges store target address, distance in centimetres and flags. Bits 8 and above hold a one-based byte offset into a cell-local table of NUL-terminated UTF-8 names after the shortcuts. Zero omits the name.
* Each shortcut starts with four u16 values for source slot, target slot, mode mask and step count, followed by u32 weighted cost and physical distance, then u16 slots excluding the source and including the target. Mode order is defined by MODES in the compiler. Foot profiles can penalize non-trails by 25 percent. Highway avoidance excludes highway edges. The generator uses shortest paths between boundary nodes and merges identical paths across modes. Cells with more than 32 boundary nodes or oversized tables use ordinary edges.
* Each request checks the header and then validates directory pages and cells on use. CRC32 detects corruption and provides no publisher authentication. Use trusted sources. The worker retains four directory pages and up to twelve cells, dropping them on exit. A* tracks up to 24,576 distinct nodes per leg with a bounded heap. Search and cache storage total roughly 1.85 MiB at capacity, in addition to route output and map rendering. There is no whole-state highway hierarchy. Long or dense trips may exceed the search or output limits (4,096 points, 256 maneuver slots). Use shorter legs in that case.

## Validation

Run `python -B simulator/tests/test_rg2.py`. CMake generates the desktop demo and native regression fixtures from the same builder. Run CTest targets map_rg2_builder, map_routing_graph_storage and map_simulation_navigation. Test the device with local and cross-cell routes, wrong-way requests, different profiles, SD removal, cancellation, repeated start/stop and low PSRAM. Record actual route time and peak memory separately for urban and rural data.
