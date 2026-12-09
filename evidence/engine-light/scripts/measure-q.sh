#!/bin/bash
# measure-q.sh clip... ; Queens Mall spots: P pad behind player (620,722) 40x20, HL (565,625) HR (705,625) 16x16
for c in "$@"; do for s in "620 722 40 20" "565 625 16 16" "705 625 16 16"; do python3 -I "$(dirname "$0")/measure2.py" "$c" $s; done; echo; done
