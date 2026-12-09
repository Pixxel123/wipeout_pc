# Engine light steady: Deck picture test, 2026-12-08

Build: stock77 (old data folder; game.log "Output:" = `.local/share/gow3/out`, no `wipeout_pc`). Route
moa_therma_test-go, countdown clip 5 s (frames 0-124 measured), spot 40x20 at (140,380), 60 fps x11grab.
Chain: `deck-scripts/chain.sh` (chain logs `runs/chain-1.out`, `runs/chain-2.out`), measure: `deck-scripts/measure.py`.

## Result: NO STRONG START was recorded, so the question is not answered
Radius 2.0 ship ahead-left (EG-X, flame ship) never stood there in 7 v2 steady starts or 4 ON starts. Ship names
below are read from the pictures (`runs/ships-*.png`); only EG-X and the flame ship are known Radius 2.0 from
the 2026-12-07 data. v2e (orange/yellow, cyan marks) may be a Piranha or AG Systems ship (Radius 2.0): I cannot
confirm it from the picture. If it is, it is one strong v2 start with 0 lit frames; it is NOT counted here.

## Patch versions
- v1 (2 writes, 222 writes in game.log): v1-1, v1-2. Kept, labelled v1, not counted. The coordinator replaced
  the file with v2 (1 write, 221 writes in game.log, "Test - Engine light steady" in the log) while v1-2 had run.
- v2: v2a-v2g, 7 starts (the cap). ON: o1-o4 (4 starts, the cap).

## Per clip (frames 0-124; lit = blue excess more than 10 above the clip median)
| Clip | Patch | Ship ahead-left | Strong | Lit | Largest excess | Spot median RGB | Spot blue excess median (min / max) |
| --- | --- | --- | --- | --- | --- | --- | --- |
| o1 | ON | yellow and black | no | 0 | 1.6 | 112,105,97 | -12.0 (-14.1 / -10.4) |
| o2 | ON | blue and white | no | 0 | 0.8 | 117,108,99 | -13.9 (-15.4 / -13.0) |
| o3 | ON | blue and yellow | no | 0 | 0.6 | 122,112,102 | -15.0 (-16.1 / -14.4) |
| o4 | ON | grey camouflage | no | 0 | 1.1 | 110,104,96 | -11.5 (-13.1 / -10.4) |
| v1-1 | v1 | purple | no | 0 | 1.6 | 118,110,100 | -14.1 (-15.6 / -12.5) |
| v1-2 | v1 | red and white | no | 0 | 1.2 | 116,108,98 | -13.6 (-16.6 / -12.4) |
| v2a | v2 | brown camouflage | no | 0 | 2.1 | 114,106,98 | -12.4 (-13.0 / -10.3) |
| v2b | v2 | purple and white | no | 0 | 0.7 | 100,96,89 | -8.8 (-10.8 / -8.1) |
| v2c | v2 | purple and white | no | 0 | 1.1 | 101,97,90 | -8.9 (-10.0 / -7.8) |
| v2d | v2 | blue and white | no | 0 | 1.2 | 117,108,99 | -14.1 (-15.9 / -12.9) |
| v2e | v2 | orange and yellow | unsure | 0 | 1.2 | 126,116,106 | -15.8 (-17.1 / -14.6) |
| v2f | v2 | green | no | 0 | 1.4 | 132,121,110 | -15.9 (-16.9 / -14.5) |
| v2g | v2 | black and red | no | 0 | 1.7 | 118,110,101 | -13.5 (-16.2 / -11.8) |

Steady clips show no flash (0 lit in all 9), but so do all four ON clips, because no strong ship was present;
this is no evidence for the patch. Steady level against ON: the pad under a non-strong ship has blue excess
-8.8 to -15.9 (v2) against -11.5 to -15.0 (ON); no steady tint can be read under a strong ship. Light-off
reference `[108-137, 103-127, 96-116]` is the same range as these spots (100-132, 96-121, 89-110).

## Flame sprite check (v2, brief addition)
Box 90x45 at (595,575) on the player's ship engine glow, per-frame luma, frames 0-124:
ON o1-o4 sd 4.4-5.7 (range 99-135); v2a-v2g sd 3.4-6.3 (range 103-140). The flame still changes frame to frame
as in ON. (v1-1, v1-2 sd 10.6 and 12.1: clip window differs in time, not read as a patch effect.)
Picture: `runs/flame-v2a-vs-o3.png` (v2a left, ON o3 right, 4x).

## Pictures
`runs/<clip>/shipframe.png` (full frame at route 52.5 s), `runs/<clip>/intro/f*.png` (1 per second, route
40-52 s, includes the grid close-up), `runs/ships-*.png` (ahead-left ship crops, 2x). No strong-start
pictures (none exist). Clips `runs/<clip>/<clip>-countdown.mp4` (v1: s1-/s2-countdown.mp4), game.log,
patch_status.json.

## Notes
- Starts take about 1.5 min; 11 starts (13 in total with v1) all status ok.
- Save md5 proof: the chain hash (en_US sort) was ab0eac4e... before and after; a hash from a plain ssh shell
  uses another sort order (53b8abaa...); with LC_ALL=en_US.UTF-8 it gives ab0eac4e again. Same files.
- Not done: a strong start. Next step: more starts (probability seems about 1 in 8 per start) or force the
  ship, which this rig cannot do.

