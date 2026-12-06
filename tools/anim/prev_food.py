import sys; sys.path.insert(0,"C:/Dev/anim_work")
from common import *
from xform import *
bpy.ops.wm.open_mainfile(filepath="C:/Dev/anim_work/authored.blend")
addon_utils.enable("io_scene_xray", default_set=True)
arm=[o for o in bpy.data.objects if o.type=='ARMATURE'][0]; P=arm.pose.bones
co=setup_render(arm); sc=bpy.context.scene; sc.render.resolution_x=220; sc.render.resolution_y=300
sc.display.shading.color_type='OBJECT'
for o in bpy.data.objects:
    if o.type=='MESH': o.color=(0.75,0.75,0.75,1)
tests=[('dev_vodka.ogf','coop_drink_0',(0,0,0),(0.087266,-0.078540,0.052360)),
       ('dev_kolbasa.ogf','coop_eat_0',(0.440521,1.378287,-0.644026),(0.104196,-0.010821,0.076969)),
       ('dev_bred.ogf','coop_bread_0',(-0.287979,1.560923,1.544060),(0.096910,-0.013594,0.107925))]
FR=[int(x) for x in sys.argv[sys.argv.index('--')+1].split(',')] if '--' in sys.argv else [6,20,40,60,75,90]
for f,act,a,p in tests:
    before=set(bpy.data.objects)
    bpy.ops.xray_import.ogf(directory="C:/Dev/anim_work/props/game/", files=[{"name":f}])
    new=[o for o in bpy.data.objects if o not in before]
    root=[o for o in new if o.parent is None][0]
    for o in new: o.color=(0.9,0.1,0.1,1)
    for fr in FR:
        use(arm,act,fr)
        root.matrix_world=prop_world(arm.matrix_world@P['bip01_r_hand'].matrix,ofs(a,p))
        h=P['bip01_spine2'].head
        for v in ('q','ql'): shoot(co,f"C:/Dev/anim_work/prev/fd_{act}_{v}_{fr:03d}.png",v,(h.x,h.y,h.z-0.2))
    for o in new: o.hide_render=True
