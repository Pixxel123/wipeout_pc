# Engine light flash: what the game's own code says (2026-12-08)

Sources: the kept decompile `~/Programming/wipeout-game-data/eboot-decompile/functions/` (0x7366c0.c, 0x738a40.c,
0x73e350.c; add 0x1000000 for the 1.07 addresses of the owner's notes), disassembly of the Deck's `out/eboot.elf`
(objdump on the bytes), and the owner's notes `OpenAntiGrav/docs/ghidra/functions/ps4-omega-eu/engine-light.md`.

Read (facts):
1. The flare update (0x017366c0) draws three random numbers per update and stores a vector at flare+0x270:
   x, y = r * 0.4 - 0.2, and w = r * 2 - 1.0, so w is a normalised random value from -1.0 to +1.0
   (0x017384cf vmulss, 0x017384d3 vaddss with the constant -1.0 at 0x01863a20, its only reader).
2. w has two readers. The flare's draw (0x01738a40, line 406 of the decompile) uses
   `... + w * [flare data + 0x1b0]`: the random value is SCALED by a per-flare setting. The light
   (0x0173e350, 0x0173e5a4-0x0173e5ae: vpermilps w, vmulss by calm = 1 - boost blend, vaddss Radius) uses
   `range = Radius + w * calm`: the same value is added UNSCALED to the reach.
3. One code path serves both ship eras. 2048-era ships author Radius 30 (the notes' live read: range 29 to 31),
   so +-1.0 is +-3 %. HD-era ships author Radius 0.7 to 2.0, so +-1.0 is +-50 % to +-140 %, and a light with
   range under 0.01 is not submitted at all (a Radius 1.0 ship's light is fully off on some frames).
4. WipEout HD's own executable uses a jitter of 0.1 for this light (the owner's notes, cross-title section).
5. All of this is in the PS4 executable (1.07), which the port runs unchanged: a PS4 computes the same light
   table. The port adds nothing here (stock and our builds flash at the same rate, 2026-12-07).

Reading (mine, not proven): the size of the flicker on HD-era ships is a mismatch inside the original game
(HD-era data, written for a 0.1 jitter, fed to code that adds a normalised random value sized for the 2048-era
lights), not a design choice for these ships. Intent cannot be proven from the code.

Not read: the name and values of the flare setting at +0x1b0; WipEout 2048's own jitter sizes (its binary is
not on this machine); a real PS4's picture.

Patch consequence: v1 of the test patch zeroed w at its source (0x017384cf + the constant), which would also
freeze the flare sprite's flicker. v2 (`steady.xml`) changes only the light: `vmulss xmm4,xmm4,xmm6` at
0x0173e5aa becomes `vxorps xmm4,xmm4,xmm4`, one write, pattern unique in the file. An HD-sized flicker
(w * 0.1) does not fit in the 14 bytes of that sequence; it would need a code cave.

## 2026-12-08 later: owner's constraint and the reach cap
Owner: "I don't want to affect the engine glow/flickers around the back of the ship". The steady form makes the
glow on the hull constant, so it is dropped as the fix. Candidate: limit the reach, keep the random part:
`range = min(Radius + w * calm, 2.0)`. Ships with Radius 1.0 or less never exceed 2.0, so they are unchanged;
Radius 2.0 ships still flicker between 1.0 and 2.0. Why 2.0: standard ships reach 2.0 and showed 0 lit pad frames
(2026-12-07 clips on1, on3); the strong clips' 21-38 % lit frames put the pad's threshold near 2.2-2.6 (inferred).
Code: no room in place (the sequence is 14 bytes and a memory vminss is 8), no padding run in the image is longer
than 16 bytes, FMA is not safe on older CPUs. So `cap.xml` uses the two padding runs before the function
(15 bytes at 0x0173e341: the moved `vmovups xmm7,[r12+0x270]` + jmp back; 13 bytes at 0x0173e293: the new
`vminss xmm4,xmm4,[2.0 at 0x0186315c]` + jmp back) and re-lays the 34 bytes at 0x0173e590 with the two jumps.
Checked: both runs follow a `ret`, no branch of the function targets the inside of the re-laid bytes, vminss
does not change the flags the later `jbe` reads, disassembly of the patched bytes is as intended, all patterns
unique. Test variants: `capf.xml` (cap + every Radius read as 2.0), `rad2.xml` (every Radius read as 2.0).
Simpler alternatives not taken: Radius 2.0 -> 1.0 for the four strong ships (data or one cave; they would then
glow like standard ships), cap at the authored Radius (halves every ship's peaks).

## 2026-12-08: first cap test, a flaw, and cap2
Deck result (results.md, sections "Deterministic test" and "Reach cap"; recounted pictures looked at by me):
with every Radius read as 2.0 the pads behind the player's ship and the ship ahead flash (rad2: 12-19 and 29-56
lit frames of 125; flicker2 the same order); with the cap 0 lit frames at every spot (capf C1, C2; cap K1);
a steady 2.0 shows no tint on the pads. Hull beside the nozzle, frame-to-frame second difference of luma: ON
4.9-18.6, rad2 8.5-14.7, capf 6.9-9.4, cap 8.7-11.6, steady 1.5-2.0. So the cap keeps a hull flicker; on
strong-light ships it is in the lower half of the ON range (two clips each: a reduction is likely by
construction, half of the draws sit at the cap, but not shown by these numbers). The player's own ship on that
save is an EG-X (Radius 2.0): unpatched its pad flashed in 4 of 4 clips.
FLAW found by me after the run: cap.xml limits every ship to 2.0, and 2048-era ships author Radius 30. Corrected:
`cap2.xml`, range = min(Radius + w * calm, max(Radius, 2.0)): `vmaxss xmm0,xmm0,[2.0]` in the 13-byte run,
`vminss xmm4,xmm4,xmm0` in a third padding run (0x017425f1, 15 bytes, after a ret); xmm0 (Radius) is dead after
the add (overwritten at 0x0173e5cd before any read), xmm6 is NOT free (read at 0x0173e5de), so no register 2.0.
Four writes. Test forms `cap2f.xml`, `rad2.xml`. `cap.xml` / `capf.xml` moved to `superseded/`.
Picture for the owner: `cap-before-after.png` (from the first cap test).

## 2026-12-08: cap2 result (results.md "Corrected cap"; Deck end state checked by me)
Moa Therma, 125 frames a clip: cap2f D1, D2: 0 lit frames at the three pad spots (largest excess 0.5-2.0); rad2 R3
flashes (10 / 9 / 33 lit); cap2 alone K2: 0 lit at the pad behind the player's EG-X (unpatched ON clips: 7-21 lit),
with a small residual there (largest excess 9.4, 8 frames more than 5 above the median; source not found; below
the flash threshold of 10; flashes are 23-61). Hull d2 luma: cap2f 7.7-10.9, cap2 6.5 / 8.0, rad2 7.7 / 10.1,
ON 4.9-18.6: the hull still flickers (steady 1.5-2.0); on strong-light ships the right-hand spot is below the ON
range (7.7-10.4 against 11.8-18.6), so a reduction there is likely. Queens Mall (2048 event, Feisar 2048):
cap2 against ON: pad behind the player R 58-61, G 35-40, B 12-21 against R 58-61, G 39, B 17-21; hull d2
1.2-4.8 in all: no difference beyond the spread of two pairs (a small one is not excluded by the data; by the
code the reach goes from 29-31 to 29-30). No crash, hang or broken picture in 8 starts; writes 224 (cap2).
NOT tested: in a race (boosting changes the light's colour and removes the random part), other tracks, the
grid intro close-up, split screen, VR, the 1.00 game without the 1.07 update (patterns would have to match).

## 2026-12-08: corrections after review
- The 13-byte padding run at 0x0173e293 follows `ret; call 0x01800910`, not a bare `ret`. The call is the
  stack-check failure stub that many functions end with (it does not return), so the run is still unreachable.
- Hull flicker, pooled for the player's EG-X (the light is the same in ON, rad2 and flicker2 clips, and the same
  capped light in cap, capf, cap2, cap2f): uncapped 9 clips, capped 6 clips. Left spot median 11.0 against 8.7,
  right spot 13.9 against 9.0 (steady floor about 2). So the cap DOES reduce the rear flicker on Radius 2.0
  ships, by about a quarter to 40 % on this measure: the flicker goes on, its bright peaks are clipped.
- The owner's Amphiseum fly-by sighting was not reproduced; the 2.0 limit is checked on the Moa Therma countdown
  only. The K2 residual (9.4) is one clip, unexplained.
- If the mod goes on the owner's Deck: check the patch line and write count in the first game.log of the play
  build (all tests ran on stock77), and move the mod aside in every later test chain.

## 2026-12-08: data change (owner's option 2) and a correction on the hull
Files: all 66 EngineLightData.xml are stored uncompressed (scan: job tmp `elight/scan.py`; data00 2048 ships 3.0 / 30,
data01 + data03 hdships, data08 VR ships). Radius 2.0: egx @0x1dd5ac8df, egx_c1 + egx_n1 @0x1ef2f615e, piranha (3 names)
@0x179c19e64, ag_systems_c1 + n1 @0x12824f1b6 (data01.psarc; 4 distinct entries). Above 1.0 and not changed: zone 1.8,
goteki_c1 1.5, auricom_c1 / n1 1.5, mirage_c1 / n1 1.3. Test form: `deck-scripts/apply-eltest.py` on a copy of stock77's
menu_patches.py (`<Radius>2.0f` -> `<Radius>1.0f`, 4 lines; 5 of the runtime's 8 slots with the Eliminator line).
Deck result (results.md "Data change"; end state and stock77 md5 e8af0f18 checked by me): E1, E2 0 lit frames at the
player's pad (N5, N6 unpatched: 21 and 16 lit), four "applies" lines, 220 writes. Hull beside the nozzle d2: E 5.4-8.0,
unpatched 4.9-18.6, cap 6.5-11.6. Mean brightness there: not readable (the hover moves the hull under the spot).
CORRECTION (my own measure, `deck-scripts/cockpit-tint.py`, table `runs/data/cockpit-tint.txt`): blue cast on the player's
white cockpit panel, mean(B - (R+G)/2) over 40x50 at (615,435), 125 frames. Unpatched (6 clips): median about -35, 33-45
frames more than 8 above it, peaks to +2.6. Cap K1, K2 and data change E1, E2: 0 frames, spread under 2 (as flat as the
steady clip S1). So BOTH forms remove the blue flashes on the upper hull of a strong-light ship, not only on the
ground: the panel is farther than 2.0 from the light. What I told the owner before ("the hull still flickers" under the
cap) holds only beside the nozzle (spots HL / HR; the steady clip is flat there, so that flicker is the light).
Videos for the owner: `side-by-side-three.mp4` (N5 | K2 | E1, crop 760x560 at (260,240)).

## 2026-12-08: built in, play build on the Deck, Amphiseum
- Commit b3542ea on local branch `game/engine-light-reach` (upstream/main 384bd89): `engine_light_patches()` in
  `scripts/menu_patches.py`, always on (owner: "Always on"), two tests. Deck F1, F2 with this script on a stock77 copy:
  0 lit at the player's pad, cockpit tint 0 flash frames. Not pushed.
- Play build: `~/Games/Wipeout Omega/combined-g3-light/wipeout-x86_64.AppImage` (md5 f0c1e603, 111,786,488 B) =
  combined-g3 (2e08d020) repacked with that script only (mksquashfs zstd 128K all-root + the original 944,632-byte
  runtime). G1 (first start, shader build 8.8 s, 3,525 pipelines) and G2: the Ships line, four applies, 220 writes, G2
  0 lit at A, B, C, cockpit tint 0 (results.md "Play build check"). The owner starts AppImages directly from the folder.
- Amphiseum (results.md "Amphiseum", `runs/amphiseum/`, route amphiseum_test-go, stock77 against a copy with the script,
  U1 P1 U2 P2): countdown cockpit panel flashes blue on 40 and 48 of 125 frames unpatched, 0 and 0 with the change
  (rerun by me). The pad behind the player does NOT flash on Amphiseum in any clip (a brighter pad there). Fly-by: U1
  shows the owner's sighting, a floor pad going blue on alternate frames under a red / yellow rival (read as a
  Piranha by the test runner; frames 160-219, `pics/U1_flyby_f219.png` against `f217_dark`). P1, P2 and U2 had no such
  rival in the fly-by, so the fly-by under the change with a strong-light rival was NOT seen: rivals are random.
  Whole-frame blue count is not a clean measure (camera swings over the blue glass floor count too).
  Video for the owner: `amphiseum-side-by-side.mp4` (U1 | P1, 12 s before to 5 s after the HUD).
- Deck: /tmp/.mount_wipeou* holds 104 folders and 2 dead FUSE mounts from before these runs (left alone).

## 2026-12-08: the owner found a flash that is still there (Amphiseum, changed clip P1)
Owner: "the piranha ship in the background in the fly by still has the flickering"; "It's a piranha with a secondary
livery". CONFIRMED by me (`deck-scripts/flicker-fine.py`, `blue-series.py`; frames P1 184-192 looked at): in P1's first
fly-by shot the pad behind a yellow / white rival flashes blue on single frames, and a second pad farther back does too.
Counts, strongly blue pixels at track level per frame: U1 (unpatched, Piranha in the near slot) lit on about 47 % of
frames 1-205; P1 (changed) lit on 25 of 166 frames (about 15 %), in two places (x 90-300 y 344-368 and x 345-620
y 314-341, both moving with the camera). U2 and P2 (no such rival in the shot): smooth series, no single-frame spikes.
So the change cut the rate about three times and did NOT remove the flash on this track. My claim "0 flash frames" holds
for the Moa Therma grid only; cap2's 2.0 limit was never run on Amphiseum either.
Cause NOT settled. (b) a reach of 0-2 still reaches the pad behind this ship model on Amphiseum (rate 47 % -> 15 % fits
a pad near 1.75-2.05 from the light), or (d) the rival's data read is not changed (the player's EG-X is proven changed;
the same loader, 0x335030 in the kept decompile, reads every ship). Against "every standard ship does it": U2 / P2 show
none. Archive list on the Deck = the nine scanned archives (no second Piranha file). No other default in the loader.
Test that would settle it: the PLAYER flies a Piranha on Amphiseum (fixed camera behind it, every start), unpatched
against changed, lit fraction of its own pad; needs a new go route with the ship pick. Test patch ready: `rad1.xml`
form (every ship Radius 1.0 in code: c5fa1005 704b1200 at 0x0173e48c, 1.0 at 0x01863004), not yet written or run.
Commit b3542ea's subject and test line overclaim ("do not flash"): amend when the cause is known (unpushed).

