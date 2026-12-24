#!/bin/sh
# Compares two run_match.sh "equal" outputs: pictures, sound and saved settings must
# be the same byte for byte. The clock chip (m48t35) holds the real time, so it's left out.
a=$1; b=$2; n=0; d=0
for f in "$a"/frame_*.ppm "$a"/out.wav "$a"/nvram "$a"/ioasic; do
	n=$((n+1))
	cmp -s "$f" "$b/$(basename "$f")" || { d=$((d+1)); [ $d -le 5 ] && echo "differs: $(basename "$f")"; }
done
echo "$n files, $d differ"
[ $d -eq 0 ]
