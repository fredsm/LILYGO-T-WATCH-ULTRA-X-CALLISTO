"""Read ordinary OSM PBF snapshots and extract WGS84 geographic search rows.

Standard-library only. Uses bounded protobuf blocks and a temporary disk-backed
node/member store, independent of order of OSM entities. No network, routing,
or inference of missing postal address components.
"""
import itertools
import json
import math
import sqlite3
import struct
import tempfile
import zlib
from pathlib import Path

MAX_HEADER = 64 * 1024
MAX_BLOCK = 32 * 1024 * 1024
MAX_MEMBERS = 100_000
MAX_TAGS = 8192
MAX_STRING_BYTES = 65536
GEOMETRY_ROLES = {"inner", "outer", "label", "admin_centre", "admin_center"}
TRAILS = {"path", "footway", "cycleway", "track", "steps", "bridleway", "pedestrian"}
UNNAMED_POIS = {"fuel", "hospital", "pharmacy", "drinking_water", "toilets", "shelter",
                "trailhead", "viewpoint", "charging_station", "parking", "bus_stop"}


def varint(data, pos):
    result = 0
    for shift in range(0, 64, 7):
        if pos >= len(data):
            raise ValueError("truncated OSM protobuf varint")
        value = data[pos]
        pos += 1
        if shift == 63 and value > 1:
            raise ValueError("overflowing OSM protobuf varint")
        result |= (value & 127) << shift
        if not value & 128:
            return result, pos
    raise ValueError("invalid OSM protobuf varint")


def fields(data):
    pos = 0
    while pos < len(data):
        key, pos = varint(data, pos)
        number, wire = key >> 3, key & 7
        if not 0 < number < (1 << 29):
            raise ValueError("invalid OSM protobuf field")
        if wire == 0:
            value, pos = varint(data, pos)
        elif wire in (1, 2, 5):
            if wire == 2:
                size, pos = varint(data, pos)
            else:
                size = 8 if wire == 1 else 4
            if size > len(data) - pos:
                raise ValueError("truncated OSM protobuf field")
            value = data[pos:pos+size]
            pos += size
        else:
            raise ValueError("unsupported OSM protobuf wire type")
        yield number, wire, value


def message(data):
    result = {}
    for number, wire, value in fields(memoryview(data)):
        result.setdefault(number, []).append((wire, value))
    return result


def single(msg, number, wire, default=None):
    entries = msg.get(number, [])
    if not entries:
        if default is None:
            raise ValueError("missing OSM protobuf field")
        return default
    if len(entries) != 1 or entries[0][0] != wire:
        raise ValueError("invalid OSM scalar field")
    return entries[0][1]


def payloads(msg, number):
    for wire, value in msg.get(number, []):
        if wire != 2:
            raise ValueError("invalid OSM message field")
        yield value


def numbers(msg, number):
    for wire, value in msg.get(number, []):
        if wire == 0:
            yield value
        elif wire == 2:
            pos = 0
            while pos < len(value):
                n, pos = varint(value, pos)
                yield n
        else:
            raise ValueError("invalid OSM packed field")


def zig(n):
    return (n >> 1) ^ -(n & 1)


def signed(n):
    return n - (1 << 64) if n >= (1 << 63) else n


def ident(n):
    if not 0 < n < (1 << 63):
        raise ValueError("invalid OSM snapshot entity ID")
    return n


def deltas(values):
    value = 0
    for n in values:
        value += zig(n)
        yield value


def read_blocks(source):
    """OSMHeader followed by OSMData; raw and zlib Blob payloads."""
    header_seen = False
    while True:
        size = source.read(4)
        if not size:
            break
        if len(size) != 4 or not 0 < (size := struct.unpack(">I", size)[0]) < MAX_HEADER:
            raise ValueError("invalid OSM PBF blob header size")
        header = source.read(size)
        if len(header) != size:
            raise ValueError("truncated OSM PBF blob header")
        h = message(header)
        kind = bytes(single(h, 1, 2))
        size = single(h, 3, 0)
        if not 0 < size <= MAX_BLOCK:
            raise ValueError("invalid OSM PBF blob size")
        contents = source.read(size)
        if len(contents) != size:
            raise ValueError("truncated OSM PBF blob")
        b = message(contents)
        if sum(n in b for n in (1, 3, 4, 5, 6, 7)) != 1 or not (1 in b or 3 in b):
            raise ValueError("unsupported OSM PBF compression (use raw or zlib)")
        if 1 in b:
            raw = single(b, 1, 2)
            if 2 in b and single(b, 2, 0) != len(raw):
                raise ValueError("invalid raw OSM PBF length")
        else:
            expected = single(b, 2, 0)
            if not 0 <= expected <= MAX_BLOCK:
                raise ValueError("oversized OSM PBF raw block")
            stream = zlib.decompressobj()
            try:
                raw = stream.decompress(single(b, 3, 2), expected + 1)
            except zlib.error as exc:
                raise ValueError("invalid OSM PBF zlib payload") from exc
            if len(raw) != expected or not stream.eof or stream.unused_data or stream.unconsumed_tail:
                raise ValueError("invalid OSM PBF zlib length")
        if kind == b"OSMHeader":
            if header_seen:
                raise ValueError("duplicate OSM PBF header")
            required = {bytes(v) for v in payloads(message(raw), 4)}
            if b"OsmSchema-V0.6" not in required or required - {b"OsmSchema-V0.6", b"DenseNodes"}:
                raise ValueError("unsupported OSM PBF required feature (snapshot only)")
            header_seen = True
        elif kind == b"OSMData" and header_seen:
            yield raw
        else:
            raise ValueError("unexpected OSM PBF blob type or order")
    if not header_seen:
        raise ValueError("missing OSM PBF header")


