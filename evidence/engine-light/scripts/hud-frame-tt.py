import sys, subprocess
# Time Trial: first frame (60 fps) from which the lap timer box (bottom-left, crop 160x24 at (30,700)) has B-R > 40 for 60 frames in a row
raw=subprocess.run(["ffmpeg","-v","error","-i",sys.argv[1],"-vf","crop=160:24:30:700","-f","rawvideo","-pix_fmt","rgb24","-"],capture_output=True).stdout
k=160*24*3; N=160*24; v=[]
for i in range(len(raw)//k):
    b=raw[i*k:(i+1)*k]; v.append(sum(b[2::3])/N-sum(b[0::3])/N)
print(next(i for i in range(len(v)-60) if all(x>40 for x in v[i:i+60])))
