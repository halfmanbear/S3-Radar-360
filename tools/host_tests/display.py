"""Compare real LovyanGFX host output across the full and retained paths."""
import json
import os
from pathlib import Path
import struct
import subprocess
import tempfile
import zlib

root = Path(__file__).resolve().parents[2]
preview = root / "tools/host_preview"
env = {k: v for k, v in os.environ.items() if not k.startswith("C3_")}
env.update(C3_HIDE_CLOCK="1", C3_REPLAY="1", TZ="UTC")

with tempfile.TemporaryDirectory() as tmp:
    base = Path(tmp)
    line = struct.pack("<BBH8h", 2, 0, 2, -4000, -3000, 4000, 3000,
                       -4000, -3000, 4000, 3000)
    body = line + struct.pack("<BBhhB4s", 7, 2, 500, 500, 4, b"Test")
    chart = base / "chart"
    chart.write_bytes(struct.pack("<4sB3xIIiiII", b"C3MP", 1, 32 + len(body),
                                  zlib.crc32(body), 406400000, -737800000,
                                  len(line), 0) + body)
    cases = [(0, dict(C3_CHECK_STATIC="1")), (1, dict(C3_BRIGHTNESS="9")),
             (7, dict(C3_SWEEP="1", C3_MAP=str(chart))),
             (50, dict(C3_WEATHER="1", C3_SWEEP="1", C3_MAP=str(chart))),
             (12, dict(C3_MAP=str(chart), C3_THEME="2", C3_BRIGHTNESS="147"))]
    for i in range(5):
        cases.append((60+i, dict(C3_WEATHER="1", C3_THEME=str(i), C3_UPDATE="1")))
    for mode in ("original", "fast", "fallback"):
        if mode != "fallback":
            subprocess.run([preview / "build.sh"], check=True,
                           env=dict(env, RD03_FAST_DISPLAY=str(int(mode == "fast"))))
        else:
            env["C3_FAIL_DMA"] = "1"
        for count, options in cases:
            if count == 0:
                options.update(C3_TEST_COUNTDOWN="1", C3_NEXT_VERSION="1.2.3",
                               C3_NOTES="RD03NOTES|1.2.3|One|Two|Three|Four|END")
            out = base / mode / str(count)
            out.mkdir(parents=True)
            files = []
            for step in range(3):
                planes = [dict(hex=f"{i+1:06x}", flight=f"TEST{i}", t="A320",
                               lat=40.646+i%7*.02+step*.003, lon=-73.78+i//7*.02,
                               alt_baro=12000, gs=150, track=90, seen_pos=0)
                          for i in range(count)]
                files.append(out / f"{step}.json")
                files[-1].write_text(json.dumps(dict(ac=planes)))
            subprocess.run([preview / "host_preview", root / "data", out, "40.64",
                            "-73.78", str(4+(count-60)%3 if count>=60 else 1), "0", *files], env=dict(env, **options),
                           check=True)
            if count == 0:
                assert (out / "tick.bmp").read_bytes() == (out / "fresh.bmp").read_bytes()
            for name in ("radar", "radar_stream", "replay-0", "replay-1",
                         "replay-2", *(["weather"] if "C3_WEATHER" in options else [])):
                bmp = out / (name + ".bmp")
                reference = base / "original" / str(count) / bmp.name
                if bmp.read_bytes() != reference.read_bytes():
                    raise RuntimeError(f"{mode}, {count} aircraft: {name} differs")
print("Retained and fallback images match full strips.")
