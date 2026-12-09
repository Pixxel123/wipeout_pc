#!/bin/bash
# measure-all.sh dir clip... ; spots: A old pad (140,380) B behind player (590,640) C behind ahead ship (620,332) H1/H2 hull L/R of nozzle 16x16
for n in "${@:2}"; do
 for s in "140 380 40 20" "590 640 40 20" "620 332 40 20" "580 548 16 16" "704 548 16 16"; do python3 -I "$(dirname "$0")/measure2.py" "$1/$n/$n-countdown.mp4" $s; done; echo
done
