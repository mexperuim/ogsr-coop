# Standing eat / drink animations, run after author.py (adds to authored.blend):
# the right arm, neck and head follow the NPCs' campfire item animation (item_1 sausage, item_2 bread, item_4 bottle),
# copied relative to the chest onto the standing idle; the left arm gets its own pose instead of hanging
# (drink: fist on the hip; eat: holds the rest of the food in front of the belly).
import sys; sys.path.insert(0,"C:/Dev/anim_work")
from common import *
from mathutils import Vector, Matrix, Quaternion
import math
bpy.ops.wm.open_mainfile(filepath="C:/Dev/anim_work/authored.blend")
addon_utils.enable("io_scene_xray", default_set=True)
for o in list(bpy.data.objects):
    if o.type=='EMPTY': bpy.data.objects.remove(o)
arm=[o for o in bpy.data.objects if o.type=='ARMATURE'][0]; P=arm.pose.bones
BASE='norm_torso_0_idle_0'
FWD=Vector((0,1,0)); UP=Vector((0,0,1)); RIGHT=Vector((1,0,0))
def smooth(x): x=max(0,min(1,x)); return x*x*(3-2*x)
def rot_about(b, R):
    pb=P[b]; h=pb.head.copy()
    pb.matrix=Matrix.Translation(h)@R.to_matrix().to_4x4()@Matrix.Translation(-h)@pb.matrix
    bpy.context.view_layer.update()
def solve(side, T, pole, w):
    if w<=0: return
    ua,fa,ha=f'bip01_{side}_upperarm',f'bip01_{side}_forearm',f'bip01_{side}_hand'
    S=P[ua].head.copy(); E=P[fa].head.copy(); W=P[ha].head.copy()
    T=W.lerp(T,w)
    a=(E-S).length; b=(W-E).length
    d=min(max((T-S).length,abs(a-b)+1e-3),a+b-1e-3)
    u=(T-S).normalized(); T=S+u*d
    x=(a*a-b*b+d*d)/(2*d); h=math.sqrt(max(a*a-x*x,0))
    v=(pole-S); v=(v-u*v.dot(u)).normalized()
    E2=S+u*x+v*h
    rot_about(ua,(E-S).rotation_difference(E2-S))
    E=P[fa].head.copy(); W=P[ha].head.copy()
    rot_about(fa,(W-E).rotation_difference(T-E))
def blend(a,b,t):
    la,ra,sa=a.decompose(); lb,rb,sb=b.decompose()
    return Matrix.LocRotScale(la.lerp(lb,t), ra.slerp(rb,t), sa.lerp(sb,t))
RCHAIN=['bip01_neck','bip01_head','bip01_r_clavicle','bip01_r_upperarm','bip01_r_forearm','bip01_r_hand']+[pb.name for pb in P if pb.name.startswith('bip01_r_finger')]
LFING=[pb.name for pb in P if pb.name.startswith('bip01_l_finger')]
use(arm,'item_5_attack_0',40); LGRIP={n:P[n].matrix_basis.copy() for n in LFING}
def wcurve(pts):
    def w(f):
        for (f0,v0),(f1,v1) in zip(pts,pts[1:]):
            if f0<=f<=f1: return v0+(v1-v0)*smooth((f-f0)/(f1-f0))
        return pts[-1][1]
    return w

def make(name, src, ltarget, lpole, lfist, N=108, a0=12, a1=96, head_w=1.0):
    src_n=int(bpy.data.actions[src].frame_range[1])
    lw=wcurve([(0,0.0),(16,1.0),(92,1.0),(107,0.0)])
    frames=[]
    for f in range(N):
        if f<a0: sf,w=0,smooth(f/a0)
        elif f>a1: sf,w=src_n,smooth((N-1-f)/(N-1-a1))
        else: sf,w=round((f-a0)/(a1-a0)*src_n),1.0
        use(arm,src,sf); S={n:P[n].matrix_basis.copy() for n in RCHAIN}
        use(arm,BASE,f)
        for n in RCHAIN:
            ww=w*head_w if n in ('bip01_neck','bip01_head') else w
            P[n].matrix_basis=blend(P[n].matrix_basis,S[n],ww)
        bpy.context.view_layer.update()
        ctx={'sp':P['bip01_spine'].head.copy(),'sp2':P['bip01_spine2'].head.copy(),'lt':P['bip01_l_thigh'].head.copy(),'pel':P['bip01_pelvis'].head.copy()}
        solve('l',ltarget(ctx),lpole(ctx),lw(f))
        b={pb.name:pb.matrix_basis.copy() for pb in P}
        for n in LFING: b[n]=blend(b[n],LGRIP[n],lw(f)*lfist)
        frames.append(b)
    act=bpy.data.actions.new(name); act.use_fake_user=True
    arm.animation_data.action=act
    if len(act.slots)==0: act.slots.new(id_type='OBJECT', name=arm.name)
    arm.animation_data.action_slot=act.slots[0]
    for f,b in enumerate(frames):
        for pb in P:
            pb.matrix_basis=b[pb.name]
            pb.keyframe_insert('location',frame=f); pb.keyframe_insert('rotation_euler',frame=f)
    act.xray.fps=30.0; act.xray.speed=1.0; act.xray.flags=bpy.data.actions[BASE].xray.flags
    print("MADE",name)

hip=lambda c: c['lt']+UP*0.13+RIGHT*(-0.07)+FWD*(-0.01)
hip_pole=lambda c: c['sp2']+RIGHT*(-0.8)+UP*(-0.2)+FWD*(-0.5)
belly=lambda c: c['sp2']+FWD*0.25+UP*(-0.31)+RIGHT*(-0.03)
belly_pole=lambda c: c['sp2']+RIGHT*(-0.6)+UP*(-0.6)+FWD*(-0.2)
for n in ('coop_drink_0','coop_eat_0','coop_bread_0'):
    if n in bpy.data.actions: bpy.data.actions.remove(bpy.data.actions[n])
make('coop_drink_0','item_4_attack_0',hip,hip_pole,0.8)
make('coop_eat_0','item_1_attack_0',belly,belly_pole,0.7)
make('coop_bread_0','item_2_attack_0',belly,belly_pole,0.7)
bpy.ops.wm.save_as_mainfile(filepath="C:/Dev/anim_work/authored.blend")
print("AUTHORED FOOD OK")
