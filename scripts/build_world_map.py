#!/usr/bin/env python3
"""Generate the built-in world map drawn at the 50 to 200 km ranges.

    python3 scripts/build_world_map.py path/to/natural-earth-vector/geojson

Reads the Natural Earth 1:10m files (public domain, naturalearthdata.com):
ne_10m_coastline, ne_10m_lakes, ne_10m_admin_0_boundary_lines_land,
ne_10m_rivers_lake_centerlines and ne_10m_populated_places_simple for cities.
Minor lakes and all rivers are flagged as detail, drawn only at the 50 and 100 km
ranges. Lines are simplified, split into short runs with a bounding box each
(so the radar can skip what is off screen), and stored in units of 180/32768
degree (~600 m): each run's first point as int16, the rest as int8 steps.

Output: src/data/world_map_data.cpp
"""

import json
import sys
import unicodedata
from pathlib import Path

OUT = Path(__file__).resolve().parent.parent / "src" / "data" / "world_map_data.cpp"

# Layer numbers match ui::map::Layer.
COAST, LAKE, RIVER, BORDER = 0, 1, 2, 3
# Douglas-Peucker tolerance in degrees. A grid step is 0.0055 degree, so finer
# values gain little; 0.008 is about one pixel at the 100 km range.
COAST_TOL, LAKE_TOL, RIVER_TOL, BORDER_TOL = 0.008, 0.008, 0.01, 0.008
MAX_LAKE_RANK = 8       # Natural Earth scalerank: 0 most important
MAX_RIVER_RANK = 6
MAX_BASE_LAKE_RANK = 6  # lakes above this, and every river, are detail only
MIN_EXTENT = 2          # grid steps; smaller islands and lakes are dropped
MAX_STEP = 127          # int8 step limit; longer segments get extra points
MAX_RUN = 96            # points per stored run
MIN_CITY_POP = 150_000


def q(deg: float) -> int:
    return max(-32767, min(32767, round(deg * 32768 / 180)))


def simplify(points, tol):
    """Douglas-Peucker on (lon, lat) in degrees, longitude scaled by latitude."""
    if len(points) < 3:
        return points
    import math
    keep = [False] * len(points)
    keep[0] = keep[-1] = True
    stack = [(0, len(points) - 1)]
    while stack:
        a, b = stack.pop()
        (x0, y0), (x1, y1) = points[a], points[b]
        k = math.cos(math.radians((y0 + y1) / 2))
        dx, dy = (x1 - x0) * k, y1 - y0
        length = math.hypot(dx, dy)
        best, best_d = -1, tol
        for i in range(a + 1, b):
            px, py = (points[i][0] - x0) * k, points[i][1] - y0
            d = abs(dx * py - dy * px) / length if length else math.hypot(px, py)
            if d > best_d:
                best, best_d = i, d
        if best >= 0:
            keep[best] = True
            stack += [(a, best), (best, b)]
    return [p for p, k in zip(points, keep) if k]


def lines_of(geometry):
    kind, coords = geometry["type"], geometry["coordinates"]
    if kind == "LineString":
        return [coords]
    if kind == "MultiLineString":
        return coords
    if kind == "Polygon":
        return coords
    if kind == "MultiPolygon":
        return [ring for poly in coords for ring in poly]
    return []


def split_long(pts):
    """Add points along segments too long for an int8 step."""
    out = [pts[0]]
    for x, y in pts[1:]:
        x0, y0 = out[-1]
        n = (max(abs(x - x0), abs(y - y0)) + MAX_STEP - 1) // MAX_STEP
        for i in range(1, n):
            out.append((x0 + round((x - x0) * i / n), y0 + round((y - y0) * i / n)))
        out.append((x, y))
    return out


def keep_line(layer, detail, qp, out):
    if len(qp) < 2:
        return
    if (max(p[0] for p in qp) - min(p[0] for p in qp) < MIN_EXTENT and
            max(p[1] for p in qp) - min(p[1] for p in qp) < MIN_EXTENT):
        return
    out.append((layer, detail, split_long(qp)))


def load_lines(path: Path, layer: int, tol: float, max_rank=None, detail_from=None):
    """(layer, detail, points) per line; detail_from=0 flags every line."""
    out = []
    for feature in json.loads(path.read_text())["features"]:
        geometry = feature.get("geometry")
        if not geometry:
            continue
        props = feature.get("properties") or {}
        if str(props.get("featurecla", "")).startswith("Lake Centerline"):
            continue  # river paths through lakes
        rank = props.get("scalerank")
        rank = 0 if rank is None else rank
        if max_rank is not None and rank > max_rank:
            continue
        detail = int(detail_from is not None and rank >= detail_from)
        for line in lines_of(geometry):
            pts = simplify([(p[0], p[1]) for p in line], tol)
            qp = []
            for lon, lat in pts:
                p = (q(lon), q(lat))
                if qp and abs(p[0] - qp[-1][0]) > 32768:
                    # Crossing the 180th meridian: end the line here, or its
                    # bounding box would span the whole world.
                    keep_line(layer, detail, qp, out)
                    qp = []
                if not qp or qp[-1] != p:
                    qp.append(p)
            keep_line(layer, detail, qp, out)
    return out


