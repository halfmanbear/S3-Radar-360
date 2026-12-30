#!/usr/bin/env python3
"""Wrap a board's app image in the radar browser update format."""

import argparse
from release_metadata import metadata
import hashlib
import re
import struct
from pathlib import Path

TARGETS = {
    "rd03": (9, 0x500000),  # one stock GeekMagic firmware slot
}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("board", choices=TARGETS)
    parser.add_argument("version")
    parser.add_argument("app", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    version = args.version.removeprefix("v")
    if not re.fullmatch(r"(0|[1-9][0-9]*)(\.(0|[1-9][0-9]*)){2}", version):
        parser.error("version must be a stable version such as 1.2.3")
    if len(version) >= 32 or any(int(part) > 0xFFFFFFFF for part in version.split(".")):
        parser.error("version is out of range")
    chip, limit = TARGETS[args.board]
    app = args.app.read_bytes()
    release, _, marker = metadata()
    if version != release or marker.encode() not in app:
        parser.error("app metadata does not match release.json or package version")
    if not 36 <= len(app) <= limit:
        parser.error("app image length is outside the target slot limits")
    if app[0] != 0xE9 or int.from_bytes(app[12:14], "little") != chip or app[32:36] != b"\x32\x54\xcd\xab":
        parser.error("input must be a compatible app image")
    header = struct.pack("<4s16s32sI32s", b"PRU1", args.board.encode(), version.encode(),
                         len(app), hashlib.sha256(app).digest())
    args.output.write_bytes(header + app)


if __name__ == "__main__":
    main()
