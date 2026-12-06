# first-person cigarette for the GA hands' kolbasa_eat motion: GA's kolbasa_hud skeleton (+ its motion refs) with the
# sausage mesh swapped for GA's cigarette (weapons\sigaret\sigaret.ogf: filter at y 0, glowing tip at +0.07), turned
# so it sits in the fingers: filter at FILTER, lit end along LIT. -> props/out/coop_sigaret_hud.ogf
import bpy, addon_utils, bmesh, os, sys
from mathutils import Vector, Matrix
addon_utils.enable("io_scene_xray", default_set=True)
import io_scene_xray.utils.obj as _xo
_xo.get_current_user=lambda: "ogsr-coop"
D="C:/Dev/anim_work/props/smoke/"; OUT="C:/Dev/anim_work/props/out/"
# where the filter sits (between the thumb and index fingertips, item frame) and where the lit end points (up out of
# the fist and a little away from the face, so it shows while the hand comes up; item +x = screen up, -y = away)
A=sys.argv[sys.argv.index('--')+1:] if '--' in sys.argv else []
FILTER=Vector(tuple(float(v) for v in A[0].split(','))) if A and ',' in A[0] else Vector((-0.02,0.02,-0.008))
LIT=Vector(tuple(float(v) for v in A[1].split(','))).normalized() if len(A)>1 and ',' in A[1] else Vector((0.6,-0.3,-0.6)).normalized()
for o in list(bpy.data.objects): bpy.data.objects.remove(o)
bpy.ops.xray_import.ogf(directory=D, files=[{"name":"kolbasa_hud.ogf"}])
arm=[o for o in bpy.data.objects if o.type=='ARMATURE'][0]
print("KOL bones",[b.name for b in arm.data.bones],"root",[b.name for b in arm.data.bones if not b.parent])
x=arm.xray
for k in dir(x):
    if 'motion' in k.lower() or 'ref' in k.lower(): print("XRAY",k,getattr(x,k,None))
try: print("REFS",[r.name for r in x.motionrefs_collection])
except Exception as e: print("REFS?",e)
for o in [o for o in bpy.data.objects if o.type=='MESH']: bpy.data.objects.remove(o)
before=set(bpy.data.objects)
bpy.ops.xray_import.ogf(directory=D, files=[{"name":"sigaret.ogf"}])
new=[o for o in bpy.data.objects if o not in before]
ms=[o for o in new if o.type=='MESH']
for m in ms:
    dg=m.evaluated_get(bpy.context.evaluated_depsgraph_get()).data
    world=[m.matrix_world@v.co for v in dg.vertices]
    m.parent=None
    for md in list(m.modifiers): m.modifiers.remove(md)
    for v,p in zip(m.data.vertices,world): v.co=p
    m.matrix_world=Matrix.Identity(4)
    print("SIG mesh",m.name,len(world),"y",round(min(p.y for p in world),4),round(max(p.y for p in world),4),
          "x",round(min(p.x for p in world),4),round(max(p.x for p in world),4),"z",round(min(p.z for p in world),4),round(max(p.z for p in world),4),
          "mat",[s.material.name for s in m.material_slots],[ (s.material.xray.eshader if s.material else '') for s in m.material_slots])
    for img in bpy.data.images: print("IMG",img.name,img.filepath)
for o in new:
    if o.type!='MESH': bpy.data.objects.remove(o)
root=[b.name for b in arm.data.bones if not b.parent][0]
for m in ms:
    # importer world space is the game's x,z,y; the bone frames are from the kolbasa armature, so +y here = lead_gun +y
    m.data.transform(Matrix.Translation(FILTER)@Vector((0,1,0)).rotation_difference(LIT).to_matrix().to_4x4()@Matrix.Translation(Vector((0,0,-0.0047)))); m.data.update()
    m.vertex_groups.clear(); vg=m.vertex_groups.new(name=root); vg.add(list(range(len(m.data.vertices))),1.0,'REPLACE')
    m.xray.isroot=False; m.parent=arm; md=m.modifiers.new("arm",'ARMATURE'); md.object=arm
for o in bpy.data.objects: o.select_set(False)
arm.select_set(True); bpy.context.view_layer.objects.active=arm
if '--test' in sys.argv: sys.exit(0)
r=bpy.ops.xray_export.ogf_file(filepath=OUT+"coop_sigaret_hud.ogf", fmt_version='soc', texture_name_from_image_path=False, export_motions=False)
print("EXPORT",r,os.path.getsize(OUT+"coop_sigaret_hud.ogf"))
