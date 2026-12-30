#!/bin/bash
# Builds firmware, all that is needed is Docker.
#
# Usage: tools/build.sh <model> [make variables...], e.g. tools/build.sh Shelly1
#
# Output is build_<model>/fw.zip and releases/<version>/shelly-homekit-<model>.zip
set -e
cd "$(dirname "$0")/.."
MOS_IMAGE=ghcr.io/markirb/mos@sha256:286d1b6aad443325842566db3cbc58e0484a5edcdf842e288e853462d57fba44
MODEL=${1:?Usage: $0 <model> [make variables...]}
shift
case $MODEL in
  *Gen3 | ShellyPlus1Mini | ShellyPlus1PMMini) SDK=vendor/mongoose-os/platforms/esp32c3/sdk.version ;;
  ShellyPlus*) SDK=vendor/mongoose-os/platforms/esp32/sdk.version ;;
  *) SDK= ;;
esac
# This image is not published anywhere, it is made here.
if [ -n "$SDK" ] && ! docker image inspect "$(cat $SDK)" >/dev/null 2>&1; then
  docker build -t "$(cat $SDK)" -f vendor/mongoose-os/tools/docker/esp32/Dockerfile .
fi
# The build runs in other containers, paths must be the same everywhere.
# shellcheck disable=SC2086
docker run --rm $DOCKER_OPTS -v "$PWD:$PWD" -w "$PWD" \
  -v /var/run/docker.sock:/var/run/docker.sock "$MOS_IMAGE" \
  sh -c 'git config --global --add safe.directory "*"; exec make "$@"' \
  make "$MODEL" LOCAL=1 RELEASE=1 "$@"
