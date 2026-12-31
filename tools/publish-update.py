#!/usr/bin/env python3
"""Adds a version to the update directory that devices check for updates.

Usage: tools/publish-update.py <version> <dir with ZIPs> <checkout of branch updates>

The directory is served by raw.githubusercontent.com because browsers can only
download files from hosts that allow it (CORS), release assets on GitHub do not.
"""
import json
import pathlib
import shutil
import sys

REPO = "vistalba/shelly-homekit"
KEEP = 10  # Number of versions to keep, devices can go back to the one they had before.


def main():
    version, src, out = sys.argv[1], pathlib.Path(sys.argv[2]), pathlib.Path(sys.argv[3])
    prefix = "shelly-homekit-"
    zips = sorted(src.glob(f"**/{prefix}*.zip"))
    if not zips:
        sys.exit(f"No firmware in {src}")
    dst = out / version
    shutil.rmtree(dst, ignore_errors=True)
    dst.mkdir(parents=True)
    urls = {}
    for z in zips:
        shutil.copy(z, dst / z.name)
        urls[z.stem[len(prefix):]] = (
            f"https://raw.githubusercontent.com/{REPO}/updates/{version}/{z.name}"
        )
    info = {
        "version": version,
        "rel_notes": f"https://github.com/{REPO}/releases/tag/{version}",
        "urls": urls,
    }
    # List of [regular expression of the current version, update].
    (out / "update.json").write_text(json.dumps([[".*", info]], indent=2) + "\n")
    versions = [d for d in out.iterdir() if d.is_dir() and d.name[0].isdigit()]
    versions.sort(key=lambda d: [int(x) for x in d.name.split("-")[0].split(".")])
    for old in versions[:-KEEP]:
        if old != dst:
            shutil.rmtree(old)
    print(json.dumps(info, indent=2))


main()