## 2026-12-08 afternoon: "player flies a Piranha" round (runs/amph-piranha), read by me frame by frame

Design fault (mine): the first fly-by shot shows the rival at the FRONT of the grid, a random ship. The player's
Piranha starts 8th, is not in that shot, and the ground behind it at the countdown does not flash in any start (test runner:
0 of 20 frames in all seven, the forced 2.0 start included). So the round did not put a Piranha in the place where the
owner saw the flash. What the first shot (frames 1-220) does show, near ship by its livery:

| start | reach | near ship (authored Radius) | pad behind it |
|---|---|---|---|
| U1 | unpatched | Auricom ("THE AURICOM WAY"; base 1.0 or C1/N1 1.5, model not told apart) | lit on single frames 45 and 67; far pads lit on frames 95-143 |
| U2 | unpatched | Auricom, same livery | no flash (the hull edge flickers) |
| A2 | every ship 2.0 | EG-X, yellow/black | flashes: 49 of 201 frames counted, sustained (flicker-fine median 45-59) |
| A1 | every ship 1.0 | EG-X, yellow with the bear logo | no flash; the nozzle glow flickers (A1-spot.png) |
| A05 | every ship 0.5 | Tigron (0.7) | no flash |
| P1 | data change | Tigron (0.7) | no flash |
| P2 | data change | Harimau (1.0) | no flash |

