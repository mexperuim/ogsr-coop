import sys; sys.path.insert(0,"C:/Dev/anim_work")
from common import *
from xform import *
arm=load(); arm.animation_data_create(); co=setup_render(arm); co.data.ortho_scale=0.6; bpy.context.scene.display.shading.color_type='OBJECT'
tests=[('dev_vodka.ogf','item_4_attack_0',50,(0,0,0),(0.087266,-0.078540,0.052360)),
       ('dev_bred.ogf','item_2_attack_0',50,(-0.287979,1.560923,1.544060),(0.096910,-0.013594,0.107925)),
       ('dev_kolbasa.ogf','item_1_attack_0',50,(0.440521,1.378287,-0.644026),(0.104196,-0.010821,0.076969))]
for f,act,fr,a,p in tests:
    before=set(bpy.data.objects)
    bpy.ops.xray_import.ogf(directory="C:/Dev/anim_work/props/game/", files=[{"name":f}])
    new=[o for o in bpy.data.objects if o not in before]
    root=[o for o in new if o.parent is None][0]
    use(arm,act,fr)
    B=arm.matrix_world@arm.pose.bones['bip01_r_hand'].matrix
    root.matrix_world=prop_world(B,ofs(a,p))
    for o in new: o.color=(0.9,0.1,0.1,1)
    h=B.to_translation()
    for v in ('q','side'): shoot(co,f"C:/Dev/anim_work/props/val_{f[:-4]}_{v}.png",v,(h.x,h.y,h.z))
    for o in new: o.hide_render=True
    print("VAL",f,[o.type for o in new])
