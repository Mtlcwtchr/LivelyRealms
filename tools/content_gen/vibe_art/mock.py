import json, os
from PIL import Image, ImageDraw
O=__import__('os').path.dirname(__import__('os').path.abspath(__file__)) + '/out/'
idx=json.load(open(O+'index.json'))
L=lambda n: Image.open(O+n+'.png').convert('RGBA')
PX=32
W,H=1180,1250
im=Image.new('RGBA',(W,H),(74,122,62,255))
# facades: wall 2x tiles wide (6 m) x 3 m, roof strip above, a door and a window
x=20;y=20
pairs=[('log','roof_shingle','door_plank','window_shutters'),('plank','roof_thatch','door_iron','window_flowers'),('timber','roof_tile','door_arch','window_shutters'),('adobe','roof_thatch','door_plank','window_plain'),
       ('rubble','roof_slate','door_iron','window_arch'),('ashlar','roof_tile','door_arch','window_arch'),('brick','roof_tile','door_double','window_flowers'),('marble','roof_tile','door_double','window_plain')]
for k,(w,r,d,wn) in enumerate(pairs):
    fx=20+(k%4)*(6*PX+24); fy=20+(k//4)*(6*PX+30)
    wt=L(w); rt=L(r)
    for i in range(3):
        im.alpha_composite(rt,(fx+i*64,fy)); im.alpha_composite(rt.crop((0,0,64,24)),(fx+i*64,fy+64))
        im.alpha_composite(wt,(fx+i*64,fy+88)); im.alpha_composite(wt.crop((0,0,64,32)),(fx+i*64,fy+88+64))
    ImageDraw.Draw(im).rectangle((fx,fy+86,fx+191,fy+90),fill=(40,24,16,255))
    dd=L(d); im.alpha_composite(dd,(fx+30,fy+88+96-dd.height))
    ww=L(wn); im.alpha_composite(ww,(fx+110,fy+88+96-32-ww.height))
# furniture on a plank floor
fy=20+2*(6*PX+30)+10
fl=L('plank')
for i in range(0,W,64):
    for j in range(fy,H,64):
        im.alpha_composite(fl.point(lambda v:int(v*0.72)),(i,j))
x=20;yy=fy+20;rowh=0
for n in idx['furniture']:
    s=L(n)
    if x+s.width>W-20: x=20; yy+=rowh+16; rowh=0
    im.alpha_composite(s,(x,yy)); x+=s.width+18; rowh=max(rowh,s.height)
im=im.crop((0,0,W,yy+rowh+20))
im.resize((im.width*2,im.height*2),Image.NEAREST).convert('RGB').save(__import__('os').path.dirname(__import__('os').path.abspath(__file__)) + '/out/_mock.png')
print(im.size)
