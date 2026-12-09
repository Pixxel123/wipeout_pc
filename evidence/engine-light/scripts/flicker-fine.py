"""Fine flicker map at full resolution: 16x16 cells in a crop, second difference over time of blue excess
B-(R+G)/2 and of red excess R-(G+B)/2 (a Fury ship's light is orange). Median over 20-frame windows = sustained
alternation. Usage: flicker-fine.py clip.mp4 first last x y w h"""
import subprocess, sys
path = sys.argv[1]; first, last, X, Y, W, H = map(int, sys.argv[2:8]); C = 16
raw = subprocess.run(['ffmpeg', '-v', 'error', '-i', path, '-vf', f'select=between(n\\,{first}\\,{last}),crop={W}:{H}:{X}:{Y}',
                      '-vsync', '0', '-f', 'rawvideo', '-pix_fmt', 'rgb24', '-'], capture_output=True).stdout
fs = W * H * 3; n = len(raw) // fs; cw, ch = W // C, H // C
be, re_ = [], []
for i in range(n):
    f = raw[i * fs:(i + 1) * fs]; b = [0.0] * (cw * ch); r = [0.0] * (cw * ch)
    for y in range(ch * C):
        row = f[y * W * 3:(y + 1) * W * 3]; base = (y // C) * cw
        for cx in range(cw):
            seg = row[cx * C * 3:(cx + 1) * C * 3]; sr, sg, sb = sum(seg[0::3]), sum(seg[1::3]), sum(seg[2::3])
            b[base + cx] += sb - (sr + sg) / 2; r[base + cx] += sr - (sg + sb) / 2
    be.append([v / (C * C) for v in b]); re_.append([v / (C * C) for v in r])
for name, s in (('blue', be), ('red', re_)):
    for w0 in range(1, n - 1, 20):
        best = []
        for c in range(cw * ch):
            d = sorted(abs(s[t][c] - (s[t - 1][c] + s[t + 1][c]) / 2) for t in range(w0, min(w0 + 20, n - 1)))
            best.append((d[len(d) // 2], d[-1], c))
        best.sort(reverse=True)
        print(f'{name:4s} frames {first + w0:4d}-{first + min(w0 + 19, n - 2):4d}: ' + '  '.join(
            f'({X + (c % cw) * C + 8},{Y + (c // cw) * C + 8}) med {m:.1f} max {x:.0f}' for m, x, c in best[:4]))
