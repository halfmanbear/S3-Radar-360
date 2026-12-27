"""Set the installed release version and repository in GitHub tag builds."""

Import("env")

import os
import re

version = os.environ.get("PLANE_RADAR_BUILD_VERSION", "")
repository = os.environ.get("GITHUB_REPOSITORY", "")
if version:
    if not re.fullmatch(r"(0|[1-9][0-9]*)(\.(0|[1-9][0-9]*)){2}", version):
        raise ValueError("PLANE_RADAR_BUILD_VERSION must be a stable version")
    env.Append(CPPDEFINES=[("PLANE_RADAR_VERSION", env.StringifyMacro(version))])
if repository:
    if not re.fullmatch(r"[A-Za-z0-9_.-]+/[A-Za-z0-9_.-]+", repository):
        raise ValueError("Invalid GitHub repository")
    env.Append(CPPDEFINES=[("PLANE_RADAR_RELEASE_REPO", env.StringifyMacro(repository))])
