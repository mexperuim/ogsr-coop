# 30 frames of coop_antirad_0 with the injector, from the character's front-left (the forearm side) -> prev/sc_ar_NN.png
import sys; sys.path.insert(0,"C:/Dev/anim_work")
from common import *
from xform import *
from mathutils import Vector, Matrix
bpy.ops.wm.open_mainfile(filepath="C:/Dev/anim_work/authored.blend")
addon_utils.enable("io_scene_xray", default_set=True)
arm=[o for o in bpy.data.objects if o.type=='ARMATURE'][0]; P=arm.pose.bones
W=lambda b: arm.matrix_world@P[b].matrix
RL=Matrix(((0,0,1),(0,1,0),(-1,0,0))); QL=RL.to_4x4(); QL.translation=Vector((0.065,-0.01,-0.02))
before=set(bpy.data.objects)
bpy.ops.xray_import.ogf(directory="C:/Dev/anim_work/props/out/", files=[{"name":"coop_injector.ogf"}])
inj=[o for o in bpy.data.objects if o not in before and o.parent is None][0]
co=setup_render(arm); sc=bpy.context.scene; sc.display.shading.color_type='OBJECT'
sc.render.resolution_x=420; sc.render.resolution_y=480; co.data.ortho_scale=1.15
for ob in bpy.data.objects:
    if ob.type=='MESH': ob.color=(0.72,0.72,0.70,1)
for ob in [inj]+list(inj.children): ob.color=(0.85,0.2,0.12,1)
N=150
for k in range(30):
    f=round(k*149/29); use(arm,'coop_antirad_0',f)
    inj.matrix_world=W('bip01_r_hand')@QL
    inj.hide_render = f<9 or f>146
    h=(arm.matrix_world@P['bip01_spine2'].head)
    shoot(co,f"C:/Dev/anim_work/prev/sc_ar_{k:02d}.png",'q',(h.x,h.y,h.z-0.12))
