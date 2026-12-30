#!/usr/bin/env python3
"""Write synthetic RainViewer-style weather tiles for the PC preview (C3_WEATHER_TILES).

The tiles use the Universal Blue palette with the snow mask, centred on Heathrow
(51.47, -0.45) for zooms 0-7, so every radar range has data. They contain:
light showers within 20 km, four isolated cells about one zoom-7 texel across,
a heavy band with a hail core crossing the 0 deg longitude tile edge 31 km east,
a wide rain band 90-180 km south-west and a snow area 60-160 km north-west.
"""

import argparse
import math
from pathlib import Path

LAT0, LON0 = 51.47, -0.45
KM_PER_LON = 111.0 * math.cos(math.radians(LAT0))
RAIN = [(10, (170, 230, 250)), (15, (120, 210, 250)), (20, (94, 201, 250)), (25, (60, 160, 250)),
        (30, (45, 117, 249)), (35, (30, 80, 220)), (40, (255, 238, 0)), (45, (255, 170, 0)),
        (50, (255, 68, 0)), (55, (255, 120, 255)), (60, (255, 255, 255))]
SNOW = [(10, (200, 240, 255)), (15, (170, 220, 255)), (20, (130, 195, 255)),
        (25, (100, 170, 255)), (30, (70, 140, 255)), (35, (40, 110, 255))]


def blob(x, y, cx, cy, r, peak):
    return peak * math.exp(-((x - cx) ** 2 + (y - cy) ** 2) / (2 * r * r))


def field(lat, lon):
    """Reflectivity in dBZ and whether it is snow, at a point."""
    x = (lon - LON0) * KM_PER_LON
    y = (lat - LAT0) * 111.0
    if abs(x) > 400 or abs(y) > 400:
        return 0, False
    z = 0
    for cx, cy, r, peak in [(-6, 4, 2.5, 22), (3, -7, 3, 18), (9, 8, 2, 25), (-12, -10, 3.5, 20),
                            (14, -2, 1.8, 24)]:
        z = max(z, blob(x, y, cx, cy, r, peak))
    for cx, cy in [(-3, -3), (5, 2), (-9, 12), (11, -12)]:
        z = max(z, blob(x, y, cx, cy, 0.45, 30))
    d = (x - 31) - 0.25 * y
    band = 52 * math.exp(-d * d / (2 * 4.0 ** 2)) * math.exp(-y * y / (2 * 35.0 ** 2))
    z = max(z, band, blob(x, y, 31, 6, 1.5, 62))
    d = (x + y + 170) / 1.414
    along = (x - y) / 1.414
    z = max(z, 40 * math.exp(-d * d / (2 * 15 ** 2)) * math.exp(-along * along / (2 * 120 ** 2)))
    snow = blob(x, y, -80, 90, 35, 33)
    return max(z, snow), snow > z


def colour(dbz, snow):
    rgb = None
    for lowest, step in SNOW if snow else RAIN:
        if dbz >= lowest:
            rgb = step
    return rgb


def write_tile(out, zoom, tx, ty):
    world = 256 << zoom
    buf = bytearray(256 * 256 * 4)
    for py in range(256):
        merc = math.pi * (1 - 2 * (ty * 256 + py + 0.5) / world)
        lat = math.degrees(math.atan(math.sinh(merc)))
        for px in range(256):
            lon = (tx * 256 + px + 0.5) / world * 360 - 180
            rgb = colour(*field(lat, lon))
            if rgb:
                i = (py * 256 + px) * 4
                buf[i:i + 4] = bytes((*rgb, 255))
    (out / f"{zoom}_{tx}_{ty}.rgba").write_bytes(buf)


def main():
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("out", type=Path, nargs="?",
                        default=Path(__file__).resolve().parent / "weather_tiles",
                        help="output folder (default: tools/host_preview/weather_tiles)")
    args = parser.parse_args()
    args.out.mkdir(parents=True, exist_ok=True)
    for zoom in range(8):
        n = 1 << zoom
        tile_x = lambda lon: int((lon + 180) / 360 * n)
        tile_y = lambda lat: int((1 - math.asinh(math.tan(math.radians(lat))) / math.pi) / 2 * n)
        for tx in range(tile_x(LON0 - 6), tile_x(LON0 + 6) + 1):
            for ty in range(tile_y(LAT0 + 4), tile_y(LAT0 - 4) + 1):
                write_tile(args.out, zoom, tx % n, ty)
    print(f"{len(list(args.out.glob('*.rgba')))} tiles in {args.out}")


if __name__ == "__main__":
    main()