## Deterministic test (flicker2 / steady2)
Chain: `deck-scripts/chain-det.sh` (mode = patch file name), measure `deck-scripts/measure2.py` + `measure-all.sh`.
Raw: `runs/det/` (clips, logs, `measure.txt`, `chain-3.out`, `pics/`). Order F1, S1, S2, F2; all status ok;
every log: 221 writes and "Test - Engine light flicker2" / "steady2".
Spots (1280x800 clip, frames 0-124): A (140,380) 40x20 old spot; B (590,640) 40x20 pad behind the PLAYER's
ship (EG-X, same in every clip); C (620,332) 40x20 pad behind the ship ahead (centre-right, a different
rival each clip, so C and A depend on which rival stood there). Lit = blue excess more than 10 above the clip
median. Columns: lit / largest excess / median RGB / blue excess median [min,max]. Dark Q = median of the
lowest-quartile (by luma) frames.

| Clip | A | B | C |
| --- | --- | --- | --- |
| F1 | 0 / 2.0 / 115,108,99 / -12.7 [-14.8,-10.7] | 11 / 57.0 / 143,145,143 / -0.8 [-3.0,56.1] | 45 / 67.2 / 92,99,95 / 0.4 [-0.6,67.6] |
| F2 | 0 / 2.9 / 121,112,102 / -14.5 [-16.0,-11.6] | 17 / 62.1 / 139,143,141 / 1.5 [-2.5,63.5] | 24 / 61.5 / 91,97,95 / 0.5 [-0.5,62.0] |
| S1 | 0 / 1.2 / 100,96,89 / -8.6 [-10.2,-7.4] | 0 / 3.1 / 142,144,142 / -1.1 [-2.3,2.0] | 0 / 1.1 / 92,98,94 / -0.6 [-1.1,0.5] |
| S2 | 0 / 1.3 / 114,106,98 / -12.4 [-13.6,-11.1] | 0 / 1.5 / 135,140,139 / 1.4 [-5.7,2.9] | 0 / 0.8 / 88,94,92 / 0.7 [0.0,1.5] |

Steady tint (c): S pad blue excess at A is -8.6 / -12.4; the v2 clips (last chain, steady, same spot) give
-8.8 to -15.9, the ON clips -11.5 to -15.0: no tint difference at A. At B the S clips' median blue excess
(-1.1, 1.4) equals the F clips' DARK-frame medians (-0.3 / 2.2 in F1 / F2 dark quartile) and the ON clips'
dark quartiles (0.7-2.5): the steady light leaves the pad at the dark-frame level, no steady tint. At C
likewise (S 0.7 and -0.6 against F dark 0.1 / 0.1). In absolute terms: no visible steady tint under any ship at reach 2.0.
Reading: F clips flash at B and C (11-45 lit of 125 = 9-36 %, largest excess 57-67), S clips have 0 lit and
flat lines (blue excess spread under 9 at B, under 2.2 at C). MET at B and C. NOT MET at A: F1 and F2 have 0
lit frames at A (the 2026-12-07 strong clips flashed there). The ahead-left ship was not near the spot's pad
or the ship's light does not reach it in these clips; I did not investigate further. S at A flat (as F).
Pictures (`runs/det/pics/`, each with `_grid3x.png`, a 3x crop of x 480-800, y 300-500): S1_f47_steady,
F1_f47_flash (blue pad ahead), F1_f69_dark, o1_f47_ON (last chain). Player's ship rear (3x crop
`_hull3x.png`, bright and dark frame): F1_hull_f32_bright / f100_dark, S1_hull_f13_bright / f117_dark. The
grid-intro close-up frames are in `runs/det/<clip>/intro/` (1 per second); I did not pick one from them.

## Reach cap (rad2 / capf / cap)
Chain: `deck-scripts/chain-det.sh` again; raw `runs/cap/` (`measure.txt`, `chain-4.out`, `pics/`). Order R1 (rad2),
C1 (capf), C2 (capf), R2 (rad2), K1 (cap). All status ok. Writes: rad2 221, capf 224, cap 223 (220 + patch
lines), each log names its patch. No crash, no broken picture on the grid in any frame I viewed (C1 and R1
frames viewed).

| Clip | A lit / max | B lit / max | C lit / max | A median BE |
| --- | --- | --- | --- | --- |
| R1 rad2 | 4 / 27.4 | 12 / 56.7 | 29 / 53.8 | -14.0 |
| R2 rad2 | 6 / 30.0 | 19 / 51.5 | 56 / 63.6 | -14.1 |
| C1 capf | 0 / 2.0 | 0 / 1.9 | 0 / 1.5 | -16.7 |
| C2 capf | 0 / 1.7 | 0 / 2.2 | 0 / 1.1 | -12.7 |
| K1 cap | 0 / 1.0 | 0 / 2.4 | 0 / 1.3 | -14.0 |
| ON o1-o4 (last chain) | 0 | 12, 21, 7, 8 lit (max 23-61) | 0 (no strong rival at C) | -11.5 to -15.0 |

Full RGB and min/max columns: `runs/cap/measure.txt`. Reading: R clips flash like the F clips at B and C (and
at A, weakly, 4-6 lit): MET. C clips have 0 lit at all three spots, flat lines: MET. K1 "looks like an ON
clip": PARTLY. At A and C K1 equals ON (0 lit), but at B (pad behind the player's own EG-X, Radius 2.0) ON
flashes in all four clips (7-21 lit) while K1 has 0: the cap also removes the flash of the player's own
strong light, as it should; the two are not identical there.

