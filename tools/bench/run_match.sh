#!/bin/sh
# Scripted run of The Grid for speed and exactness checks (headless, no sound device).
#   GRID_IMAGES  program images (tools/build_images.py output)
#   GRID_SOUND   folder with the sound ROMs (U2-U4)
#   GRID_NVRAM   folder with the saved settings to start from (copied, never changed)
#   GRID_SCRIPT  input script (--script format, host/controls.cpp)
# usage: run_match.sh <exe> <out dir> equal|time [more host options]
#   equal: pictures every 100 frames and the sound as out.wav, for compare.sh
#   time:  every frame drawn, timing from frame 9600 (--time-from)
set -e
exe=$1; out=$2; mode=$3; shift 3
: "${GRID_IMAGES:?}" "${GRID_SOUND:?}" "${GRID_NVRAM:?}" "${GRID_SCRIPT:?}"
mkdir -p "$out"
cp "$GRID_NVRAM"/* "$out"/
if [ "$mode" = equal ]; then
	"$exe" "$GRID_IMAGES" --scale 2 --sound "$GRID_SOUND" --nvram "$out" --out "$out" --snap 100 --frames 11400 --script "$GRID_SCRIPT" --wav "$out/out.wav" "$@" 2> "$out/log.txt"
	grep "^ran" "$out/log.txt"
else
	"$exe" "$GRID_IMAGES" --render-all --sound "$GRID_SOUND" --nvram "$out" --out "$out" --snap 0 --frames 11400 --script "$GRID_SCRIPT" --time-from 9600 "$@" 2> "$out/log.txt"
	grep "^game step\|^picture" "$out/log.txt"
fi
