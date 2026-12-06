import sys; sys.path.insert(0,"C:/Dev/anim_work")
from common import *
from xform import *
from mathutils import Matrix
arm=load(); arm.animation_data_create(); co=setup_render(arm); co.data.ortho_scale=0.55
bpy.context.scene.display.shading.color_type='OBJECT'
for o in bpy.data.objects:
    if o.type=='MESH': o.color=(0.75,0.75,0.75,1)
use(arm,'item_4_attack_0',50)
B=arm.matrix_world@arm.pose.bones['bip01_r_hand'].matrix
O=ofs((0,0,0),(0.087266,-0.078540,0.052360))
for f in ["dev_vodka.ogf","dev_drink_stalker.ogf","dev_drink_pivo.ogf","dev_samogon.ogf","kefir.ogf","water.ogf"]:
    before=set(bpy.data.objects)
    bpy.ops.xray_import.ogf(directory="C:/Dev/anim_work/props/game/", files=[{"name":f}])
    new=[o for o in bpy.data.objects if o not in before]
    root=[o for o in new if o.parent is None][0]
    ms=[o for o in new if o.type=='MESH']
    top=max((root.matrix_world.inverted()@(m.matrix_world@v.co)).z for m in ms for v in m.data.vertices)
    if f=="dev_vodka.ogf": VT=top
    print("TOP",f,round(top,3))
    sh=Matrix.Translation((0,0,VT-top))   # blender local z = x-ray y (up)
    root.matrix_world=prop_world(B,O)@sh
    for o in new: o.color=(0.9,0.1,0.1,1)
    h=B.to_translation()
    shoot(co,f"C:/Dev/anim_work/prev/drinkfix_{f[:-4]}.png",'side',(h.x,h.y,h.z))
    for o in new: o.hide_render=True
