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

# Docker Hub limits the number of downloads, mirror of Google has the same images.
get() {
  local name=$1 image=$1 i from
  [ -z "$2" ] || image=${1%:*}@$2
  docker image inspect "$name" >/dev/null 2>&1 && return
  for i in 1 2 3 4 5; do
    for from in docker.io mirror.gcr.io; do
      if docker pull -q "$from/$image"; then
        docker tag "$from/$image" "$name"
        return
      fi
    done
    sleep $((i * 20))
  done
  echo "Cannot download $name" >&2
  return 1
}

if [ -z "$SDK" ]; then
  case $MODEL in
    ShellyU | ShellyU25 | ShellyUDuo | ShellyURGBW2) get mgos/ubuntu-build:bionic-r4 \
      sha256:952b12e6d1442060ce6f898983bc10fd4baa2c6baa00d679c22315c042205a64 ;;
    *) get mgos/esp8266-build:3.0.6_1391d154-r1 \
      sha256:cb2d2a6253423b61fc336c6a326394b5077c05635a145e50a676334fefbc4456 ;;
  esac
# This image is not published anywhere, it is made here.
elif ! docker image inspect "$(cat $SDK)" >/dev/null 2>&1; then
  get "espressif/idf:$(sed -n 's/^ARG IDF_VERSION=//p' vendor/mongoose-os/tools/docker/esp32/Dockerfile)"
  docker build -t "$(cat $SDK)" -f vendor/mongoose-os/tools/docker/esp32/Dockerfile .
fi
# The build runs in other containers, paths must be the same everywhere.
# shellcheck disable=SC2086
docker run --rm $DOCKER_OPTS -v "$PWD:$PWD" -w "$PWD" \
  -v /var/run/docker.sock:/var/run/docker.sock "$MOS_IMAGE" \
  sh -c 'git config --global --add safe.directory "*"; exec make "$@"' \
  make "$MODEL" LOCAL=1 RELEASE=1 "$@"
