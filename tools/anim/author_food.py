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
def base(f):
    # every bone back to rest first: a bone the idle clip doesn't key would keep the last pose set (runs differed)
    for pb in P: pb.matrix_basis=Matrix.Identity(4)
    use(arm,BASE,f)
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

def make(name, src, ltarget, lpole, lfist, N=108, a0=12, a1=96, head_w=1.0, s0=0, s1=None, ik_blend=False, lweight=1.0):
    src_n=int(bpy.data.actions[src].frame_range[1]) if s1 is None else s1
    _lw=wcurve([(0,0.0),(16,1.0),(N-16,1.0),(N-1,0.0)]); lw=lambda f: _lw(f)*lweight
    frames=[]
    for f in range(N):
        if f<a0: sf,w=s0,smooth(f/a0)
        elif f>a1: sf,w=src_n,smooth((N-1-f)/(N-1-a1))
        else: sf,w=round(s0+(f-a0)/(a1-a0)*(src_n-s0)),1.0
        use(arm,src,sf); S={n:P[n].matrix_basis.copy() for n in RCHAIN}
        base(f)
        if w>=0.999 or not ik_blend:
            for n in RCHAIN:
                ww=w*head_w if n in ('bip01_neck','bip01_head') else w
                P[n].matrix_basis=blend(P[n].matrix_basis,S[n],ww)
            bpy.context.view_layer.update()
        else:
            # where the copied pose puts the hand and the elbow (on this frame's idle body)
            idle={n:P[n].matrix_basis.copy() for n in RCHAIN}
            for n in RCHAIN: P[n].matrix_basis=S[n]
            bpy.context.view_layer.update()
            th=P['bip01_r_hand'].head.copy(); te=P['bip01_r_forearm'].head.copy()
            for n in RCHAIN: P[n].matrix_basis=idle[n]
            bpy.context.view_layer.update()
            # neck / head / clavicle blend as before; the arm by IK along a straight line, the elbow towards the copy's
            for n in ('bip01_neck','bip01_head','bip01_r_clavicle'):
                ww=w*head_w if n in ('bip01_neck','bip01_head') else w
                P[n].matrix_basis=blend(P[n].matrix_basis,S[n],ww)
            bpy.context.view_layer.update()
            solve('r',th,te+(te-P['bip01_r_upperarm'].head)*0.5,w)
            # the hand's own turn and the fingers blend
            for n in ['bip01_r_hand']+[k for k in RCHAIN if k.startswith('bip01_r_finger')]:
                P[n].matrix_basis=blend(P[n].matrix_basis,S[n],w)
            bpy.context.view_layer.update()
        ctx={'sp':P['bip01_spine'].head.copy(),'sp2':P['bip01_spine2'].head.copy(),'lt':P['bip01_l_thigh'].head.copy(),'pel':P['bip01_pelvis'].head.copy()}
        _tr=P['bip01_r_upperarm'].head-P['bip01_l_upperarm'].head; _tr.z=0; _tr.normalize(); ctx['tr']=_tr; ctx['tf']=UP.cross(_tr)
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

hip=lambda c: c['lt']+UP*0.13+RIGHT*(-0.13)+FWD*0.02   # (further out: the fist sank into the hip)
hip_pole=lambda c: c['sp2']+RIGHT*(-0.8)+UP*(-0.2)+FWD*(-0.5)
belly=lambda c: c['sp2']+FWD*0.25+UP*(-0.31)+RIGHT*(-0.03)
belly_pole=lambda c: c['sp2']+RIGHT*(-0.6)+UP*(-0.6)+FWD*(-0.2)
for n in ('coop_drink_0','coop_eat_0','coop_bread_0','coop_smoke_0','coop_canned_0','coop_repair_0','coop_pda_0','coop_guitar_0','coop_harmonica_0'):
    if n in bpy.data.actions: bpy.data.actions.remove(bpy.data.actions[n])
