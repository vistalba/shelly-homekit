#!/bin/bash
#
# Imports a release of the Mongoose networking library:
#
#   tools/update-mongoose.sh 7.24
#
# See vendor/libs/mongoose/README.md.

set -euo pipefail

if [ $# -ne 1 ]; then
  echo "Usage: $0 VERSION" >&2
  exit 1
fi

version=$1
lib=$(cd "$(dirname "$0")/.." && pwd)/vendor/libs/mongoose
dst=$lib/include/mongoose7
url=https://raw.githubusercontent.com/cesanta/mongoose/$version

# These names are also used by Mongoose OS, for different things.
names="mg_str mg_strcmp mg_strcasecmp mg_strdup mg_casecmp mg_ncasecmp mg_rpc"

tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

for f in mongoose.c mongoose.h LICENSE; do
  curl -fsSL -o "$tmp/$f" "$url/$f"
done
for n in $names; do
  sed -i "s/\\b$n\\b/${n/mg_/mg7_}/g" "$tmp/mongoose.c" "$tmp/mongoose.h"
done

mkdir -p "$dst"
cp "$tmp"/{mongoose.c,mongoose.h,LICENSE} "$dst/"
sed -i "s/^version: .*/version: $version/" "$lib/mos.yml"
echo "Imported $version. Now build, test and check src/mg_net_lwip.c against src/sock.c."
