"""Compile an RG2 region from directed CSVs or an OSM extract. See docs/rg2.md."""
import argparse
import csv
import heapq
import math
import struct
import zlib
from pathlib import Path

PAGE = 4096
ENTRIES = 127
CELL = 65536
# (profile bit, avoid highways, prefer trails)
MODES = [(p, a, t) for p in (1, 2, 4, 8) for a in (False, True)
         for t in ((False, True) if p <= 2 else (False,))]


def coordinate(lat, lon):
    if not (-90 <= lat <= 90 and -180 <= lon <= 180):
        raise ValueError("invalid coordinate")
    return round(lat * 1e7), round(lon * 1e7)


def metres(a, b):
    y, x = (math.radians(c / 1e7) for c in a)
    v, u = (math.radians(c / 1e7) for c in b)
    h = math.sin((y-v)/2)**2 + math.cos(y)*math.cos(v)*math.sin((x-u)/2)**2
    return 12742017.6 * math.asin(math.sqrt(min(1, h)))


def named_flags(flags, name, names):
    if not 0 < flags <= 63:
        raise ValueError("invalid flags")
    if name:
        value = " ".join(name.split()).encode("utf-8")[:64].decode("utf-8", "ignore").encode("utf-8")
        if value and all(c >= 32 and c != 127 for c in value):
            flags |= names.setdefault(value, len(names)+1) << 8
    return flags


def csv_graph(nodes, edges):
    coords, ids = [], {}
    with open(nodes, newline="", encoding="utf-8-sig") as f:
        for row in csv.DictReader(f):
            key = row["id"]
            if not key or key in ids:
                raise ValueError("missing or duplicate node")
            ids[key] = len(coords)
            coords.append(coordinate(float(row["lat"]), float(row["lon"])))
    names = {}
    adj = [[] for _ in coords]
    with open(edges, newline="", encoding="utf-8-sig") as f:
        for row in csv.DictReader(f):
            adj[ids[row["source"]]].append((ids[row["target"]], int(row["distance_cm"]), named_flags(int(row["flags"]), row.get("name"), names)))
    return coords, adj, list(names)