# drink: the left arm stays relaxed at the side (the idle's own arm): the fist on the hip flared the elbow and pushed
# the left shoulder up into a lump
make('coop_drink_0','item_4_attack_0',hip,hip_pole,0.0,ik_blend=True,lweight=0.0)
# smoking: two drags from the campfire smoking loop (item_3_attack_0 236..422), 7 s like the engine's use time
make('coop_smoke_0','item_3_attack_0',hip,hip_pole,0.8,N=210,a0=14,a1=194,s0=236,s1=422)
# coop_eat_0 / coop_bread_0: by IK below (the campfire arm copied onto the standing idle held the food out at arm's length)
# smoking: two drags from the campfire smoking loop (item_3_attack_0 236..422), 7 s like the engine's use time

# ---------- IK-planned ones (both hands): canned food with a spoon, the repair kit ----------
def build_ik(name, N, rplan, lplan, rpole, lpole, rfist, lfist, head=None, rtilt=None):
    frames=[]
    for f in range(N):
        base(f)
        c={'f':f,'rh':P['bip01_r_hand'].head.copy(),'lh':P['bip01_l_hand'].head.copy(),'sp2':P['bip01_spine2'].head.copy(),'hd':P['bip01_head'].head.copy(),
           'rs':P['bip01_r_upperarm'].head.copy(),'ls':P['bip01_l_upperarm'].head.copy(),
           'hip':P['bip01_l_thigh'].head.copy()+UP*0.13+RIGHT*(-0.13)+FWD*0.02}
        rt_=(c['rs']-c['ls']); rt_.z=0; rt_.normalize(); c['tr']=rt_; c['tf']=UP.cross(rt_); c['tc']=(c['rs']+c['ls'])/2
        if head:
            a=head(f)
            if abs(a)>1e-4:
                rot_about('bip01_neck',Matrix.Rotation(a*0.45,3,'X').to_quaternion())
                rot_about('bip01_head',Matrix.Rotation(a*0.55,3,'X').to_quaternion())
        lt,lw_=lplan(f,c); solve('l',lt,lpole(c),lw_)
        rt,rw_=rplan(f,c); solve('r',rt,rpole(c),rw_)
        if rtilt:
            a=rtilt(f)
            if abs(a)>1e-4: rot_about('bip01_r_hand',Matrix.Rotation(a,3,c['tr']).to_quaternion())
        b={pb.name:pb.matrix_basis.copy() for pb in P}
        for n in LFING: b[n]=blend(b[n],LGRIP[n],lfist(f))
        for n in RFING: b[n]=blend(b[n],RGRIP[n],rfist(f))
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
RFING=[pb.name for pb in P if pb.name.startswith('bip01_r_finger')]
use(arm,'item_5_attack_0',40); RGRIP={n:P[n].matrix_basis.copy() for n in RFING}
def vcurve(pts):
    def v(f,c):
        for (f0,a),(f1,b) in zip(pts,pts[1:]):
            if f0<=f<=f1:
                a=a(c) if callable(a) else a; b=b(c) if callable(b) else b
                return a.lerp(b,smooth((f-f0)/(f1-f0)))
        b=pts[-1][1]; return b(c) if callable(b) else b
    return v
rpole=lambda c:c['sp2']+RIGHT*0.6+UP*(-0.5)+FWD*(-0.3)
lpole=lambda c:c['sp2']+RIGHT*(-0.6)+UP*(-0.5)+FWD*(-0.3)
mouth=lambda c: c['hd']+FWD*0.125+UP*0.005

# canned food: the can (the item's own model) in the left hand at the chest, the right hand spoons from it to the mouth 3x
N=120
can=lambda c: c['sp2']+c['tf']*0.30+UP*(-0.26)+c['tr']*(-0.03)   # the chest's own frame (the idle torso is turned)
dip_hi=lambda c: can(c)+c['tr']*0.07+UP*0.13+c['tf']*0.01
dip_lo=lambda c: can(c)+c['tr']*0.07+UP*0.07+c['tf']*0.01
at_m=lambda c: mouth(c)+c['tf']*0.10+UP*(-0.06)+c['tr']*0.04
pts=[(0,lambda c:c['rh']),(16,dip_hi)]
for k,f0 in enumerate((16,44,72)):
    pts+=[(f0+5,dip_lo),(f0+9,dip_hi),(f0+18,at_m),(f0+24,at_m),(f0+28,dip_hi)]
