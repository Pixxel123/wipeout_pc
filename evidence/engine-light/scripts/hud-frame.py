import sys, subprocess
# first frame (60 fps) from which the race HUD shows for 30 frames in a row: lap panel (blue box bottom-left) AND the yellow position digit top-right
def series(vf,w,h):
    raw=subprocess.run(["ffmpeg","-v","error","-i",sys.argv[1],"-vf",vf,"-f","rawvideo","-pix_fmt","rgb24","-"],capture_output=True).stdout
    n=w*h*3; return [[sum(raw[i*n+c:(i+1)*n:3])/(w*h) for c in range(3)] for i in range(len(raw)//n)]
P=series("crop=200:40:10:650",200,40); Y=series("crop=50:50:1120:110",50,50)
ok=[(p[2]-(p[0]+p[1])/2>25) and (y[0]-y[2]>50) for p,y in zip(P,Y)]
first=next(i for i in range(len(ok)-30) if all(ok[i:i+30]))
print(first)
