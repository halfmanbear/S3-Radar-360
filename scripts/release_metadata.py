"""Single source for build identity, PRU1 highlights and GitHub notes."""
import json
import re
from pathlib import Path


def metadata():
    data = json.loads((Path(__file__).resolve().parents[1] / "release.json").read_text())
    version, lines = data["version"], data["highlights"]
    if (len(version) > 15 or not re.fullmatch(r"(0|[1-9][0-9]*)(\.(0|[1-9][0-9]*)){2}", version)
            or any(int(x) > 0xffffffff for x in version.split("."))):
        raise ValueError("Invalid release version")
    if not isinstance(lines, list) or len(lines) != 4 or any(
            not re.fullmatch(r"[A-Za-z0-9 .,!?()+/-]{1,24}", x) or not x.strip() for x in lines):
        raise ValueError("Expected four short ASCII highlights")
    return version, lines, "RD03NOTES|" + version + "|" + "|".join(lines) + "|END"


if __name__ == "__main__":
    version, lines, marker = metadata()
    print("\n".join("- " + line for line in lines))
    print("\n<!-- " + marker + " -->")
