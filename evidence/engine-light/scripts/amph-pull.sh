#!/bin/bash
# amph-pull.sh NAME : pull one start into runs/amph-piranha/NAME, cut fly-by/grid, grid frame, 20-frame contact sheet (grid frames 60-79, crop behind the player's ship)
cd "$(dirname "$0")/../runs/amph-piranha" || exit 1
n=$1; mkdir -p $n; scp -q -r ${DECK:-deck@steamdeck}:diag/.steady/$n/{$n-countdown.mp4,game.log,patch_status.json,offset.txt,status} $n/
bash ../../deck-scripts/amph-prep.sh $n
h=$(cut -d' ' -f2 $n/window.txt)
bash ../../deck-scripts/frame.sh $n/$n-grid.mp4 60 ${n}_grid_f60.png
ffmpeg -loglevel error -y -i $n/$n-grid.mp4 -vf "select='between(n,60,79)',crop=560:160:360:600,scale=400:114,tile=4x5" -frames:v 1 ${n}_behind20.png
echo "$n status=$(cat $n/status) writes=$(grep -m1 -o '[0-9]* writes' $n/game.log) ships=$(grep -c 'engine light radius 2.0 read as 1.0' $n/game.log) applies=$(grep -c 'file patch /app0/data01.psarc.*applies' $n/game.log) patch=$(grep -m1 -o 'Test - Engine light [a-z0-9]*' $n/game.log)"
