import argparse
import hashlib
import math
import re
import struct
import sys
from pathlib import Path

from PIL import Image


GAME = Path(__file__).resolve().parents[2] / "Dillen-Game"
SOURCE = GAME / "map/source"
WORLD = GAME / "map/world/entities/world.dentitytable"
TARGET = GAME / "scripts/dillen_weather_map.lua"
FILES = ("default.map", "definition.csv", "provinces.bmp", "climate.bmp", "terrain.bmp",
         "adjacencies.csv", "positions.txt", "terrain.txt", "continent.txt", "port_links.csv", "region.txt")


def read(name):
    return (SOURCE / name).read_text(encoding="latin1")


def section(config, name):
    return re.search(name + r"\s*=\s*\{([^}]*)\}", config)[1]


def records(name):
    for line in read(name).splitlines()[1:]:
        fields = line.strip().strip('"').split(";")
        if fields[0].isdigit():
            yield fields


def geography():
    colours = {}
    for fields in records("definition.csv"):
        rgb = tuple(map(int, fields[1:4]))
        if rgb in colours:
            raise ValueError(f"duplicate province colour {rgb}")
        colours[rgb] = int(fields[0])
    count = max(colours.values())
    with Image.open(SOURCE / "provinces.bmp") as image:
        width, height = image.size
        flipped = image.transpose(getattr(Image, "Transpose", Image).FLIP_TOP_BOTTOM)
        raster = [colours.get(pixel, 0) for pixel in flipped.getdata()]
    boxes = [[width, height, -1, -1] for place in range(count + 1)]
    higher = [{} for place in boxes]
    lower = [[] for place in boxes]
    for vertical in range(height):
        start = vertical * width
        for horizontal in range(width):
            offset = start + horizontal
            here = raster[offset]
            if not here:
                continue
            box = boxes[here]
            if horizontal < box[0]:
                box[0] = horizontal
            if vertical < box[1]:
                box[1] = vertical
            if horizontal > box[2]:
                box[2] = horizontal
            box[3] = vertical
            east = raster[offset + 1 if horizontal + 1 < width else start]
            west = raster[offset - 1 if horizontal else start + width - 1]
            if east > here:
                higher[here][east] = None
            if west > here:
                higher[here][west] = None
            if vertical + 1 < height and raster[offset + width] > here:
                higher[here][raster[offset + width]] = None
            if vertical and raster[offset - width] > here:
                higher[here][raster[offset - width]] = None
    for here, neighbours in enumerate(higher):
        for there in neighbours:
            lower[there].append(here)
    edges = [small + list(big) for small, big in zip(lower, higher)]
    for fields in records("adjacencies.csv"):
        here, there = map(int, fields[:2])
        if 0 < here <= count and 0 < there <= count and there not in edges[here]:
            edges[here].append(there)
            edges[there].append(here)
    return width, height, boxes, edges


def single(value):
    return struct.unpack("<f", struct.pack("<f", value))[0]