pts+=[(106,dip_hi),(119,lambda c:c['rh'])]
r_can=vcurve(pts)
l_can=vcurve([(0,lambda c:c['lh']),(14,can),(106,can),(119,lambda c:c['lh'])])
wN=wcurve([(0,0.0),(10,1.0),(108,1.0),(119,0.0)])
look=lambda f: -math.radians(10)*wN(f)
build_ik('coop_canned_0',N,lambda f,c:(r_can(f,c),wN(f)),lambda f,c:(l_can(f,c),wN(f)),
         lambda c:c['sp2']+c['tr']*0.7+UP*(-0.6)+c['tf']*0.1,lpole,   # elbow out to the side (down and in sank it into the chest)
         wcurve([(0,0.0),(10,0.6),(108,0.6),(119,0.0)]),wcurve([(0,0.0),(10,0.8),(108,0.8),(119,0.0)]),head=look)

# sausage / bread: the food held close in front of the chest in the right hand, three bites (up to the mouth, a
# moment there, back down), the head dips a little towards it; the left fist on the hip
N=120
hold=lambda c: c['sp2']+FWD*0.27+UP*(-0.14)+RIGHT*0.11
bite=lambda c: mouth(c)+FWD*0.11+UP*(-0.07)+RIGHT*0.05
pts=[(0,lambda c:c['rh']),(14,hold)]
for f0 in (18,50,82):
    pts+=[(f0+8,bite),(f0+16,bite),(f0+26,hold)]
pts+=[(108,hold),(119,lambda c:c['rh'])]
r_eat=vcurve(pts)
wN=wcurve([(0,0.0),(12,1.0),(108,1.0),(119,0.0)])
def near_mouth(f):
    for f0 in (18,50,82):
        if f0+4<=f<=f0+22: return smooth(min(f-(f0+4),(f0+22)-f)/5.0)
    return 0.0
for nm in ('coop_eat_0','coop_bread_0'):
    build_ik(nm,N,lambda f,c:(r_eat(f,c),wN(f)),lambda f,c:(c['hip'],wN(f)),rpole,
             lambda c:c['sp2']+RIGHT*(-0.8)+UP*(-0.2)+FWD*(-0.5),
             wcurve([(0,0.0),(12,0.7),(108,0.7),(119,0.0)]),wcurve([(0,0.0),(12,0.8),(108,0.8),(119,0.0)]),
             head=lambda f:-math.radians(4)*wN(f)-math.radians(8)*near_mouth(f))

# repair kit: the tool box in the left hand at the belt, the right hand works in it (rummages, turns), the head down
N=150
box=lambda c: c['sp2']+c['tf']*0.30+UP*(-0.50)+c['tr']*(-0.06)   # (the chest's frame, as the PDA)
work=lambda c: box(c)+c['tr']*0.12+UP*0.30+c['tf']*0.02
pts=[(0,lambda c:c['rh']),(18,work)]
for i,f0 in enumerate(range(18,126,12)):
    o=Vector(((-1)**i*0.03,0.02*((i%3)-1),0.0))
    pts+=[(f0+6,lambda c,o=o: work(c)+o+UP*(-0.06)),(f0+12,lambda c,o=o: work(c)+o*0.5)]
pts+=[(149,lambda c:c['rh'])]
r_rep=vcurve(pts)
l_rep=vcurve([(0,lambda c:c['lh']),(16,box),(134,box),(149,lambda c:c['lh'])])
wN=wcurve([(0,0.0),(12,1.0),(136,1.0),(149,0.0)])
build_ik('coop_repair_0',N,lambda f,c:(r_rep(f,c),wN(f)),lambda f,c:(l_rep(f,c),wN(f)),rpole,
         lambda c:c['sp2']+RIGHT*(-0.5)+UP*(-0.6)+FWD*(-0.4),
         wcurve([(0,0.0),(12,0.8),(136,0.8),(149,0.0)]),wcurve([(0,0.0),(12,0.9),(136,0.9),(149,0.0)]),
         head=lambda f:-math.radians(22)*wN(f))
# ---------- loops (played while it lasts): the PDA, instruments ----------
# PDA: held in the left hand at the lower chest, well in front (forearm level), the right index finger reads it:
# taps in different spots, a swipe across, a pause; the head looks down at it, glances up once, breathes a little.
# All in the chest's own frame (the idle torso is turned). Loops: the last frame meets the first.
N=180
def pda(c,f=0):
    br=math.sin(2*math.pi*f/90)*0.006                     # breathing: two slow rises per loop
    return c['tc']+c['tf']*0.38+UP*(-0.14+br)+c['tr']*(-0.06)
