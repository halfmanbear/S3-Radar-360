#!/usr/bin/env python3
"""Developer serial upload for a board on the stock GeekMagic layout.

The script first reads the partition table from the board. It refuses to
continue unless the table matches this build's table byte for byte. Then it
writes the app to ota_0 (0x20000) and erases otadata, so that the bootloader
starts ota_0. The bootloader, the partition table, NVS, ota_1 and the
GeekMagic LittleFS volume are left as they are.

An app started this way is not a trial installation: with otadata erased,
the bootloader treats ota_0 as the only choice. Use GeekMagic's web updater
to test the trial path. See docs/recovery.md.
"""

import argparse
import subprocess
import sys
import tempfile
from pathlib import Path

APP_OFFSET = 0x20000
OTADATA = (0xF000, 0x2000)
TABLE = (0x8000, 0xC00)


def esptool(args, *command):
    base = [sys.executable, str(args.esptool), "--chip", "esp32s3", "--port", args.port,
            "--baud", str(args.baud), "--before", "default_reset"]
    subprocess.run(base + list(command), check=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("--port", required=True)
    parser.add_argument("--baud", type=int, default=460800)
    parser.add_argument("--esptool", type=Path, required=True, help="path to esptool.py")
    parser.add_argument("app", type=Path)
    parser.add_argument("partitions", type=Path)
    args = parser.parse_args()

    expected = args.partitions.read_bytes()
    with tempfile.TemporaryDirectory() as folder:
        table = Path(folder) / "table.bin"
        esptool(args, "--after", "no_reset",
                "read_flash", hex(TABLE[0]), hex(TABLE[1]), str(table))
        found = table.read_bytes()
    if found[:len(expected)] != expected[:TABLE[1]]:
        sys.exit("The board's partition table is not the stock GeekMagic layout this build "
                 "expects. Nothing was written. See docs/recovery.md.")
    esptool(args, "--after", "no_reset",
            "write_flash", "--flash_mode", "keep", "--flash_freq", "keep",
            "--flash_size", "keep", hex(APP_OFFSET), str(args.app))
    esptool(args, "--after", "hard_reset",
            "erase_region", hex(OTADATA[0]), hex(OTADATA[1]))


if __name__ == "__main__":
    main()
