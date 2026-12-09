import sys, subprocess, statistics as st
# usage: measure2.py clip.mp4 x y w h  -> one line; frames 0-124; lit = blue excess > clip median + 10
f=sys.argv[1]; x,y,w,h=map(int,sys.argv[2:6])
raw=subprocess.run(["ffmpeg","-v","error","-i",f,"-vf",f"crop={w}:{h}:{x}:{y}","-f","rawvideo","-pix_fmt","rgb24","-"],capture_output=True).stdout
n=w*h*3; fr=[[sum(raw[i*n+c:(i+1)*n:3])/(w*h) for c in range(3)] for i in range(min(len(raw)//n,125))]
be=[p[2]-(p[0]+p[1])/2 for p in fr]; Y=[.299*p[0]+.587*p[1]+.114*p[2] for p in fr]; m=st.median(be)
q=sorted(range(len(fr)),key=lambda i:Y[i])[:len(fr)//4]
dm=[round(st.median(fr[i][c] for i in q)) for c in range(3)]; dbe=st.median(be[i] for i in q)
d2=lambda v:st.pstdev([v[i+1]-2*v[i]+v[i-1] for i in range(1,len(v)-1)])
print(f"{f.split('/')[-1][:-14]:4s} ({x},{y}) lit {sum(v>m+10 for v in be):3d} max {max(be)-m:5.1f} RGB {[round(st.median(p[c] for p in fr)) for c in range(3)]} BE {m:6.1f} [{min(be):6.1f},{max(be):6.1f}] sd {st.pstdev(be):4.1f} | Y sd {st.pstdev(Y):4.1f} [{min(Y):.0f},{max(Y):.0f}] | d2Y {d2(Y):4.1f} d2BE {d2(be):4.1f} | darkQ RGB {dm} BE {dbe:6.1f}")
