#!/bin/bash
#
# Imports a release of mbedTLS into vendor/libs/mbedtls.
#
# Usage: tools/update-mbedtls.sh 3.6.8
#
# Stay on an LTS branch: https://github.com/Mbed-TLS/mbedtls/blob/development/BRANCHES.md
# Applies to ESP8266 and Ubuntu. On ESP32, mbedTLS is a part of ESP-IDF.

set -e -o pipefail

VERSION="$1"
[ -n "$VERSION" ] || { echo "Usage: $0 <version>" >&2; exit 1; }

DST="$(cd "$(dirname "$0")/.." && pwd)/vendor/libs/mbedtls"
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT

git clone -q --depth 1 -b "v$VERSION" https://github.com/Mbed-TLS/mbedtls "$TMP/mbedtls"

rm -rf "$DST/mbedtls"
mkdir -p "$DST/mbedtls/library"
cp "$TMP"/mbedtls/library/*.[ch] "$DST/mbedtls/library/"
cp -r "$TMP/mbedtls/include" "$TMP/mbedtls/LICENSE" "$DST/mbedtls/"
rm -f "$DST/mbedtls/include/CMakeLists.txt" "$DST/mbedtls/include/.gitignore"
# Ours is used instead: vendor/libs/mbedtls/include/mbedtls/mbedtls_config.h
rm "$DST/mbedtls/include/mbedtls/mbedtls_config.h"
sed -i -e "s/^version: .*/version: $VERSION/" "$DST/mos.yml"

echo "Imported mbedTLS $VERSION ($(git -C "$TMP/mbedtls" rev-parse HEAD))"