def text(table, i):
    if not 0 <= i < len(table):
        raise ValueError("invalid OSM string index")
    return table[i]


def tags(msg, table):
    result = {}
    for k, v in zip(numbers(msg, 2), numbers(msg, 3), strict=True):
        if not k or len(result) >= MAX_TAGS:
            raise ValueError("invalid or excessive OSM tags")
        key = text(table, k)
        if key in result:
            raise ValueError("duplicate OSM tag")
        result[key] = text(table, v)
    return result


def dense_tags(values, table):
    result = {}
    while True:
        k = next(values, None)
        if k is None:
            raise ValueError("truncated dense OSM tags")
        if not k:
            return result
        v = next(values, None)
        if v is None or len(result) >= MAX_TAGS:
            raise ValueError("invalid dense OSM tags")
        key = text(table, k)
        if key in result:
            raise ValueError("duplicate OSM tag")
        result[key] = text(table, v)


def coords(y, x, gran, yo, xo):
    y, x = yo + y * gran, xo + x * gran
    if not -90_000_000_000 <= y <= 90_000_000_000 or not -180_000_000_000 <= x <= 180_000_000_000:
        raise ValueError("invalid OSM coordinates")
    return round(y / 100), round(x / 100)


def groups(source):
    for raw in read_blocks(source):
        block = message(raw)
        table = []
        for string in payloads(message(single(block, 1, 2)), 1):
            if len(string) > MAX_STRING_BYTES:
                raise ValueError("OSM string exceeds limit")
            table.append(bytes(string).decode("utf-8"))
        if not table or table[0]:
            raise ValueError("invalid OSM string table")
        gran = single(block, 17, 0, 100)
        if not 0 < gran <= 0x7fffffff:
            raise ValueError("invalid OSM coordinate granularity")
        yo, xo = signed(single(block, 19, 0, 0)), signed(single(block, 20, 0, 0))
        for group in payloads(block, 2):
            yield message(group), table, gran, yo, xo


def nodes(group, table, gran, yo, xo):
    for raw in payloads(group, 1):
        n = message(raw)
        yield ident(zig(single(n, 1, 0))), coords(zig(single(n, 8, 0)), zig(single(n, 9, 0)), gran, yo, xo), tags(n, table)
    for raw in payloads(group, 2):
        n = message(raw)
        kv = iter(numbers(n, 10))
        first = next(kv, None)
        kv = itertools.chain((first,), kv) if first is not None else None
        for i, y, x in zip(deltas(numbers(n, 1)), deltas(numbers(n, 8)), deltas(numbers(n, 9)), strict=True):
            yield ident(i), coords(y, x, gran, yo, xo), dense_tags(kv, table) if kv is not None else {}
        if kv is not None and next(kv, None) is not None:
            raise ValueError("extra dense OSM tags")


def bounded(values):
    result = list(itertools.islice(values, MAX_MEMBERS + 1))
    if len(result) > MAX_MEMBERS:
        raise ValueError("OSM way or relation member limit exceeded")
    return result


def members(msg, table):
    result = bounded((ident(i), typ, text(table, role)) for i, typ, role in
                     zip(deltas(numbers(msg, 9)), numbers(msg, 10), numbers(msg, 8), strict=True))
    if any(typ not in (0, 1, 2) for _, typ, _ in result):
        raise ValueError("invalid OSM relation member type")
    return [(i, typ, role if role in GEOMETRY_ROLES else "") for i, typ, role in result]


def clean(value, limit):
    value = " ".join(value.split())
    value = "".join(c for c in value if ord(c) >= 32 and ord(c) != 127)
    return value.encode("utf-8")[:limit].decode("utf-8", errors="ignore").rstrip()