def runs(pts):
    i = 0
    while i < len(pts) - 1:
        yield pts[i:i + MAX_RUN]
        i += MAX_RUN - 1  # runs share their end point


def join_lines(lines):
    """Chain lines of one layer and detail that meet end to end, which turns
    Natural Earth's many short border pieces into a few long lines."""
    out = []
    groups = {}
    for layer, detail, pts in lines:
        groups.setdefault((layer, detail), []).append(list(pts))
    for (layer, detail), group in groups.items():
        ends = {}
        for i, pts in enumerate(group):
            ends.setdefault(pts[0], []).append(i)
            ends.setdefault(pts[-1], []).append(i)
        used = [False] * len(group)

        def take(point, skip):
            for j in ends.get(point, []):
                if not used[j] and j != skip:
                    return j
            return None

        for i, pts in enumerate(group):
            if used[i]:
                continue
            used[i] = True
            chain = pts
            for forward in (True, False):
                while True:
                    end = chain[-1] if forward else chain[0]
                    j = take(end, i)
                    if j is None:
                        break
                    used[j] = True
                    other = group[j] if group[j][0] == end else group[j][::-1]
                    if not forward:
                        other = other[::-1]
                    chain = chain + other[1:] if forward else other[:-1] + chain
            out.append((layer, detail, chain))
    return out


def ascii_name(text: str) -> str:
    text = unicodedata.normalize("NFKD", text).encode("ascii", "ignore").decode()
    return text.replace("\\", "").replace('"', "")[:19]


def main() -> None:
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    src = Path(sys.argv[1])
    lines = []
    lines += load_lines(src / "ne_10m_coastline.geojson", COAST, COAST_TOL)
    lines += load_lines(src / "ne_10m_lakes.geojson", LAKE, LAKE_TOL, MAX_LAKE_RANK,
                        MAX_BASE_LAKE_RANK + 1)
    lines += load_lines(src / "ne_10m_rivers_lake_centerlines.geojson", RIVER, RIVER_TOL,
                        MAX_RIVER_RANK, 0)
    lines += load_lines(src / "ne_10m_admin_0_boundary_lines_land.geojson", BORDER, BORDER_TOL)

    lines = join_lines(lines)

    steps, records = [], []
    for layer, detail, pts in lines:
        for chunk in runs(pts):
            lons = [p[0] for p in chunk]
            lats = [p[1] for p in chunk]
            records.append((layer, detail, len(chunk), len(steps) // 2, chunk[0][0], chunk[0][1],
                            min(lons), min(lats), max(lons), max(lats)))
            for (x0, y0), (x1, y1) in zip(chunk, chunk[1:]):
                assert abs(x1 - x0) <= MAX_STEP and abs(y1 - y0) <= MAX_STEP
                steps += [x1 - x0, y1 - y0]

    cities = []
    for feature in json.loads((src / "ne_10m_populated_places_simple.geojson").read_text())["features"]:
        p = feature["properties"]
        pop = p.get("pop_max") or 0
        capital = p.get("adm0cap") == 1
        if pop < MIN_CITY_POP and not capital:
            continue
        name = ascii_name(p.get("nameascii") or p.get("name") or "")
        if not name:
            continue
        lon, lat = feature["geometry"]["coordinates"][:2]
        rank = 3 if pop >= 1_000_000 or capital else 2
        cities.append((pop, q(lon), q(lat), rank, name))
    cities.sort(key=lambda c: -c[0])  # most important first

    with OUT.open("w") as f:
        f.write("// Generated by scripts/build_world_map.py from Natural Earth 1:10m\n")
        f.write("// (public domain, naturalearthdata.com). Do not edit.\n")
        f.write('#include "data/world_map.h"\n\n')
        f.write("namespace data::world_map {\n\n")
        f.write("const int8_t kSteps[] = {\n")
        for i in range(0, len(steps), 24):
            f.write("    " + ",".join(map(str, steps[i:i + 24])) + ",\n")
        f.write("};\n\n")
        f.write("const Line kLines[] = {\n")
        for r in records:
            f.write("    {%d,%d,%d,%d,%d,%d,%d,%d,%d,%d},\n" % r)
        f.write("};\n")
        f.write(f"const size_t kLineCount = {len(records)};\n\n")
        f.write("const City kCities[] = {\n")
        for _, lon, lat, rank, name in cities:
            f.write(f'    {{{lon},{lat},{rank},"{name}"}},\n')
        f.write("};\n")
        f.write(f"const size_t kCityCount = {len(cities)};\n\n")
        f.write("}  // namespace data::world_map\n")
    size = len(steps) + len(records) * 20 + sum(len(c[4]) + 9 for c in cities)
    print(f"{len(records)} runs, {len(steps) // 2} steps, {len(cities)} cities, "
          f"about {size // 1024} KB -> {OUT}")


if __name__ == "__main__":
    main()
