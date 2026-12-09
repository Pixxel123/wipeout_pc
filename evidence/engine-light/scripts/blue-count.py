import sys, subprocess, re, statistics as st
# blue-count.py clip.mp4 [nframes] : per frame number of pixels with B-(R+G)/2 > 60 (1280x800); flash = count > 1.5x median of the 4 neighbours (i-2,i-1,i+1,i+2) and >= 2000 higher
f=sys.argv[1]; N=int(sys.argv[2]) if len(sys.argv)>2 else 720
vf=f"select='lt(n,{N})',format=gbrp,geq=r='255*gt(b(X,Y)-(r(X,Y)+g(X,Y))/2,60)':g=0:b=0,extractplanes=r,signalstats,metadata=print:key=lavfi.signalstats.YAVG:file=-"
out=subprocess.run(["ffmpeg","-v","error","-i",f,"-vf",vf,"-f","null","-"],capture_output=True,text=True).stdout
c=[float(x)/255*1024000 for x in re.findall(r"YAVG=([0-9.]+)",out)]
fl=[]
for i in range(2,len(c)-2):
    m=st.median([c[i-2],c[i-1],c[i+1],c[i+2]])
    if c[i]>1.5*m and c[i]-m>=2000: fl.append((i,round(c[i]),round(m)))
print(f"{f.split('/')[-1]} frames {len(c)} count median {st.median(c):.0f} max {max(c):.0f} flash frames {len(fl)} largest jump {max((a-b for _,a,b in fl),default=0)}")
for x in sorted(fl,key=lambda t:t[1]-t[2],reverse=True)[:8]: print("   frame",x[0],"count",x[1],"neigh median",x[2])
open(f.replace('.mp4','.counts.txt'),'w').write("\n".join(f"{i} {v:.0f}" for i,v in enumerate(c)))
