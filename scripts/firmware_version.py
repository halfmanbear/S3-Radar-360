"""Set the version from release.json and verify release tags."""

import os
from pathlib import Path
import re
import sys

Import("env")

sys.path.insert(0, env.subst("$PROJECT_DIR/scripts"))
from release_metadata import metadata

version, _, marker = metadata()
if os.environ.get("PLANE_RADAR_BUILD_VERSION", version) != version:
    raise ValueError("Release tag does not match release.json")
env.Append(CPPDEFINES=[("PLANE_RADAR_VERSION", env.StringifyMacro(version))])
repository = os.environ.get("GITHUB_REPOSITORY", "")
if repository:
    if not re.fullmatch(r"[A-Za-z0-9_.-]+/[A-Za-z0-9_.-]+", repository):
        raise ValueError("Invalid GitHub repository")
    env.Append(CPPDEFINES=[("PLANE_RADAR_RELEASE_REPO", env.StringifyMacro(repository))])

# Avoid shell quoting the marker in compiler flags.
header = Path(env.subst("$BUILD_DIR/release_notes.h"))
header.parent.mkdir(parents=True, exist_ok=True)
contents = '#define RELEASE_RECORD "' + marker + '"\n'
if not header.exists() or header.read_text() != contents:
    header.write_text(contents)
env.Append(CPPPATH=[str(header.parent)])
