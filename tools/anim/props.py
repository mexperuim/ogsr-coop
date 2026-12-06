import sys; sys.path.insert(0,"C:/Dev/anim_work")
from common import *
from xform import *
from mathutils import Vector, Matrix
bpy.ops.wm.open_mainfile(filepath="C:/Dev/anim_work/authored.blend")
addon_utils.enable("io_scene_xray", default_set=True)
for o in list(bpy.data.objects):
    if o.type=='EMPTY': bpy.data.objects.remove(o)
arm=[o for o in bpy.data.objects if o.type=='ARMATURE'][0]; P=arm.pose.bones
def imp(d,f):
    before=set(bpy.data.objects)
    bpy.ops.xray_import.ogf(directory=d, files=[{"name":f}])
    new=[o for o in bpy.data.objects if o not in before]
    root=[o for o in new if o.parent is None][0]
    ms=[o for o in new if o.type=='MESH']
    pts=[root.matrix_world.inverted()@(m.matrix_world@v.co) for m in ms for v in m.data.vertices]
    lo=Vector([min(p[i] for p in pts) for i in range(3)]); hi=Vector([max(p[i] for p in pts) for i in range(3)])
    print("IMP",f,"size",tuple(round(x,3) for x in hi-lo),"centre",tuple(round(x,3) for x in (lo+hi)/2))
    return root,(lo+hi)/2,hi-lo
def W(b): return arm.matrix_world@P[b].matrix
def palm(s): return (W(f'bip01_{s}_hand').to_translation()*0.45+W(f'bip01_{s}_finger1').to_translation()*0.35+W(f'bip01_{s}_finger0').to_translation()*0.2)
def frame_from(z,xhint,origin):
    z=z.normalized(); x=(xhint-z*xhint.dot(z)).normalized(); y=z.cross(x)
    M=Matrix((x,y,z)).transposed().to_4x4(); M.translation=origin; return M
FWD=Vector((0,1,0)); UP=Vector((0,0,1)); RIGHT=Vector((1,0,0))
res={}
# syringe: right palm, needle towards the side of the neck at the jab
syr,sc,ss=imp("C:/Dev/anim_work/props/out/","coop_syringe.ogf")
use(arm,'coop_medkit_0',66)
neck=P['bip01_l_upperarm'].head.lerp(P['bip01_l_forearm'].head,0.25)+RIGHT*(-0.01)
o=palm('r'); Q=frame_from(neck-o, UP, o)
Bh=W('bip01_r_hand'); res['syringe']=mat_to_hpb(ofs_from_world(Bh,Q)); print("OFS syringe",res['syringe'])
# medkit: left palm, box flat (thin axis up), centred a bit above the palm
kit,kc,ks=imp("C:/Dev/anim_work/props/game/","dev_aptechka_low.ogf")
use(arm,'coop_medkit_0',60)
thin=min(range(3),key=lambda i:ks[i]); longi=max(range(3),key=lambda i:ks[i])
axes=[Vector((1,0,0)),Vector((0,1,0)),Vector((0,0,1))]
o=palm('l')+UP*(ks[thin]/2+0.015)
# rotation taking kit's thin axis to UP and long axis to RIGHT
R=Matrix((RIGHT,UP.cross(RIGHT),UP)).transposed()   # world columns: x=RIGHT,y=?,z=UP
Kloc=Matrix((axes[longi],axes[thin].cross(axes[longi]),axes[thin])).transposed()
Q=(R@Kloc.inverted()).to_4x4(); Q.translation=o-(R@Kloc.inverted())@kc
Bh=W('bip01_l_hand'); res['medkit']=mat_to_hpb(ofs_from_world(Bh,Q)); print("OFS medkit",res['medkit'])
# bandage roll: right palm, roll axis along the left forearm (it wraps round it)
roll,rc,rs=imp("C:/Dev/anim_work/props/out/","coop_bandage_roll.ogf")
use(arm,'coop_bandage_0',50)
ax=(W('bip01_l_hand').to_translation()-W('bip01_l_forearm').to_translation())
pr=palm('r'); a0=W('bip01_l_forearm').to_translation(); u=ax.normalized()
near=a0+u*(pr-a0).dot(u); away=(pr-near); away=away-u*away.dot(u); away.normalize()
o=near+away*(0.045+0.028)
Q=frame_from(ax, UP, o)   # roll's own axis is local Z, resting on the forearm

