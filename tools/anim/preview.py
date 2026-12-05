import sys; sys.path.insert(0,"C:/Dev/anim_work")
from common import *
bpy.ops.wm.open_mainfile(filepath="C:/Dev/anim_work/authored.blend")
arm=[o for o in bpy.data.objects if o.type=='ARMATURE'][0]
for o in list(bpy.data.objects):
    if o.type=='EMPTY': bpy.data.objects.remove(o)
co=setup_render(arm)
acts=sys.argv[sys.argv.index('--')+1].split(',')
frames=[int(x) for x in sys.argv[sys.argv.index('--')+2].split(',')]
views=sys.argv[sys.argv.index('--')+3].split(',')
for a in acts:
    for f in frames:
        use(arm,a,f); h=arm.matrix_world@arm.pose.bones['bip01_spine2'].head
        for v in views: shoot(co,f"C:/Dev/anim_work/prev/{a}_{v}_{f:03d}.png",v,(h.x,h.y,h.z-0.15))
