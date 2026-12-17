"""Bounded, read-only PMTiles v3 / MVT geographic extraction for GSI2.

No third-party dependency or network access. Archive traversal mirrors the
firmware's directory and Hilbert conventions, with desktop tile size limits.
"""
import math
import sqlite3
import struct
import tempfile
import zlib
from pathlib import Path

DIRECTORY_BYTES = 512 * 1024
DIRECTORY_ENTRIES = 16384
TILE_BYTES = 4 * 1024 * 1024
MAX_TILES = 5_000_000
MAX_FEATURES = 131072
MAX_COMMANDS = 262144
MAX_ID = ((1 << 64) - 1) // 3  # first tile ID of zoom 32, exclusive


def varint(data, pos):
    value = 0
    for shift in range(0, 64, 7):
        if pos >= len(data):
            raise ValueError("truncated varint")
        byte = data[pos]
        pos += 1
        if shift == 63 and byte & 0xfe:
            raise ValueError("varint overflow")
        value |= (byte & 127) << shift
        if not byte & 128:
            return value, pos
    raise ValueError("varint overflow")


def zigzag(value):
    return (value >> 1) ^ -(value & 1)


def decode_bytes(data, compression, maximum):
    if compression == 1:
        if len(data) > maximum:
            raise ValueError("uncompressed payload exceeds limit")
        return data
    if compression != 2:
        raise ValueError("unsupported PMTiles compression (expect none or gzip)")
    stream = zlib.decompressobj(16 + zlib.MAX_WBITS)
    try:
        out = stream.decompress(data, maximum + 1)
    except zlib.error as error:
        raise ValueError("invalid gzip payload") from error
    if len(out) > maximum or not stream.eof or stream.unused_data or stream.unconsumed_tail:
        raise ValueError("invalid or oversized gzip payload")
    return out


def tile_base(zoom):
    return ((1 << (2 * zoom)) - 1) // 3


