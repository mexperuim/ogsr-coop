# the antirad injector gun as a co-op prop: GA's first-person antirad model (gwr\equipment\antirad\antirad_hud.ogf)
# without the loose ampoule and the needle cap -> props/out/coop_injector.ogf. Local frame: origin in the grip,
# +Z along the barrel towards the needle, +Y up from the grip to the barrel. Prints the needle tip in that frame.
import bpy, addon_utils, bmesh, math, os
from mathutils import Vector, Matrix
addon_utils.enable("io_scene_xray", default_set=True)
import io_scene_xray.utils.obj as _xo
_xo.get_current_user=lambda: "ogsr-coop"
OUT="C:/Dev/anim_work/props/out/"; os.makedirs(OUT,exist_ok=True)
for o in list(bpy.data.objects): bpy.data.objects.remove(o)
bpy.ops.xray_import.ogf(directory="C:/Dev/anim_work/props/antirad/", files=[{"name":"antirad_hud.ogf"}])
ms=[o for o in bpy.data.objects if o.type=='MESH']
m=[o for o in ms if len(o.data.vertices)>500][0]
for o in ms:
    if o is not m: bpy.data.objects.remove(o)
# bake the rest pose into the mesh, drop the ampoule / cap vertices
gs=[g.name for g in m.vertex_groups]
drop={'cartrige','cartrige_probka','cartrige_liquid','cartrige_liquid_up','kolpak'}
dg=m.evaluated_get(bpy.context.evaluated_depsgraph_get()).data
world=[m.matrix_world@v.co for v in dg.vertices]
kill=[v.index for v in m.data.vertices if v.groups and gs[max(v.groups,key=lambda g:g.weight).group] in drop]
mw=m.matrix_world.copy(); m.parent=None
for md in list(m.modifiers): m.modifiers.remove(md)
for v,p in zip(m.data.vertices,world): v.co=p
m.matrix_world=Matrix.Identity(4)
for o in [o for o in bpy.data.objects if o.type=='ARMATURE']: bpy.data.objects.remove(o)
bm=bmesh.new(); bm.from_mesh(m.data); bm.verts.ensure_lookup_table()
bmesh.ops.delete(bm,geom=[bm.verts[i] for i in kill],context='VERTS'); bm.to_mesh(m.data); bm.free()
m.vertex_groups.clear()
vs=[v.co.copy() for v in m.data.vertices]
cx=sum(v.x for v in vs)/len(vs)
# grip: the lowest part of the body (the handle), its centre a third of the way up
low=min(v.z for v in vs); grip=[v for v in vs if v.z<low+0.04]
gy=sum(v.y for v in grip)/len(grip); gz=low+0.035
tipy=max(v.y for v in vs); tip=[v for v in vs if v.y>tipy-0.004]; tz=sum(v.z for v in tip)/len(tip)
print("INJ grip y",round(gy,3),"z",round(gz,3),"tip y",round(tipy,3),"z",round(tz,3),"verts",len(vs))
# local frame: x = world x, y = world z (up), z = world y (towards the needle)
R=Matrix(((1,0,0,0),(0,0,1,0),(0,1,0,0),(0,0,0,1)))   # (x,y,z)->(x,z,y): det -1, so mirror x back
R=Matrix(((-1,0,0,0),(0,0,1,0),(0,1,0,0),(0,0,0,1)))
T=R@Matrix.Translation(Vector((-cx,-gy,-gz)))
m.data.transform(T); m.data.update()
tipL=T@Vector((cx,tipy,tz))
print("INJ tip local",tuple(round(x,4) for x in tipL))
m.name="coop_injector"
ad=bpy.data.armatures.new("coop_injector_arm"); ao=bpy.data.objects.new("coop_injector",ad); bpy.context.scene.collection.objects.link(ao)
bpy.context.view_layer.objects.active=ao; bpy.ops.object.mode_set(mode='EDIT')
eb=ad.edit_bones.new("link"); eb.head=(0,0,0); eb.tail=(0,0.05,0); bpy.ops.object.mode_set(mode='OBJECT')
m.xray.isroot=False; m.parent=ao; vg=m.vertex_groups.new(name="link"); vg.add(list(range(len(m.data.vertices))),1.0,'REPLACE')
md=m.modifiers.new("arm",'ARMATURE'); md.object=ao
for o in bpy.data.objects: o.select_set(False)
ao.select_set(True); bpy.context.view_layer.objects.active=ao; ao.xray.isroot=True
r=bpy.ops.xray_export.ogf_file(filepath=OUT+"coop_injector.ogf", fmt_version='soc', texture_name_from_image_path=False, export_motions=False)
print("EXPORT",r,os.path.getsize(OUT+"coop_injector.ogf"))
