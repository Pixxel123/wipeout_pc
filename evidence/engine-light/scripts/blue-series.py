"""Per frame: number of strongly blue pixels (B-(R+G)/2 > 50) in a crop. Usage: blue-series.py clip first last x y w h"""
import subprocess, sys
path = sys.argv[1]; first, last, X, Y, W, H = map(int, sys.argv[2:8])
raw = subprocess.run(['ffmpeg', '-v', 'error', '-i', path, '-vf', f'select=between(n\\,{first}\\,{last}),crop={W}:{H}:{X}:{Y}',
                      '-vsync', '0', '-f', 'rawvideo', '-pix_fmt', 'rgb24', '-'], capture_output=True).stdout
fs = W * H * 3; out = []
for i in range(len(raw) // fs):
    f = raw[i * fs:(i + 1) * fs]
    out.append(sum(1 for r, g, b in zip(f[0::3], f[1::3], f[2::3]) if b - (r + g) / 2 > 50))
print(' '.join(str(v) for v in out))
