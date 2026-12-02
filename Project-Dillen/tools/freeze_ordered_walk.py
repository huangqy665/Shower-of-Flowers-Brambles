import argparse
import re
import struct
import sys
from array import array
from pathlib import Path


ROOT = Path(__file__).resolve().parents[2] / "Dillen-Game"
DEST = ROOT / "diplomacy/native/static/definitions/threat_geometry.dstatic"


def geometry():
    asset = ROOT / "presentation/map_world/assets"
    descriptor = (asset / "world_raster.dasset").read_text()
    field = lambda key: int(re.search(r"\b" + key + r"\s*=\s*(\d+)", descriptor)[1])
    width, height, count = field("width"), field("height"), field("province_count") + 1
    raster = array("H")
    raw = (asset / "rasters/world.dmapindex").read_bytes()
    assert len(raw) == field("runs") * 4 and "format = index16_rle" in descriptor
    for site, repeat in struct.iter_unpack("<HH", raw):
        assert site < count and repeat and len(raster) + repeat <= width * height
        raster.extend(array("H", (site,)) * repeat)
    assert len(raster) == width * height
    heights = (ROOT / "map/world/entities/world.dentitytable").read_text()
    sizes = {0: 1}
    for match in re.finditer(r"row\s*=\s*\{\s*(\d+)\s+(\d+)\s+[01]\s+(?:yes|no)\s+\S+\s+\S+\s+(\d+)\s+(\d+)", heights):
        site, source, x_span, y_span = map(int, match.groups())
        assert site == source and source not in sizes
        span = x_span + y_span
        sizes[source] = 1 + (span >= 30) + (span >= 60) + (span >= 90)
    assert set(sizes) == set(range(count))
    higher = [dict() for _ in range(count)]
    for row in range(height):
        base = row * width
        for column in range(width):
            index = base + column
            site = raster[index]
            if not site:
                continue
            east = raster[index + 1 if column + 1 < width else base]
            west = raster[index - 1 if column else base + width - 1]
            north = raster[index + width] if row + 1 < height else 0
            south = raster[index - width] if row else 0
            if east > site:
                higher[site][east] = None
            if west > site:
                higher[site][west] = None
            if north > site:
                higher[site][north] = None
            if south > site:
                higher[site][south] = None
    rows = [[] for _ in range(count)]
    for site, neighbors in enumerate(higher):
        for neighbor in neighbors:
            rows[neighbor].append(site)
    for site, neighbors in enumerate(higher):
        rows[site].extend(neighbors)
    for line in (ROOT / "map/source/adjacencies.csv").read_text(encoding="latin1").splitlines()[1:]:
        fields = line.split(";")
        if len(fields) < 3:
            continue
        try:
            start, end = map(int, fields[:2])
        except ValueError:
            continue
        if 0 < start < count and 0 < end < count and end not in rows[start]:
            rows[start].append(end)
            rows[end].append(start)
    return sizes, rows


def render(sizes, rows):
    return ("static_definition = {\n"
            "    name = dillen.diplomacy.threat_geometry type = dillen.diplomacy.walk_geometry schema_version = 1\n"
            "    fields = { nodes = { list = {\n" +
            "".join("        " + " ".join(map(str, (sizes[site], len(row), *row))) + "\n"
                    for site, row in enumerate(rows)) + "    } } }\n}\n")


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--stream", action="store_true")
    args = parser.parse_args()
    content = render(*geometry())
    if args.stream:
        lines = content.splitlines()
        for start in range(0, len(lines), 200):
            print("\n".join(lines[start:start + 200]), flush=True)
            if start + 200 < len(lines):
                sys.stdin.readline()
    elif not DEST.exists() or DEST.read_text() != content:
        raise SystemExit("ordered geometry differs from frozen inputs")