def classify(t, entity):
    """Only use supplied name/address tags. No guessed city, postcode or number."""
    name = t.get("name:en") or t.get("name") or ""
    number = t.get("addr:housenumber", "")
    street = t.get("addr:street") or t.get("addr:place") or ""
    housename = t.get("addr:housename", "")
    address = t.get("addr:full", "")
    explicit = bool(number or housename or address)
    if explicit and not address:
        line = " ".join(v for v in (number, street) if v)
        address = ", ".join(v for v in (line or housename, t.get("addr:unit"),
                                      t.get("addr:city"), t.get("addr:state"), t.get("addr:postcode"),
                                      t.get("addr:country")) if v)
    highway = t.get("highway", "")
    route = t.get("route", "")
    category = next((t[k] for k in ("amenity", "shop", "tourism", "leisure", "healthcare",
                    "historic", "office", "sport", "natural", "aeroway", "railway", "public_transport")
                    if t.get(k) not in (None, "", "no")), "")
    place = t.get("place", "") or ("administrative" if t.get("boundary") == "administrative" else "")
    if explicit:
        kind = "poi" if name and category else "address"
        name = name or housename or " ".join(v for v in (number, street) if v) or address
    elif place and name:
        kind, category = "place", place
    elif entity != "node" and (highway or route in {"hiking", "foot", "bicycle", "mtb", "walking", "running"}):
        kind = "trail" if highway in TRAILS or route in {"hiking", "foot", "bicycle", "mtb", "walking", "running"} else "street"
        category = highway or route
        name = name or t.get("ref", "")
    elif category or t.get("building") or highway in UNNAMED_POIS:
        kind = "poi"
        category = category or highway or "building"
        if not name and category in UNNAMED_POIS:
            name = category.replace("_", " ").title()
    else:
        return None
    name = clean(name, 63)
    if not name or not any(c.isalnum() or ord(c) >= 128 for c in name):
        return None
    return dict(name=name, address=clean(address, 127), category=clean(category or kind, 31), kind=kind)


def locations(db, refs):
    result = {}
    for start in range(0, len(refs), 500):
        batch = refs[start:start+500]
        if batch:
            query = "SELECT id,y,x FROM nodes WHERE id IN (" + ",".join("?" for _ in batch) + ")"
            result.update((i, (y, x)) for i, y, x in db.execute(query, batch))
    return result


