#!/bin/bash
# amph-prep.sh NAME : cut NAME/NAME-countdown.mp4 (30 s wide) to NAME-flyby.mp4 (HUD-720 .. HUD+300) and NAME-grid.mp4 (HUD+60, 125 frames)
n=$1; d=$(dirname "$0"); h=$(python3 -I $d/hud-frame.py $n/$n-countdown.mp4 | cut -d' ' -f1); echo "$n HUD frame $h" | tee $n/hud.txt
s=$((h-720)); [ $s -lt 0 ] && { echo "WARN window starts before clip: $s"; s=0; }
ffmpeg -loglevel error -y -i $n/$n-countdown.mp4 -vf "trim=start_frame=$s:end_frame=$((h+300)),setpts=PTS-STARTPTS" -c:v libx264 -crf 10 -preset fast -pix_fmt yuv420p $n-flyby.mp4
ffmpeg -loglevel error -y -i $n/$n-countdown.mp4 -vf "trim=start_frame=$((h+60)):end_frame=$((h+185)),setpts=PTS-STARTPTS" -c:v libx264 -crf 10 -preset fast -pix_fmt yuv420p $n/$n-grid.mp4
echo "$s $h" > $n/window.txt
