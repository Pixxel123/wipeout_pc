"""Blue cast on the player's hull at the countdown, per 20x20 cell of the region x 400-880, y 380-700 (1280x800 grid
clip, 125 frames). Per cell and frame: mean(B - (R+G)/2). A flash frame of a cell = more than 6 above the median
of the cell's two frames before and two after (the ship sways, so a whole-clip median is no use). Mode "map": prints the flash-frame count of every cell for each clip. Mode "cells x,y x,y ...": prints, per
clip, the frames on which at least half of the named cells flash, and the p95 and max of their mean jump.
Usage: hull-cast.py map name=clip ... | hull-cast.py cells 31,9 32,9 -- name=clip ..."""
import subprocess, sys
X0, Y0, W, H, C, N = 400, 380, 480, 320, 20, 125
def series(path):
    raw = subprocess.run(['ffmpeg', '-nostdin', '-v', 'error', '-i', path, '-frames:v', str(N), '-vf', f'crop={W}:{H}:{X0}:{Y0}',
                          '-f', 'rawvideo', '-pix_fmt', 'rgb24', '-'], capture_output=True).stdout
    fs = W * H * 3; cw, ch = W // C, H // C; out = []
    for i in range(len(raw) // fs):
        f = raw[i * fs:(i + 1) * fs]; cells = [0.0] * (cw * ch)
        for y in range(H):
            row = f[y * W * 3:(y + 1) * W * 3]; r = row[0::3]; g = row[1::3]; b = row[2::3]
            for cx in range(cw):
                s = slice(cx * C, (cx + 1) * C)
                cells[(y // C) * cw + cx] += sum(b[s]) - (sum(r[s]) + sum(g[s])) / 2
        out.append([v / (C * C) for v in cells])
    return out, cw, ch
mode = sys.argv[1]; args = sys.argv[2:]
pick = []
if mode == 'cells':
    k = args.index('--'); pick = [tuple(map(int, a.split(','))) for a in args[:k]]; args = args[k + 1:]
for a in args:
    name, path = a.split('='); s, cw, ch = series(path); n = len(s)
    def up(t, c):
        if t < 2 or t > n - 3: return 0.0
        q = sorted((s[t - 2][c], s[t - 1][c], s[t + 1][c], s[t + 2][c])); return s[t][c] - (q[1] + q[2]) / 2
    if mode == 'map':
        print(f'{name} ({n} frames): flash frames per cell, rows y {Y0}.. step {C}, columns x {X0}.. step {C}')
        for cy in range(ch):
            print('  ' + ' '.join(f'{sum(up(t, cy * cw + cx) > 6 for t in range(n)):3d}' for cx in range(cw)))
    else:
        idx = [cy * cw + cx for cx, cy in pick]
        fl = [t for t in range(n) if sum(up(t, c) > 6 for c in idx) * 2 >= len(idx)]
        m = sorted(sum(up(t, c) for c in idx) / len(idx) for t in range(n))
        print(f'{name:4s} frames {n}  flash frames {len(fl):3d}  jump: p95 {m[int(n * .95)]:5.1f} max {m[-1]:5.1f}  first: {fl[:12]}')
