"""Side-by-side clip of two wide recordings (1280x800, 60 fps): for each segment, the same number of frames from a
start frame in each clip, scaled to WxH, labelled, put next to each other; segments joined in order.
Usage: side-by-side.py out.mp4 LEFT_LABEL left.mp4 RIGHT_LABEL right.mp4 SEG... with SEG = left_start:right_start:frames"""
import subprocess, sys, tempfile, os
out, ll, lc, rl, rc = sys.argv[1:6]; segs = [tuple(map(int, s.split(':'))) for s in sys.argv[6:]]
W, H = 960, 600; FONT = '/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf'
tmp = tempfile.mkdtemp(dir=os.environ.get('TMPDIR', '/tmp')); parts = []
def lab(t): return f"drawtext=fontfile={FONT}:text='{t}':fontcolor=white:fontsize=30:x=14:y=h-50:box=1:boxcolor=black@0.65:boxborderw=8"
for k, (a, b, n) in enumerate(segs):
    p = f'{tmp}/seg{k}.mp4'
    f = (f"[0]select=between(n\\,{a}\\,{a + n - 1}),setpts=N/60/TB,scale={W}:{H},{lab(ll)}[l];"
         f"[1]select=between(n\\,{b}\\,{b + n - 1}),setpts=N/60/TB,scale={W}:{H},{lab(rl)}[r];[l][r]hstack[v]")
    subprocess.run(['ffmpeg', '-nostdin', '-v', 'error', '-y', '-i', lc, '-i', rc, '-filter_complex', f, '-map', '[v]', '-r', '60',
                    '-c:v', 'libx264', '-crf', '16', '-preset', 'fast', p], check=True); parts.append(p)
open(f'{tmp}/list.txt', 'w').write(''.join(f"file '{p}'\n" for p in parts))
subprocess.run(['ffmpeg', '-nostdin', '-v', 'error', '-y', '-f', 'concat', '-safe', '0', '-i', f'{tmp}/list.txt',
                '-c:v', 'libx264', '-crf', '22', '-preset', 'medium', '-pix_fmt', 'yuv420p', out], check=True)
print(out, os.path.getsize(out), 'bytes')
