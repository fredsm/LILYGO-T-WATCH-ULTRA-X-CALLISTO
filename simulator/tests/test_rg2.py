import io
import struct
import subprocess
import sys
import tempfile
import unittest
import zlib
from types import SimpleNamespace
from unittest.mock import patch
from pathlib import Path

from rg2_fixtures import fixtures
import build_routing_graph as rg


class GraphTests(unittest.TestCase):
    def test_directory_and_cells(self):
        for name, coords, adj, size in fixtures():
            f = io.BytesIO()
            stats = rg.compile_region(f, coords, adj, size, [b"Test Street"])
            data = f.getvalue()
            magic, version, length, count, nodes, edges, scale, tables = struct.unpack_from("<4s7I", data)
            self.assertEqual((magic, version, length, nodes, edges), (b"RGR2", 2, len(data), len(coords), sum(map(len, adj))))
            self.assertLessEqual(scale, 99000)
            end = 4096*(1+(count+126)//127)
            for at in range(0, end, 4096):
                self.assertEqual(zlib.crc32(data[at:at+4092]), struct.unpack_from("<I", data, at+4092)[0])
            cells = {}
            references = []
            for i in range(count):
                rec = 4096*(1+i//127)+4+(i%127)*32
                south, west, north, east, offset, length, crc, skip = struct.unpack_from("<4i4I", data, rec)
                self.assertTrue(i < skip <= count)
                if not offset:
                    self.assertGreater(skip, i+2)
                    continue
                self.assertEqual(skip, i+1)
                self.assertEqual(offset, end)
                self.assertLessEqual(length, 65536)
                end += length
                cell = data[offset:end]
                self.assertEqual(crc, zlib.crc32(cell))
                n, e, extra = struct.unpack_from("<3I", cell)
                cells[i] = n
                for j in range(n):
                    y, x, first, access = struct.unpack_from("<iiII", cell, 12+16*j)
                    self.assertTrue(south <= y <= north and west <= x <= east and first <= e and access < 512)
                for k in range(e):
                    target, distance, flags = struct.unpack_from("<III", cell, 12+16*n+12*k)
                    references.append(target)
                    self.assertTrue(distance and flags & 15)
                    if flags >> 8:
                        self.assertEqual(cell[12+16*n+12*e+extra+(flags >> 8)-1:], b"Test Street\0")
            self.assertEqual(end, len(data))
            self.assertEqual(sum(cells.values()), nodes)
            for target in references:
                self.assertLess(target & 511, cells[target >> 9])
            if name == "chain":
                self.assertEqual((stats[2], tables), (128, 126))

    def test_shortcuts_all_profiles(self):
        # One-way direct highway, trail detour and ordinary road. Use Floyd-Warshall
        # as an independent oracle for the builder's per-mode Dijkstra searches.
        adj = [[(1, 50, 47), (2, 40, 15), (3, 25, 24)], [(3, 45, 47)],
               [(3, 40, 15)], [(0, 60, 6)]]
        data = rg.shortcuts(range(4), adj, list(range(4)), [1]*4, 65536)
        self.assertTrue(data)
        self.assertFalse(rg.shortcuts(range(4), adj, list(range(4)), [1]*4, 1))
        for bit, (profile, avoid, trails) in enumerate(rg.MODES):
            costs = {}
            for i, edges in enumerate(adj):
                for j, d, flags in edges:
                    if flags & profile and not (flags & 16 and avoid):
                        costs[i, j] = d + (d//4 if trails and not flags & 32 else 0)
            best = dict(costs)
            for k in range(4):
                for i in range(4):
                    for j in range(4):
                        if i != j and (i, k) in best and (k, j) in best:
                            best[i, j] = min(best.get((i, j), 99999), best[i, k]+best[k, j])
            got, at = {}, 0
            while at < len(data):
                a, b, mask, n, cost, distance = struct.unpack_from("<4H2I", data, at)
                path = (a,) + struct.unpack_from(f"<{n}H", data, at+16)
                at += 16+n*2
                if mask & (1 << bit):
                    self.assertEqual(path[-1], b)
                    self.assertEqual(cost, sum(costs[i, j] for i, j in zip(path, path[1:])))
                    self.assertLessEqual(distance, cost)
                    got[a, b] = cost
            self.assertEqual(best, got)

    def test_access(self):
        self.assertEqual(rg.road_flags(dict(highway="motorway")), (24, 0))
        self.assertEqual(rg.road_flags(dict(highway="residential", oneway="-1")), (3, 15))
        self.assertEqual(rg.road_flags(dict(highway="path", access="private")), (0, 0))
        self.assertEqual(rg.road_flags(dict(highway="steps", foot="yes")), (3, 3))

    def test_csv_cli(self):
        with tempfile.TemporaryDirectory() as folder:
            src, edges, out = [Path(folder)/f for f in ("nodes.csv", "edges.csv", "region.rg2")]
            src.write_text("id,lat,lon\na,0,0\nb,0.01,0\n", encoding="utf8")
            edges.write_text("source,target,distance_cm,flags,name\na,b,111200,15,First St\n", encoding="utf8")
            args = [sys.executable, "-B", rg.__file__, src, edges, out]
            subprocess.run(args, check=True, capture_output=True)
            data = out.read_bytes()
            self.assertTrue(data.endswith(b"First St\0"))
            self.assertNotEqual(subprocess.run(args, capture_output=True).returncode, 0)
            self.assertEqual(out.read_bytes(), data)

    def test_extract_clipping_and_shared_nodes(self):
        def node(ref):
            location = SimpleNamespace(lat=0, lon=ref/100, valid=lambda: True)
            return SimpleNamespace(ref=ref, location=location)

        def way(*refs):
            return SimpleNamespace(is_way=lambda: True, nodes=[node(i) for i in refs],
                                   tags=dict(highway="residential", name="Street", oneway="yes"))

        items = [SimpleNamespace(is_way=lambda: False), way(1, 2, 8, 3), way(2, 4)]
        osm = SimpleNamespace(FileProcessor=lambda path: SimpleNamespace(with_locations=lambda: items))
        with patch.dict(sys.modules, {"osmium": osm}):
            coords, adj, names = rg.osm_graph("fixture.osm.pbf", (0, -1, 0.05, 1))
        self.assertEqual(len(coords), 4)
        self.assertEqual(names, [b"Street"])
        self.assertEqual([[(v, f & 15) for v, _, f in row] for row in adj],
                         [[(1, 15)], [(0, 3), (3, 15)], [], [(1, 3)]])
        rg.compile_region(io.BytesIO(), coords, adj, names=names)

    def test_invalid(self):
        for edges in [[(1, 2, 1)], [(0, 0, 1)], [(0, 5, 16)], [(0, 5, 64)]]:
            with self.assertRaises(ValueError):
                rg.compile_region(io.BytesIO(), [(0, 0)], [edges])


if __name__ == "__main__":
    unittest.main()
