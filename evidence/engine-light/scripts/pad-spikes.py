"""Single-frame blue flashes at track level in a fly-by shot. Per frame: strongly blue pixels (B-(R+G)/2 > 50) in a
crop at half resolution; a flash frame = count more than 60 above the median of the 2 frames before and 2 after.
Prints the number of flash frames, the series of excess counts, and where (x range, full-res) the blue pixels sit
in the strongest flash frames. Usage: pad-spikes.py name=clip first last [y h]"""
import subprocess, sys
name, path = sys.argv[1].split('='); first, last = int(sys.argv[2]), int(sys.argv[3])
Y, H = (int(sys.argv[4]), int(sys.argv[5])) if len(sys.argv) > 5 else (290, 180)
W2, H2 = 640, H // 2
raw = subprocess.run(['ffmpeg', '-v', 'error', '-i', path, '-vf',
                      f'select=between(n\\,{first}\\,{last}),crop=1280:{H}:0:{Y},scale={W2}:{H2}:flags=area',
                      '-vsync', '0', '-f', 'rawvideo', '-pix_fmt', 'rgb24', '-'], capture_output=True).stdout
fs = W2 * H2 * 3; n = len(raw) // fs; cnt = []; cols = []
for i in range(n):
    f = raw[i * fs:(i + 1) * fs]; c = 0; col = [0] * 16
    r = f[0::3]; g = f[1::3]; b = f[2::3]
    for p in range(W2 * H2):
        if b[p] - (r[p] + g[p]) / 2 > 50:
            c += 1; col[(p % W2) * 16 // W2] += 1
    cnt.append(c); cols.append(col)
flash = []
for t in range(2, n - 2):
    med = sorted([cnt[t - 2], cnt[t - 1], cnt[t + 1], cnt[t + 2]])[1:3]; med = (med[0] + med[1]) / 2
    if cnt[t] - med > 60: flash.append((cnt[t] - med, first + t, cols[t]))
print(f'{name}: {len(flash)} flash frames of {n - 4}; frames: ' + ' '.join(str(t) for _, t, _ in flash))
for ex, t, col in sorted(flash, reverse=True)[:4]:
    xs = [i for i, v in enumerate(col) if v > 0.15 * max(col)]
    print(f'    frame {t}: +{ex:.0f} px (half-res), x about {xs[0] * 80}-{(xs[-1] + 1) * 80}')