def shortcuts(group, adj, address, boundary, budget):
    """Exact local portal paths. An oversized table falls back to ordinary edges."""
    portals = [i for i in group if boundary[i]]
    if len(portals) < 2 or len(portals) > 32:
        return b""
    cell = address[group[0]] >> 9
    routes = {}
    used = 0
    # Combine modes that produce identical local weighted graphs.
    variants = {}
    for bit, (profile, avoid, trails) in enumerate(MODES):
        edges = tuple((u, v, d, d + (d//4 if trails and not flags & 32 else 0))
                      for u in group for v, d, flags in adj[u]
                      if address[v] >> 9 == cell and flags & profile and not (avoid and flags & 16))
        variants[edges] = variants.get(edges, 0) | (1 << bit)
    for edges, mask in variants.items():
        local = {}
        for u, v, d, cost in edges:
            local.setdefault(u, []).append((v, d, cost))
        for start in portals:
            best = {start: (0, 0, None)}
            queue = [(0, start)]
            while queue:
                cost, u = heapq.heappop(queue)
                if cost != best[u][0]:
                    continue
                for v, d, weight in local.get(u, ()):
                    if v not in best or cost + weight < best[v][0]:
                        best[v] = cost + weight, best[u][1] + d, u
                        heapq.heappush(queue, (cost + weight, v))
            for end in portals:
                if end == start or end not in best:
                    continue
                cost, distance, cur = best[end]
                if cost > 0xffffffff:
                    return b""
                path = [address[end] & 511]
                while cur != start:
                    path.append(address[cur] & 511)
                    cur = best[cur][2]
                key = (address[start] & 511, cost, distance, tuple(reversed(path)))
                if key not in routes:
                    used += 16 + len(path)*2
                    if used > budget:
                        return b""
                routes[key] = routes.get(key, 0) | mask
    result = bytearray()
    for (start, cost, distance, path), mask in sorted(routes.items()):
        result.extend(struct.pack("<4H2I", start, path[-1], mask, len(path), cost, distance))
        result.extend(struct.pack(f"<{len(path)}H", *path))
    return result


def compile_region(out, coords, adj, cell_nodes=384, names=()):
    n = len(coords)
    if not n or len(adj) != n or not 1 <= cell_nodes <= 512:
        raise ValueError("invalid graph or cell size")
    incoming = bytearray(n)
    scale, count = 100.0, 0
    for i, edges in enumerate(adj):
        for j, d, flags in edges:
            if not (0 <= j < n and 0 < d <= 0xffffffff and 0 < flags and flags >> 8 <= len(names) and not flags & 192 and flags & 15):
                raise ValueError("invalid edge")
            incoming[j] |= (flags & 15) | (0 if flags & 16 else (flags & 15) << 4)
            length = metres(coords[i], coords[j])
            if length:
                scale = min(scale, d / length)
            count += 1
    if not count:
        raise ValueError("empty graph")
    directory, groups, address = [], {}, [0]*n

    def split(group):
        idx = len(directory)
        lo, west = min(coords[i][0] for i in group), min(coords[i][1] for i in group)
        hi, east = max(coords[i][0] for i in group), max(coords[i][1] for i in group)
        directory.append([lo, west, hi, east, 0, 0, 0, 0])
        size = 12 + len(group)*16 + sum(len(adj[i]) for i in group)*12
        if len(group) > cell_nodes or size > CELL:
            if len(group) == 1:
                raise ValueError("node exceeds cell capacity")
            axis = int(east-west > hi-lo)
            group.sort(key=lambda i: coords[i][axis])
            mid = len(group)//2
            split(group[:mid])
            split(group[mid:])
        else:
            groups[idx] = group
            for slot, i in enumerate(group):
                address[i] = idx << 9 | slot
        directory[idx][7] = len(directory)

    split(list(range(n)))
    if len(directory) >= 1 << 23:
        raise ValueError("too many cells")
    boundary = bytearray(n)
    for i, edges in enumerate(adj):
        for j, _, _ in edges:
            if address[i] >> 9 != address[j] >> 9:
                boundary[i] = boundary[j] = 1
    pages = (len(directory)+ENTRIES-1)//ENTRIES
    out.seek((1+pages)*PAGE)
    overlays = 0
    for idx, group in groups.items():
        nodes, edges = bytearray(), bytearray()
        labels, offsets = bytearray(), {}
        label_budget = CELL-12-16*len(group)-12*sum(len(adj[i]) for i in group)
        for i in group:
            nodes.extend(struct.pack("<iiII", *coords[i], len(edges)//12, incoming[i] | boundary[i] << 8))
            for j, distance, flags in adj[i]:
                key = flags >> 8
                if key and key not in offsets:
                    name = names[key-1]
                    if len(labels)+1+len(name) <= label_budget:
                        offsets[key] = len(labels)+1
                        labels.extend(name+b"\0")
                bits = (flags & 63) | (offsets.get(key, 0) << 8)
                edges.extend(struct.pack("<III", address[j], distance, bits))
        extra = shortcuts(group, adj, address, boundary, label_budget-len(labels))
        overlays += bool(extra)
        data = struct.pack("<III", len(group), len(edges)//12, len(extra)) + nodes + edges + extra + labels
        if out.tell()+len(data) > 0xffffffff:
            raise ValueError("region exceeds FAT32 limit, extract a smaller region")
        directory[idx][4:7] = out.tell(), len(data), zlib.crc32(data)
        out.write(data)
    length = out.tell()
    out.seek(0)
    header = bytearray(PAGE)
    struct.pack_into("<4s7I4i", header, 0, b"RGR2", 2, length, len(directory), n, count,
                     int(scale*990), overlays, *directory[0][:4])
    struct.pack_into("<I", header, PAGE-4, zlib.crc32(header[:-4]))
    out.write(header)
    for page in range(pages):
        data = bytearray(PAGE)
        struct.pack_into("<I", data, 0, page)
        for slot, entry in enumerate(directory[page*ENTRIES:(page+1)*ENTRIES]):
            struct.pack_into("<4i4I", data, 4+slot*32, *entry)
        struct.pack_into("<I", data, PAGE-4, zlib.crc32(data[:-4]))
        out.write(data)
    return n, count, len(groups), overlays, length


def road_flags(tags):
    """Conservative subset of OSM highway tagging. Unknown road types are skipped."""
    road = tags.get("highway", "")
    kind = road.removesuffix("_link")
    if kind in ("motorway", "trunk"):
        mask = 8
    elif kind in ("primary", "secondary", "tertiary", "unclassified", "residential",
                  "living_street", "service", "road"):
        mask = 15
    elif kind in ("track", "path"):
        mask = 7
    elif kind in ("pedestrian", "steps", "footway", "bridleway"):
        mask = 3
    elif kind == "cycleway":
        mask = 4
    else:
        return 0, 0
    if tags.get("motorroad") == "yes":
        mask &= 8
    default = mask
    for key, bits in (("access", 15), ("vehicle", 12), ("foot", 3),
                      ("bicycle", 4), ("motor_vehicle", 8), ("motorcar", 8)):
        value = tags.get(key)
        if value in ("no", "private", "destination", "customers", "delivery", "agricultural", "forestry"):
            mask &= ~bits
        elif value in ("yes", "designated", "permissive"):
            mask |= bits & (default if key in ("access", "vehicle") else 15)
    if tags.get("area") == "yes" or tags.get("construction"):
        return 0, 0
    extra = 16 if kind in ("motorway", "trunk") else 32 if kind in ("path", "track", "bridleway") else 0
    implied = kind == "motorway" or tags.get("junction") == "roundabout"
    oneway = tags.get("oneway", "yes" if implied else "no")
    forward = reverse = mask
    for mode, bits in (("motor_vehicle", 8), ("bicycle", 4), ("foot", 3)):
        rule = tags.get("oneway:" + mode, "no" if mode == "foot" else oneway)
        if rule == "-1":
            forward &= ~bits
        elif rule in ("yes", "1", "true"):
            reverse &= ~bits
        elif rule not in ("no", "0", "false"):
            forward &= ~bits
            reverse &= ~bits
    return (forward | extra if forward else 0), (reverse | extra if reverse else 0)


def osm_graph(path, bbox=None):
    try:
        import osmium
    except ImportError as exc:
        raise ValueError("OSM input requires python -m pip install 'osmium>=4'") from exc
    ids, coords, adj, names = {}, [], [], {}
    for way in osmium.FileProcessor(str(path)).with_locations():
        if not way.is_way():
            continue
        forward, reverse = road_flags(dict(way.tags))
        if not (forward or reverse):
            continue
        name = way.tags.get("name") or way.tags.get("ref")
        if forward:
            forward = named_flags(forward, name, names)
        if reverse:
            reverse = named_flags(reverse, name, names)
        previous = None
        for node in way.nodes:
            if not node.location.valid():
                previous = None
                continue
            lat, lon = node.location.lat, node.location.lon
            if bbox and not (bbox[0] <= lon <= bbox[2] and bbox[1] <= lat <= bbox[3]):
                previous = None
                continue
            if node.ref not in ids:
                ids[node.ref] = len(coords)
                coords.append(coordinate(lat, lon))
                adj.append([])
            current = ids[node.ref]
            if previous is not None and previous != current:
                distance = max(1, round(metres(coords[previous], coords[current])*100))
                if forward:
                    adj[previous].append((current, distance, forward))
                if reverse:
                    adj[current].append((previous, distance, reverse))
            previous = current
    return coords, adj, list(names)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path, help="nodes CSV or .osm.pbf")
    parser.add_argument("edges", nargs="?", type=Path, help="directed edges CSV for CSV input")
    parser.add_argument("output", type=Path)
    parser.add_argument("--bbox", type=float, nargs=4, metavar=("WEST", "SOUTH", "EAST", "NORTH"))
    args = parser.parse_args()
    if args.output.suffix != ".rg2" or args.output.exists():
        parser.error("choose a new .rg2 output file")
    if args.bbox and (args.edges or not (-180 <= args.bbox[0] < args.bbox[2] <= 180 and
                                         -90 <= args.bbox[1] < args.bbox[3] <= 90)):
        parser.error("invalid OSM bounding box")
    try:
        graph = csv_graph(args.source, args.edges) if args.edges else osm_graph(args.source, args.bbox)
        if not args.edges:
            print("Experimental OSM import: turn relations, barriers and conditional access are not modeled.")
        with args.output.open("xb") as out:
            try:
                stats = compile_region(out, *graph[:2], names=graph[2])
                out.flush()
            except BaseException:
                out.close()
                args.output.unlink()
                raise
        print("%d nodes, %d edges, %d cells, %d shortcut tables, %d bytes" % stats)
    except (ValueError, KeyError, OSError, RuntimeError, struct.error) as exc:
        parser.error(str(exc))


if __name__ == "__main__":
    main()
