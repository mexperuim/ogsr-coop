import sys
from PIL import Image
fr=[40,52,60,67,80,100]; vs=('front','q','ql','side')
ims=[[Image.open(f'C:/Dev/anim_work/prev/arc_{v}_{f:03d}.png').convert('RGB') for f in fr] for v in vs]
w,h=ims[0][0].size; S=Image.new('RGB',(w*len(fr),h*len(vs)))
for r,row in enumerate(ims):
    for i,im in enumerate(row): S.paste(im,(i*w,r*h))
S=S.resize((S.width*3//4,S.height*3//4)); S.save(sys.argv[1])
