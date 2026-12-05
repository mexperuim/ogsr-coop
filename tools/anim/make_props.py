import bpy, addon_utils, bmesh, math, sys
from mathutils import Vector, Matrix
addon_utils.enable("io_scene_xray", default_set=True)
# never write the Windows user name into the models (revision owner / modifier)
import io_scene_xray.utils.obj as _xo
_xo.get_current_user=lambda: "ogsr-coop"
OUT="C:/Dev/anim_work/props/out/"
import os; os.makedirs(OUT,exist_ok=True)
def clear():
    for o in list(bpy.data.objects): bpy.data.objects.remove(o)
def export(obj,name):
    # one-bone skinned model, like the game's own props (a static model breaks the tessellated model shader)
    ad=bpy.data.armatures.new(name[:-4]+"_arm"); ao=bpy.data.objects.new(name[:-4],ad); bpy.context.scene.collection.objects.link(ao)
    bpy.context.view_layer.objects.active=ao; bpy.ops.object.mode_set(mode='EDIT')
    eb=ad.edit_bones.new("link"); eb.head=(0,0,0); eb.tail=(0,0.05,0); bpy.ops.object.mode_set(mode='OBJECT')
    obj.xray.isroot=False
    obj.parent=ao; vg=obj.vertex_groups.new(name="link"); vg.add(list(range(len(obj.data.vertices))),1.0,'REPLACE')
    md=obj.modifiers.new("arm",'ARMATURE'); md.object=ao
    obj=ao
    for o in bpy.data.objects: o.select_set(False)
    obj.select_set(True); bpy.context.view_layer.objects.active=obj
    obj.xray.isroot=True
    r=bpy.ops.xray_export.ogf_file(filepath=OUT+name, fmt_version='soc', texture_name_from_image_path=False, export_motions=False)
    print("EXPORT",name,r,os.path.exists(OUT+name) and os.path.getsize(OUT+name))

# ---- syringe ----
clear()
bpy.ops.xray_import.ogf(directory="C:/Dev/anim_work/props/", files=[{"name":"medkit_hud.ogf"}])
m=[o for o in bpy.data.objects if o.type=='MESH'][0]
mw=m.matrix_world.copy(); m.parent=None; m.matrix_world=mw
for md in list(m.modifiers): m.modifiers.remove(md)
m.vertex_groups.clear()
for o in [o for o in bpy.data.objects if o.type=='ARMATURE']: bpy.data.objects.remove(o)
bpy.context.view_layer.objects.active=m; m.select_set(True)
bpy.ops.object.transform_apply(location=True,rotation=True,scale=True)
vs=[v.co.copy() for v in m.data.vertices]
ys=[v.y for v in vs]; y0,y1=min(ys),max(ys)
def spread(lo,hi):
    sel=[v for v in vs if lo<=v.y<=hi]; return max((Vector((v.x,0,v.z))-Vector((sum(w.x for w in sel)/len(sel),0,sum(w.z for w in sel)/len(sel)))).length for v in sel)
L=y1-y0; endA=spread(y0,y0+L*0.1); endB=spread(y1-L*0.1,y1)
tip_at_max = endB<endA
cx=sum(v.x for v in vs)/len(vs); cz=sum(v.z for v in vs)/len(vs)
# grip = 40% from the bulb end
gy = (y0+L*0.40) if tip_at_max else (y1-L*0.40)
print("SYR len",round(L,3),"tip at",'+y' if tip_at_max else '-y', round(endA,3),round(endB,3))
# local frame: origin grip, +Z towards the needle tip
R=Matrix.Rotation(math.pi/2 if tip_at_max else -math.pi/2,4,'X')  # +y -> +z (or -y -> +z)
T=R@Matrix.Translation(Vector((-cx,-gy,-cz)))
m.data.transform(T); m.data.update()
print("SYR z range",round(min(v.co.z for v in m.data.vertices),3),round(max(v.co.z for v in m.data.vertices),3))
m.name="coop_syringe"
export(m,"coop_syringe.ogf")
mat_band=None

# ---- bandage roll (new) ----
clear()
bpy.ops.xray_import.ogf(directory="C:/Dev/anim_work/props/", files=[{"name":"bandage_hud.ogf"}])
src=[o for o in bpy.data.objects if o.type=='MESH'][0]
mat=src.material_slots[0].material
for o in list(bpy.data.objects): bpy.data.objects.remove(o)
me=bpy.data.meshes.new("coop_bandage_roll"); ob=bpy.data.objects.new("coop_bandage_roll",me); bpy.context.scene.collection.objects.link(ob)
bm=bmesh.new(); uv=bm.loops.layers.uv.new("Texture")
N=16; r=0.026; h=0.075
ring0=[bm.verts.new((r*math.cos(2*math.pi*i/N),r*math.sin(2*math.pi*i/N),-h/2)) for i in range(N)]
ring1=[bm.verts.new((r*math.cos(2*math.pi*i/N),r*math.sin(2*math.pi*i/N), h/2)) for i in range(N)]
U0,U1,V0,V1=0.03,0.97,0.04,0.26   # gauze strip of the texture
for i in range(N):
    j=(i+1)%N
    f=bm.faces.new((ring0[i],ring0[j],ring1[j],ring1[i]))
    us=(U0+(U1-U0)*i/N, U0+(U1-U0)*(i+1)/N)
    for l,(u,v) in zip(f.loops,((us[0],V0),(us[1],V0),(us[1],V1),(us[0],V1))): l[uv].uv=(u,v)
for ring,flip,(cu,cv) in ((ring0,True,(0.125,0.736)),(ring1,False,(0.125,0.505))):
    c=bm.verts.new((0,0,ring[0].co.z))
    for i in range(N):
        j=(i+1)%N
        vs3=(c,ring[j],ring[i]) if flip else (c,ring[i],ring[j])
        f=bm.faces.new(vs3)
        for l in f.loops:
            p=l.vert.co; l[uv].uv=(cu+p.x/r*0.055, cv+p.y/r*0.075)
# a short loose end hanging off the roll
t0=bm.verts.new((r,-0.0,-h/2)); t1=bm.verts.new((r,0,h/2)); t2=bm.verts.new((r+0.004,-0.05,h/2)); t3=bm.verts.new((r+0.004,-0.05,-h/2))
b0,b1,b2,b3=[bm.verts.new(v.co+Vector((0.0006,0,0))) for v in (t0,t1,t2,t3)]
for vs4 in ((t0,t1,t2,t3),(b3,b2,b1,b0)):
    f=bm.faces.new(vs4)
    for l,(u,v) in zip(f.loops,((0.1,V0),(0.1,V1),(0.3,V1),(0.3,V0))): l[uv].uv=(u,v)
bm.normal_update(); bm.to_mesh(me); bm.free()
me.materials.append(mat)
export(ob,"coop_bandage_roll.ogf")
