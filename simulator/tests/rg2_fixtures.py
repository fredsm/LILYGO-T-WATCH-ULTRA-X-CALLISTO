"""Generate C++ test and desktop demo data with the actual desktop compiler."""
import io
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "scripts"))
from build_routing_graph import compile_region, metres


def fixtures():
    demo = [(350000000, -800000000), (350010000, -800000000),
            (350010000, -799980000), (350020000, -799980000)]
    yield "demo", demo, [[(j, round(metres(a, b)*100), 47) for j, b in enumerate(demo)
                          if abs(i-j) == 1] for i, a in enumerate(demo)], 384
    yield "simple", [(0, 0), (200000, 0)], [[(1, 230000, 19)], []], 384
    yield "choices", [(0, 0), (100000, 100000), (200000, 0)], [
        [(2, 230000, 1), (1, 130000, 33)], [(2, 130000, 33 | 256)], []], 384
    # 128 leaves, three directory pages, multiple cache evictions and transit shortcuts.
    yield "chain", [(i*10000, 0) for i in range(384)], [
        [(i+1, 11120, 15)] if i < 383 else [] for i in range(384)], 3


if __name__ == "__main__":
    with open(sys.argv[1], "w", encoding="ascii") as out:
        out.write("#pragma once\nnamespace rg2_fixture {\n")
        for name, coords, adj, size in fixtures():
            stream = io.BytesIO()
            compile_region(stream, coords, adj, size, [b"Test Street"])
            data = stream.getvalue()
            out.write(f"inline constexpr unsigned char {name}[]={{\n")
            for i in range(0, len(data), 32):
                out.write(",".join(map(str, data[i:i+32])) + ",\n")
            out.write("};\n")
        out.write("}\n")
