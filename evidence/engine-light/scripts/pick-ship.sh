#!/bin/bash
# Hand session on the TEST save: the owner picks a ship in the race setup, the save that results is kept as a
# second base save for the tests. The owner's own save, backups, shader store and driver caches are moved aside
# and restored when the game exits. Build: stock77 (uses ~/.local/share/gow3, no data-folder copy).
set -u
DG=/home/deck/diag; U=/home/deck/.local/share/gow3/user; C=/home/deck/.cache; DATA=/home/deck/.local/share/gow3
MESA="mesa_shader_cache mesa_shader_cache_db mesa_shader_cache_sf radv_builtin_shaders"
SNAP=$DG/phase0/savedata-snapshot-20261123; OUT=$DG/phase0/savedata-piranha-20261208
L=$DG/pick-ship.log; exec >> "$L" 2>&1
echo "== pick-ship $(date '+%F %T')"
pgrep -x gow3-probe >/dev/null && { echo "STOP: a game is running"; exit 1; }
[ -e "$OUT" ] && { echo "STOP: $OUT exists"; exit 1; }
for d in "$U"/cache.bak-* "$U"/savedata.bak-* "$U"/savedata_backups.bak-* "$C"/*.bak-*; do [ -e "$d" ] && { echo "STOP: backup still there: $d"; exit 1; }; done
( set -o noclobber; echo "pick-ship (owner at the Deck)" > $DG/deck-busy ) 2>/dev/null || { echo "STOP: lock held by $(cat $DG/deck-busy)"; exit 1; }
STAMP=pk-$(date +%Y%m%d-%H%M%S)
sum() { (cd "$1" && find . -type f | sort | xargs md5sum | md5sum | cut -c1-12); }
echo "owner store before: $(du -sb $U/cache | cut -f1)  owner save before: $(sum $U/savedata)  mods.json $(md5sum $DATA/mods.json | cut -c1-8)  mods dir [$(ls -A $DATA/mods)]"
restore() {
  rm -rf "$U/cache"; [ -d "$U/cache.bak-$STAMP" ] && mv "$U/cache.bak-$STAMP" "$U/cache"
  rm -rf "$U/savedata" "$U/savedata_backups"
  [ -d "$U/savedata.bak-$STAMP" ] && mv "$U/savedata.bak-$STAMP" "$U/savedata"
  [ -d "$U/savedata_backups.bak-$STAMP" ] && mv "$U/savedata_backups.bak-$STAMP" "$U/savedata_backups"
  for d in $MESA; do rm -rf "$C/$d"; [ -e "$C/$d.bak-$STAMP" ] && mv "$C/$d.bak-$STAMP" "$C/$d"; done
  echo "owner store after: $(du -sb $U/cache | cut -f1)  owner save after: $(sum $U/savedata)  backups $(ls -A $U/savedata_backups | wc -l)  mods.json $(md5sum $DATA/mods.json | cut -c1-8)"
  rm -f $DG/deck-busy; echo "PICK DONE $(date +%T)"
}
trap restore EXIT
trap 'pkill -x gow3-probe; exit 130' INT TERM HUP
mv "$U/cache" "$U/cache.bak-$STAMP"; mv "$U/savedata" "$U/savedata.bak-$STAMP"; mv "$U/savedata_backups" "$U/savedata_backups.bak-$STAMP"
for d in $MESA; do [ -e "$C/$d" ] && mv "$C/$d" "$C/$d.bak-$STAMP"; done
mkdir -p "$U/cache" "$U/savedata_backups"; cp -a "$SNAP" "$U/savedata"
echo "test save in: $(sum $U/savedata) (snapshot $(sum $SNAP))"
export DISPLAY=:0 XAUTHORITY=$(ls /run/user/1000/xauth_* | head -1) PYTHONUNBUFFERED=1
cd "$DG/stock77" && ./AppRun --play > "$DG/pick-ship.game.out" 2>&1
echo "game exited $(date +%T)"
cp -a "$U/savedata" "$OUT" && echo "kept: $OUT $(sum $OUT)"
cp "$U/last_run.log" "$DG/pick-ship.last_run.log" 2>/dev/null
