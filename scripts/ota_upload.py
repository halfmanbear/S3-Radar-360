#!/usr/bin/env python3
"""Install an RD03 update package (.pru) on a radar over the LAN.

Arms the upload, waits for the button tap on the radar (30 seconds), sends the
package, then waits for the restart and prints the running version.
"""

import argparse
import json
import re
import sys
import time
import urllib.parse
import urllib.request
import uuid
from pathlib import Path


def call(host, path, method="GET", body=None, headers=None, timeout=10):
    request = urllib.request.Request(f"http://{host}{path}", data=body, method=method,
                                     headers=headers or {})
    with urllib.request.urlopen(request, timeout=timeout) as response:
        return json.load(response)


def read_package(path):
    data = path.read_bytes()
    if data[:8] != b"PRU1rd03":
        sys.exit(f"{path}: not an RD03 update package")
    version = data[20:52].split(b"\0")[0].decode()
    digest = data[56:88].hex()
    notes = re.search(rb"RD03NOTES\|[0-9.]+\|(?:[ -{}~]{1,24}\|){4}END", data)
    return data, version, digest, notes.group(0).decode("latin1") if notes else ""


def upload(host, token, data):
    boundary = uuid.uuid4().hex
    body = (f"--{boundary}\r\nContent-Disposition: form-data; name=\"firmware\"; "
            f"filename=\"rd03.pru\"\r\nContent-Type: application/octet-stream\r\n\r\n").encode()
    body += data + f"\r\n--{boundary}--\r\n".encode()
    return call(host, "/api/update?token=" + urllib.parse.quote(token), "POST", body,
                {"Content-Type": f"multipart/form-data; boundary={boundary}"}, timeout=180)


def wait_for_restart(host, limit=90):
    time.sleep(5)
    deadline = time.monotonic() + limit
    while time.monotonic() < deadline:
        try:
            state = call(host, "/api/state", timeout=5)
            if state.get("uptime_s", limit) < limit:
                return state
        except OSError:
            pass
        time.sleep(3)
    return None


def main():
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("host", help="radar address, for example 192.168.1.50")
    parser.add_argument("package", type=Path, help="update package, such as s3-radar-360-rd03.pru")
    parser.add_argument("--replace-original", action="store_true",
                        help="allow the update to overwrite the original GeekMagic firmware")
    args = parser.parse_args()

    data, version, digest, notes = read_package(args.package)
    fields = dict(method="file", version=version, digest=digest, notes=notes)
    if args.replace_original:
        fields["replace_original"] = "1"
    query = urllib.parse.urlencode(fields)
    armed = call(args.host, "/api/update/arm?" + query, "POST", b"")
    if "token" not in armed:
        sys.exit("arm refused: " + armed.get("error", str(armed)))
    token = armed["token"]

    print(f"Armed {version}. Tap the radar button within 30 seconds.", flush=True)
    status_path = "/api/update/status?token=" + urllib.parse.quote(token)
    while True:
        time.sleep(1)
        status = call(args.host, status_path)
        if status.get("confirmed"):
            break
        if not status.get("waiting"):
            sys.exit("Confirmation window expired; nothing was installed.")

    print(f"Confirmed. Uploading {len(data):,} bytes...", flush=True)
    result = upload(args.host, token, data)
    if not result.get("ok"):
        sys.exit("upload failed: " + result.get("error", str(result)))

    print("Installed. Waiting for the restart...", flush=True)
    state = wait_for_restart(args.host)
    if state is None:
        sys.exit("The radar did not answer after the restart; check it directly.")
    print(f"Running {state.get('version')} (reset {state.get('reset')}, "
          f"safe mode {'on' if state.get('safe') else 'off'}, up {state.get('uptime_s')} s).")
    if state.get("safe") or state.get("version") != version:
        sys.exit(1)


if __name__ == "__main__":
    main()