def tile_xyz(ident):
    if not 0 <= ident < MAX_ID:
        raise ValueError("invalid tile ID")
    zoom = (3 * ident + 1).bit_length() - 1
    zoom //= 2
    d = ident - tile_base(zoom)
    x = y = 0
    scale = 1
    while scale < (1 << zoom):
        rx = (d // 2) & 1
        ry = (d ^ rx) & 1
        if not ry:
            if rx:
                x, y = scale - 1 - x, scale - 1 - y
            x, y = y, x
        x += scale * rx
        y += scale * ry
        d //= 4
        scale *= 2
    return zoom, x, y


class Archive:
    """Read logical archive, including CALLISTO .pmtiles.parts manifests."""
    def __init__(self, path):
        self.path = Path(path)
        self.file = None
        self.current = -1
        self.part_size = 0
        self.parts = []
        if self.path.name.lower().endswith(".pmtiles.parts"):
            with self.path.open("rb") as source:
                lines = source.read(257).decode("ascii").splitlines()
            if len(lines) != 3 or lines[0] != "PMTSPLIT1":
                raise ValueError("invalid split manifest")
            self.part_size, self.size = map(int, lines[1:])
            if not 127 <= self.part_size <= 0xffff0000 or self.size < 127:
                raise ValueError("invalid split size")
            count = (self.size + self.part_size - 1) // self.part_size
            if not 1 <= count <= 128:
                raise ValueError("invalid split part count")
            for i in range(count):
                part = self.path.with_name(self.path.name[:-6] + f".{i:03d}")
                if part.stat().st_size != min(self.part_size, self.size - i * self.part_size):
                    raise ValueError("split archive part length mismatch")
                self.parts.append(part)
        elif self.path.suffix.lower() == ".pmtiles":
            self.size = self.path.stat().st_size
            self.part_size = max(1, self.size)
            self.parts = [self.path]
        else:
            raise ValueError("expect .pmtiles or .pmtiles.parts")

    def __enter__(self):
        return self

    def __exit__(self, *args):
        if self.file:
            self.file.close()

    def read(self, offset, length):
        if offset < 0 or length < 0 or offset + length > self.size:
            raise ValueError("archive range outside file")
        result = bytearray()
        while length:
            part, local = divmod(offset, self.part_size)
            if part != self.current:
                if self.file:
                    self.file.close()
                self.file = self.parts[part].open("rb")
                self.current = part
            n = min(length, self.part_size - local)
            self.file.seek(local)
            data = self.file.read(n)
            if len(data) != n:
                raise ValueError("archive changed or truncated")
            result.extend(data)
            offset += n
            length -= n
        return bytes(result)


def directory(data):
    count, pos = varint(data, 0)
    if not 1 <= count <= DIRECTORY_ENTRIES or 4 * count > len(data) - pos:
        raise ValueError("invalid directory count")
    columns = []
    for _ in range(4):
        col = []
        for i in range(count):
            v, pos = varint(data, pos)
            col.append(v)
        columns.append(col)
    if pos != len(data):
        raise ValueError("trailing directory data")
    ids, runs, lengths, offsets = columns
    ident = offset = 0
    entries = []
    for i in range(count):
        if (i and not ids[i]) or not lengths[i] or (not i and not offsets[i]):
            raise ValueError("invalid directory entry")
        ident += ids[i]
        offset = offsets[i] - 1 if offsets[i] else offset + lengths[i-1]
        if ident >= MAX_ID or runs[i] > MAX_ID - ident or offset + lengths[i] > (1 << 64) - 1:
            raise ValueError("directory range overflow")
        if i + 1 < count and runs[i] > ids[i+1]:
            raise ValueError("overlapping tile runs")
        entries.append((ident, runs[i], offset, lengths[i]))
    return entries


class Tiles:
    def __init__(self, archive, min_zoom=None, max_zoom=None):
        self.archive = archive
        header = archive.read(0, 127)
        if header[:8] != b"PMTiles\x03":
            raise ValueError("expected PMTiles v3")
        self.root, metadata, self.leaves, self.tiles = (struct.unpack_from("<QQ", header, off) for off in (8, 24, 40, 56))
        sections = (self.root, metadata, self.leaves, self.tiles)
        if any(off > archive.size or length > archive.size - off for off, length in sections):
            raise ValueError("archive section outside file")
        ranges = sorted((off, off + n) for off, n in sections if n)
        if any(a < 127 or b > archive.size for a, b in ranges) or any(ranges[i][1] > ranges[i+1][0] for i in range(len(ranges)-1)):
            raise ValueError("invalid archive section ranges")
        if not self.root[1] or self.root[0] + self.root[1] > 16384:
            raise ValueError("invalid PMTiles root")
        self.dir_compression, self.tile_compression, typ, low, high = header[97:102]
        if typ != 1:
            raise ValueError("search extraction requires vector MVT PMTiles, not raster imagery")
        if self.dir_compression not in (1, 2) or self.tile_compression not in (1, 2):
            raise ValueError("unsupported PMTiles compression (expect none or gzip)")
        if low > high or high > 31:
            raise ValueError("invalid archive zoom range")
        if (min_zoom is not None and not 0 <= min_zoom <= 31) or (max_zoom is not None and not 0 <= max_zoom <= 31):
            raise ValueError("zoom range must be 0..31")
        self.lo = max(low, min_zoom if min_zoom is not None else low)
        self.hi = min(high, max_zoom if max_zoom is not None else high)
        if self.lo > self.hi:
            raise ValueError("selected zooms do not intersect archive")
        self.header_low, self.header_high = tile_base(low), tile_base(high+1)
        self.count = 0

    def get(self, section, offset, length, limit, compression):
        if not 0 < length <= limit or offset + length > section[1]:
            raise ValueError("archive entry outside section or exceeds limit")
        return decode_bytes(self.archive.read(section[0] + offset, length), compression, limit)

    def iter_dir(self, data, floor, ceiling, depth):
        if depth > 4:
            raise ValueError("PMTiles directory depth limit")
        entries = directory(data)
        low, high = tile_base(self.lo), tile_base(self.hi + 1)
        for i in range(len(entries) - 1, -1, -1):
            ident, run, offset, length = entries[i]
            end = entries[i+1][0] if i+1 < len(entries) else ceiling
            if ident < floor or ident >= ceiling or end > ceiling or (run and ident + run > end):
                raise ValueError("directory entry outside parent range")
            if run:
                start, stop = max(ident, low), min(ident + run, high)
                if start >= stop:
                    continue
                if self.count + stop - start > MAX_TILES:
                    raise ValueError("tile scan limit exceeded; select a smaller zoom range or region")
                tile = self.get(self.tiles, offset, length, TILE_BYTES, self.tile_compression)
                for tile_id in range(stop - 1, start - 1, -1):
                    self.count += 1
                    yield tile_xyz(tile_id), tile
            elif ident < high and end > low:
                leaf = self.get(self.leaves, offset, length, DIRECTORY_BYTES, self.dir_compression)
                yield from self.iter_dir(leaf, ident, end, depth+1)

    def __iter__(self):
        root = self.get(self.root, 0, self.root[1], DIRECTORY_BYTES, self.dir_compression)
        yield from self.iter_dir(root, self.header_low, self.header_high, 1)


def fields(data):
    """Yield protobuf field number, wire type and bounded borrowed value."""
    data = memoryview(data)
    pos = 0
    while pos < len(data):
        key, pos = varint(data, pos)
        number, wire = key >> 3, key & 7
        if not 0 < number <= 0x1fffffff:
            raise ValueError("invalid MVT protobuf field")
        if wire == 0:
            value, pos = varint(data, pos)
        elif wire in (1, 2, 5):
            length = 8 if wire == 1 else 4
            if wire == 2:
                length, pos = varint(data, pos)
            if length > len(data) - pos:
                raise ValueError("truncated MVT field")
            value = data[pos:pos+length]
            pos += length
        else:
            raise ValueError("unsupported protobuf wire type")
        yield number, wire, value


def packed(data):
    pos = 0
    while pos < len(data):
        v, pos = varint(data, pos)
        if v > 0xffffffff:
            raise ValueError("MVT packed uint32 overflow")
        yield v


def text(data):
    return bytes(data).decode("utf-8", errors="strict")


def value(data):
    for n, w, v in fields(data):
        if n == 1 and w == 2:
            return text(v)
        if n in (4, 5, 6) and w == 0:
            if n == 6:
                return zigzag(v)
            return v if n == 5 or v < (1 << 63) else v - (1 << 64)
    return ""


def clean(value, limit):
    if not isinstance(value, (str, int)):
        return ""
    string = " ".join(str(value).split())
    string = "".join(c for c in string if ord(c) >= 32 and ord(c) != 127)
    return string.encode("utf-8")[:limit].decode("utf-8", errors="ignore").rstrip()


def attr(tags, *keys):
    for k in keys:
        v = clean(tags.get(k), 127)
        if v:
            return v
    return ""


ROADS = {"transportation", "transportation_name", "road", "roads", "road_label", "street", "street_name", "highway"}
TRAILS = {"trail", "trails", "path", "paths"}
PLACES = {"place", "places", "place_label", "city", "town", "locality"}
POIS = {"poi", "pois", "mountain_peak", "peak", "building", "buildings", "park", "parks", "landuse", "water_name", "aeroway", "amenity", "shop"}
ADDRESSES = {"address", "addresses", "housenumber", "house_number", "house_numbers"}
TRAIL_CLASSES = {"path", "footway", "cycleway", "track", "steps", "bridleway", "trail"}


def describe(layer, tags):
    category = attr(tags, "subclass", "kind_detail", "amenity", "shop", "class", "highway", "kind", "tourism", "leisure")
    name = attr(tags, "name:en", "name_en", "name")
    number = attr(tags, "addr:housenumber", "housenumber", "house_number")
    street = attr(tags, "addr:street", "street", "street_name")
    address = attr(tags, "addr:full", "address")
    explicit_address = bool(address)
    if not address:
        street_line = " ".join(part for part in (number, street) if part)
        locality = [attr(tags, "addr:city", "city", "locality"), attr(tags, "addr:state", "state", "region"), attr(tags, "addr:postcode", "postcode", "postal_code", "zip")]
        if street_line:
            address = ", ".join(part for part in (street_line, *locality) if part)
    if number or explicit_address or layer in ADDRESSES:
        if not name:
            name = " ".join(part for part in (number, street) if part) or address
        kind = "poi" if layer in POIS and attr(tags, "name:en", "name_en", "name") else "address"
    elif layer in TRAILS or (layer in ROADS and category.lower() in TRAIL_CLASSES):
        kind = "trail"
    elif layer in ROADS:
        kind = "street"
    elif layer in PLACES:
        kind = "place"
    elif layer in POIS:
        kind = "poi"
    else:
        return None
    if not name and kind in ("street", "trail"):
        name = attr(tags, "ref")
    name = clean(name, 63)
    if not name or not any(c.isalnum() or ord(c) >= 128 for c in name):
        return None
    return dict(name=name, address=clean(address, 127), category=clean(category or kind, 31), kind=kind)


def clip_segment(a, b, extent):
    """Clip to tile bounds so buffer copies do not become off-tile hits."""
    x, y = a
    dx, dy = b[0]-x, b[1]-y
    low, high = 0.0, 1.0
    for p, q in ((-dx, x), (dx, extent-x), (-dy, y), (dy, extent-y)):
        if not p:
            if q < 0:
                return None
            continue
        t = q/p
        if p < 0:
            low = max(low, t)
        else:
            high = min(high, t)
        if low > high:
            return None
    return (x+dx*low, y+dy*low), (x+dx*high, y+dy*high)


def positions(commands, typ, extent):
    """Validated MVT geometry -> points or approximate line/polygon centres."""
    x = y = total = 0
    current = []
    parts = []
    pos = 0
    while pos < len(commands):
        cmd = commands[pos]
        pos += 1
        op, count = cmd & 7, cmd >> 3
        total += count
        if not count or total > MAX_COMMANDS:
            raise ValueError("invalid or oversized geometry commands")
        if op == 7:
            if typ != 3 or count != 1 or len(current) < 3:
                raise ValueError("invalid polygon closure")
            parts.append(current)
            current = []
            continue
        if op not in (1, 2) or pos + 2*count > len(commands):
            raise ValueError("invalid or truncated geometry command")
        if op == 1 and typ != 1:
            if count != 1 or (typ == 3 and current) or (typ == 2 and current and len(current) < 2):
                raise ValueError("invalid geometry move")
            if current:
                parts.append(current)
                current = []
        if op == 2 and (typ == 1 or not current):
            raise ValueError("invalid geometry line")
        for _ in range(count):
            x += zigzag(commands[pos]); y += zigzag(commands[pos+1]); pos += 2
            if abs(x) > 1 << 24 or abs(y) > 1 << 24:
                raise ValueError("geometry coordinate exceeds limit")
            current.append((x, y))
    if typ == 3:
        if current or not parts:
            raise ValueError("unclosed polygon")
    elif typ == 2:
        if len(current) < 2:
            raise ValueError("invalid line geometry")
        parts.append(current)
    elif typ == 1:
        if not current:
            raise ValueError("empty point geometry")
        for x, y in current:
            if 0 <= x <= extent and 0 <= y <= extent:
                yield x, y
        return
    if typ == 2:
        # Prefer the longest clipped segment, a point actually on the displayed road.
        best, length = None, -1.0
        for part in parts:
            for a, b in zip(part, part[1:]):
                segment = clip_segment(a, b, extent)
                if segment:
                    a, b = segment
                    d = (a[0]-b[0])**2 + (a[1]-b[1])**2
                    if d > length:
                        best, length = ((a[0]+b[0])/2, (a[1]+b[1])/2), d
        if best:
            yield best
    else:
        # An approximate feature location, not a surveyed address entrance.
        left = min(x for part in parts for x, y in part)
        right = max(x for part in parts for x, y in part)
        top = min(y for part in parts for x, y in part)
        bottom = max(y for part in parts for x, y in part)
        if left <= extent and right >= 0 and top <= extent and bottom >= 0:
            yield (max(0, left)+min(extent, right))/2, (max(0, top)+min(extent, bottom))/2


def tile_features(data, xyz):
    zoom, tx, ty = xyz
    scale = 1 << zoom
    layers = features = 0
    for n, w, layer in fields(data):
        if n != 3 or w != 2:
            continue
        layers += 1
        if layers > 128:
            raise ValueError("MVT layer limit")
        name, extent, version = "", 4096, 0
        keys, values, items = [], [], []
        for n, w, v in fields(layer):
            if n == 1 and w == 2:
                name = text(v)
            elif n == 2 and w == 2:
                features += 1
                if features > MAX_FEATURES:
                    raise ValueError("MVT feature limit")
                items.append(v)
            elif n == 3 and w == 2:
                keys.append(text(v))
            elif n == 4 and w == 2:
                values.append(value(v))
            elif n == 5 and w == 0:
                extent = v
            elif n == 15 and w == 0:
                version = v
        if not name or version not in (1, 2) or not 1 <= extent <= 1 << 20:
            raise ValueError("invalid MVT layer header")
        for item in items:
            typ, ids, geometry_parts = 0, [], []
            for n, w, v in fields(item):
                if n == 2 and w in (0, 2):
                    ids.extend([v] if w == 0 else packed(v))
                elif n == 3 and w == 0:
                    typ = v
                elif n == 4 and w in (0, 2):
                    geometry_parts.append((w, v))
            if len(ids) % 2 or len(ids) > 16384:
                raise ValueError("invalid MVT tags")
            tags = {}
            for k, v in zip(ids[::2], ids[1::2]):
                if k >= len(keys) or v >= len(values):
                    raise ValueError("invalid MVT tag reference")
                tags[keys[k]] = values[v]
            desc = describe(name.lower(), tags)
            if not desc or typ not in (1, 2, 3):
                continue
            geometry = []
            for wire, part in geometry_parts:
                geometry.extend([part] if wire == 0 else packed(part))
                if len(geometry) > 3*MAX_COMMANDS:
                    raise ValueError("MVT geometry limit")
            for x, y in positions(geometry, typ, extent):
                longitude = (tx + x/extent) / scale * 360 - 180
                latitude = math.degrees(math.atan(math.sinh(math.pi * (1-2*(ty+y/extent)/scale))))
                yield dict(desc, lat=latitude, lon=longitude)


def extract_rows(path, min_zoom=None, max_zoom=None, stats=None, work_dir=None):
    """Scan detailed zooms first; disk-backed geographic duplicate filtering."""
    stats = stats if stats is not None else {}
    stats.update(tiles=0, features=0, duplicates=0)
    with tempfile.TemporaryDirectory(prefix="gsi2-pmtiles-", dir=work_dir) as tmp, Archive(path) as archive:
        db = sqlite3.connect(Path(tmp) / "seen.db")
        try:
            db.execute("PRAGMA cache_size=-8192")
            db.execute("CREATE TABLE seen(kind TEXT,name TEXT,address TEXT,y INTEGER,x INTEGER,PRIMARY KEY(kind,name,address,y,x)) WITHOUT ROWID")
            tiles = Tiles(archive, min_zoom, max_zoom)
            for xyz, data in tiles:
                stats["tiles"] += 1
                for row in tile_features(data, xyz):
                    # Smaller bins for exact point destinations; wider for redundant road segments.
                    grid = {"street": 200, "trail": 200, "place": 1000, "address": 20000, "poi": 10000}[row["kind"]]
                    key = (row["kind"], row["name"].casefold(), row["address"].casefold(), round(row["lat"]*grid), round(row["lon"]*grid))
                    if not db.execute("INSERT OR IGNORE INTO seen VALUES (?,?,?,?,?)", key).rowcount:
                        stats["duplicates"] += 1
                        continue
                    stats["features"] += 1
                    yield row
                if stats["tiles"] % 1000 == 0:
                    db.commit()
        finally:
            db.close()
