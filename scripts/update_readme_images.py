#!/usr/bin/env python3
"""Render offline examples. Check input and PNG hashes without OS font dependencies."""
import argparse
import hashlib
import io
import json
import os
from pathlib import Path
import subprocess
import tempfile

from release_metadata import metadata

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / "docs/images"
HOST = ROOT / "tools/host_preview"
HEATHROW = HOST/"fixtures/heathrow.c3mp"
GROUPS = dict(radar=["display-hero", "display-10km"], setup=["status-screens"],
              maps=["display-map", "wide"], themes=["themes"], weather=["display-weather"],
              ota=["update"], install=["install"], web=["web-desktop", "web-phone"])
VERSION, LINES, RECORD = metadata()
MAJOR, MINOR, PATCH = map(int, VERSION.split("."))
NEXT = f"{MAJOR}.{MINOR}.{PATCH+1}"
LAT, LON = 51.47, -0.45


def digest(data):
    return hashlib.sha256(data).hexdigest()


def inputs():
    files = ["release.json", "scripts/release_metadata.py", "scripts/update_readme_images.py",
             "platformio.ini", "tools/host_preview/build.sh",
             "tools/host_preview/make_weather_tiles.py"]
    files.extend("src/services/"+name for name in ("web_page.h", "radar_location.cpp",
                 "adsb_store.cpp", "route.cpp", "forecast.cpp"))
    for folder in ("src/ui", "src/data", "include", "tools/host_preview", "data"):
        files.extend(str(p.relative_to(ROOT)) for p in (ROOT/folder).rglob("*")
                     if p.suffix in (".cpp", ".h", ".hpp", ".vlw"))
    return digest("".join(f + digest((ROOT/f).read_bytes()) for f in sorted(files)).encode())


def fixtures(tmp):
    aircraft = [("BAW432", "A320", 2, 3, 2400), ("KLM21", "B738", -4, -2, 4100),
                ("VIR8", "B789", 4, -3, 7200), ("UKP01", "EC35", -3, 4, 1500),
                ("EZY314", "A319", 8, 4, 9500), ("DLH72", "A321", -7, -7, 12000)]
    for step in range(3):
        planes = [dict(hex=f"40{i:04x}", flight=name, t=kind, lat=LAT+y/111,
                       lon=LON+(x+(step-2)*.25)/69, alt_baro=h, track=90+i*43,
                       gs=155, seen_pos=0) for i, (name, kind, x, y, h) in enumerate(aircraft)]
        (tmp/f"{step}.json").write_text(json.dumps(dict(ac=planes)))


def web(frame):
    from playwright.sync_api import sync_playwright
    from PIL import Image
    html = (ROOT/"src/services/web_page.h").read_text().split('R"HTML(')[1].split(')HTML"')[0]
    state = dict(name="plane-radar-a1b2", host="plane-radar-a1b2.local", port=80, aircraft=4,
                 data_age_s=2, beyond=2, web_update=True, update_version=NEXT, version=VERSION,
                 lat=LAT, lon=LON, places=[], map_layers=127, ac_show=31, weatherCapable=True,
                 weather=True, sweep=True, clock=True, runways=True, adaptive=True, alerts=[],
                 brightness=255, rotation=0, timezone=0, min_alt=0, max_alt=60000, max_ac=64,
                 police_symbols=True, medical_symbols=True,
                 police_ids="", medical_ids="", backup_ssid="", alt_unit=0, speed_unit=0,
                 ranges=[f"{x} km" for x in (5,10,15,25,50,100,200)], range=0,
                 map=dict(ready=True,count=1,maps=239772,used=1888256,free=4206592,
                          capacity=6160384,room=4206592,raw_limit=2097152), theme=0,
                 install=dict(layout_ok=True,problem="",trial=False,trial_left_s=0,
                              stock=True,stock_version="0.4.63"),
                 themes=[dict(id=i,name=n,colors=["#071226"]*14,alt=True) for i,n in
                         enumerate(["Night navy","Classic green","Amber","Night red","Daylight"])]
                         + [dict(id=255,name="Custom",colors=["#071226"]*14,alt=True)],
                 alt_key=[[0,"orange"],[15000,"turquoise"],[42000,"violet"]],
                 health=dict(source="adsb.fi",fps=20,refresh_hz=30,updated_pct=18,idle_pct=[38,50]))
    with sync_playwright() as pw:
        browser = pw.chromium.launch()
        for width, height in [(1140,920),(390,844)]:
            page = browser.new_page(viewport=dict(width=width,height=height))
            def serve(route):
                url = route.request.url
                if url == "http://radar/":
                    route.fulfill(body=html,content_type="text/html; charset=utf-8")
                elif url.endswith("/api/state"):
                    route.fulfill(json=state)
                elif "/screen.bmp?" in url:
                    route.fulfill(body=frame,content_type="image/bmp")
                else:
                    route.abort()
            page.route("**/*", serve)
            page.goto("http://radar/")
            page.wait_for_function("frame && !document.getElementById('fwalert').hidden && document.querySelector('#ranges button')")
            yield Image.open(io.BytesIO(page.screenshot(animations="disabled"))).convert("RGB")
            page.close()
        browser.close()


