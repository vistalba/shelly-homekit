#!/usr/bin/env python3
"""Checks if there are newer releases of libraries that the firmware is made of.

Exit code is 1 if there are. With --json, prints them as a list for .github/workflows/update-libraries.yaml instead.
"""
import json
import pathlib
import re
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent

# ID, name, repository, file with the current version, pattern in the file,
# pattern of acceptable tags (stay on the same branch), URL of the release, how to update.
LIBS = (
    (
        "mongoose",
        "Mongoose",
        "https://github.com/cesanta/mongoose",
        "vendor/libs/mongoose/include/mongoose7/mongoose.h",
        r'MG_VERSION "([\d.]+)"',
        r"(7\.\d+(?:\.\d+)?)",
        "https://github.com/cesanta/mongoose/releases/tag/{}",
        "tools/update-mongoose.sh",
    ),
    (
        "mbedtls",
        "mbedTLS (ESP8266)",
        "https://github.com/Mbed-TLS/mbedtls",
        "vendor/libs/mbedtls/mbedtls/include/mbedtls/build_info.h",
        r'MBEDTLS_VERSION_STRING +"([\d.]+)"',
        r"(?:v|mbedtls-)(3\.6\.\d+)",
        "https://github.com/Mbed-TLS/mbedtls/releases/tag/v{}",
        "tools/update-mbedtls.sh",
    ),
    (
        "esp-idf",
        "ESP-IDF (ESP32)",
        "https://github.com/espressif/esp-idf",
        "vendor/mongoose-os/tools/docker/esp32/Dockerfile",
        r"IDF_VERSION=v([\d.]+)",
        r"v(5\.5(?:\.\d+)?)",
        "https://github.com/espressif/esp-idf/releases/tag/v{}",
        "tools/update-esp-idf.sh",
    ),
)


def key(version):
    return [int(x) for x in version.split(".")]


as_json = "--json" in sys.argv[1:]
outdated = []
for lib_id, name, repo, file, cur_re, tag_re, url, script in LIBS:
    current = re.search(cur_re, (ROOT / file).read_text()).group(1)
    refs = subprocess.check_output(["git", "ls-remote", "--tags", repo], text=True)
    tags = (re.fullmatch(tag_re, r.split("refs/tags/")[1]) for r in refs.splitlines())
    latest = max((m.group(1) for m in tags if m), key=key)
    if key(latest) > key(current):
        outdated.append(
            {
                "id": lib_id,
                "name": name,
                "current": current,
                "latest": latest,
                "url": url.format(latest),
                "script": script,
            }
        )
        msg = f"{name}: {current} is used, {latest} is available. To update: {script} {latest}"
    else:
        msg = f"{name}: {current} is the latest"
    print(msg, file=sys.stderr if as_json else sys.stdout)
if as_json:
    print(json.dumps(outdated))
else:
    sys.exit(1 if outdated else 0)