Measures: `deck-scripts/pad-spikes.py` (single-frame jumps of strongly blue pixels in y 290-470; frames 240-700 are
the track tour, blue surface, useless for it) and `flicker-fine.py`; every counted frame of U2, A1, A05, P1, P2 looked
at by eye (job tmp amph2/tri-*.png): all are nozzle glow or screens, none is a pad. Full table of the 46 HD-era and
VR light files re-read from the archives: every Piranha name (piranha, _c1, _n1) is ONE stored file in data01, no
other archive has one; Auricom base 1.0 (data03), C1/N1 1.5; Tigron/Qirex 0.7; Harimau 1.0.

Hypothesis (d) "a rival's read is not changed": read `src/runtime_file.c` again. The file layer has two read paths
(`do_read`, `do_pread`), both call `file_patches_apply` for a file marked at open, and the change is put into every
read that overlaps its bytes (partial overlaps too). The four "applies" lines are printed at the first open of
data01.psarc, so they do not prove which ship was read, but there is no read of those bytes that returns 2.0.
(d) is ruled out by the code unless the game gets a Piranha's Radius from somewhere other than this file.
NOT measured directly: a Piranha in the front slot with every ship forced to 1.0.

Working model, NOT proven and NOT fitting every number: the ground under a ship is lit on a frame when
reach = Radius + w (w in -1..1) is more than the distance d from the light to a vertex of the ground mesh (the light
is a vertex light: a whole pad polygon lights at once, see runs/amphiseum P1 frame 189). The two Piranha points of
the first round give d of 2.06 and 1.7, from counts at different on-screen sizes and different slots. The A2 and A1
EG-X have different liveries, possibly different models (Distance 1.2 against 0.2): not a same-ship pair.

