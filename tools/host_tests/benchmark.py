"""Compare cached weather redraw time with a similarly instrumented host preview."""
import argparse
import os
from pathlib import Path
import re
import statistics
import subprocess
import sys
import tempfile

root = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root/"scripts"))
from update_readme_images import fixtures

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--baseline", type=Path, help="optional host_preview with C3_BENCH support")
args = parser.parse_args()
env = {k: v for k, v in os.environ.items() if not k.startswith("C3_")}
env.update(C3_HIDE_CLOCK="1", C3_BENCH="1", C3_WEATHER="1", TZ="UTC", RD03_FAST_DISPLAY="1")
preview = root/"tools/host_preview"
subprocess.run([preview/"build.sh"], env=env, check=True)
binaries = [preview/"host_preview"]
if args.baseline:
    binaries.insert(0, args.baseline.resolve())
with tempfile.TemporaryDirectory() as folder:
    tmp = Path(folder)
    fixtures(tmp)
    for index, km in enumerate((5,10,15,25,50,100,200)):
        medians = []
        for binary in binaries:
            times = []
            for _ in range(3):
                out = subprocess.check_output([binary, root/"data", tmp, "51.47", "-0.45",
                    str(index), "0", *sorted(tmp.glob("*.json"))], env=env)
                times.append(float(re.search(rb"draw_us ([.0-9]+)", out)[1]))
            medians.append(statistics.median(times))
        print(f"{km:3d} km, microseconds per draw", *medians)
