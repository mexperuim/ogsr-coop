# every co-op clip: 8 evenly spaced frames, front-quarter view -> prev/all_<clip>_<k>.png
import sys; sys.path.insert(0,"C:/Dev/anim_work")
from common import *
bpy.ops.wm.open_mainfile(filepath="C:/Dev/anim_work/authored.blend")
arm=[o for o in bpy.data.objects if o.type=='ARMATURE'][0]
for o in list(bpy.data.objects):
    if o.type=='EMPTY': bpy.data.objects.remove(o)
co=setup_render(arm); sc=bpy.context.scene; sc.render.resolution_x=200; sc.render.resolution_y=280
acts=[a.name for a in bpy.data.actions if a.name.startswith('coop_')]
print("ACTS",acts)
for a in acts:
    n=int(bpy.data.actions[a].frame_range[1])
    for k in range(8):
        f=round(k*n/7)
        use(arm,a,f); h=arm.matrix_world@arm.pose.bones['bip01_spine2'].head
        shoot(co,f"C:/Dev/anim_work/prev/all_{a}_{k}.png","q",(h.x,h.y,h.z-0.15))