### Three checks on the clips in hand, same day

1. Hull of the PLAYER's Piranha at the countdown, seven known reaches (`deck-scripts/hull-cast.py`, single-frame jumps
   of blue cast, 125 frames). Map A2 against A05 first: at 0.5 only the nozzle cells jump (the glow sprite), at 2.0
   the wings and rear hull jump too. Twelve wing cells away from the nozzle, flash frames of 125:
   U1 38, U2 33, A2 41 | P1 0, P2 1, A1 0, A05 0.
   So the data change reaches a Piranha load, MEASURED: the P starts equal forced 1.0, not unpatched. (d) is ruled
   out for the player's Piranha by measurement, and for a rival by the code (one loader, one stored file).
   Side result: the ground at x 420-620, y 380-400 (pad of the rival ahead-left, 7th slot) jumps on 24 frames in U1
   and A2, 0 in U2, P1, P2, A1, A05. The test runner's "0 of 20" looked only behind the player's ship.
2. Far pads in A1, P1, P2, A05 (`deck-scripts/frame-spikes.py`, patches of touching cells below the crowd, then by
   eye): every patch is scenery entering at the left edge (blue structure, the animated AG-SYS screen, a blurred ship)
   or a nozzle glow. No pad flash found at 1.0 or under the data change in this round's first shot. The new shot is a
   low side pan with few far pads in view: it is not the shot of the first round.
