# CALLISTO GSI2 offline geographic search

GSI2-A replaces GSI1. Existing .gsi files are ignored, not modified or deleted.
GSI2-B adds desktop PMTiles extraction; GSI2-C adds explicit on-watch building.
Neither automatically indexes archives at boot or SD mount. Geographic search
is independent of rendering and routing.

## Desktop generation and installation

Run from the repository:

```powershell
python scripts/build_map_search_index.py locations.csv region.gsi2
python scripts/build_map_search_index.py north-carolina.pmtiles north-carolina.gsi2
python scripts/build_map_search_index.py region.pmtiles.parts region.gsi2
python scripts/build_map_search_index.py north-carolina.pmtiles nc-places.gsi2 --min-zoom 9 --max-zoom 10
```

CSV requires name,lat,lon (WGS84); optional address,category,kind (place,
street, address, poi or trail). Copy the resulting file to /maps/index/search/
on SD, then search Maps with All sources or Map data. No network required.
The standard-library desktop writer uses temporary SQLite disk storage to
sort/deduplicate records/postings, not as a runtime dependency. It rejects
an existing target or invalid input instead of publishing a partial index.

PMTiles v3 vector and CALLISTO split archives support none/gzip compression.
Raster and other compression are rejected. Default scans all available zooms,
highest detail first, walking root/leaf directories and shared tile runs.
MVT geometry is projected to WGS84. Common place, road, trail, POI and address
layers are recognized; name:en, name_en, name, then road ref are used. Only
present address components are included, not inferred. Named roads/trails
use a clipped segment midpoint; polygons use an approximate bounding-box
centre, not a routing node or entrance. Points outside their tile are skipped.

Desktop deduplication uses kind, case-folded name, address and rounded spatial
bin (0.005 degrees for roads/trails, 0.001 places, 0.0001 POIs, 0.00005 addresses).
Features straddling bin boundaries can repeat and close same-name features
can merge. Exact record duplicates are also removed. Original archives remain
read-only and must stay immutable. Use smaller regional archives or separate
zoom ranges if 1M locations are exceeded. Temporary files are cleaned up;
on POSIX publish on a filesystem supporting hard links, then copy to SD.
Directory limits mirror firmware (512 KiB, 16,384 entries, depth 4);
desktop MVT limit is 4 MiB, 128 layers, 131,072 features/tile, 262,144
geometry commands and 5M addressed tiles. This is not a complete archive
validator; a valid archive may contain no searchable data.

## On-watch construction (GSI2-C)

Maps > Map Manager > Index Manager: locate a compatible vector archive, select
Build search index for this archive, then Build search index. Search Index
shows phase, locations, tiles, postings, pause, explicit resume and confirmed
discard. One archive/build at a time. The completed index is installed as
/maps/index/search/watch-<path-hash>.gsi2 and can immediately be searched.
Existing output is never overwritten; explicitly remove it to replace it.

Extraction walks high zoom first. The SD-backed pipeline uses batches of 128
candidate positions, 1024-posting sort runs, external merge, index encoding
and 32 KiB assembly steps. The full index is never kept in RAM. Large optional
buffers use PSRAM; each step releases its managed SD lease. Existing storage
worker prioritizes ordinary work; no new radio claims, task manager tool or
Smart Power policy changes. Maps can be left while building; charge the watch
and allow ample SD space. Actual background scheduling depends on the normal
firmware power and UI servicing.

Alternating checksummed checkpoints and hidden .gsib-* spool files retain
progress across pauses, handover and restart. Resume is explicit, including
after reboot. Media generation, map revision and sampled source signature
detect common source changes; keep the entire source immutable (signature
is not a complete cryptographic hash). Discard removes identified staging
files only. If both checkpoints become invalid, staged files are retained
rather than automatically deleting them. Once assembled, staged output is
size/header checked and renamed. FAT/device recovery needs hardware validation.

Temporary storage can exceed final file size substantially: up to three
40-byte-per-posting spools plus encoded sections, record data and final output.
GSI2 limits apply. Firmware accepts none/gzip vector tiles up to the existing
512 KiB tile limit. Malformed or oversized visited tiles stop the build rather
than silently skipping them. Deduplication is per extraction batch, not across
all tiles; repeated labels may increase index size. Prefer desktop for dense
or large archives, cross-tile deduplication, zoom selection or failed watch
builds. Overnight runtime and RAM peaks have not been measured on hardware.

