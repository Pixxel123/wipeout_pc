"""Single-frame blue flashes anywhere in the picture. 16x16 cells over the whole 1280x800 frame below the overlay
(y >= 100). Per cell and frame: mean(B - (R+G)/2); a cell jumps on a frame when it is more than 12 above the median
of its two frames before and two after. Prints every group of 3 or more touching cells that jump on one frame (a lit pad is one patch, the crowd is
scattered cells), with its box (full-resolution x and y ranges) and the largest jump. Usage: frame-spikes.py name=clip first last"""
import subprocess, sys
name, path = sys.argv[1].split('='); first, last = int(sys.argv[2]), int(sys.argv[3])
W, H, Y0, C = 1280, 656, 100, 16
raw = subprocess.run(['ffmpeg', '-nostdin', '-v', 'error', '-i', path, '-vf', f'select=between(n\\,{first}\\,{last}),crop={W}:{H}:0:{Y0}',
                      '-vsync', '0', '-f', 'rawvideo', '-pix_fmt', 'rgb24', '-'], capture_output=True).stdout
fs = W * H * 3; n = len(raw) // fs; cw, ch = W // C, H // C; s = []
for i in range(n):
    f = raw[i * fs:(i + 1) * fs]; cells = [0.0] * (cw * ch)
    for y in range(H):
        row = f[y * W * 3:(y + 1) * W * 3]; r = row[0::3]; g = row[1::3]; b = row[2::3]
        base = (y // C) * cw
        for cx in range(cw):
            k = slice(cx * C, (cx + 1) * C)
            cells[base + cx] += sum(b[k]) - (sum(r[k]) + sum(g[k])) / 2
    s.append([v / (C * C) for v in cells])
hits = 0
for t in range(2, n - 2):
    js = []
    for c in range(cw * ch):
        q = sorted((s[t - 2][c], s[t - 1][c], s[t + 1][c], s[t + 2][c])); j = s[t][c] - (q[1] + q[2]) / 2
        if j > 12: js.append((j, c))
    left = {c for _, c in js}; jump = {c: j for j, c in js}
    while left:  # groups of touching cells: a lit pad is one patch, the crowd is scattered single cells
        seed = left.pop(); grp = [seed]; todo = [seed]
        while todo:
            c = todo.pop()
            for d in (-cw - 1, -cw, -cw + 1, -1, 1, cw - 1, cw, cw + 1):
                e = c + d
                if e in left and abs(e % cw - c % cw) <= 1: left.discard(e); grp.append(e); todo.append(e)
        if len(grp) >= 3:
            hits += 1; xs = [c % cw for c in grp]; ys = [c // cw for c in grp]
            print(f'  {name} frame {first + t}: {len(grp):3d} touching cells, x {min(xs) * C}-{(max(xs) + 1) * C} y {Y0 + min(ys) * C}-{Y0 + (max(ys) + 1) * C}, largest +{max(jump[c] for c in grp):.0f}')
print(f'{name}: {hits} patches in {n - 4} frames')
