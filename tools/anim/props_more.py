# offsets for the canned food (can in the left hand, spoon in the right), the repair kit box (left hand), + previews
import sys; sys.path.insert(0,"C:/Dev/anim_work")
from common import *
from xform import *
from mathutils import Vector, Matrix
bpy.ops.wm.open_mainfile(filepath="C:/Dev/anim_work/authored.blend")
addon_utils.enable("io_scene_xray", default_set=True)
arm=[o for o in bpy.data.objects if o.type=='ARMATURE'][0]; P=arm.pose.bones
def imp(f):
    before=set(bpy.data.objects)
    bpy.ops.xray_import.ogf(directory="C:/Dev/anim_work/props/game/", files=[{"name":f}])
    new=[o for o in bpy.data.objects if o not in before]
    root=[o for o in new if o.parent is None][0]
    ms=[o for o in new if o.type=='MESH']
    pts=[root.matrix_world.inverted()@(m.matrix_world@v.co) for m in ms for v in m.data.vertices]
    lo=Vector([min(p[i] for p in pts) for i in range(3)]); hi=Vector([max(p[i] for p in pts) for i in range(3)])
    return root,new,pts,lo,hi
def W(b): return arm.matrix_world@P[b].matrix
def palm(s): return (W(f'bip01_{s}_hand').to_translation()*0.45+W(f'bip01_{s}_finger1').to_translation()*0.35+W(f'bip01_{s}_finger0').to_translation()*0.2)
def frame_from(z,xhint,origin):
    z=z.normalized(); x=(xhint-z*xhint.dot(z)).normalized(); y=z.cross(x)
    M=Matrix((x,y,z)).transposed().to_4x4(); M.translation=origin; return M
FWD=Vector((0,1,0)); UP=Vector((0,0,1)); RIGHT=Vector((1,0,0))
res={}
# can: upright in the left palm, its middle at the palm (fingers round it)
can,canN,cp,clo,chi=imp("dev_conserv.ogf")
use(arm,'coop_canned_0',50)
Q=Matrix.Translation(palm('l')+UP*0.01+RIGHT*0.02-Vector(((clo.x+chi.x)/2,(clo.y+chi.y)/2,(clo.z+chi.z)/2)))
res['can']=mat_to_hpb(ofs_from_world(W('bip01_l_hand'),Q))
# spoon: handle in the right palm, the bowl end towards the mouth at a bite (frame 40)
sp,spN,spp,slo,shi=imp("item_lozhka.ogf")
def width(y0,y1):
    s=[p for p in spp if y0<=p.y<=y1]; return max(p.x for p in s)-min(p.x for p in s)
