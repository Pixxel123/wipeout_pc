#!/bin/bash
# steady chain: chain.sh step...   step = NAME:MODE[:route[:cutstart]] MODE = patch file name or on   (stock77, route moa_therma_test-go, 60 fps recording)
# Work folder is hidden: ~/diag/.steady (needs steady.xml). Models on 2026-12-07 light-off/chain.sh.
set -u
DG=/home/deck/diag; W=$DG/.steady; U=/home/deck/.local/share/gow3/user; C=/home/deck/.cache
DATA=/home/deck/.local/share/gow3; MODD=$DATA/mods/zz_steady_test
MESA="mesa_shader_cache mesa_shader_cache_db mesa_shader_cache_sf radv_builtin_shaders"
BUILD=$DG/stock77; ROUTE=$DG/routes/moa_therma_test-go.pad; UNIT=wipeout-steady
SNAP=$DG/phase0/savedata-snapshot-20261123
exec >> "$W/chain.out" 2>&1
for d in "$U"/cache.bak-* "$U"/savedata.bak-* "$U"/savedata_backups.bak-* "$C"/*.bak-*; do [ -e "$d" ] && { echo "backup still there: $d"; echo "CHAIN DONE"; exit 1; }; done
source "$DG/t2/t2-lib.sh"; acquire_lock "engine-light-steady" || { echo "CHAIN DONE"; exit 1; }
STAMP=st-$(date +%Y%m%d-%H%M%S)
echo "owner store before: $(du -sb $U/cache)"; cp -p $DATA/mods.json $W/mods.json.before
echo "owner save before: $(cd $U/savedata && find . -type f | sort | xargs md5sum | md5sum)"
restore() {
  rm -rf "$MODD"
  rm -rf "$U/cache"; [ -d "$U/cache.bak-$STAMP" ] && mv "$U/cache.bak-$STAMP" "$U/cache"
  rm -rf "$U/savedata" "$U/savedata_backups"
  [ -d "$U/savedata.bak-$STAMP" ] && mv "$U/savedata.bak-$STAMP" "$U/savedata"
  [ -d "$U/savedata_backups.bak-$STAMP" ] && mv "$U/savedata_backups.bak-$STAMP" "$U/savedata_backups"
  for d in $MESA; do rm -rf "$C/$d"; [ -e "$C/$d.bak-$STAMP" ] && mv "$C/$d.bak-$STAMP" "$C/$d"; done
  echo "owner store after: $(du -sb $U/cache)"
  echo "owner save after: $(cd $U/savedata && find . -type f | sort | xargs md5sum | md5sum)"
  echo "backups entries: $(ls -A $U/savedata_backups | wc -l)"
  cmp -s $DATA/mods.json $W/mods.json.before && echo "mods.json unchanged" || echo "mods.json CHANGED"
  echo "mods dir: [$(ls -A $DATA/mods)]"
}
trap 'pkill -x ffmpeg; restore; rm -f ~/diag/deck-busy; echo "CHAIN DONE $(date +%T)"' EXIT
trap 'pkill -x gow3-probe; exit 130' INT TERM HUP
echo "== start $(date +%T) stamp $STAMP"
mv "$U/cache" "$U/cache.bak-$STAMP"; mv "$U/savedata" "$U/savedata.bak-$STAMP"; mv "$U/savedata_backups" "$U/savedata_backups.bak-$STAMP"
for d in $MESA; do [ -e "$C/$d" ] && mv "$C/$d" "$C/$d.bak-$STAMP"; done
mkdir -p "$U/cache" "$U/savedata_backups"
export DISPLAY=:0 XAUTHORITY=$(ls /run/user/1000/xauth_* | head -1)
for STEP in "$@"; do
  IFS=: read NAME MODE RT CUT DUR BLD <<< "$STEP"; DUR=${DUR:-5}; BUILD=${BLD:-$DG/stock77}; RT=${RT:-moa_therma_test-go}; [ "$RT" = - ] && RT=moa_therma_test-go; [ "${CUT:-}" = - ] && CUT=; ROUTE=$DG/routes/${RT:-moa_therma_test-go}.pad; CUT=${CUT:-50.4}
  w=0; while pgrep -x gow3-probe >/dev/null || systemctl --user is-active --quiet $UNIT; do sleep 10; w=$((w+10)); [ $w -ge 1800 ] && { echo "STOP: game running over 30 min"; break 2; }; done
  b=0; while [ "$(ps -eo pcpu,comm | awk '$2 ~ /^baloo_file/ {s+=$1} END{print int(s)}')" -ge 20 ] && [ $b -lt 600 ]; do sleep 5; b=$((b+5)); done
  echo "baloo wait ${b}s"
  for d in $MESA; do rm -rf "$C/$d"; done
  rm -rf "$MODD"
  if [ $MODE != on ]; then mkdir -p "$MODD/patches" && cp $W/$MODE.xml "$MODD/patches/$MODE.xml"; fi
  rm -rf "$U/savedata" "$U/savedata_backups"; cp -a "$SNAP" "$U/savedata"; mkdir -p "$U/savedata_backups"
  OUTD=$W/$NAME; rm -rf "$OUTD"; mkdir -p "$OUTD"; G=$OUTD/game.log
  echo replay > "$DG/pad.ctl"
  printf '%s\n' "build=$BUILD" "mode=$MODE" "route=$ROUTE" GOW3_FRAME_STATS=1 GOW3_STALL_MS=25 > "$OUTD/env.txt"
  args=(-E DISPLAY -E XAUTHORITY -E GOW3_DATA_DIR=$DATA -E GOW3_FRAME_STATS=1 -E GOW3_STALL_MS=25 -E GOW3_PAD_FILE="$DG/pad.ctl" -E GOW3_PAD_REPLAY="$ROUTE")
  echo "-- start $NAME $(date +%T) mode=$MODE"
  nice -n 5 ffmpeg -hide_banner -nostdin -loglevel warning -f x11grab -framerate 60 -draw_mouse 0 -video_size 1280x800 -i :0 \
    -c:v libx264 -preset ultrafast -crf 10 -pix_fmt yuv420p -t 200 "$W/$NAME.mkv" 2> "$OUTD/ffmpeg.log" &
  FF=$!; date +%s.%N > "$OUTD/rec-start.txt"; sleep 1
  systemd-run --user --collect --unit $UNIT "${args[@]}" bash -c \
    "PYTHONUNBUFFERED=1 '$BUILD' --play 2>&1 | python3 -I -u '$DG/stamp.py' '$G' > /dev/null" || { echo launchfail > $OUTD/status; kill -INT $FF; continue; }
  t=0; status=ok
  until grep -q "pad replay finished" "$G" 2>/dev/null; do
    sleep 2; t=$((t+2))
    [ $t -ge 400 ] && { status=timeout; break; }
    if [ $t -gt 10 ] && ! systemctl --user is-active --quiet $UNIT; then status=crashed; break; fi
  done
  [ $status = ok ] && sleep 3
  kill -INT $FF; wait $FF
  echo $status > $OUTD/status
  pkill -x gow3-probe
  w=0; while { pgrep -x gow3-probe >/dev/null || systemctl --user is-active --quiet $UNIT; } && [ $w -lt 30 ]; do sleep 1; w=$((w+1)); done
  if pgrep -x gow3-probe >/dev/null; then pkill -9 -x gow3-probe; systemctl --user stop $UNIT 2>/dev/null; sleep 5; fi
  rm -rf "$MODD"
  cp -p $DATA/out/patch_status.json "$OUTD/" 2>/dev/null
  [ -d "$HOME/.local/share/wipeout_pc" ] && echo "WARNING: wipeout_pc appeared"
  rs=$(cat $OUTD/rec-start.txt); rep=$(grep -m1 "pad replay of" $G | cut -c1-12)
  o=$(python3 -I -c "import sys,datetime;rs,rep=float('$rs'),'$rep';h,m,s=rep.split(':');t=datetime.datetime.fromtimestamp(rs);print(round(int(h)*3600+int(m)*60+float(s)-(t.hour*3600+t.minute*60+t.second+t.microsecond/1e6),2))")
  echo $o > $OUTD/offset.txt
  ffmpeg -hide_banner -nostdin -loglevel error -y -ss $(python3 -c "print($o+$CUT)") -t $DUR -i $W/$NAME.mkv -c:v libx264 -crf 10 -preset fast -pix_fmt yuv420p $OUTD/$NAME-countdown.mp4
  ffmpeg -hide_banner -nostdin -loglevel error -y -ss $(python3 -c "print($o+$CUT+2.1)") -i $W/$NAME.mkv -frames:v 1 $OUTD/shipframe.png
  mkdir -p $OUTD/intro; ffmpeg -hide_banner -nostdin -loglevel error -y -ss $(python3 -c "print($o+$CUT-10.4)") -t 12 -i $W/$NAME.mkv -vf fps=2 $OUTD/intro/f%02d.png
  [ -s $OUTD/$NAME-countdown.mp4 ] && rm -f $W/$NAME.mkv
  echo "  $NAME status=$status offset=$o patch=$(grep -c 'Engine light' $G) $(grep -m1 'writes from' $G | cut -c1-200) | out: $(grep -m1 'Output:' $G | cut -c1-120)"
  sleep 8
done
echo "LAUNCHES DONE"
