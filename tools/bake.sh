#!/bin/sh
# bake.sh CAPTURE FILE: cook every asset of the museum and put the result in one
# file. As obsidian.baked it makes the first start quick without any caches.
set -eu
capture=$1 file=$2
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
look() {
  "$capture" --museum --msaa 4 --ibl ./assets/hdr/meadow_2_4k.hdr --size 640x360 \
    --output "$work/frame.rgba" "$@" >"$work/log" 2>&1 || { tail -5 "$work/log" >&2; exit 1; }
}
tries=0
look --frames 30
while look --frames 2; grep -q 'Cache Miss' "$work/log"; do
  tries=$((tries + 1))
  [ "$tries" -lt 4 ] || { echo "assets keep missing the cache:" >&2; grep 'Cache Miss' "$work/log" >&2; exit 1; }
done
look --frames 2 --bake "$file"
grep '^\[BAKE\]' "$work/log"