def positions(boxes, sea):
    units = [((left + right + 1) // 2, (bottom + top + 1) // 2) if right >= 0 else (0, 0)
             for left, bottom, right, top in boxes]
    centres = [point if all(point) else (1, 1) for point in units]
    ports = units.copy()
    text = re.sub("#[^\n]*", "", read("positions.txt"))
    blocks = re.split(r"(?:^|\n)\s*(\d+)\s*=\s*\{", text)
    for identifier, block in zip(blocks[1::2], blocks[2::2]):
        here = int(identifier)
        if here >= len(boxes):
            continue
        for kind, body in re.findall(r"\b(unit|text_position|naval_base)\s*=\s*\{([^}]*)\}", block):
            coords = dict(re.findall(r"\b([xy])\s*=\s*([0-9.\-]+)", body))
            if len(coords) != 2:
                continue
            point = tuple(int(single(float(coords[axis]))) for axis in ("x", "y"))
            if kind == "unit" or (kind == "text_position" and here in sea):
                units[here] = point
            if kind == "naval_base":
                ports[here] = point
    return centres, units, ports


def endpoints(here, there, sea, units, ports):
    start = ports[here] if here not in sea and there in sea else units[here]
    end = ports[there] if here in sea and there not in sea else units[there]
    return start, end


def bearing(start, end):
    angle = single(math.atan2(start[1] - end[1], end[0] - start[0]))
    turn = single(angle / single(math.tau))
    return math.floor(single(single(single(turn + 0.5) + single(0.0005)) * 1000))


def terrain():
    categories = read("terrain.txt").split("#white")[0]
    for name, body, rgb in re.findall(r"(\w+)\s*=\s*\{([^{}]*?)color\s*=\s*\{([^}]*)\}", categories):
        params = dict(re.findall(r"(\w+)\s*=\s*([.\-\d]+)", body))
        numbers = ", ".join(f"{key} = {round(float(params.get(key, 0)) * 1000)}"
                            for key in ("temperature", "humidity", "precipitation"))
        yield f"        {name} = {{ {numbers}, rgb = {{ {', '.join(rgb.split())} }} }},"


def navigation(sea, edges):
    continents = re.sub("#[^\n]*", "", read("continent.txt"))
    lakes = set(map(int, section(continents, "lake").split()))
    water = {site for site in sea - lakes if not sea.isdisjoint(edges[site])}
    harbours = {}
    for fields in records("port_links.csv"):
        port, outlet = map(int, fields[:2])
        if outlet in water:
            if port in harbours or port in sea or not 0 < port < len(edges):
                raise ValueError(f"invalid or duplicate port {port}")
            harbours[port] = outlet
    return water, harbours


def movement_palette():
    source = re.sub(r"#[^\n]*", "", read("terrain.txt"))
    categories = {}
    for name, body in re.findall(r"(\w+)\s*=\s*\{([^{}]*?)(?=color\s*=\s*\{)", source):
        length = re.search(r"\bmovement_cost\s*=\s*([.\d]+)", body)
        if length:
            categories[name] = round(float(length[1]) * 1000)
    costs = [0] * 256
    for category, indices in re.findall(r"\btype\s*=\s*(\w+)[^{}]*?\bcolor\s*=\s*\{([^{}]*)\}", source):
        if category in categories:
            for entry in indices.split():
                if entry.isdigit() and int(entry) < 256:
                    costs[int(entry)] = categories[category]
    if not any(costs):
        raise ValueError("no terrain movement costs found")
    return costs


def edge_length(start, end, raster, costs, width, height):
    east, north = start
    target, stop = end
    offset = target - east
    if abs(offset) > width // 2:
        offset -= width if offset > 0 else -width
    rise = stop - north
    total = 0
    for index in range(max(abs(offset), abs(rise))):
        valid = 0 <= east < width and 0 <= north < height
        total += costs[raster[east, height - 1 - north] if valid else 0]
        if index < abs(offset):
            east = (east + (1 if offset > 0 else -1)) % width
        if index < abs(rise):
            north += 1 if rise > 0 else -1
    return total


def sea_length(first, second, width):
    across = abs(first[0] - second[0])
    return math.isqrt(16 * (min(across, width - across) ** 2 + (first[1] - second[1]) ** 2))


def generate():
    config = re.sub("#[^\n]*", "", read("default.map"))
    high = section(config, "high_pressure_zones").split()
    low = re.findall(r"(\d+)\s*=\s*(\d+)", section(config, "low_pressure_zones"))
    sea = set(map(int, section(config, "sea_starts").split()))
    width, height, boxes, edges = geography()
    centres, units, ports = positions(boxes, sea)
    rows = re.findall(r'row\s*=\s*\{\s*\d+\s+(\d+)\s+(\d+)\s+\S+\s+\S+\s+\S+\s+(\d+)\s+(\d+)\s+"(\w+)"',
                      WORLD.read_text(encoding="utf-8-sig"))
    if len(rows) + 1 != len(boxes):
        raise ValueError("province count disagrees with world.dentitytable")
    yield "return {"
    yield f"    width = {width}, height = {height},"
    regions = re.sub(r"#[^\n]*", "", read("region.txt"))
    for name, region in (("baltic", "baltic_sea_region"), ("black_sea", "black_sea_region"),
                         ("mediterranean", "mediterranean_region")):
        identifiers = list(map(int, section(regions, region).split()))
        if not identifiers or not set(identifiers).issubset(sea):
            raise ValueError("invalid naval region: " + region)
        yield "    " + name + " = { " + ", ".join(map(str, identifiers)) + " },"
    yield "    high = { " + ", ".join(high) + " },"
    yield "    low = { " + ", ".join(f"{{ {home}, {mask} }}" for home, mask in low) + " },"
    yield "    terrain = {"
    yield from terrain()
    yield "    },"
    water, harbours = navigation(sea, edges)
    navigable = water.union(harbours)
    for name, entries in (("waters", sorted(water)), ("ports", sorted(harbours))):
        yield f"    {name} = {{"
        for offset in range(0, len(entries), 16):
            batch = entries[offset:offset + 16]
            yield "        " + ", ".join(map(str, batch)) + ","
        yield "    },"
    with Image.open(SOURCE / "climate.bmp") as climate, Image.open(SOURCE / "terrain.bmp") as ground:
        if ground.size != (width, height) or ground.mode not in ("P", "L"):
            raise ValueError("expected an indexed terrain map matching provinces.bmp")
        costs, raster = movement_palette(), ground.load()
        yield "    outlets = {"
        for fields in records("port_links.csv"):
            port, outlet = map(int, fields[:2])
            if outlet not in edges[port]:
                for start, end in ((port, outlet), (outlet, port)):
                    points = endpoints(start, end, sea, units, ports)
                    length = edge_length(*points, raster, costs, width, height)
                    yield f'        ["{start}/{end}"] = {length},'
        yield "    },"
        yield "    sites = {"
        if climate.size != (width, height) or climate.mode not in ("P", "L"):
            raise ValueError("expected an indexed climate map matching provinces.bmp")
        for here, row in enumerate(rows, 1):
            left, bottom, right, top = boxes[here]
            span = right + top - left - bottom + 2
            if (int(row[0]) != here or int(row[1]) != (here in sea) or right < 0
                    or span != int(row[2]) + int(row[3])):
                raise ValueError(f"province {here} disagrees with world.dentitytable")
            longitude, latitude = units[here]
            valid = 0 <= longitude < width and 0 <= latitude < height
            palette = climate.getpixel((longitude, height - 1 - latitude)) if valid else 0
            fields = list(map(str, (*centres[here], longitude, latitude, palette, span)))
            for there in edges[here]:
                points = endpoints(here, there, sea, units, ports)
                length = edge_length(*points, raster, costs, width, height)
                segment = f"{there}:{bearing(*points)}/{length}"
                if here in navigable and there in navigable:
                    segment += f"/{sea_length(centres[here], centres[there], width)}"
                fields.append(segment)
            yield '        "' + " ".join(fields) + '",'
    yield "    }"
    yield "}"


def main():
    parser = argparse.ArgumentParser(description="Reconstruct the native weather atlas on stdout (requires Pillow).")
    parser.add_argument("--check", action="store_true", help="Report source SHA-256 hashes and compare the mounted atlas.")
    options = parser.parse_args()
    output = ("\n".join(generate()) + "\n").encode("ascii")
    if not options.check:
        sys.stdout.buffer.write(output)
        return 0
    for path in [SOURCE / name for name in FILES] + [WORLD, TARGET]:
        print(hashlib.sha256(path.read_bytes()).hexdigest(), path.relative_to(GAME))
    expected = TARGET.read_bytes()
    if output != expected:
        first = next((index for index, pair in enumerate(zip(output, expected)) if pair[0] != pair[1]),
                     min(len(output), len(expected)))
        print(f"Mismatch at byte {first}; generated SHA-256 {hashlib.sha256(output).hexdigest()}", file=sys.stderr)
        return 1
    print(f"OK: {len(output)} bytes, {output.count(b':')} directed edges")
    return 0


if __name__ == "__main__":
    sys.exit(main())
