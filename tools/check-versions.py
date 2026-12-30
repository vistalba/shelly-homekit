#!/usr/bin/env python3
"""Checks if there are newer releases of libraries that the firmware is made of.

Exit code is 1 if there are, so that a scheduled workflow sends a notification.
"""
import pathlib
import re
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent

# Name, repository, file with the current version, pattern in the file,
# pattern of acceptable tags (stay on the same branch), how to update.
LIBS = (
    (
        "Mongoose",
        "https://github.com/cesanta/mongoose",
        "vendor/libs/mongoose/include/mongoose7/mongoose.h",
        r'MG_VERSION "([\d.]+)"',
        r"(7\.\d+(?:\.\d+)?)",
        "tools/update-mongoose.sh VERSION",
    ),
    (
        "mbedTLS (ESP8266)",
        "https://github.com/Mbed-TLS/mbedtls",
        "vendor/libs/mbedtls/mbedtls/include/mbedtls/build_info.h",
        r'MBEDTLS_VERSION_STRING +"([\d.]+)"',
        r"(?:v|mbedtls-)(3\.6\.\d+)",
        "tools/update-mbedtls.sh VERSION",
    ),
    (
        "ESP-IDF (ESP32)",
        "https://github.com/espressif/esp-idf",
        "vendor/mongoose-os/tools/docker/esp32/Dockerfile",
        r"IDF_VERSION=v([\d.]+)",
        r"v(5\.5(?:\.\d+)?)",
        "change IDF_VERSION in vendor/mongoose-os/tools/docker/esp32/Dockerfile "
        "and the tag in vendor/mongoose-os/platforms/esp32*/sdk.version",
    ),
)


def key(version):
    return [int(x) for x in version.split(".")]


outdated = False
for name, repo, file, cur_re, tag_re, how in LIBS:
    current = re.search(cur_re, (ROOT / file).read_text()).group(1)
    refs = subprocess.check_output(["git", "ls-remote", "--tags", repo], text=True)
    tags = (re.fullmatch(tag_re, r.split("refs/tags/")[1]) for r in refs.splitlines())
    latest = max((m.group(1) for m in tags if m), key=key)
    if key(latest) > key(current):
        outdated = True
        print(f"::error::{name}: {current} is used, {latest} is available. To update: {how}")
    else:
        print(f"{name}: {current} is the latest")
sys.exit(1 if outdated else 0)
