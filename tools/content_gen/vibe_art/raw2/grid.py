# LR-182 raw2: count grid cells of *_build.png by magenta separator rows/columns
import glob, numpy as np
from PIL import Image
def runs(v):
    r=[];s=None
    for i,x in enumerate(v):
        if x and s is None: s=i
        if not x and s is not None: r.append((s,i));s=None
    if s is not None: r.append((s,len(v)))
    return r
for f in sorted(glob.glob("*_build.png")):
    a=np.asarray(Image.open(f).convert("RGB")).astype(int)
    mag=(a[...,0]>180)&(a[...,2]>180)&(a[...,1]<90)
    h,w=mag.shape
    out=[]
    for half in (mag[:h//2],mag[h//2:]):
        cols=runs(half.mean(0)<0.6)  # content columns
        cols=[c for c in cols if c[1]-c[0]>w*0.08]
        out.append([c[1]-c[0] for c in cols])
    rows=[r for r in runs(mag.mean(1)<0.6) if r[1]-r[0]>h*0.1]
    print(f, "rows",len(rows),[r[1]-r[0] for r in rows],"top",out[0],"bottom",out[1])
