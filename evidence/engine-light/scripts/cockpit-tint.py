"""Blue tint of the player's white cockpit panel, per frame: mean(B - (R+G)/2) over a 40x50 box at (615,435)
of the 1280x800 countdown clip, frames 0-124. Usage: cockpit-tint.py name=clip.mp4 ..."""
import subprocess, sys
X, Y, W, H, N = 615, 435, 40, 50, 125
for arg in sys.argv[1:]:
    name, path = arg.split('=')
    raw = subprocess.run(['ffmpeg', '-v', 'error', '-i', path, '-frames:v', str(N), '-vf', f'crop={W}:{H}:{X}:{Y}',
                          '-f', 'rawvideo', '-pix_fmt', 'rgb24', '-'], capture_output=True).stdout
    fs = W * H * 3; v = []
    for i in range(len(raw) // fs):
        f = raw[i * fs:(i + 1) * fs]
        r, g, b = sum(f[0::3]), sum(f[1::3]), sum(f[2::3])
        v.append((b - (r + g) / 2) / (W * H))
    s = sorted(v); med = s[len(s) // 2]
    print(f'{name:10s} frames {len(v)}  median {med:6.1f}  p95 {s[int(len(s) * .95)]:6.1f}  max {s[-1]:6.1f}  '
          f'frames more than 8 above the median: {sum(x > med + 8 for x in v):3d}  more than 15: {sum(x > med + 15 for x in v):3d}')