res['roll']=mat_to_hpb(ofs_from_world(W('bip01_r_hand'),Q)); print("OFS roll",res['roll'])
# pill tube (the drug items' own models, e.g. drug_coagulant): right palm, across the hand
tube,tc,ts=imp("C:/Dev/anim_work/props/game/","drug_coagulant.ogf")
use(arm,'coop_pills_0',20)
fa=(W('bip01_l_hand').to_translation()-W('bip01_l_forearm').to_translation()).normalized()
across=UP   # the tube stands up in the left fist
o=palm('l')
longi=max(range(3),key=lambda i:ts[i]); axes=[Vector((1,0,0)),Vector((0,1,0)),Vector((0,0,1))]
Rw=frame_from(across,fa,Vector((0,0,0)))          # world: tube's long axis across the palm
Kl=frame_from(axes[longi],axes[(longi+1)%3],Vector((0,0,0)))  # its own long axis -> z
Q=Rw@Kl.inverted(); Q.translation=o-(Q.to_3x3()@tc)
res['pills']=mat_to_hpb(ofs_from_world(W('bip01_l_hand'),Q)); print("OFS pills",res['pills'])
# render frames with the props riding the bones like the engine does
co=setup_render(arm)
bpy.context.scene.display.shading.color_type='OBJECT'
for o in bpy.data.objects:
    if o.type=='MESH': o.color=(0.75,0.75,0.75,1)
for o in [syr,roll]+list(kit.children)+list(tube.children)+[tube]: o.color=(0.9,0.15,0.1,1)
def place(f):
    use(arm,'coop_medkit_0',f)
    syr.matrix_world=prop_world(W('bip01_r_hand'),ofs(*res['syringe']))
    kit.matrix_world=prop_world(W('bip01_l_hand'),ofs(*res['medkit']))
    roll.hide_render=True; syr.hide_render=False
    for c in kit.children: c.hide_render=False
for f in (20,40,66,90):
    place(f); h=P['bip01_spine2'].head
    for v in ('q','ql'): shoot(co,f"C:/Dev/anim_work/prev/mk3_{v}_{f:03d}.png",v,(h.x,h.y,h.z-0.15))
import json; json.dump({k:[list(v[0]),list(v[1])] for k,v in res.items()},open("C:/Dev/anim_work/props/offsets.json","w"))
co.data.ortho_scale=0.55
for f in (40,66):
    place(f); h=P['bip01_r_hand'].head
    for v in ('q','ql','side','front'): shoot(co,f"C:/Dev/anim_work/prev/mk3z_{v}_{f:03d}.png",v,(h.x,h.y,h.z))

def place_b(f):
    use(arm,'coop_bandage_0',f)
    roll.matrix_world=prop_world(W('bip01_r_hand'),ofs(*res['roll'])); roll.hide_render=False; syr.hide_render=True
    for c in kit.children: c.hide_render=True
co.data.ortho_scale=0.7
for f in (30,45,60):
    place_b(f); h=P['bip01_l_hand'].head
    for v in ('q','ql','side'): shoot(co,f"C:/Dev/anim_work/prev/bd3_{v}_{f:03d}.png",v,(h.x,h.y,h.z))
# check: hpb roundtrip
import random
for _ in range(3):
    a=(random.uniform(-3,3),random.uniform(-1.4,1.4),random.uniform(-3,3)); O=ofs(a,(0.1,0.2,0.3)); a2,p2=mat_to_hpb(O)
    print("RT",max(abs(x-y) for r1,r2 in zip(O,ofs(a2,p2)) for x,y in zip(r1,r2)))
place(66)
for o in [syr]+list(syr.children):
    print("SYRO",o.name,o.type,len(o.data.vertices) if o.type=='MESH' else '')
ms=[o for o in [syr]+list(syr.children) if o.type=='MESH']
pts=[m.matrix_world@v.co for m in ms for v in m.data.vertices]
print("SYRW min",tuple(round(min(p[i] for p in pts),3) for i in range(3)),"max",tuple(round(max(p[i] for p in pts),3) for i in range(3)))
print("PALM",tuple(round(x,3) for x in palm('r')),"HD",tuple(round(x,3) for x in P['bip01_head'].head))
print("SYRMW",syr.matrix_world)

def place_p(f):
    use(arm,'coop_pills_0',f)
    tube.matrix_world=prop_world(W('bip01_l_hand'),ofs(*res['pills']))
    for o in [tube]+list(tube.children): o.hide_render=False
    roll.hide_render=True; syr.hide_render=True
    for c in kit.children: c.hide_render=True
co.data.ortho_scale=0.9
for f in (20,44):
    place_p(f); h=P['bip01_spine2'].head
    for v in ('q','side','front'): shoot(co,f"C:/Dev/anim_work/prev/pl3_{v}_{f:03d}.png",v,(h.x,h.y,h.z-0.12))
