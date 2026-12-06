import sys; sys.path.insert(0,"C:/Dev/anim_work")
from common import *
bpy.ops.wm.open_mainfile(filepath="C:/Dev/anim_work/authored.blend")
addon_utils.enable("io_scene_xray", default_set=True)
for o in list(bpy.data.objects):
    if o.type=='EMPTY': bpy.data.objects.remove(o)
arm=[o for o in bpy.data.objects if o.type=='ARMATURE'][0]
bpy.context.view_layer.objects.active=arm; arm.select_set(True)
r=bpy.ops.xray_import.omf(directory="C:/Dev/anim_work/", files=[{"name":"stalker_animation.omf"}], import_motions=False, import_bone_parts=True)
print("PARTS",r,[ (c.name,len(c.bones)) for c in arm.data.collections])
mine=['coop_medkit_0','coop_bandage_0','coop_pills_0','coop_drink_0','coop_eat_0','coop_bread_0','coop_smoke_0','coop_canned_0','coop_repair_0','coop_pda_0','coop_guitar_0','coop_harmonica_0','coop_antirad_0']
arm.xray.motions_collection.clear()
for n in mine:
    m=arm.xray.motions_collection.add(); m.name=n
    a=bpy.data.actions[n]; a.xray.bonepart_name=''; a.xray.flags=0; a.xray.fps=30.0; a.xray.speed=1.0
    print("ACT",n,a.frame_range[:])
r=bpy.ops.xray_export.omf_file(filepath="C:/Dev/anim_work/coop_use_animation.omf", fmt_ver='cscop', export_mode='OVERWRITE', high_quality=False)
print("EXPORT",r)
