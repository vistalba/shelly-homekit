#!/bin/bash
#
# Changes the version of ESP-IDF and makes the build image, which fails if our patches do not apply.
#
# Usage: tools/update-esp-idf.sh 5.5.7
#
# Stay on the same minor version: libraries in vendor/ are made for its API.

set -e -o pipefail

VERSION="$1"
[ -n "$VERSION" ] || { echo "Usage: $0 <version>" >&2; exit 1; }

cd "$(dirname "$0")/../vendor/mongoose-os"
DOCKERFILE=tools/docker/esp32/Dockerfile
IMAGE=ghcr.io/vistalba/shelly-homekit-esp32-build:$VERSION-r1

sed -i "s/^ARG IDF_VERSION=.*/ARG IDF_VERSION=v$VERSION/" "$DOCKERFILE"
for p in esp32 esp32c3; do echo "$IMAGE" >"platforms/$p/sdk.version"; done
docker build -t "$IMAGE" -f "$DOCKERFILE" ../..

echo "Changed to ESP-IDF $VERSION"
