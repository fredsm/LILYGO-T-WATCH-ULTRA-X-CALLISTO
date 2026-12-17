# CALLISTO GSI2 offline geographic search

GSI2-A replaces GSI1. Existing .gsi files are ignored, not modified or deleted.
GSI2-B adds desktop PMTiles extraction; GSI2-C adds explicit on-watch building;
GSI2-D adds desktop OpenStreetMap PBF extraction.
Neither automatically indexes archives at boot or SD mount. Geographic search
is independent of rendering and routing.

## Desktop generation and installation

Run from the repository:

```powershell
python scripts/build_map_search_index.py locations.csv region.gsi2
python scripts/build_map_search_index.py north-carolina.pmtiles north-carolina.gsi2
python scripts/build_map_search_index.py region.pmtiles.parts region.gsi2
python scripts/build_map_search_index.py north-carolina.pmtiles nc-places.gsi2 --min-zoom 9 --max-zoom 10
python scripts/build_map_search_index.py north-carolina.osm.pbf nc-osm.gsi2
python scripts/build_map_search_index.py north-carolina.osm.pbf charlotte.gsi2 --bbox -81.1 34.9 -80.5 35.6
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

## Desktop OSM PBF extraction (GSI2-D)

Use a regional OSM snapshot, usually named `region.osm.pbf` or `region.pbf`.
The importer uses only the Python standard library (including SQLite/zlib),
not an online geocoding service, a map renderer, or a routing graph. It reads
normal and dense nodes, ways and supported relations. Raw and zlib PBF blobs
are supported; history/change files and other compression are not. The input
must remain immutable. This is an extractor for normal OSM snapshots rather
than a general-purpose OSM editing or validation library.

* Places: named cities, towns, villages/localities, and administrative
  boundary relations; label/admin-centre members take precedence.
* Streets and trails: named/ref-labelled highway ways and named hiking,
  cycling or walking route relations. Linear ways use an actual referenced
  node as the search location; closed non-linear ways use an approximate
  bounding-box centre. Relation geometry uses direct members only.
* Addresses: explicit `addr:housenumber`, `addr:housename`, `addr:full`,
  street/place, unit, city, state, postcode and country when present.
  Address-bearing buildings and named POIs are supported. Searchable names
  prefer `name:en` then `name`. Example: `125 Main Street 28115`.
* POIs: named amenities, shops, tourism, healthcare, historic, leisure,
  natural features and buildings, plus selected unnamed useful POIs such as
  drinking water, fuel and toilets. Categories are indexed too.

Temporary SQLite on the desktop stores node coordinates, needed relation
members and representative way geometry. The source is scanned twice so
way/relation and node order do not matter. No full regional graph is kept in
memory. The PBF blob limit is 32 MiB and member limit 100,000 per visited
way/relation; strings are capped at 64 KiB. Original files are read-only.
A malformed visited field, unsupported required feature or failed
decompression aborts publishing. Incomplete references and unsupported
nested relation geometry are skipped and reported for visited searchable
features (a known label/admin-centre can still locate its relation);
missing addresses are not guessed. Address interpolation, associatedStreet
inference, reverse geocoding, nested relation geometry, entrance inference,
and locality spatial joins are not implemented.

GSI2-D uses the same portable output and exact record deduplication as CSV
and PMTiles. Nearby repeating street/trail labels are additionally
deduplicated in 0.005-degree bins. Unlike MVT extraction, address records
are not spatially merged. In a dense region the 1M location or posting
limits may require smaller files. `--bbox WEST SOUTH EAST NORTH` restricts
output by representative point (not geometry clipping); it still reads
the whole input for node/member resolution, and does not accept a
dateline-wrapping box. Prefer a smaller source extract for very large inputs.
No changes to firmware, storage lifecycle, network, or Smart Power are
required. OSM-derived output usually includes more address tags than
render-oriented tiles, but source completeness varies by region. Desktop
temporary disk requirements and performance depend on input size; no
large-regional benchmark has been measured. Use trusted OSM extracts
and retain applicable source attribution/license information.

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
worker prioritizes ordinary work; no new radio claims or Task Manager item.
The builder stays active through ordinary display blanking, PIN lock and
Smart Power idle, holding a storage sleep blocker even between batches. It
does not keep the display lit. Temporary decoder/PSRAM or admission pressure
retries with bounded backoff (ten attempts); USB handover, media changes,
explicit pause, shutdown and persistent errors retain a resumable checkpoint.
Maps can be left while building; charge the watch and allow ample SD space.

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
or large archives, cross-tile deduplication, zoom selection, OSM PBF extraction or failed watch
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

See [remote provider contracts and configuration](map-providers.md) for PROV-A through D.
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
discard on the firmware path. Progress snapshots and split-archive validation
use bounded, explicitly allocated PSRAM instead of permanently reserved
internal DRAM. The active workspace is released after a drained pause,
completion, failure or discard; only the last display snapshot remains
until successful discard or reboot. The linked static-RAM budget is unchanged.
On hardware: build a small archive, query
the index, pause/reboot/resume, SD handover, concurrent SD use, measure
temporary disk use, runtime, worker stack and heap headroom.

map_osm_pbf_search_builder tests raw/zlib PBF, dense and ordinary nodes,
nondefault coordinate granularity and signed offsets, unordered ways/relations,
addresses, POIs, direct relation members, missing geometry, bounding filters,
repeated labels, source preservation, no overwrite and malformed inputs. The
map_offline_search_index C++ test also consumes an index built from this fixture.
