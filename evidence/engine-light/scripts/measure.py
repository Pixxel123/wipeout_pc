import sys, subprocess, statistics as st
# usage: measure.py clip.mp4 [x y w h] ; frames 0-124 (countdown window), 1280x800 ; per-frame mean RGB of the crop
f = sys.argv[1]; x,y,w,h = (140,380,40,20) if len(sys.argv)<6 else map(int,sys.argv[2:6])
raw = subprocess.run(["ffmpeg","-v","error","-i",f,"-vf",f"crop={w}:{h}:{x}:{y}","-f","rawvideo","-pix_fmt","rgb24","-"],capture_output=True).stdout
n = w*h*3; fr=[]
for i in range(min(len(raw)//n,125)):
    b = raw[i*n:(i+1)*n]; fr.append([sum(b[c::3])/(w*h) for c in range(3)])
be = [p[2]-(p[0]+p[1])/2 for p in fr]; med = st.median(be)
lit = sum(1 for v in be if v>med+10)
Y = [0.299*p[0]+0.587*p[1]+0.114*p[2] for p in fr]
print(f"{f.split('/')[-1]:20s} fr {len(fr)} lit {lit:3d} maxexc {max(be)-med:5.1f} medRGB {[round(st.median(p[c] for p in fr)) for c in range(3)]} BE med {med:5.1f} min {min(be):5.1f} max {max(be):5.1f} | Y sd {st.pstdev(Y):5.2f} range {min(Y):.0f}-{max(Y):.0f}")