Hull glow (the owner's question). Spots on the player's ship (same in all clips): HL (580,548) 16x16 and HR (704,548)
16x16, the red hull left and right of the nozzle, off the flame. Plain luma sd is dominated by the ship's slow
bob, so I report the frame-to-frame second difference (d2 = sd of v[i+1] - 2 v[i] + v[i-1]) of luma (Y) and blue
excess (BE), which is flat for a smooth bob and large for a per-frame flicker. d2Y at HL / HR, d2BE at HL:
- R1 8.5 / 14.7, d2BE 16.4; R2 14.0 / 8.9, 27.4
- C1 8.7 / 8.5, 17.7; C2 6.9 / 9.4, 14.2
- K1 8.7 / 11.6, 18.0
- ON o1 11.0 / 11.8, 20.7; o2 17.6 / 18.6, 36.2; o3 4.9 / 13.9, 9.2; o4 15.6 / 16.4, 30.3
- F1 9.6 / 9.9, 18.7; F2 12.4 / 15.4, 25.1 (flicker2)
- S1 2.0 / 1.8, 3.9; S2 1.5 / 1.6, 2.2; v2 steady clips (last chain) 1.1-2.3 / 2.7-5.4, 1.1-5.4
So the hull flickers in R, C, K1, F and ON at the same order (d2Y 5-19), and is flat only in the steady clips
(d2Y under 2.4 at HL, under 5.4 at HR). C keeps the hull flicker: its d2Y (6.9-9.4) is inside the ON/R range
but at its lower half (ON median about 13, R about 12); with 2 clips per patch and ON values from 4.9 to 18.6 I cannot
call that a real reduction. K1 (8.7 / 11.6) is inside the ON range. The flicker is the light's random range (the
steady-form clips, which keep the sprite random, are flat). Caveat: the ship bobs and the spot's content moves,
so absolute sd/min/max (in measure.txt) are not usable; only d2 is. Grid-intro close-up not used.
Pictures (`runs/cap/pics/`, with `_grid3x.png` crops): C1_f47, R1_f42_flash (blue pad ahead); player's ship
rear, bright and dark, with `_hull3x.png`: R1_hull_f81_bright / f122_dark, C1_hull_f19_bright / f84_dark. Bright and dark are
chosen by hull luma, which includes bob.

Anything that went wrong: nothing failed. Spot A did not flash in F clips (see above). My first save hash
differed only by sort locale (see above).

## Corrected cap (cap2 / cap2f)
Chain: `deck-scripts/chain-det2.sh` (step NAME:MODE[:route[:cutstart[:seconds]]]), `measure-q.sh`. Raw: `runs/cap2/`
(`measure-moa.txt`, `measure-q.txt`, `measure-q-pair2.txt`, `chain-5/6/7.out`, `pics/`, `qfirst/` = two Q pairs
with a worse cut, kept). Writes and patch name checked in every log: D1, D2 cap2f 225; R3 rad2 221; K2 cap2 224; QK cap2
224; QON 220. No crash, no hang, no broken picture (viewed D1, R3, Q frames).

### Moa Therma (spots as in "Reach cap": A (140,380), B (590,640), C (620,332), hull HL (580,548), HR (704,548))
| Clip | A lit/max | B lit/max | C lit/max | hull d2Y HL / HR | hull d2BE HL |
| --- | --- | --- | --- | --- | --- |
| D1 cap2f | 0 / 2.0 | 0 / 1.1 | 0 / 0.5 | 9.8 / 7.7 | 19.4 |
| D2 cap2f | 0 / 1.0 | 0 / 1.6 | 0 / 0.8 | 10.9 / 10.4 | 22.2 |
| R3 rad2 | 10 / 35.7 | 9 / 48.0 | 33 / 57.1 | 7.7 / 10.1 | 14.1 |
| K2 cap2 | 0 / 1.7 | 0 / 9.4 | 0 / 0.5 | 6.5 / 8.0 | 14.2 |
Expected and met: D clips 0 lit at all spots with flat pad lines (blue excess spread under 2.8 at A, B, C); R3 flashes
(A, B, C); K2 has 0 lit at B. Detail on K2 at B: the largest excess is 9.4 (below the lit threshold 10); 8 of 125 frames are
more than 5 above the median, against 2.4 in K1 and 1.1-1.6 in D. ON clips had 23-61 at B. Source not found (a small
residual, not a flash). Hull d2Y: D 7.7-10.9, K2 6.5 / 8.0, R3 7.7 / 10.1; earlier ON 4.9-17.6 (HL) and 11.8-18.6 (HR),
earlier R/F 8.5-15.4: D and K2 are inside the combined range, at its low end for HR (7.7-10.4 against ON 11.8-18.6;
with 2-4 clips per kind I cannot call that a reduction). The hull still flickers (steady clips are 1.5-5).

### Queens Mall (2048 event)
Route `~/diag/routes/w2048_tower-go.pad` (2048 track select Right x4; memory note queens-mall-preload: this is the game's
Queens Mall). It is a 2048 event: the loading screen in the intro frames reads "QUEENS MALL" with the 2048 barrel-roll tip,
the game is the Feisar 2048-era ship (FEISAR plate, yellow hull), the track is the 2048 mall (the HUD is the 2048 one).
The flyby before the grid lasts 2.7 s longer or shorter per start, so a fixed cut missed the grid in two pairs (kept in
`qfirst/`). The final pair (QON3, QK3) was recorded 14 s from route 49.5 s; the window used is 125 frames from 60
frames after the HUD appears (frames 220-344 of QON3, 100-224 of QK3; `*-win-countdown.mp4`). Race clock 0.00.0 in both.
Spots (1280x800): P pad behind the player's ship (620,722) 40x20, HL (565,625) and HR (705,625) 16x16 (the tail light glow of
the hull). P median RGB, blue excess:
| Clip | P RGB | P blue excess [min,max] | hull d2Y HL / HR |
| --- | --- | --- | --- |
| QON3 | 58,39,21 | -26.2 [-33.4,-21.5] | 4.6 / 4.8 |
| QK3 (cap2) | 58,35,12 | -32.0 [-36.4,-26.8] | 3.6 / 3.2 |
| QON2 (earlier pair, window frames 160-284) | 61,39,17 | -32.2 [-35.8,-28.7] | 2.3 / 1.2 |
| QK2 (earlier pair, window 60-184) | 61,40,21 | -32.0 [-36.8,-24.2] | 4.0 / 2.4 |
Reading: no difference beyond the run-to-run spread. The spread, from the two ON clips: R 58-61, G 39, B 17-21 (so up to
4 in B) and blue excess -26 to -32; the cap clips (58-61, 35-40, 12-21) sit inside it. Hull d2Y varies 1.2-4.8 across the
four clips whatever the patch (the hull spot moves with the hover, absolute levels of RGB move 120-200 in R), so the Q hull
measure is weak; Q-K is not outside Q-ON there either. Only two pairs and the same-patch spread is as large as the
ON/cap gap, so a small effect (under about 10 in B at the pad) cannot be excluded. No dim red pool difference was seen.
Pictures (`runs/cap2/pics/`, `_grid3x.png` = 3x crop): D1_f47 and R3_f65_flash (blue pad ahead in R3, not in D1);
QON3_f60 and QK3_f60 (crop is the lower part of the ship and the pad).
Anything that went wrong: the Q cut (above), repeated 3 times; each recording rerun cost 2 starts. Nothing else.

