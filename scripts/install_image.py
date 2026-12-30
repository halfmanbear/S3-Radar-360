"""PlatformIO post-build step: write the stock-compatible install image.

After every app build, ${BUILD_DIR}/s3-radar-360-rd03-install.bin holds the
same app with its descriptor rewritten for GeekMagic's web updater (see
app_image.py). The .pru update package is built from this file too, so every
install route runs an identical image.

`pio run -t upload` is replaced by dev_serial_upload.py. The framework's
default upload writes an Arduino bootloader, a partition table and boot_app0
at 0xE000, which is inside the stock NVS partition.
"""

import sys
from pathlib import Path

Import("env")

sys.path.insert(0, env.subst("$PROJECT_DIR/scripts"))
from app_image import patch
from release_metadata import metadata

INSTALL_NAME = "s3-radar-360-rd03-install.bin"


def build_install_image(source, target, env):
    app = Path(target[0].get_abspath())
    out = app.with_name(INSTALL_NAME)
    out.write_bytes(patch(app.read_bytes(), metadata()[0]))
    print(f"Install image -> {out}")


env.AddPostAction("$BUILD_DIR/${PROGNAME}.bin", build_install_image)

env.Replace(
    UPLOADCMD=" ".join([
        '"$PYTHONEXE"',
        '"$PROJECT_DIR/scripts/dev_serial_upload.py"',
        '--port "$UPLOAD_PORT"',
        "--baud $UPLOAD_SPEED",
        '--esptool "$UPLOADER"',
        '"$BUILD_DIR/%s"' % INSTALL_NAME,
        '"$BUILD_DIR/partitions.bin"',
    ])
)