3. The first round's P1 at full resolution (job tmp amph2/oldP1-*.png): the camera sits behind a white / pink / yellow
   near ship, the ship whose pad flashes is a yellow / white / red one two rows ahead (the owner: a Piranha with a
   secondary livery; I cannot read the team from 50 pixels). Frame 189: its whole pad polygon is bright blue, frame
   150 a dimmer cast. The second flashing pad's ship was not identified.

State: cause most likely (b), the reach of 0 to 2 still gets to a vertex of that pad. Not seen directly: a Piranha
at a known 1.0 lighting a pad. Bench that would show it and give the reach that clears the pad: a one-ship mode
(time trial / speed lap) with the player's Piranha as the near ship of the fly-by, if that mode runs the fly-by.

## Time-trial bench (runs/tt-piranha): the player's Piranha alone, the fly-by's first shot looks at it

Route `amphiseum_tt-go.pad` (owner: "Time trial is one press to the right"), save savedata-piranha-20261208. The
first shot is 300 frames with the Piranha parked on its pad and the pad in view all the time. Measure
`deck-scripts/tt-pad.py`: strongly blue pixels at track level, unlit frames read 0, lit frames 200-7,400.

| start | reach | frames with the pad lit, of 300 |
|---|---|---|
| U1 | unpatched | 157 of 298 (52.7 %) |
| U2 | unpatched | 170 (56.7 %) |
| A1-nopatch, A07-nopatch, A05-nopatch | unpatched (the mod patch was not applied: 220 writes) | 147, 159, 179 (49.0-59.7 %) |
| P1 | data change | 6 single frames (2.0 %) |
| P2 | data change | 1 single frame (0.3 %) |

