#!/bin/sh
# Fetches the Steam Audio library that src/audio/spatial_steam.c loads at run
# time. Without it the engine uses its built-in spatializer.
# Usage: tools/fetch-steam-audio.sh [already-downloaded.zip]
set -eu
version=4.8.1
sum=4a0aa5ec1176f38f0b0993a37c2259d9e86f27e22d5e24f83ec4c3cb9a1d5449
url=https://github.com/ValveSoftware/steam-audio/releases/download/v$version/steamaudio_$version.zip
root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
target=$root/vendor/steam-audio/lib/linux-x64

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
if [ $# -gt 0 ]; then
  zip=$1
else
  zip=$work/steamaudio.zip
  curl -fL --proto '=https' -o "$zip" "$url"
fi
echo "$sum  $zip" | sha256sum -c -
unzip -q -j "$zip" steamaudio/lib/linux-x64/libphonon.so -d "$work"
mkdir -p "$target"
install -m 644 "$work/libphonon.so" "$target/libphonon.so"
echo "installed $target/libphonon.so"
