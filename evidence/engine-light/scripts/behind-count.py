import sys, subprocess
# behind-count.py clip : per grid frame 60-79, mean blue excess of the floor strips left and right of the ship rear (crop 80x60 at (380,690) and (840,690)) 
f=sys.argv[1]
def s(x):
    raw=subprocess.run(["ffmpeg","-v","error","-i",f,"-vf",f"select='between(n,60,79)',crop=80:60:{x}:690","-f","rawvideo","-pix_fmt","rgb24","-vsync","0","-"],capture_output=True).stdout
    n=80*60*3; return [round(sum(raw[i*n+2:(i+1)*n:3])/4800-(sum(raw[i*n:(i+1)*n:3])+sum(raw[i*n+1:(i+1)*n:3]))/9600,1) for i in range(len(raw)//n)]
print(f.split('/')[-1][:3], "L", s(380)); print("    R", s(840))
