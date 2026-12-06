# the injector in the right hand (coop_antirad_0): held in the fist like a pistol (author.py aims the hand); prints the
# engine offset (HPB + position on bip01_r_hand) and renders frames with it
import sys; sys.path.insert(0,"C:/Dev/anim_work")
from common import *
from xform import *
from mathutils import Vector, Matrix
bpy.ops.wm.open_mainfile(filepath="C:/Dev/anim_work/authored.blend")
addon_utils.enable("io_scene_xray", default_set=True)
arm=[o for o in bpy.data.objects if o.type=='ARMATURE'][0]; P=arm.pose.bones
def W(b): return arm.matrix_world@P[b].matrix
def wp(b): return arm.matrix_world@P[b].head
def palm(s): return (W(f'bip01_{s}_hand').to_translation()*0.45+W(f'bip01_{s}_finger1').to_translation()*0.35+W(f'bip01_{s}_finger0').to_translation()*0.2)
UP=Vector((0,0,1))
TIP=Vector((0.0,0.1163,0.2674))
F=76
use(arm,'coop_antirad_0',F)
tr=wp('bip01_r_upperarm')-wp('bip01_l_upperarm'); tr.z=0; tr.normalize(); tf=UP.cross(tr)
site=wp('bip01_l_forearm').lerp(wp('bip01_l_hand'),0.35)+tr*0.035
o=palm('r'); d=site-o
print("AR dist palm->site",round(d.length,3),"tip",round(TIP.length,3))
# held like a pistol: the grip in the fist, the needle along the hand's +x (grip_test.py; author.py aims the hand)
RL=Matrix(((0,0,1),(0,1,0),(-1,0,0))); QL=RL.to_4x4(); QL.translation=Vector((0.065,-0.01,-0.02))
Q=W('bip01_r_hand')@QL
res=mat_to_hpb(ofs_from_world(W('bip01_r_hand'),Q))
print("OFS injector",res)
before=set(bpy.data.objects)
bpy.ops.xray_import.ogf(directory="C:/Dev/anim_work/props/out/", files=[{"name":"coop_injector.ogf"}])
inj=[o for o in bpy.data.objects if o not in before and o.parent is None][0]
co=setup_render(arm)
bpy.context.scene.display.shading.color_type='OBJECT'
for ob in bpy.data.objects:
    if ob.type=='MESH': ob.color=(0.75,0.75,0.75,1)
for ob in [inj]+list(inj.children): ob.color=(0.9,0.15,0.1,1)
co.data.ortho_scale=1.25
for f in (0,14,24,30,46,60,76,96,116,140):
    use(arm,'coop_antirad_0',f)
    inj.matrix_world=prop_world(W('bip01_r_hand'),ofs(*res))
    h=wp('bip01_spine2')
    for v in ('front','q','ql'): shoot(co,f"C:/Dev/anim_work/prev/ar_{v}_{f:03d}.png",v,(h.x,h.y,h.z-0.25))
# close-ups of the shot (-- close): the hands and the needle at the forearm
if 'close' in sys.argv:
    co.data.ortho_scale=0.55; bpy.context.scene.render.resolution_x=400; bpy.context.scene.render.resolution_y=400
    for f in (40,52,60,67,80,100):
        use(arm,'coop_antirad_0',f)
        inj.matrix_world=prop_world(W('bip01_r_hand'),ofs(*res))
        c=wp('bip01_l_forearm').lerp(wp('bip01_l_hand'),0.4)
        for v in ('front','q','ql','side'): shoot(co,f"C:/Dev/anim_work/prev/arc_{v}_{f:03d}.png",v,(c.x,c.y,c.z))
# how far the needle tip is from the forearm site at the shot frames (should be ~0 at 64, ~1 cm in at 67-86)
for f in (52,60,64,67,76,86,96):
    use(arm,'coop_antirad_0',f)
    tip=W('bip01_r_hand')@Vector((0.332,0.107,-0.020))
    tr=wp('bip01_r_upperarm')-wp('bip01_l_upperarm'); tr.z=0; tr.normalize()
    s=wp('bip01_l_forearm').lerp(wp('bip01_l_hand'),0.35)+tr*0.035
    print("TIPGAP",f,round((tip-s).length,3))
# the engine offset must give back the same placement (it went wrong once at pitch 90)
use(arm,'coop_antirad_0',76)
chk=prop_world(W('bip01_r_hand'),ofs(*res)); print("ROUNDTRIP",round(max(abs(a-b) for ra,rb in zip(chk,W('bip01_r_hand')@QL) for a,b in zip(ra,rb)),5))