## Binary format (version 2)

All numeric fields are little-endian. FNV-1a 32-bit (offset basis 2166136261,
prime 16777619) is an accidental-corruption check, not publisher authentication.
Use trusted indexes. Maximum file size is 2^32-1 bytes.

* Header: 64 bytes. Magic GSI2, then nine u32 fields: version (2), total size,
  record count, token count, posting count, dictionary offset (64), postings
  offset, record directory offset, record blob offset. Bytes 40-59 zero;
  bytes 60-63 FNV of bytes 0-59. All four sections contiguous.
* Dictionary: sorted, unique bytewise tokens, fixed 44-byte entries. A
  32-byte zero-padded token (1-31 bytes), u32 first posting slot, u32 posting
  count, u32 FNV of first 40 bytes followed by zero-based dictionary slot
  as little-endian u32. Posting ranges nonempty.
* Postings: 8 bytes, u32 record ID followed by u32 FNV of ID, dictionary slot
  and absolute posting slot (all u32). IDs start at zero; each token's IDs
  are sorted and unique.
* Record directory: 12-byte entries in ID order: u32 offset relative to
  record blob, u32 record byte length, u32 FNV of offset, length, ID, then
  record payload. No native C++ struct layout is stored.
* Record blob: signed E7 lat/lon (two i32), kind u8 (0-4), then u8 byte
  lengths for name, address and category, then three raw UTF-8 fields without
  NUL. Limits 63, 127, 31; name mandatory. No control bytes. Max 233 bytes.

Distinct tokens from name, address and category are indexed; repeated tokens
within a record share a posting. Strings are variable-length, not interned.

## Query and resource limits

ASCII case-insensitive token-prefix search. ASCII punctuation separates words;
UTF-8 non-ASCII bytes preserved (no Unicode folding or accent normalization).
At most 16 unique query words and 31 bytes per word. The longest query token
anchors a dictionary binary lookup; candidate records must match all tokens
in any field. Exact name/address rank highest, then other name/address/category
matches, with distance tie-break.

One file supports up to 1M locations, 2M tokens and 16M postings. Up to 16
files per query, 1024 matching dictionary tokens per file, 8192 examined postings
across search including duplicates. Broad prefixes may return incomplete results;
refine the query. Not exhaustive nearest-neighbour or fuzzy search. No full index
loaded: PSRAM bitmap at most 125,000 bytes per file, at most 32 staged results
(~8 KiB). Only visited entries and records checked; invalid/cancelled files publish
no partial results. Full validation is a later phase. Existing SD lease,
generation and Vault cancellation contracts apply.

## Rollout checkpoints

| Phase | Scope |
|---|---|
| GSI2-A | Format, indexed runtime reader, CSV writer, interoperable fixture, search feedback |
| GSI2-B | PMTiles/MVT extraction and desktop builder |
| GSI2-C | Explicit resumable on-watch construction in Index Manager |
| GSI2-D | Desktop OSM PBF importer |
| PROV-A through D | Independent map/search/route providers, remote JSON search, Valhalla, profiles |
| UI-A/B | Compact Maps/Map Manager, provider and index management |
| VAL-A | Simulator and physical-watch acceptance |

Keep native RG2 reader and existing remote tile/provider support. No on-watch
RG2 compiler. Keep PM13 freeze. Providers must honor independent Wi-Fi and
Internet policies, TLS verification, bounded responses and Vault grants.

## Validation

map_pmtiles_search_builder tests desktop extraction with synthetic leaf
directories, shared runs, gzip/raw/split archives, WGS84, roads, numeric house
numbers, POIs, trails, polygons, duplicates, zoom bounds and malformed input.

map_offline_search_index uses the desktop-generated GSI2 fixture to cover
exact/prefix searches, cross-field queries, distance ranking, candidate
isolation, duplicates, rejection of GSI1, cancellation and malformed data.

map_onwatch_search_builder exercises multi-run external sort, numeric
house number, pause/resume, revision change, protected output and staged
discard on the firmware path. On hardware: build a small archive, query
the index, pause/reboot/resume, SD handover, concurrent SD use, measure
temporary disk use, runtime, worker stack and heap headroom.
