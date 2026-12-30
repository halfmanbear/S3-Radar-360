#!/usr/bin/env python3
"""ESP32-S3 app images in the form GeekMagic's own web updater accepts.

The stock RD03 firmware's /api/ota handler takes a raw app image and checks
the image header, the app descriptor magic, the project name "radar21en" and
a size of at most one 5 MB slot. An Arduino build names itself
"arduino-lib-builder", so the descriptor is rewritten here. The image
checksum and the appended SHA-256 are then recomputed so that the bootloader
and esp_ota_end() still accept the image.

The descriptor version becomes "s3-radar-360 <version>". The firmware uses
that prefix to tell its own images from GeekMagic's in the other slot.

Usage: app_image.py patch VERSION IN OUT | app_image.py info IMAGE
"""

import argparse
import hashlib
import struct
import sys
from pathlib import Path

CHIP_ESP32S3 = 9
SLOT_SIZE = 0x500000
STOCK_PROJECT = "radar21en"
VERSION_PREFIX = "s3-radar-360 "
DESC_MAGIC = 0xABCD5432
# The descriptor opens the first segment: 24-byte image header + 8-byte segment header.
DESC_OFFSET = 32
VERSION_FIELD = (DESC_OFFSET + 16, 32)
PROJECT_FIELD = (DESC_OFFSET + 48, 32)


class ImageError(ValueError):
    pass


def _layout(image):
    """Offset of the checksum byte, and the end of the image (after the SHA-256)."""
    if len(image) < DESC_OFFSET + 256 or image[0] != 0xE9:
        raise ImageError("not an ESP app image")
    if struct.unpack_from("<H", image, 12)[0] != CHIP_ESP32S3:
        raise ImageError("image is not for the ESP32-S3")
    if image[23] != 1:
        raise ImageError("image has no appended SHA-256")
    if struct.unpack_from("<I", image, DESC_OFFSET)[0] != DESC_MAGIC:
        raise ImageError("image has no app descriptor")
    pos = 24
    for _ in range(image[1]):
        if pos + 8 > len(image):
            raise ImageError("truncated segment header")
        length = struct.unpack_from("<I", image, pos + 4)[0]
        pos += 8 + length
        if pos > len(image):
            raise ImageError("truncated segment")
    checksum_at = pos + 15 - pos % 16
    end = checksum_at + 1 + 32
    if end > len(image):
        raise ImageError("truncated image")
    return checksum_at, end


def _checksum(image):
    value = 0xEF
    pos = 24
    for _ in range(image[1]):
        length = struct.unpack_from("<I", image, pos + 4)[0]
        for byte in image[pos + 8:pos + 8 + length]:
            value ^= byte
        pos += 8 + length
    return value


def _field(image, field):
    offset, size = field
    return bytes(image[offset:offset + size]).split(b"\0", 1)[0].decode("ascii", "replace")


def _set_field(image, field, text):
    offset, size = field
    raw = text.encode("ascii")
    if len(raw) >= size:
        raise ImageError(f"'{text}' does not fit the {size}-byte descriptor field")
    image[offset:offset + size] = raw.ljust(size, b"\0")


def info(image):
    checksum_at, end = _layout(image)
    return {
        "project": _field(image, PROJECT_FIELD),
        "version": _field(image, VERSION_FIELD),
        "length": end,
        "checksum_ok": image[checksum_at] == _checksum(image),
        "sha256_ok": hashlib.sha256(image[:checksum_at + 1]).digest() == image[checksum_at + 1:end],
    }


def patch(image, version):
    """Return a copy of `image` that the stock updater accepts as radar21en."""
    checksum_at, end = _layout(image)
    if any(image[end:]):
        raise ImageError("unexpected data after the image")
    out = bytearray(image[:end])
    _set_field(out, PROJECT_FIELD, STOCK_PROJECT)
    _set_field(out, VERSION_FIELD, VERSION_PREFIX + version)
    out[checksum_at] = _checksum(out)
    out[checksum_at + 1:end] = hashlib.sha256(out[:checksum_at + 1]).digest()
    if len(out) > SLOT_SIZE:
        raise ImageError(f"image is {len(out)} bytes, more than a {SLOT_SIZE}-byte slot")
    result = info(out)
    assert result["checksum_ok"] and result["sha256_ok"]
    return bytes(out)


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    sub = parser.add_subparsers(dest="command", required=True)
    p = sub.add_parser("patch")
    p.add_argument("version")
    p.add_argument("input", type=Path)
    p.add_argument("output", type=Path)
    i = sub.add_parser("info")
    i.add_argument("image", type=Path)
    args = parser.parse_args()
    try:
        if args.command == "patch":
            args.output.write_bytes(patch(args.input.read_bytes(), args.version))
        else:
            for key, value in info(args.image.read_bytes()).items():
                print(f"{key}: {value}")
    except ImageError as error:
        sys.exit(f"error: {error}")


if __name__ == "__main__":
    main()