So (b) is SEEN: a Piranha whose load is changed (measured on this same ship at the countdown) still lights its pad
on a few single frames. With reach uniform in Radius-1 .. Radius+1 and a sharp limit d: 53 % at 2.0 gives d = 1.94,
1-2 % at 1.0 gives d = 1.96-1.99: one d fits both. A reach that never passes about 1.9 would give 0 here (0.7 and
0.5 arms: reruns pending, the first tries ran without their patch).

Reruns with the patch proven (221 writes, patch name): A1 (every ship 1.0) 5 lit frames of 294, A07 (0.7) 0 of 295
(largest count 4 px), A05 (0.5) 0 of 296. The first tries failed because the chain was given "rad1.xml" and looks
for "<mode>.xml". Hull at the countdown of the same clips (hull-cast map, HUD+60..184): unpatched, the wings and
rear hull jump on 40-54 frames; at 1.0 the nozzle column plus a faint ring of cells beside it (2-15 frames); at 0.7
only the nozzle column (the glow sprite). Clip for the owner: piranha-time-trial-three.mp4 (U1 / P1 / A07).
CAUSE SETTLED for this ship and pad: reach. Open: the first round's higher rate (other livery, other slot, second
ship not identified); ships whose authored Radius is 1.0-1.8 are not changed and can do the same at a low rate.

## Decision and proof, 2026-12-08 (late afternoon)

Owner (question dialog): reach 0.5 for the eight strong-light ships; the six other models above 1.0 "Not now".
Script: `NEW_RADIUS = b'<Radius>0.5f</Radius>'` (md5 4365c3a6…, copy `menu_patches-0.5.py`), 5 tests pass, real
archive gives four 2.0f -> 0.5f lines. Commit amended locally: 02d1154 on `game/engine-light-reach` (old b3542ea kept
as `backup/engine-light-reach-1.0`), not pushed. Message: Amphiseum time-trial counts only.
Bench with the SHIPPED form (runs/tt-q, stock77 contents + the script, log line "read as 0.5 (4 files)", file_patches
lines end in the hex of 0.5f): Q1 0 lit frames of 297, Q2 0 of 296 (largest count 8 and 10 px). Wings at the
countdown 0 and 0 flash frames of 125 (unpatched U1 51 by the same cells), nozzle glow 49 and 51.
CORRECTION of my "hull beside the nozzle" number (10-39 at 1.0, 0 at 0.5, told to the owner): at 0.5 the same cells
read 0 in Q1 and 14 in Q2. The ship sits one 20-px cell further left in Q2, so those cells lie inside the glow sprite.
The measure follows the ship's place, not the reach. What the maps do show: at 1.0 a faint ring of cells on the wing
roots (2-15 frames of 125) that is absent at 0.7 and 0.5; the nozzle column and the lit nozzle rim stay.
Play build: `~/Games/Wipeout Omega/combined-g3-light/wipeout-x86_64.AppImage` is now md5 47e78022… (combined-g3
2e08d020… with only menu_patches.py replaced: tree diff shows that one file, mount check shows the 0.5 script); the
1.0 build is kept as `~/diag/play-build-old/combined-g3-light-radius1.0.AppImage` (f0c1e603…). Not started in game
by me after the repack. Note: `~/.local/share/gow3/out/file_patches.txt` is shared by every build and is written
again at each start by the build that starts.

## Side-by-sides for the owner, stock vs 0.5 (2026-12-08 evening)

Amphiseum: `amphiseum-stock-vs-0.5.mp4` (tt-piranha U1 | tt-q Q1, fly-by shot + HUD-60..HUD+300).
Moa Therma: runs/moa-q (route moa_therma_test-go, EG-X save, stock77 vs stock77 contents + the 0.5 script, logs
proven). `moa-pair1.mp4` (MU1 | MQ1), `moa-pair2.mp4` (MU2 | MQ2): fly-by from loading end 460 frames, then
HUD-60..HUD+300. Fly-by front rivals differ in both pairs (the test runner's ship reading was wrong). Countdown, spot B
behind the EG-X (`measure.py 590 640 40 20`, HUD+60..184, 125 frames): lit MU1 12, MU2 8 | MQ1 0, MQ2 0.
Cutter: `deck-scripts/side-by-side.py`.
