#!/usr/bin/env python3
"""Install S3-Radar-360 on a radar that runs GeekMagic's own firmware.

Sends s3-radar-360-rd03-install.bin to GeekMagic's web updater (POST /api/ota),
which is what its "Start update" button does. The radar then starts
S3-Radar-360 as a trial: see README.md, "Install the firmware".
"""

import argparse
import http.client
import json
import sys
import time
import urllib.request
from pathlib import Path

sys.path.insert(0, str(Path(__file__).parent))
from app_image import ImageError, STOCK_PROJECT, VERSION_PREFIX, info  # noqa: E402


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("host", help="radar address, for example 192.168.1.50")
    parser.add_argument("image", type=Path, help="s3-radar-360-rd03-install.bin")
    args = parser.parse_args()
    data = args.image.read_bytes()
    try:
        meta = info(data)
    except ImageError as error:
        sys.exit(f"{args.image}: {error}")
    if (meta["project"] != STOCK_PROJECT or not meta["version"].startswith(VERSION_PREFIX)
            or not meta["checksum_ok"] or not meta["sha256_ok"]):
        sys.exit(f"{args.image}: not an S3-Radar-360 install image")
    print(f"Sending {meta['version']} ({len(data):,} bytes) to {args.host}...", flush=True)
    # A plain request: GeekMagic's server fails uploads sent with "Expect: 100-continue".
    connection = http.client.HTTPConnection(args.host, timeout=90)
    connection.request("POST", "/api/ota", body=data,
                       headers={"Content-Type": "application/octet-stream"})
    try:
        response = connection.getresponse()
        text = response.read().decode("utf-8", "replace").strip()
        if response.status != 200:
            sys.exit(f"GeekMagic refused the image: HTTP {response.status} {text}")
        print("Accepted. Waiting for S3-Radar-360 to start...", flush=True)
    except (TimeoutError, ConnectionError, http.client.HTTPException):
        # GeekMagic sometimes restarts before its reply gets out.
        print("No reply from GeekMagic; it may be restarting. Waiting...", flush=True)
    state = wait_for_trial(args.host)
    if state is None:
        sys.exit("S3-Radar-360 did not answer on the LAN. On a new installation it opens its "
                 "setup hotspot first: check the radar's screen.")
    trial = state.get("install", {}).get("trial")
    print(f"Running {state.get('version')}" + (" as a trial: keep it on the web page." if trial else "."))


def wait_for_trial(host, limit=90):
    """S3-Radar-360's state once it answers, or None (it may be in its Wi-Fi setup)."""
    deadline = time.monotonic() + limit
    while time.monotonic() < deadline:
        time.sleep(5)
        try:
            with urllib.request.urlopen(f"http://{host}/api/state", timeout=5) as reply:
                state = json.load(reply)
            if "install" in state:
                return state
        except (OSError, ValueError):
            pass
    return None


if __name__ == "__main__":
    main()
