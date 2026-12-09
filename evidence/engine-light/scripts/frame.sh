#!/bin/bash
# frame.sh clip.mp4 index out.png  (full frame) ; also out-crop3.png: 3x crop of the grid view (x 440-800, y 300-540 scaled 3x -> use as given)
ffmpeg -loglevel error -y -i "$1" -vf "select=eq(n\,$2)" -frames:v 1 -vsync 0 "$3"
