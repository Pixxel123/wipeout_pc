"""Time-trial bench (one ship on the grid): frames of the first fly-by shot on which the pad behind the ship is lit.
Per frame: pixels with B-(R+G)/2 > 50 in x 0-900, y 300-600 of the 1280x800 wide clip (half resolution). The shot =
the frames between the loading screen's end and the white cross-fade (mean luma jumps above 200). Lit = count above
THRESH half-res pixels (the unlit shot has near 0: the cyan device at the right is outside the box).
Usage: tt-pad.py name=clip ... [--series]"""
import subprocess, sys
THRESH = 150; W2, H2 = 450, 150
series = '--series' in sys.argv
for a in [x for x in sys.argv[1:] if '=' in x]:
    name, path = a.split('=')
    raw = subprocess.run(['ffmpeg', '-nostdin', '-v', 'error', '-i', path, '-vf',
                          f'select=between(n\\,700\\,1400),crop=900:300:0:300,scale={W2}:{H2}:flags=area',
                          '-vsync', '0', '-f', 'rawvideo', '-pix_fmt', 'rgb24', '-'], capture_output=True).stdout
    fs = W2 * H2 * 3; n = len(raw) // fs; cnt = []; luma = []
    for i in range(n):
        f = raw[i * fs:(i + 1) * fs]; r = f[0::3]; g = f[1::3]; b = f[2::3]
        cnt.append(sum(1 for p in range(W2 * H2) if b[p] - (r[p] + g[p]) / 2 > 50))
        luma.append((sum(r) + sum(g) + sum(b)) / (3 * W2 * H2))
    # the shot: first frame after the loading screen (white, luma > 200) with luma < 150, up to the next luma > 200
    t = 0
    while t < n and luma[t] <= 200: t += 1          # reach the loading screen if the window starts before it
    while t < n and luma[t] > 150: t += 1           # its end
    a0 = t
    while t < n and luma[t] <= 200: t += 1
    b0 = t; shot = cnt[a0:b0]
    lit = [700 + a0 + i for i, c in enumerate(shot) if c > THRESH]
    runs = sum(1 for i, c in enumerate(shot) if c > THRESH and (i == 0 or shot[i - 1] <= THRESH))
    print(f'{name:11s} shot frames {700 + a0}-{700 + b0 - 1} ({len(shot)})  lit {len(lit):3d} = {100 * len(lit) / max(1, len(shot)):4.1f} %  in {runs} runs  largest {max(shot) if shot else 0} px')
    if series: print('   ' + ' '.join(str(c) for c in shot))