def scr(c,f,dx,dz,lift=0.0):                               # a point on the screen (dx right, dz up), lift off it
    return pda(c,f)+c['tr']*(0.08+dx)+UP*(0.05+dz)+c['tf']*(0.02+lift)
hov=lambda dx,dz: (lambda c,f: scr(c,f,dx,dz,0.03))
tch=lambda dx,dz: (lambda c,f: scr(c,f,dx,dz,0.0))
keys=[(0,hov(0,0)),
      (10,hov(0.01,0.02)),(14,tch(0.01,0.02)),(20,hov(0.01,0.02)),              # tap
      (32,hov(-0.02,0.0)),(36,tch(-0.02,0.0)),(42,hov(-0.02,0.0)),             # tap
      (54,hov(-0.03,0.03)),(58,tch(-0.03,0.03)),(70,tch(0.03,0.03)),(76,hov(0.03,0.03)),   # swipe across
      (96,hov(0.0,0.0)),                                                        # pause, reading
      (108,hov(0.02,-0.01)),(112,tch(0.02,-0.01)),(117,hov(0.02,-0.01)),       # double tap
      (121,tch(0.02,-0.01)),(127,hov(0.02,-0.01)),
      (140,hov(0.0,0.035)),(150,tch(0.0,0.035)),(150,tch(0.0,0.035)),(156,tch(0.0,0.0)),(164,hov(0.0,0.0)),  # scroll down
      (179,hov(0,0))]
def r_pda(f,c):
    for i in range(len(keys)-1):
        f0,p0=keys[i]; f1,p1=keys[i+1]
        if f0<=f<=f1 and f1>f0:
            t=smooth((f-f0)/(f1-f0)); return p0(c,f).lerp(p1(c,f),t)
    return keys[-1][1](c,f)
l_pda=lambda f,c:(pda(c,f),1.0)
glance=wcurve([(0,0.0),(80,0.0),(86,1.0),(94,1.0),(100,0.0),(179,0.0)])
nod=lambda f: math.sin(2*math.pi*f/60)*math.radians(1.5)
look=lambda f: -math.radians(14)*(1-glance(f))+math.radians(2)*glance(f)+nod(f)
build_ik('coop_pda_0',N,lambda f,c:(r_pda(f,c),1.0),l_pda,rpole,lpole,lambda f:0.3,lambda f:0.8,head=look)

# instruments: both arms, the neck and the head from the NPCs' campfire loops (guitar_0, harmonica_0), relative to the
# chest, on the standing idle
BOTH=RCHAIN+['bip01_l_clavicle','bip01_l_upperarm','bip01_l_forearm','bip01_l_hand']+LFING
def make_loop(name, src):
    n=int(bpy.data.actions[src].frame_range[1])+1; frames=[]
    for f in range(n):
        use(arm,src,f); S={k:P[k].matrix_basis.copy() for k in BOTH}
        base(f % int(bpy.data.actions[BASE].frame_range[1]+1))
        b={pb.name:pb.matrix_basis.copy() for pb in P}
        b.update(S); frames.append(b)
    act=bpy.data.actions.new(name); act.use_fake_user=True
    arm.animation_data.action=act
    if len(act.slots)==0: act.slots.new(id_type='OBJECT', name=arm.name)
    arm.animation_data.action_slot=act.slots[0]
    for f,b in enumerate(frames):
        for pb in P:
            pb.matrix_basis=b[pb.name]
            pb.keyframe_insert('location',frame=f); pb.keyframe_insert('rotation_euler',frame=f)
    act.xray.fps=30.0; act.xray.speed=1.0; act.xray.flags=bpy.data.actions[BASE].xray.flags
    print("MADE",name,n)
make_loop('coop_guitar_0','guitar_0')
make_loop('coop_harmonica_0','harmonica_0')
bpy.ops.wm.save_as_mainfile(filepath="C:/Dev/anim_work/authored.blend")
print("AUTHORED FOOD OK")