def generate(tmp, groups):
    from PIL import Image
    env = {k:v for k,v in os.environ.items() if not k.startswith("C3_")}
    # Real-shaped rain from synthetic RainViewer tiles around Heathrow, drawn
    # through the firmware's own resampling. Generated here: they are not in git.
    tiles = tmp/"weather_tiles"
    subprocess.run(["python3", HOST/"make_weather_tiles.py", tiles], check=True,
                   stdout=subprocess.DEVNULL)
    env.update(TZ="UTC", C3_FIXED_TIME="1784550600", RD03_FAST_DISPLAY="1",
               C3_WEATHER_TILES=str(tiles))
    subprocess.run([HOST/"build.sh"], cwd=ROOT, env=env, check=True)
    fixtures(tmp)
    cache = {}
    wide = tmp/"channel.fixture"
    wide.write_text(json.dumps(dict(ac=[
        dict(hex="400101",flight="BAW92",t="A320",lat=51.34,lon=1.02,alt_baro=12000,track=75,gs=310,seen_pos=0),
        dict(hex="400202",flight="AFR63",t="B738",lat=50.79,lon=1.64,alt_baro=21000,track=280,gs=370,seen_pos=0)])))

    empty = tmp/"empty.fixture"
    empty.write_text('{"ac":[]}')
    light = tmp/"light.fixture"
    light.write_text(json.dumps(dict(ac=json.loads((tmp/"2.json").read_text())["ac"][:3])))

    def render(index=0, theme=0, traffic=None, **options):
        key = index, theme, traffic, tuple(sorted(options.items()))
        if key not in cache:
            folder = tmp/str(len(cache))
            folder.mkdir()
            feed = [traffic] if traffic else (sorted(tmp.glob("*.json")) if index < 4 else [wide])
            result = subprocess.run([HOST/"host_preview", ROOT/"data", folder,
                str(LAT if index < 4 else 51.06), str(LON if index < 4 else 1.31),
                str(index), "0", *feed], check=True, capture_output=True,
                env=dict(env, C3_THEME=str(theme), **options))
            if b"REJECTED" in result.stdout:
                raise ValueError(result.stdout)
            cache[key] = folder
        return cache[key]

    def panel(index=0, theme=0, name="radar", **options):
        return Image.open(render(index,theme,**options)/(name+".bmp")).convert("RGB")

    def grid(images, cols):
        result = Image.new("RGB",(360*cols,360*((len(images)+cols-1)//cols)))
        for i,img in enumerate(images):
            result.paste(img,(i%cols*360,i//cols*360))
        return result

    local = dict(C3_MAP=str(HEATHROW), C3_MAP_LAYERS="127", C3_RUNWAYS="1")
    hero = dict(C3_WEATHER="1",C3_SWEEP="1")
    if "weather" in groups or "radar" in groups:
        forecast = tmp/"forecast.fixture"
        forecast.write_text(json.dumps(dict(
            current=dict(temperature_2m=18.5, apparent_temperature=17.4, precipitation=.4,
                         relative_humidity_2m=83, cloud_cover=75, wind_speed_10m=14,
                         wind_direction_10m=235, wind_gusts_10m=26, pressure_msl=1014,
                         visibility=14000, weather_code=61, is_day=1),
            daily=dict(time=["2026-07-20","2026-07-21","2026-07-22"],weather_code=[61,2,0],
                       temperature_2m_max=[20,22,24],temperature_2m_min=[11,13,12],
                       precipitation_probability_max=[80,30,5]))))
    if "radar" in groups:
        from PIL import ImageDraw
        flight = tmp/"flight.fixture"
        flight.write_text(json.dumps(dict(ac=[dict(
            hex="400001", flight="BAW117", r="G-STBA", t="B77W", lat=51.52,
            lon=-0.54, alt_baro=6400, baro_rate=1450, gs=240, track=290,
            squawk="5241", seen_pos=0)])))
        pages = [
            panel(0, theme=1, **hero),
            panel(1, theme=2, traffic=flight, C3_CARD="1", C3_MAP=str(HEATHROW), C3_MAP_LAYERS="11",
                  C3_ROUTE="GB LHR London|US JFK New York"),
            panel(0, name="weather", C3_WEATHER="1", C3_FORECAST=str(forecast)),
        ]
        # Match the round panel cutout on both light and dark GitHub pages.
        mask = Image.new("L", (1440, 1440))
        ImageDraw.Draw(mask).ellipse((0, 0, 1439, 1439), fill=255)
        mask = mask.resize((360, 360), Image.Resampling.LANCZOS)
        strip = Image.new("RGBA", (1128, 360))
        for i, page in enumerate(pages):
            page.putalpha(mask)
            strip.paste(page, (i*384, 0))
        yield "display-hero", strip
        yield "display-10km", panel(1, traffic=light, **local)
    if "setup" in groups:
        yield "status-screens", grid([panel(name="status_"+s) for s in
                                      ("portal","connecting","connected","failed")],4)
    if "maps" in groups:
        yield "display-map", grid([panel(i, traffic=empty, **local) for i in (3,2,1)],3)
        yield "wide", grid([panel(i,t) for t in range(5) for i in (4,5,6)],3)
    if "themes" in groups:
        yield "themes", grid([panel(1,t) for t in range(5)],5)
    if "weather" in groups:
        yield "display-weather", grid([panel(2,name=n,C3_WEATHER="1",C3_FORECAST=str(forecast))
                                      for n in ("radar","weather")],2)
    if "ota" in groups:
        opts = dict(C3_CURRENT=VERSION,C3_NEXT_VERSION=NEXT,C3_UPDATE="1",
                    C3_NOTES=RECORD.replace(VERSION,NEXT,1))
        yield "update", grid([panel(1,name=n,**opts) for n in ("radar","confirm")],2)
    if "install" in groups:
        yield "install", grid([panel(1, C3_NOTICE="TRIAL 29m"),
                               *(panel(name="status_"+s) for s in ("revert_hold","stock_confirm"))],3)
    if "web" in groups:
        yield from zip(GROUPS["web"], web((render(**hero)/"radar.bmp").read_bytes()),strict=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--check",action="store_true")
    mode.add_argument("--force",action="store_true")
    parser.add_argument("--only",choices=GROUPS)
    args = parser.parse_args()
    manifest = OUT/"manifest.json"
    saved = json.loads(manifest.read_text()) if manifest.exists() else {}
    common = inputs()
    chart = digest(common.encode() + HEATHROW.read_bytes())

    def signature(name):
        return chart if name in ("display-hero", "display-map", "display-10km") else common

    def current(name):
        path = OUT/(name+".png")
        return path.exists() and saved.get(name) == [signature(name),digest(path.read_bytes())]

    groups = [g for g,names in GROUPS.items() if (not args.only or args.only==g)
              and (args.force or not all(map(current,names)))]
    if not groups:
        print("README images current")
        return
    if args.check:
        raise SystemExit("Outdated README images: "+", ".join(groups))
    with tempfile.TemporaryDirectory() as folder:
        for name,img in generate(Path(folder),groups):
            buf = io.BytesIO()
            img.save(buf,format="PNG",optimize=True)
            data = buf.getvalue()
            path = OUT/(name+".png")
            if not path.exists() or path.read_bytes()!=data:
                path.write_bytes(data)
            saved[name] = [signature(name),digest(data)]
    manifest.write_text(json.dumps(saved,indent=2,sort_keys=True)+"\n")


if __name__ == "__main__":
    main()