bowl_neg = width(slo.y,slo.y+0.04) > width(shi.y-0.04,shi.y)
use(arm,'coop_canned_0',40)
mouth=P['bip01_head'].head+FWD*0.125+UP*0.005
o=palm('r'); d=(mouth-o)
# spoon local axis towards the bowl: -y (or +y); grip 30% from the handle end
ax=Vector((0,-1,0)) if bowl_neg else Vector((0,1,0))
grip=(shi.y-(shi.y-slo.y)*0.3) if bowl_neg else (slo.y+(shi.y-slo.y)*0.3)
L=frame_from(ax,Vector((0,0,1)),Vector((0,0,0)))          # local: bowl axis -> z, spoon's up (local z) -> x
Wd=frame_from(d,UP,Vector((0,0,0)))
R=Wd@L.inverted(); Q=R.copy(); Q.translation=o-R.to_3x3()@Vector((0,grip,0.006))
res['spoon']=mat_to_hpb(ofs_from_world(W('bip01_r_hand'),Q))
# repair box: flat on the left palm, long side across, its bottom on the palm
box,boxN,bp,blo,bhi=imp("repbox.ogf")
use(arm,'coop_repair_0',70)
Q=Matrix.Translation(palm('l')+UP*0.025+RIGHT*0.10-Vector(((blo.x+bhi.x)/2,(blo.y+bhi.y)/2,blo.z)))
res['box']=mat_to_hpb(ofs_from_world(W('bip01_l_hand'),Q))
cig,cigN,_,_,_=imp("sigaret.ogf")
# PDA: in the left palm, its face (thin axis) towards the eyes, long side across the hand
pdo,pdN,pp,plo,phi=imp("dev_pda.ogf")
ps=phi-plo; thin=min(range(3),key=lambda i:ps[i]); longi=max(range(3),key=lambda i:ps[i])
axes=[Vector((1,0,0)),Vector((0,1,0)),Vector((0,0,1))]
use(arm,'coop_pda_0',30)
eye=P['bip01_head'].head+FWD*0.08; o=palm('l')+UP*0.02
n=(eye-o).normalized()
Wd=frame_from(n,RIGHT,Vector((0,0,0)))   # z = face normal, x = across
L=frame_from(axes[thin],axes[longi],Vector((0,0,0)))
R=Wd@L.inverted(); Q=R.copy(); Q.translation=o+n*(ps[thin]/2)-R.to_3x3()@((plo+phi)/2)
res['pda']=mat_to_hpb(ofs_from_world(W('bip01_l_hand'),Q))
gt,gtN,_,_,_=imp("item_guitar.ogf"); hm,hmN,_,_,_=imp("item_harmonica.ogf")
for k,v in res.items(): print("OFS",k,"hpb {%.6ff, %.6ff, %.6ff}"%v[0],"pos {%.6ff, %.6ff, %.6ff}"%v[1])
print("BOWL_NEG",bowl_neg)
co=setup_render(arm); sc=bpy.context.scene; sc.render.resolution_x=240; sc.render.resolution_y=300
sc.display.shading.color_type='OBJECT'
for o in bpy.data.objects:
    if o.type=='MESH': o.color=(0.75,0.75,0.75,1)
props=[can,sp,box,cig]
for g in (canN,spN,boxN,cigN,pdN,gtN,hmN):
    for o in g: o.color=(0.9,0.1,0.1,1)
def show(objs):
    for g in (canN,spN,boxN,cigN,pdN,gtN,hmN):
        for o in g: o.hide_render = o not in objs
co.data.ortho_scale=1.0
for act,frames,setp in (
    ('coop_canned_0',(20,26,40,60,96),lambda: (can.__setattr__('matrix_world',prop_world(W('bip01_l_hand'),ofs(*res['can']))),sp.__setattr__('matrix_world',prop_world(W('bip01_r_hand'),ofs(*res['spoon']))),show(canN+spN))),
    ('coop_repair_0',(30,60,90),lambda: (box.__setattr__('matrix_world',prop_world(W('bip01_l_hand'),ofs(*res['box']))),show(boxN))),
    ('coop_pda_0',(10,40),lambda: (pdo.__setattr__('matrix_world',prop_world(W('bip01_l_hand'),ofs(*res['pda']))),show(pdN))),
    ('coop_guitar_0',(0,80),lambda: (gt.__setattr__('matrix_world',prop_world(W('bip01_l_hand'),ofs((-1.651084,-1.341824,1.200789),(0.077492,-0.030020,0.090059)))),show(gtN))),
    ('coop_harmonica_0',(0,100),lambda: (hm.__setattr__('matrix_world',prop_world(W('bip01_l_hand'),ofs((0.0,-1.204452,-1.262921),(0.081856,-0.035081,0.011694)))),show(hmN))),
    ('coop_smoke_0',(20,40,70,100,150),lambda: (cig.__setattr__('matrix_world',prop_world(W('bip01_r_finger11'),ofs((9.0,0,0),(0.025,-0.02,0.0)))),show(cigN)))):
    for f in frames:
        use(arm,act,f); setp(); h=P['bip01_spine2'].head
        for v in ('q','side'): shoot(co,f"C:/Dev/anim_work/prev/mo_{act}_{v}_{f:03d}.png",v,(h.x,h.y,h.z-0.2))
