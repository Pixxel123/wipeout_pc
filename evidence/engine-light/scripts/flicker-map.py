"""Where does a clip flicker? Blue excess B-(R+G)/2 per 8x8-pixel cell (clip scaled to 320x200), second difference
over time |x[t] - (x[t-1]+x[t+1])/2|, which a smooth camera move keeps small and a one-frame light change makes large.
Prints the strongest cells per 30-frame window. Usage: flicker-map.py clip.mp4 [first last]"""
import subprocess, sys
path = sys.argv[1]; first, last = (int(sys.argv[2]), int(sys.argv[3])) if len(sys.argv) > 3 else (0, 720)
W, H, C = 320, 200, 8
raw = subprocess.run(['ffmpeg', '-v', 'error', '-i', path, '-vf', f'select=between(n\\,{first}\\,{last}),scale={W}:{H}',
                      '-vsync', '0', '-f', 'rawvideo', '-pix_fmt', 'rgb24', '-'], capture_output=True).stdout
fs = W * H * 3; n = len(raw) // fs; cw, ch = W // C, H // C
series = []
for i in range(n):
    f = raw[i * fs:(i + 1) * fs]; cells = [0.0] * (cw * ch)
    for y in range(H):
        row = f[y * W * 3:(y + 1) * W * 3]; base = (y // C) * cw
        for cx in range(cw):
            seg = row[cx * C * 3:(cx + 1) * C * 3]
            cells[base + cx] += sum(seg[2::3]) - (sum(seg[0::3]) + sum(seg[1::3])) / 2
    series.append([v / (C * C) for v in cells])
for w0 in range(1, n - 1, 30):
    best = []
    for c in range(cw * ch):
        d = [abs(series[t][c] - (series[t - 1][c] + series[t + 1][c]) / 2) for t in range(w0, min(w0 + 30, n - 1))]
        d.sort(); best.append((d[len(d) // 2], d[-1], c))  # median second difference: sustained alternation
    best.sort(reverse=True)
    print(f'frames {first + w0:4d}-{first + min(w0 + 29, n - 2):4d}: ' + '  '.join(
        f'({(c % cw) * C * 4 + 16},{(c // cw) * C * 4 + 16}) med {m:.1f} max {x:.0f}' for m, x, c in best[:4]))
