# Discord showcase for co-op 1.9.1: 1280x720 frames at 30 fps -> dvid/f_NNNNN.png (Blender encodes the MP4)
import glob, os
from PIL import Image, ImageDraw, ImageFont
import os as _os
SP=_os.environ.get('COOP_CLIPS',_os.path.join(_os.environ['TEMP'],'coop_clips')).replace(chr(92),'/'); OUT=SP+'/dvid/'
os.makedirs(OUT,exist_ok=True)
for f in glob.glob(OUT+'*.png'): os.remove(f)
W,H,FPS=1280,720,30
BG=(23,26,18); PANEL=(38,43,29); INK=(230,224,200); SOFT=(179,173,149); HOT=(242,194,48)
def font(sz,bold=True):
    f=ImageFont.truetype('C:/Windows/Fonts/bahnschrift.ttf',sz)
    try: f.set_variation_by_name('Bold' if bold else 'Regular')
    except Exception: pass
    return f
F_BIG,F_T,F_S,F_L=font(64),font(44),font(26,False),font(24)
def seq(name,a,b,x0,x1,y0=0.0,y1=1.0):
    out=[]
    for f in sorted(glob.glob(SP+'/frames_'+name+'/*.jpg'))[a:b]:
        im=Image.open(f).convert('RGB'); w,h=im.size
        out.append(im.crop((int(w*x0),int(h*y0),int(w*x1),int(h*y1))))
    return out
def pngs(pat,n): return [Image.open(pat%k).convert('RGB') for k in range(n)]
def fit(im,bw,bh):
    s=min(bw/im.width,bh/im.height); return im.resize((max(1,int(im.width*s)),max(1,int(im.height*s))),Image.LANCZOS)
def pick(frames,ms,t): return frames[int(t*1000/ms)%len(frames)]
def panel(c,im,box,label=None):
    x,y,bw,bh=box; d=ImageDraw.Draw(c)
    d.rounded_rectangle((x-6,y-6,x+bw+6,y+bh+6+(40 if label else 0)),14,fill=PANEL)
    f=fit(im,bw,bh); c.paste(f,(x+(bw-f.width)//2,y+(bh-f.height)//2))
    if label: d.text((x+bw//2,y+bh+24),label,font=F_L,fill=INK,anchor='mm')
def title(c,t,sub=None,new=False):
    d=ImageDraw.Draw(c); x=60
    if new:
        d.rounded_rectangle((x,44,x+86,82),6,fill=HOT); d.text((x+43,63),'NEW',font=F_L,fill=(26,22,6),anchor='mm'); x+=104
    d.text((x,63),t,font=F_T,fill=INK,anchor='lm')
    if sub: d.text((60,112),sub,font=F_S,fill=SOFT,anchor='lm')
def fade(c,t,dur):
    a=min(1.0,t/0.35,(dur-t)/0.35)
    return c if a>=1 else Image.blend(Image.new('RGB',(W,H),BG),c,max(0.0,a))
fp=seq('fpsmoke3',8,70,0.12,0.88,0.12,0.98)
ar=pngs('C:/Dev/anim_work/prev/sc_ar_%02d.png',30)
gar=seq('invantirad_v10',75,150,0.34,0.64,0.08,0.95)
gdr=seq('c_energy',70,170,0.25,0.6,0.08,0.95); gsa=seq('sausage6',80,160,0.3,0.62,0.08,0.95); gbr=seq('bread6',80,160,0.3,0.62,0.08,0.95)
CL=[('coop_drink_0',107,'Drink'),('coop_smoke_0',209,'Smoking'),('coop_eat_0',119,'Sausage'),('coop_bread_0',119,'Bread'),
    ('coop_medkit_0',107,'Medkit'),('coop_antirad_0',149,'Antirad'),('coop_bandage_0',107,'Bandage'),('coop_pills_0',89,'Pills'),
    ('coop_canned_0',119,'Canned food'),('coop_pda_0',179,'PDA'),('coop_guitar_0',159,'Guitar'),('coop_harmonica_0',199,'Harmonica')]
grid=[(pngs('C:/Dev/anim_work/prev/gif_'+a+'_q_%02d.png',30),n/30.0/29*1000,t) for a,n,t in CL]
def s_title(t,dur):
    c=Image.new('RGB',(W,H),BG); d=ImageDraw.Draw(c)
    d.text((W//2,290),'OGSR Gunslinger Addon',font=F_BIG,fill=INK,anchor='mm')
    d.text((W//2,370),'CO-OP 1.9.1',font=font(80),fill=HOT,anchor='mm')
    d.text((W//2,450),'Two players, the whole campaign',font=F_S,fill=SOFT,anchor='mm')
    return c
def s_smoke(t,dur):
    c=Image.new('RGB',(W,H),BG); title(c,'Smoking, now in first person','A lit cigarette, a lighter and a drag on your own screen',True)
    panel(c,pick(fp,105,t),(150,150,980,520)); return c
def s_antirad(t,dur):
    c=Image.new('RGB',(W,H),BG); title(c,'Antirad gets its own shot','Fist up, the injector held like a pistol, the needle into the forearm',True)
    panel(c,pick(ar,172,t),(130,160,500,470),'The animation'); panel(c,pick(gar,110,t),(700,160,450,470),'In game, seen by your partner'); return c
def s_partner(t,dur):
    c=Image.new('RGB',(W,H),BG); title(c,'What your partner sees','Recorded in game from the other player\'s screen')
    for i,(fr,lab) in enumerate(((gdr,'Drink'),(gsa,'Sausage'),(gbr,'Bread'))): panel(c,pick(fr,110,t),(90+i*380,160,340,470),lab)
    return c
def s_grid(t,dur):
    c=Image.new('RGB',(W,H),BG); title(c,'Every item animation','Twelve clips, all reworked or checked for 1.9')
    for i,(fr,ms,lab) in enumerate(grid):
        x=60+(i%6)*200; y=150+(i//6)*280
        panel(c,pick(fr,ms,t),(x+6,y,176,212),lab)
    return c
def s_end(t,dur):
    c=Image.new('RGB',(W,H),BG); d=ImageDraw.Draw(c)
    d.text((W//2,250),'Co-op 1.9.1 is out',font=F_BIG,fill=INK,anchor='mm')
    d.text((W//2,330),'github.com/mexperuim/ogsr-coop/releases',font=F_T,fill=HOT,anchor='mm')
    d.text((W//2,410),'Plays with 1.9 (network version 10). Both need 1.9.1 to see the new animations.',font=F_S,fill=SOFT,anchor='mm')
    return c
k=0
for fn,dur in ((s_title,3.0),(s_smoke,7.0),(s_antirad,7.5),(s_partner,7.0),(s_grid,8.0),(s_end,4.0)):
    for i in range(int(dur*FPS)):
        t=i/FPS; fade(fn(t,dur),t,dur).save(OUT+'f_%05d.png'%k,compress_level=1); k+=1
print('frames',k,'seconds',k/FPS)
