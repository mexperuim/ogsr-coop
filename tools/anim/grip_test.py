# the injector held like a pistol in the right hand (pistol aim pose): barrel along the hand's +x, up its +y,
# grip origin G (hand frame) - renders the candidates given as -- z1,z2,...
import bpy, sys, addon_utils
sys.path.insert(0,"C:/Dev/anim_work")
from common import *
from xform import *
from mathutils import Vector, Matrix
bpy.ops.wm.open_mainfile(filepath="C:/Dev/anim_work/authored.blend")
addon_utils.enable("io_scene_xray", default_set=True)
arm=[o for o in bpy.data.objects if o.type=='ARMATURE'][0]; P=arm.pose.bones
zs=[float(z) for z in sys.argv[sys.argv.index('--')+1].split(',')]
gx=float(sys.argv[sys.argv.index('--')+2]) if len(sys.argv)>sys.argv.index('--')+2 else 0.065
gy=float(sys.argv[sys.argv.index('--')+3]) if len(sys.argv)>sys.argv.index('--')+3 else 0.0
use(arm,'norm_torso_1_aim_0',0)
W=lambda b: arm.matrix_world@P[b].matrix
before=set(bpy.data.objects)
bpy.ops.xray_import.ogf(directory="C:/Dev/anim_work/props/out/", files=[{"name":"coop_injector.ogf"}])
inj=[o for o in bpy.data.objects if o not in before and o.parent is None][0]
co=setup_render(arm); sc=bpy.context.scene; sc.display.shading.color_type='OBJECT'
for o in bpy.data.objects:
    if o.type=='MESH': o.color=(0.75,0.75,0.75,1)
for o in [inj]+list(inj.children): o.color=(0.9,0.15,0.1,1)
co.data.ortho_scale=0.45; sc.render.resolution_x=360; sc.render.resolution_y=360
import os
RL=Matrix(((0,0,-1),(0,1,0),(1,0,0))) if os.environ.get("FLIP","1")=="1" else Matrix(((0,0,1),(0,1,0),(-1,0,0)))
for i,z in enumerate(zs):
    G=Vector((gx,gy,z))
    QL=RL.to_4x4(); QL.translation=G
    Q=W('bip01_r_hand')@QL
    res=mat_to_hpb(ofs_from_world(W('bip01_r_hand'),Q))
    print("GRIP",i,z,"OFS",tuple(round(x,6) for x in res[0]),tuple(round(x,6) for x in res[1]))
    inj.matrix_world=prop_world(W('bip01_r_hand'),ofs(*res))
    p=W('bip01_r_hand').translation
    for v in ('front','side','q','ql'): shoot(co,f"C:/Dev/anim_work/prev/gt{i}_{v}.png",v,(p.x,p.y,p.z))
# the needle tip in the hand's frame: the injector vertex farthest from the grip
dg=bpy.context.evaluated_depsgraph_get()
Hi=W('bip01_r_hand').inverted(); best=None
for ob in inj.children:
    if ob.type!='MESH': continue
    me=ob.evaluated_get(dg).data
    for v in me.vertices:
        p=ob.matrix_world@v.co; d=(p-inj.matrix_world.translation).length
        if best is None or d>best[0]: best=(d,p)
print("TIPL",tuple(round(x,4) for x in Hi@best[1]),"dist",round(best[0],3),"GRIPL",tuple(round(x,4) for x in Hi@inj.matrix_world.translation))
