import glob, os, json
from PIL import Image
import os as _os
SP=_os.environ.get('COOP_CLIPS',_os.path.join(_os.environ['TEMP'],'coop_clips')).replace(chr(92),'/'); OUT=SP+'/showcase/'
def save(frames,name,ms):
    frames[0].save(OUT+name,'WEBP',save_all=True,append_images=frames[1:],duration=ms,loop=0,quality=60,method=4)
    return os.path.getsize(OUT+name)
def game(name,a,b,x0,x1,y0=0.08,y1=0.95,w=480):
    out=[]
    for f in sorted(glob.glob(SP+'/frames_'+name+'/*.jpg'))[a:b]:
        im=Image.open(f).convert('RGB'); W,H=im.size
        im=im.crop((int(W*x0),int(H*y0),int(W*x1),int(H*y1))); out.append(im.resize((w,int(w*im.height/im.width))))
    return out
sizes={}
sizes['fp_smoke']=save(game('fpsmoke3',8,70,0.12,0.88,0.12,0.98,720),'fp_smoke.webp',105)
sizes['antirad']=save([Image.open(f'C:/Dev/anim_work/prev/sc_ar_{k:02d}.png').convert('RGB') for k in range(30)],'antirad.webp',int(150/30/29*1000))
sizes['g_antirad']=save(game('invantirad_v10',75,150,0.34,0.64),'g_antirad.webp',110)
sizes['g_drink']=save(game('c_energy',70,170,0.25,0.6),'g_drink.webp',110)
sizes['g_sausage']=save(game('sausage6',80,160,0.3,0.62),'g_sausage.webp',110)
sizes['g_bread']=save(game('bread6',80,160,0.3,0.62),'g_bread.webp',110)
N={'coop_bandage_0':107,'coop_bread_0':119,'coop_canned_0':119,'coop_drink_0':107,'coop_eat_0':119,'coop_guitar_0':159,'coop_harmonica_0':199,'coop_medkit_0':107,'coop_pda_0':179,'coop_pills_0':89,'coop_repair_0':149,'coop_smoke_0':209}
for a,n in N.items():
    fr=[]
    for k in range(30):
        x=Image.open('C:/Dev/anim_work/prev/gif_%s_q_%02d.png'%(a,k)).convert('RGB'); y=Image.open('C:/Dev/anim_work/prev/gif_%s_ql_%02d.png'%(a,k)).convert('RGB')
        c=Image.new('RGB',(x.width+y.width,x.height)); c.paste(x,(0,0)); c.paste(y,(x.width,0)); fr.append(c)
    sizes[a]=save(fr,a+'.webp',int(n/30.0/29*1000))
print(json.dumps({k:v//1024 for k,v in sizes.items()}))