## Data change (Radius 2.0 -> 1.0 in the game files)
Method: copy `~/diag/.stock77-el` of stock77 (hidden, deleted after), `deck-scripts/apply-eltest.py` run on the copy's
`usr/share/gow3/scripts/menu_patches.py` ("applied"); `deck-scripts/chain-det3.sh` (step field 6 = build folder), mods dir
empty in every start (mode "on"), route moa_therma_test-go, same spots. md5 of stock77's menu_patches.py before and after:
see the end of this section (it must be equal). Raw: `runs/data/` (E1, E2, N5, N6 clips, logs, `hull-table.txt`,
`pics/`, chain-9/10.out; `E1-norec` = first E1 start, no recording, see below).
Log checks, per start: E1 and E2 each have "EL TEST: 4 engine light data changes", "Menu: Eliminator target up to 2000
(5 sliders)", and "file patch ... applies" for data09 @0x15826e and data01 @0x1dd5ac937, 0x1ef2f61b5, 0x179c19ebc, 0x12824f20c;
no "skipped"; writes 220. N5, N6: no EL TEST line, 220 writes. No wipeout_pc, "Output:" = .local/share/gow3/out.

### Pad spots (lit frames of 125 / largest excess)
| Clip | A | B (player's own EG-X pad) | C |
| --- | --- | --- | --- |
| E1 (data change) | 0 / 2.0 | 0 / 3.0 | 0 / 0.7 |
| E2 (data change) | 0 / 0.9 | 0 / 1.4 | 0 / 0.8 |
| N5 (stock77) | 0 / 2.2 | 21 / 56.9 | 0 / 1.0 |
| N6 (stock77) | 0 / 1.3 | 16 / 51.4 | 0 / 0.8 |
| o1-o4 (kept) | 0 / <=1.6 | 12 / 42.9, 21 / 61.0, 7 / 23.0, 8 / 56.2 | 0 / <=0.7 |
| K1 cap, K2 cap2 (kept) | 0 | 0 / 2.4, 0 / 9.4 | 0 |
Expected and met: B flashes in all 6 unpatched clips (7-21 lit) and in none of E1/E2 (0 lit, flat: blue excess spread
-4.2..2.2 and -0.6..2.8). So the game read the changed bytes (the picture proves it, not only the "applies" lines).
A and C are flat in every clip: no strong rival stood there (see rivals).

### Player's hull glow (HL (580,548), HR (704,548), 16x16, frames 0-124; luma / blue excess; `runs/data/hull-table.txt`)
| Clip | HL mean / p95 / min | HL BE | HL d2Y | HR mean / p95 / min | HR BE | HR d2Y |
| --- | --- | --- | --- | --- | --- | --- |
| E1 | 44.4 / 66.2 / 25.9 | -13.5 | 5.4 | 57.9 / 84.0 / 37.3 | -41.4 | 6.2 |
| E2 | 61.8 / 71.0 / 51.0 | -25.5 | 8.0 | 43.3 / 60.4 / 27.7 | -16.2 | 7.9 |
| N5 | 63.1 / 80.1 / 40.9 | -6.3 | 12.7 | 111.2 / 224.5 / 30.7 | -71.3 | 16.2 |
| N6 | 43.6 / 77.1 / 15.1 | 1.0 | 10.6 | 102.2 / 165.2 / 45.1 | -66.3 | 17.1 |
| o1 | 43.0 / 58.5 / 27.3 | -4.4 | 11.0 | 44.3 / 93.8 / 18.0 | -18.6 | 11.8 |
| o2 | 76.2 / 89.4 / 57.4 | -0.6 | 17.6 | 85.7 / 157.4 / 33.3 | -52.4 | 18.6 |
| o3 | 23.9 / 33.4 / 6.9 | -2.4 | 4.9 | 59.2 / 102.8 / 26.7 | -32.7 | 13.9 |
| o4 | 59.4 / 74.3 / 35.8 | -0.1 | 15.6 | 65.3 / 126.7 / 32.7 | -27.0 | 16.4 |
| K1 (cap) | 49.7 / 68.0 / 29.5 | -3.3 | 8.7 | 85.1 / 130.8 / 42.9 | -50.2 | 11.6 |
| K2 (cap2) | 59.9 / 82.6 / 42.1 | -2.9 | 6.5 | 188.8 / 227.4 / 94.6 | -146.2 | 8.0 |
What the numbers show: calmer: d2Y of E1/E2 is 5.4-8.0 at both spots, against 10.6-17.1 in N5/N6, 4.9-18.6 in the earlier ON
clips and 6.5-11.6 in the cap clips. E is at the low end of ON and about the level of the cap. It is not flat (steady clips are
1.5-5): a flicker stays. Dimmer: not readable. Mean/p95/min luma depend on where the hover puts the hull under the spot (K2 HR sits on
the yellow wing: 189), the spread of mean luma among the six unpatched clips is 24-111, and E's 43-62 is inside it. The
blue excess of the hull is not readable either (spread of the unpatched clips -0.6..-6 at HL). With 2 data clips against 6
unpatched clips I read: Radius 1.0 flickers the hull less than unpatched (d2 about 40-50 % lower than the N median 12.7-17), about
as much as the cap, and I cannot show a brightness drop. Pictures: `runs/data/pics/` E1_f114_bright, E1_f71_dark, N5_f117_bright,
N5_f46_dark (each full frame + `_hull3x.png`; bright/dark by summed HL+HR luma, includes hover).

### Rivals (`runs/data/pics/rivals_ahead.png`: rows E1 E2 N5 N6 o1 o2 o3 o4 K1 K2; crop of the two grid places ahead of the player)
Rivals are random per start. The nearest place ahead-left held: E1 orange/yellow, E2 green, N5 purple/white, N6 blue/yellow, o1 yellow,
o2 blue/white, o3 blue/yellow, o4 grey camouflage, K1 blue/yellow, K2 blue/orange. The place ahead-centre held a dark ship in all ten
clips. No EG-X, Piranha or flame ship in any of the ten (A and C flat). So the test says nothing about rival lights, only about the
player's own EG-X.

Went wrong: my first E1 start was aborted by me (wrong step order, restarted) and its leftover recording file made the next E1
produce no clip (ffmpeg refused to overwrite); E1 was run again (the second E1 is the kept clip, offset 9.06); both E1 logs show the
same four changes. Nothing else.
stock77 menu_patches.py md5 before and after: e8af0f1826b01fd0aa9b6b75962d198b both (equal). The copy's file was d7e943303ce7cd5c880f17a3b5422b4e.

## Data change, the port's own script
Copy `~/diag/.stock77-el` (contents of stock77), its `scripts/menu_patches.py` replaced by
`scripts/menu_patches.py` (md5 fa3aa7ca9d6e0c503676fd47952ec22a here and on the Deck); no apply-eltest.
Chain `chain-det3.sh`, route moa_therma_test-go, mods dir empty. Raw: `runs/data-final/` (F1, F2 clips, logs, chain.out).
Log lines in both F1 and F2 (exact): "Menu: Eliminator target up to 2000 (1 slider)", "Ships: engine light radius 2.0 read as 1.0
(4 files)", "Patches: CUSA07671; 220 writes ...", "Runtime: file patch /app0/data09.psarc @0x15826e applies" and data01
@0x1dd5ac937, @0x1ef2f61b5, @0x179c19ebc, @0x12824f20c, each "applies"; no "file patch ... skipped" line (two unrelated
"Patches: ... not available for this game build: skipped" lines exist in every build's log).
| Clip | A lit / max | B lit / max | C lit / max | hull d2Y HL / HR |
| --- | --- | --- | --- | --- |
| F1 | 0 / 1.1 | 0 / 6.2 | 0 / 0.6 | 6.7 / 7.9 |
| F2 | 0 / 1.6 | 0 / 1.5 | 0 / 0.8 | 4.1 / 3.9 |
B did not flash (as E1, E2); F1's largest B excess 6.2 is below the lit threshold 10. Hull d2Y is in the E1/E2 range (5.4-8.0),
F2 slightly lower. cockpit-tint.py:
F1         frames 125  median  -38.4  p95  -34.9  max  -34.6  frames more than 8 above the median:   0  more than 15:   0
F2         frames 125  median  -33.0  p95  -31.4  max  -31.2  frames more than 8 above the median:   0  more than 15:   0

## Play build check (combined-g3-light)
Build `~/Games/Wipeout Omega/combined-g3-light/wipeout-x86_64.AppImage` (md5 f0c1e6037bd3c34ac40e778a55ff6503, 111,786,488 B), started as the
file itself (`<AppImage> --play`, FUSE mount worked, no error), `GOW3_DATA_DIR=$HOME/.local/share/gow3`, `chain-det4.sh`, route
moa_therma_test-go, mods dir empty, empty test store. `combined-g3` untouched: md5 2e08d0204130318f5e3252e1af120801, 111,790,584 B.
Raw: `runs/play-build/` (G1, G2 logs, G2 clip 16 s from route 49.5 s).
Both logs (G1 13:02:52, G2 13:04:49), exact: "Output: /home/deck/.local/share/gow3/out" (data folder = gow3, no wipeout_pc created);
"Ships: engine light radius 2.0 read as 1.0 (4 files)"; "Patches: CUSA07671; 220 writes ..."; "Runtime: file patch /app0/data09.psarc @0x15826e applies"
and data01 @0x1dd5ac937, @0x1ef2f61b5, @0x179c19ebc, @0x12824f20c all "applies"; no "file patch ... skipped".
First start G1 (empty store): "Precompile boot: 3530 entries, 3525 translated ... 3837 ms" and "pipelines: 3525 built, 0 dropped, 0 failed, on 7
workers in 4987 ms, 8838 ms since the start" = the blocking shader build took 8.8 s; the replay then ran and finished (status ok, offset 19.99 s).
G2 (later start): replay of 19 samples finished, status ok, offset 10.1 s; framing the same as on stock77, the grid is in frames 0-300.
G2 measures (frames 0-124): A 0 lit / 1.6, B 0 lit / 1.4, C 0 lit / 0.7; hull d2Y HL / HR 7.5 / 7.0.
cockpit-tint.py: G2         frames 125  median  -37.3  p95  -35.3  max  -35.1  frames more than 8 above the median:   0  more than 15:   0
Rival ahead-left in G2: red and yellow. gow3.desktop (not edited): Exec="/home/deck/Games/Wipeout Omega/combined-g3-light/wipeout-x86_64.AppImage",
file time Dec 8 13:02.

## Amphiseum (fly-by and countdown)
Route `~/diag/routes/amphiseum_test-go.pad` (the one the 2026-12-08 cold-cache test used; marks countdown_ms 53848). Builds: U = stock77,
P = hidden copy of stock77 with the port's menu_patches.py (md5 fa3aa7ca9d6e0c503676fd47952ec22a); stock77's md5 e8af0f1826b01fd0aa9b6b75962d198b before and
after. Order U1, P1, U2, P2, all status ok. Log checks: P1, P2 each have the "Ships: engine light radius 2.0 read as 1.0 (4 files)" line, four data01 "applies" lines, no
"skipped", 220 writes; U1, U2 have neither line. Raw: `runs/amphiseum/` (wide 30-s clips cut from route 36 s in `<n>/<n>-countdown.mp4`, `U1-flyby.mp4` etc. (12 s before to 5 s after
the HUD), `<n>/<n>-grid.mp4`, `flash-measure.txt`, `grid-measure.txt`, `*.counts.txt` per-frame counts, `pics/`).
Cut: the race HUD frame is found per clip (lap panel blue box bottom-left AND the yellow position digit top-right, 30 frames in a row; script `hud-frame.py`):
U1 948, P1 932, U2 878, P2 929 (60 fps frames of the wide clip). Fly-by clips = HUD-720 .. HUD+300; grid clips = HUD+60 .. HUD+185 (125 frames, camera fixed).
Scripts: `deck-scripts/hud-frame.py`, `amph-prep.sh`, `blue-count.py`. (My first HUD detector fired on a green fly-by wall in P2; replaced, all clips re-cut.)

### 1. Countdown part (player's EG-X, camera fixed; framing identical to Moa Therma so the spots hold: B (590,640), cockpit box (615,435))
| Clip | B lit / largest excess | cockpit-tint.py |
| --- | --- | --- |
| U1 | 0 / 2.6 | U1         frames 125  median    0.0  p95   36.6  max   38.8  frames more than 8 above the median:  40  more than 15:  33 |
| P1 | 0 / 2.3 | P1         frames 125  median   -1.7  p95    0.6  max    0.8  frames more than 8 above the median:   0  more than 15:   0 |
| U2 | 0 / 1.8 | U2         frames 125  median   -0.9  p95   28.0  max   28.7  frames more than 8 above the median:  48  more than 15:  39 |
| P2 | 0 / 2.7 | P2         frames 125  median   -1.6  p95   -0.6  max   -0.4  frames more than 8 above the median:   0  more than 15:   0 |
Pad spot B does NOT flash on Amphiseum in any clip (also not in U1, U2: the pad behind the player is brighter here, RGB about 165-175). The measure that shows the player's
light is the cockpit panel: flickers blue in 40 and 48 of 125 frames (p95 28-37) in the unpatched clips, 0 in both patched clips (spread under 2.5). Hull d2Y (HL / HR): U1 29.3 / 32.2,
U2 22.0 / 43.3 (these spots lie on a lit part of the ship here, not comparable with Moa), P1 4.9 / 22.0, P2 13.8 / 29.4 (in `grid-measure.txt`).
Grid rivals ahead (two places; random per start): U1 yellow/pink/white ship ahead-left, dark ships ahead; P1 purple/white ahead-left, a green/black ship ahead-centre; U2 orange/yellow
ahead-left; P2 blue/white ahead-left. No EG-X or Piranha in the grid places.

### 2. Fly-by part (blue pixel count per frame, B - (R+G)/2 > 60, 1280x800; flash = count above 1.5x median of the 4 neighbours and 2,000 higher; frames before the HUD)
| Clip | flash frames | largest jump (pixels) |
| --- | --- | --- |
| U1 | 66 | 77,963 (frame 689, see below) |
| P1 | 3 | 64,584 (frame 688) |
| U2 | 4 | 6,719 |
| P2 | 3 | 138,135 (frame 689) |
Looking at the strongest frames of U1 (689, 219, 215): frame 689 (and P1 688, P2 689) is NOT a flash: the camera swings over the big blue glass floor, the count changes by tens of thousands
in a pan. The measure also counts that. Frames 219 and 215 ARE the flash: in U1 frames 160-219 the count alternates between about 12,000 and 30,000+ frame to frame (+20,000 pixels), and the pictures show
a blue-lit floor pad under a red and yellow PIRANHA rival (Radius 2.0) on and off (frame 217 dark pad, 219 lit blue: `pics/U1_flyby_f217_dark.png`, `pics/U1_flyby_f219.png`; not the player's ship, a rival).
So in this measure the real flash shows as a long run of alternating frames, while the single-frame criterion lists the many alternating frames (66) next to the false camera-swing ones; the
count of "flash frames" is a mix, read it with the pictures.
Same camera position in P1 (frame 195, `pics/P1_flyby_f195.png`, after the black cut): the rival there is a white/yellow/pink ship, not the Piranha; the pad is dark, counts flat at 12-14k. U2: rival blue/yellow, 4 weak
frames (jumps under 6,700), not looked at in detail beyond frame 133 (no blue pad). So the fly-by shows the flash only in U1, with the Piranha, and the patched clips never had a Piranha at the same place:
the fly-by comparison alone is NOT controlled (rivals random). The controlled evidence is the countdown cockpit measure above (the player's EG-X in every start).
Pictures: `pics/U1_flyby_f219.png` (flash), `pics/U1_flyby_f217_dark.png`, `pics/P1_flyby_f195.png` (same camera), `pics/U2_flyby_f133.png`, grid frames `pics/*_grid_f60.png`.

## Amphiseum, player flies a Piranha (route scouting stopped by the coordinator, no starts run)
Facts only. Scouting with stock77 (4 starts, clips in `runs/amph-piranha/scout/`): S0 = amphiseum_test-go unchanged (menu part), S1 and S2 = same pad file cut after 24.9 s
plus Down presses (S1 12 at 25.4 s + 0.9 s steps, S2 14 at 27.0 s + 1.4 s steps), T4 = full route + 4 Down presses at 25.4, 25.9, 26.4, 26.9 s.
Menu flow seen (route times): main menu, Racebox, game mode, track select (the ten Right presses at 21.6-24.0 s move the track list: Chenghou, Ubermall, The Amphiseum), ship
select from about 24.2 s, loading from about 27.4 s (the cross at 27.358). In S0 the ship select showed the yellow EG-X with the red cursor hex in the middle column, no lock,
"CONFIRM" shown. In S1, S2 and T4 the cursor was already on a locked ship low in the list from the first frame (lock icon, only "BACK" shown), so the Down presses moved over locked
ships (model shown + lock) and no unlocked ship other than the EG-X was reached; the unlocked hexes in the S0 frame are four in the middle column (a blue/white ship above the EG-X, the EG-X, two
near the bottom). Why the cursor differed between S0 and the others is not known (the menu timing is fragile; T4 differs from S0 only by the four inserted presses). No Piranha reached. Scout pad files (zz_*.pad) removed.

### Piranha save runs (the owner's hand-picked save `~/diag/phase0/savedata-piranha-20261208`, hash 8226979b3abf by the en_US find|sort|md5sum|md5sum method; copied in before every start; unchanged route amphiseum_test-go.pad)
V0 (check, stock77, mods empty): the ship-select frame (`runs/amph-piranha/V0_shipselect.png`) shows the team "PIRANHA ADVANCEMENTS" with a red/yellow ship; the grid frame at HUD+90
(`V0_grid.png`, HUD frame 1784 in the 50 s clip from route 22 s) shows a red and yellow Piranha as the player's ship behind the camera, NOT the yellow EG-X of the earlier clips.
Scripts: `chain-det5.sh` (save path changed), `amph-pull.sh`, `behind-count.py`. Clips: wide 30-s `<n>/<n>-countdown.mp4` (cut from route 36 s), `<n>-flyby.mp4` (HUD-720..HUD+300),
`<n>/<n>-grid.mp4` (HUD+60..HUD+185), full grid frame `<n>_grid_f60.png`, `<n>_behind20.png` (grid frames 60-79, crop x360-920 y600-760: the floor behind and beside the ship rear), logs, `chain.out`.
HUD frames: U1 941, P1 941, A1 939, U2 881, P2 945, A2 940, A05 938.
One line per start (status, log checks, what I see on the floor behind the player's Piranha over 20 consecutive grid frames 60-79; the ship's nozzle glow changes between blue and pink-white from frame to frame in all clips, the floor does not):
- U1 stock77: ok; 220 writes; no Ships line, no applies; floor behind the ship: no blue flash, 0 of 20.
- P1 copy: ok; 220 writes; "Ships: engine light radius 2.0 read as 1.0 (4 files)" and 4 data01 "applies" lines; 0 of 20.
- A1 stock77 + rad1.xml: ok; 221 writes; "Test - Engine light rad1"; 0 of 20.
- U2 stock77: ok; 220 writes; none of the P lines; 0 of 20.
- P2 copy: ok; 220 writes; Ships line + 4 applies; 0 of 20.
- A2 stock77 + rad2.xml: ok; 221 writes; "Test - Engine light rad2"; 0 of 20.
- A05 stock77 + rad05.xml: ok; 221 writes; "Test - Engine light rad05"; 0 of 20.
I also computed the mean blue excess of two 80x60 floor strips beside the ship rear for the 20 frames in each clip (L (380,690), R (840,690)): smooth drifts only (changes under 6 over the 20 frames, no
alternating frames) in all seven. No crash, no hang, no broken picture. Fly-by clips were cut but not examined here.

## Amphiseum time trial, the player's Piranha alone
Base save for every start: `~/diag/phase0/savedata-piranha-20261208` (copied in before every start). Route `~/diag/routes/amphiseum_tt-go.pad` on the Deck = `amphiseum_test-go.pad` with ONE Right press added on the game-mode screen
(a Down press at 20100 ms moves from the GAME MODE row to the RACE TYPE row, a Right press at 20450 ms moves Single Race to Time Trial, each released after 150 ms; the original presses from 20939 ms on are shifted by +400 ms).
Scouting (3 starts, T1-T3): T1 (presses 18650-19150 ms) ended on the Race Records screen of the Racebox list; T2 (seven Right presses on the race-type row) ended on the race-type row at Tournament; T3 (the route above) gives: RACEBOX screen with RACE TYPE = TIME TRIAL
(`scout/mode_screen.png`), track list with The Amphiseum, ship select on the red/yellow Piranha, "PIRANHA ADVANCEMENTS" (`scout/ship_select.png`), loading screen "THE AMPHISEUM", then the fly-by, a white cut, the grid with the Piranha alone
(`scout/grid_2160.png`, `grid_2250.png`, `grid_2400.png`: no other ship in view in any of them). Fly-by sheet `scout/flyby6.png` (T3 frames 1100, 1250, 1400, 1550, 1700, 1850). In T3 (60 fps clip cut from route 14 s) the Piranha is in view from clip frame about 1080 to 1620 (camera sweeps over its pad), then a white cut, the track fly-by without a ship (1700-2100), then the grid again from about 2160 (HUD frame 2157).
The Time Trial mode adds no extra screen: the track list follows at once; no lap or class screen. Race-type list order: Single Race, Time Trial, Speed Lap, Eliminator, Zone, Detonator, Tournament.
Race HUD frame detector `deck-scripts/hud-frame-tt.py` (the lap timer box at the bottom left turns blue for 60 frames; the earlier detector needs the position digit, which a time trial does not show).
Starts: chain `chain-det5.sh`, step `NAME:MODE:amphiseum_tt-go:14:62[:copy]`, wide clips `<n>/<n>-countdown.mp4` cut from route 14 s (55-62 s long, HUD frame in the clip below).
Faults in the first run of A1, A07, A05: I wrote MODE as `rad1.xml`; the chain copies `$W/$MODE.xml`, so it looked for `rad1.xml.xml`, `cp` failed, no mod folder content, and the three starts ran unpatched (220 writes, no patch line; chain.out line `cp: cannot stat ...rad1.xml.xml`; `chain-first.out`).
Kept as `A1-nopatch`, `A07-nopatch`, `A05-nopatch` (unpatched starts). Rerun with MODE `rad1`, `rad07`, `rad05`, one chain each, each proven before the next (`chain-A1.out`, `chain-A07.out`, `chain-A05.out`).
HUD frames (clip frame at 60 fps): U1 2159, P1 2159, A1 2163, A07 2162, U2 2159, P2 2159, A05 2164, A1-nopatch 2158, A07-nopatch 2159, A05-nopatch 2159.
One line per start (status; log checks):
- U1 stock77, mods empty: ok; 220 writes; no "engine light radius" line; 0 data01 "applies" lines.
- P1 copy of stock77 + the port's menu_patches.py (md5 fa3aa7ca...), mods empty: ok; 220 writes; "Ships: engine light radius 2.0 read as 1.0 (4 files)" once; 4 data01 "applies" lines.
- A1 stock77 + rad1.xml: ok; 221 writes; "Test - Engine light rad1"; no Ships line, no data01 lines.
- A07 stock77 + rad07.xml: ok; 221 writes; "Test - Engine light rad07"; same.
- U2 stock77, mods empty: ok; 220 writes; none of the lines.
- P2 copy: ok; 220 writes; Ships line once; 4 data01 "applies" lines.
- A05 stock77 + rad05.xml: ok; 221 writes; "Test - Engine light rad05"; same.
- A1-nopatch, A07-nopatch, A05-nopatch: ok; 220 writes; no patch line (unpatched).
End state: stock77 menu_patches.py md5 e8af0f1826b01fd0aa9b6b75962d198b before and after; copy `.stock77-el` deleted; mods dir empty; mods.json edb18daff18690694baea90fd8b061e7; owner store 91585321 B; owner save ab0eac4e60811de0dae61d30f695293c (en_US method), backups 0; driver caches 70729176 / 39832709 / 1310728 / 2207522 B; no wipeout_pc; no lock; nothing running; `~/diag/.steady` deleted; scout routes zz_tt1-3 deleted, only `amphiseum_tt-go.pad` added.

### Shipped form at 0.5 (Q1, Q2)
Copy of stock77 with `menu_patches-0.5.py` (md5 4365c3a6d1d7bcccc24534d54f7fa1d4) as scripts/menu_patches.py, mods empty, route amphiseum_tt-go, base save savedata-piranha-20261208, wide clips cut from route 14 s: `runs/tt-q/Q1`, `Q2` (status ok both; HUD frames Q1 2163, Q2 2164).
Both game.log: "Ships: engine light radius 2.0 read as 0.5 (4 files)", "Patches: CUSA07671; 220 writes", four data01 "applies" lines (@0x1dd5ac937, 1ef2f61b5, 179c19ebc, 12824f20c); `out/file_patches.txt` (read after Q1 and again after Q2): the four data01 lines read 3c5261646975733e322e30663c2f5261646975733e -> 3c5261646975733e302e35663c2f5261646975733e.
End state: stock77 menu_patches.py md5 e8af0f18... before and after, copy deleted, mods empty, mods.json edb18daf..., owner store 91585321 B, owner save ab0eac4e..., backups 0, driver caches 70729176 / 39832709 / 1310728 / 2207522 B, no wipeout_pc, no lock, nothing running, ~/diag/.steady deleted.

## Moa Therma, stock against the 0.5 script (MU1, MQ1, MU2, MQ2)
Route moa_therma_test-go, base save savedata-snapshot-20261123 (the player's EG-X), chain-det5 with that save, step `NAME:on:moa_therma_test-go:32:60[:copy]`, wide clips from route 32 s (loading screen, fly-by, race; 36-43 s), `runs/moa-q/<n>/`. U = stock77, mods empty; Q = copy of stock77 with `menu_patches-0.5.py` (md5 4365c3a6...), mods empty. A first MU1 with cut 40 s started after the loading screen and was discarded (the clip began in the fly-by); the MU1 kept was rerun with cut 32 s.
Proof (game.log): all four 220 writes; MU1, MU2 no "Ships:" line; MQ1, MQ2 "Ships: engine light radius 2.0 read as 0.5 (4 files)" and four data01 "applies" lines. All status ok.
HUD frames (hud-frame.py, clip frame at 60 fps): MU1 934, MQ1 942, MU2 1052, MQ2 1109.
Front of the grid in the fly-by's first shot (as seen, ship at the front pad): MU1 dark green/black ship, no bright accent; MQ1 the same dark green/black ship; MU2 dark ship with pink-white and cream wing tips; MQ2 dark ship with pink wing tips (as MU2).
End state: stock77 menu_patches.py md5 e8af0f18... before and after, copy deleted, mods empty, mods.json edb18daf..., owner store 91585321 B, owner save ab0eac4e..., backups 0, driver caches 70729176 / 39832709 / 1310728 / 2207522 B, no wipeout_pc, no lock, nothing running, ~/diag/.steady deleted.
