"""Offline PRU1 compatibility and negative packaging cases."""
from pathlib import Path
import hashlib
import json
import subprocess
import sys
import tempfile

sys.path.insert(0, "scripts")
from release_metadata import metadata

version, lines, record = metadata()
with tempfile.TemporaryDirectory() as folder:
    app = Path(folder)/"app.bin"
    package = Path(folder)/"test.pru"
    image = bytearray(36)
    image[0], image[12] = 0xe9, 9
    image[32:] = bytes.fromhex("3254cdab")
    cmd = [sys.executable,"scripts/package_update.py","rd03",version,app,package]
    app.write_bytes(image)
    assert subprocess.run(cmd,capture_output=True).returncode
    image.extend(record.encode())
    app.write_bytes(image)
    subprocess.run(cmd,check=True)
    data = package.read_bytes()
    assert data[:9] == b"PRU1rd03\0" and data[88:] == image
    assert data[20:52].rstrip(b"\0").decode() == version
    assert data[56:88] == hashlib.sha256(image).digest()
    cmd[3] = "1.2.3" if version != "1.2.3" else "1.2.4"
    assert subprocess.run(cmd,capture_output=True).returncode
    script = Path(folder)/"scripts/release_metadata.py"
    script.parent.mkdir()
    script.write_bytes(Path("scripts/release_metadata.py").read_bytes())
    for bad in [lines[:-1],lines+["extra"],["x"*25]*4,[""]*4,["|"]*4]:
        (Path(folder)/"release.json").write_text(json.dumps(dict(version=version,highlights=bad)))
        assert subprocess.run([sys.executable,script],capture_output=True).returncode