def geometry(points, area):
    """Return representative and bounds; do not invent geometry for missing refs."""
    if not points:
        return None
    ys, xs = zip(*points)
    bounds = min(ys), min(xs), max(ys), max(xs)
    representative = points[len(points)//2]
    if area and bounds[3] - bounds[1] <= 1_800_000_000:
        representative = (round((bounds[0]+bounds[2])/2), round((bounds[1]+bounds[3])/2))
    return (*representative, *bounds)


def validate_bbox(bbox):
    if bbox is None:
        return None
    w, s, e, n = bbox
    if not all(math.isfinite(v) for v in bbox) or not -180 <= w < e <= 180 or not -90 <= s < n <= 90:
        raise ValueError("bbox must be WEST SOUTH EAST NORTH (non-wrapping WGS84)")
    return bbox


def extract_rows(path, bbox=None, stats=None, work_dir=None):
    """Pass 1 caches nodes and searchable relations; pass 2 resolves ways.
    Only relation-needed way geometry is retained. Then resolve direct relation
    members with label/admin-centre preference. Incomplete geometry is counted.
    """
    bbox = validate_bbox(bbox)
    stats = stats if stats is not None else {}
    stats.update(nodes=0, ways=0, relations=0, incomplete=0, duplicates=0, filtered=0)
    path = Path(path)
    before = path.stat()
    with tempfile.TemporaryDirectory(prefix="gsi2-osm-", dir=work_dir) as tmp:
        db = sqlite3.connect(Path(tmp)/"geometry.db")
        try:
            db.execute("PRAGMA cache_size=-16384")
            db.execute("PRAGMA temp_store=FILE")
            db.executescript("""
                CREATE TABLE nodes(id INTEGER PRIMARY KEY,y INTEGER,x INTEGER);
                CREATE TABLE wanted(id INTEGER PRIMARY KEY);
                CREATE TABLE ways(id INTEGER PRIMARY KEY,y INTEGER,x INTEGER,s INTEGER,w INTEGER,n INTEGER,e INTEGER);
                CREATE TABLE relations(id INTEGER PRIMARY KEY,row TEXT,members TEXT);
                CREATE TABLE seen(kind TEXT,name TEXT,address TEXT,y INTEGER,x INTEGER,
                    PRIMARY KEY(kind,name,address,y,x)) WITHOUT ROWID;
            """)
            def emit(row, point):
                y, x = point
                lat, lon = y/1e7, x/1e7
                if bbox and not (bbox[0] <= lon <= bbox[2] and bbox[1] <= lat <= bbox[3]):
                    stats["filtered"] += 1
                    return
                # Suppress nearby repeated street/trail labels; avoid merging
                # distinct address points or similarly named businesses.
                if row["kind"] in {"street", "trail"}:
                    key = (row["kind"], row["name"].casefold(), row["address"].casefold(), round(y/50000), round(x/50000))
                    if not db.execute("INSERT OR IGNORE INTO seen VALUES(?,?,?,?,?)", key).rowcount:
                        stats["duplicates"] += 1
                        return
                yield dict(row, lat=lat, lon=lon)
            with path.open("rb") as source:
                for group, table, gran, yo, xo in groups(source):
                    for i, point, t in nodes(group, table, gran, yo, xo):
                        db.execute("INSERT INTO nodes VALUES(?,?,?)", (i, *point))
                        stats["nodes"] += 1
                        row = classify(t, "node") if t else None
                        if row:
                            yield from emit(row, point)
                    for raw in payloads(group, 4):
                        msg = message(raw)
                        t = tags(msg, table)
                        row = classify(t, "relation")
                        if not row or t.get("type") not in {"multipolygon", "boundary", "route"}:
                            continue
                        rel = members(msg, table)
                        i = ident(single(msg, 1, 0))
                        db.execute("INSERT INTO relations VALUES(?,?,?)", (i, json.dumps(row), json.dumps(rel)))
                        db.executemany("INSERT OR IGNORE INTO wanted VALUES(?)", ((i,) for i, typ, role in rel if typ == 1 and role != "inner"))
                    db.commit()
                source.seek(0)
                for group, table, _, _, _ in groups(source):
                    for raw in payloads(group, 3):
                        msg = message(raw)
                        i = ident(single(msg, 1, 0))
                        stats["ways"] += 1
                        row = classify(tags(msg, table), "way")
                        wanted = db.execute("SELECT 1 FROM wanted WHERE id=?", (i,)).fetchone()
                        if not row and not wanted:
                            continue
                        refs = bounded(ident(r) for r in deltas(numbers(msg, 8)))
                        found = locations(db, refs)
                        if not refs or len(found) != len(set(refs)):
                            stats["incomplete"] += 1
                            continue
                        points = [found[r] for r in refs]
                        area = len(refs) >= 4 and refs[0] == refs[-1] and (not row or row["kind"] not in {"street", "trail"})
                        geo = geometry(points, area)
                        if wanted:
                            db.execute("INSERT INTO ways VALUES(?,?,?,?,?,?,?)", (i, *geo))
                        if row:
                            yield from emit(row, geo[:2])
                    db.commit()
            for row_json, members_json in db.execute("SELECT row,members FROM relations"):
                stats["relations"] += 1
                row, rel = json.loads(row_json), json.loads(members_json)
                labels = [i for i, typ, role in rel if typ == 0 and role in {"label", "admin_centre", "admin_center"}]
                points = locations(db, labels)
                if points:
                    yield from emit(row, next(points[i] for i in labels if i in points))
                    continue
                bounds, reps = [], []
                incomplete = False
                for i, typ, role in rel:
                    if role == "inner" or role in {"label", "admin_centre", "admin_center"}:
                        continue
                    if typ == 1:
                        g = db.execute("SELECT y,x,s,w,n,e FROM ways WHERE id=?", (i,)).fetchone()
                        if g:
                            reps.append(g[:2])
                            bounds.extend((g[2:4], g[4:6]))
                        else:
                            incomplete = True
                    elif typ == 0:
                        point = locations(db, [i]).get(i)
                        if point:
                            reps.append(point)
                            bounds.append(point)
                        else:
                            incomplete = True
                    else:
                        incomplete = True
                if incomplete or not reps:
                    stats["incomplete"] += 1
                    continue
                # For dateline-spanning geometry or line routes, prefer an
                # actual member representative instead of the global bbox.
                crosses_dateline = max(p[1] for p in bounds)-min(p[1] for p in bounds) > 1_800_000_000
                point = reps[len(reps)//2] if crosses_dateline or row["kind"] == "trail" else geometry(bounds, True)[:2]
                yield from emit(row, point)
            after = path.stat()
            if (before.st_size, before.st_mtime_ns) != (after.st_size, after.st_mtime_ns):
                raise ValueError("OSM source changed during build")
        finally:
            db.close()
