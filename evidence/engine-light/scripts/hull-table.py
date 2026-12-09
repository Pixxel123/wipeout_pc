import sys, subprocess, statistics as st
# hull-table.py clip... ; spots HL (580,548) HR (704,548) 16x16, frames 0-124: mean luma, p95 luma, min luma, mean blue excess, d2Y
def series(f,x,y,w,h):
    raw=subprocess.run(["ffmpeg","-v","error","-i",f,"-vf",f"crop={w}:{h}:{x}:{y}","-f","rawvideo","-pix_fmt","rgb24","-"],capture_output=True).stdout
    n=w*h*3; return [[sum(raw[i*n+c:(i+1)*n:3])/(w*h) for c in range(3)] for i in range(min(len(raw)//n,125))]
for f in sys.argv[1:]:
    out=[]
    for x in (580,704):
        fr=series(f,x,548,16,16); Y=sorted(.299*p[0]+.587*p[1]+.114*p[2] for p in fr)
        y=[.299*p[0]+.587*p[1]+.114*p[2] for p in fr]; be=[p[2]-(p[0]+p[1])/2 for p in fr]
        d2=st.pstdev([y[i+1]-2*y[i]+y[i-1] for i in range(1,len(y)-1)])
        out.append(f"mean {st.mean(y):5.1f} p95 {Y[int(.95*len(Y))]:5.1f} min {Y[0]:5.1f} BE {st.mean(be):6.1f} d2Y {d2:4.1f}")
    print(f"{f.split('/')[-1][:-14]:3s} HL {out[0]} | HR {out[1]}")
