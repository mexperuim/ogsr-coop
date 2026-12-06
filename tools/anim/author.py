DBG=False
import sys; sys.path.insert(0,"C:/Dev/anim_work")
from common import *
from mathutils import Vector, Matrix
import math
arm=load(); arm.animation_data_create()
P=arm.pose.bones
BASE='norm_torso_0_idle_0'
sc=bpy.context.scene
def wpos(b): return arm.matrix_world@P[b].head

def empty(n,loc):
    e=bpy.data.objects.new(n,None); sc.collection.objects.link(e); e.location=loc; return e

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
def smooth(x): x=max(0,min(1,x)); return x*x*(3-2*x)
def keys(kf,f):
    # kf: list of (frame, value) piecewise smooth-interp; value Vector or float or None (=idle)
    for i in range(len(kf)-1):
        f0,v0=kf[i]; f1,v1=kf[i+1]
        if f0<=f<=f1:
            t=smooth((f-f0)/(f1-f0) if f1>f0 else 1)
            return v0,v1,t
    return kf[-1][1],kf[-1][1],1

def build(name, N, rplan, lplan, rpole, lpole, rfingers=None, extra=None, pose_fn=None):
    """rplan/lplan(f, idle_hand_pos, ctx) -> (target Vector, weight)"""
    use(arm,BASE,0)
    rec=[]
    for f in range(N):
        use(arm,BASE,f)
        ctx={'f':f,'rh':wpos('bip01_r_hand').copy(),'lh':wpos('bip01_l_hand').copy(),
             'sp':wpos('bip01_spine2').copy(),'hd':wpos('bip01_head').copy(),
             'lua':wpos('bip01_l_upperarm').copy(),'lfa':wpos('bip01_l_forearm').copy(),
             'rth':wpos('bip01_r_thigh').copy(),'rcalf':wpos('bip01_r_calf').copy()}
        # the chest's own frame: the standing idle's torso is turned ~27 deg from the legs (world axes)
        _tr=wpos('bip01_r_upperarm')-wpos('bip01_l_upperarm'); _tr.z=0; _tr.normalize()
        ctx['tr']=_tr; ctx['tf']=UP.cross(_tr)
        if pose_fn: pose_fn(f,ctx)
        lt,lw=lplan(f,ctx); solve('l',lt,lpole(ctx),lw)
        ctx['lua2']=P['bip01_l_upperarm'].head.copy(); ctx['lel']=P['bip01_l_forearm'].head.copy()
        rt,rw=rplan(f,ctx); solve('r',rt,rpole(ctx),rw)
        rec.append({b:P[b].matrix.copy() for b in ('bip01_neck','bip01_head','bip01_r_upperarm','bip01_r_forearm','bip01_l_upperarm','bip01_l_forearm')})
    # bake
    if DBG: print('DBG')
    src=bpy.data.actions[BASE]
    act=bpy.data.actions.new(name); act.use_fake_user=True
    basis=[]
    for f in range(N):
        use(arm,BASE,f)
        b={pb.name:pb.matrix_basis.copy() for pb in P}
        for bn in ('bip01_neck','bip01_head','bip01_r_upperarm','bip01_r_forearm','bip01_l_upperarm','bip01_l_forearm'):
            P[bn].matrix=rec[f][bn]; bpy.context.view_layer.update()
            b[bn]=P[bn].matrix_basis.copy()
        if rfingers: rfingers(f,b)
        if extra: extra(f,b)
        basis.append(b)
    arm.animation_data.action=act
    if len(act.slots)==0: act.slots.new(id_type='OBJECT', name=arm.name)
    arm.animation_data.action_slot=act.slots[0]
    for f in range(N):
        for pb in P:
            pb.matrix_basis=basis[f][pb.name]
            pb.keyframe_insert('location',frame=f); pb.keyframe_insert('rotation_euler',frame=f)
    act.xray.fps=30.0; act.xray.speed=1.0; act.xray.flags=src.xray.flags
    return act

# finger grip borrowed from item_5_attack_0 (holding the medkit item)
def grab_fingers(src, frame, side='r'):
    use(arm,src,frame)
    return {pb.name:pb.matrix_basis.copy() for pb in P if pb.name.startswith(f'bip01_{side}_finger')}
GRIP=grab_fingers('item_5_attack_0',40)
def gripf(w_of_f):
    def fn(f,b):
        w=w_of_f(f)
        for n,m in GRIP.items():
            b[n]=b[n].lerp(m,w) if hasattr(b[n],'lerp') else m
    return fn

FWD=Vector((0,1,0)); UP=Vector((0,0,1)); RIGHT=Vector((1,0,0))
def wcurve(pts):
    def w(f):
        a,bv,t=keys(pts,f); return a+(bv-a)*t
    return w
def vcurve(pts):
    def v(f,ctx):
        a,bv,t=keys(pts,f)
        a=a(ctx) if callable(a) else a; bv=bv(ctx) if callable(bv) else bv
        return a.lerp(bv,t)
    return v

# ---------- MEDKIT (left hand holds the kit, right hand takes the syringe out and jabs the neck) ----------
N=108
# (in the chest's frame: tf forward, tr right - world axes would put the kit 27 deg off to the side)
kit=lambda c: c['sp']+c['tf']*0.26+UP*(-0.30)+c['tr']*(-0.04)
site=lambda c: c['lua2'].lerp(c['lel'],0.25)+c['tr']*(-0.035)+c['tf']*0.05   # front-outer left upper arm
arm_in=lambda c: site(c)+c['tf']*0.10+c['tr']*0.09
arm_out=lambda c: site(c)+c['tf']*0.13+c['tr']*0.14
r_med=vcurve([(0,lambda c:c['rh']),(14,lambda c:kit(c)+c['tr']*0.10+UP*0.04),(20,lambda c:kit(c)+c['tr']*0.07+UP*0.05),
              (32,lambda c:kit(c)+c['tr']*0.14+UP*0.22),(46,arm_out),(54,arm_in),(78,arm_in),(86,arm_out),
              (96,lambda c:kit(c)+c['tr']*0.08+UP*0.05),(107,lambda c:c['rh'])])
rw_med=wcurve([(0,0.0),(10,1.0),(98,1.0),(107,0.0)])
l_med=vcurve([(0,lambda c:c['lh']),(12,kit),(96,kit),(107,lambda c:c['lh'])])
lw_med=wcurve([(0,0.0),(10,1.0),(98,1.0),(107,0.0)])
rpole=lambda c:c['sp']+RIGHT*0.6+UP*(-0.5)+FWD*(-0.3)
lpole=lambda c:c['sp']+RIGHT*(-0.6)+UP*(-0.5)+FWD*(-0.3)
build('coop_medkit_0',N,lambda f,c:(r_med(f,c),rw_med(f)),lambda f,c:(l_med(f,c),lw_med(f)),rpole,lpole,
      rfingers=gripf(wcurve([(0,0.0),(8,1.0),(98,1.0),(107,0.0)])))

# ---------- BANDAGE (wrap the left forearm) ----------
N=108
lfore=lambda c: c['sp']+FWD*0.32+UP*(-0.24)+RIGHT*0.08
def r_band(f,c):
    w0=wcurve([(0,0.0),(16,1.0),(92,1.0),(107,0.0)])(f)
    centre=lfore(c)+RIGHT*(-0.13)   # mid forearm (wrist sits at lfore)
    if 18<=f<=84:
        a=(f-18)/66*3*2*math.pi    # three wraps
        p=centre+UP*(0.075*math.cos(a))+FWD*(0.075*math.sin(a))+RIGHT*(0.02*math.sin(a*0.5))
    else:
        p=centre+UP*0.075 if f<18 else centre+UP*0.075+RIGHT*0.05
    return c['rh'].lerp(p,w0),1.0 if 6<f<101 else w0
def l_band(f,c):
    w0=wcurve([(0,0.0),(14,1.0),(94,1.0),(107,0.0)])(f)
    return c['lh'].lerp(lfore(c),w0),w0 if w0<1 else 1.0
lpole_b=lambda c:c['sp']+RIGHT*(-0.7)+UP*(-0.3)+FWD*0.0
build('coop_bandage_0',N,r_band,l_band,rpole,lpole_b,rfingers=gripf(wcurve([(0,0.0),(12,0.6),(96,0.6),(107,0.0)])))

# ---------- PILLS (left hand holds the tube and tips a pill into the right palm; the right hand takes it to the mouth,
# head back; the left hand rests low in front, then both go back) ----------
N=90
mouth=lambda c: c['hd']+FWD*0.125+UP*0.005
tube_l=lambda c: c['sp']+c['tf']*0.30+UP*(-0.17)+c['tr']*(-0.01)   # the chest's own frame (the idle torso is turned)
palm_r=lambda c: c['sp']+c['tf']*0.31+UP*(-0.25)+c['tr']*0.07
rest_l=lambda c: c['sp']+c['tf']*0.24+UP*(-0.40)+c['tr']*(-0.13)
rest_r=lambda c: c['sp']+c['tf']*0.22+UP*(-0.40)+c['tr']*0.17
at_mouth=lambda c: mouth(c)+c['tf']*0.05+UP*(-0.05)+c['tr']*0.02
r_pill=vcurve([(0,lambda c:c['rh']),(14,palm_r),(26,palm_r),(38,at_mouth),(50,at_mouth),(62,rest_r),(70,rest_r),(89,lambda c:c['rh'])])
rw_pill=wcurve([(0,0.0),(10,1.0),(76,1.0),(89,0.0)])
l_pill=vcurve([(0,lambda c:c['lh']),(14,tube_l),(18,lambda c:tube_l(c)+UP*0.02),(22,lambda c:tube_l(c)+UP*(-0.01)+RIGHT*0.02),(27,tube_l),
               (40,rest_l),(66,rest_l),(89,lambda c:c['lh'])])
lw_pill=wcurve([(0,0.0),(10,1.0),(76,1.0),(89,0.0)])
tilt=wcurve([(0,0.0),(34,0.0),(42,1.0),(54,1.0),(64,0.0),(89,0.0)])
look=wcurve([(0,0.0),(12,1.0),(28,1.0),(34,0.0),(89,0.0)])
def pill_head(f,c):
    a=math.radians(13)*tilt(f)-math.radians(12)*look(f)   # back (+) / down at the hands (-)
    if abs(a)>1e-4:
        rot_about('bip01_neck',Matrix.Rotation(a*0.45,3,'X').to_quaternion())
        rot_about('bip01_head',Matrix.Rotation(a*0.55,3,'X').to_quaternion())
pill_pole=lambda c:c['sp']+c['tr']*0.7+UP*(-0.6)+c['tf']*0.1   # elbow out to the side (down and in sank the arm into the chest)
build('coop_pills_0',N,lambda f,c:(r_pill(f,c),rw_pill(f)),lambda f,c:(l_pill(f,c),lw_pill(f)),pill_pole,lpole,
      rfingers=gripf(wcurve([(0,0.0),(8,0.5),(80,0.5),(89,0.0)])),pose_fn=pill_head)

# ---------- ANTIRAD (GA's injector gun, coop_injector: drawn to the chest, the left hand cocks it, the needle goes
# into the outer right thigh from the side, a hold while it shoots, a flinch, out, put away) ----------
N=150
ar_site=lambda c: c['sp']+c['tf']*0.03+c['tr']*0.26+UP*(-0.68)   # outer side of the right thigh, from the chest (in game
# only the upper body plays this: the legs are the game's own, so the thigh bones here are not where the leg will be)
ar_out=lambda c: (c['tf']*0.55+c['tr']*0.55+UP*0.6).normalized()                  # the needle comes in along -ar_out (down, back and in)
ar_at=lambda d: (lambda c: ar_site(c)+ar_out(c)*d)
ar_ready=lambda c: c['sp']+c['tf']*0.32+UP*(-0.33)+c['tr']*0.08
ar_low=lambda c: c['sp']+c['tf']*0.22+UP*(-0.34)+c['tr']*0.12
r_ar=vcurve([(0,lambda c:c['rh']),(14,ar_ready),(36,ar_ready),(52,ar_at(0.42)),(60,ar_at(0.32)),(64,ar_at(0.30)),(67,ar_at(0.295)),
             (70,ar_at(0.305)),(86,ar_at(0.30)),(92,ar_at(0.33)),(102,ar_at(0.44)),(116,ar_low),(149,lambda c:c['rh'])])
rw_ar=wcurve([(0,0.0),(10,1.0),(134,1.0),(149,0.0)])
ar_cock=lambda c: ar_ready(c)+c['tr']*(-0.16)+UP*0.06+c['tf']*0.02
l_ar=vcurve([(0,lambda c:c['lh']),(14,ar_cock),(20,ar_cock),(27,lambda c:ar_cock(c)+c['tr']*(-0.05)+c['tf']*(-0.01)),(31,ar_cock),
             (36,ar_cock),(50,lambda c:c['lh'])])
lw_ar=wcurve([(0,0.0),(12,1.0),(36,1.0),(50,0.0)])
ar_look_c=wcurve([(0,0.0),(12,1.0),(36,1.0),(46,0.0),(149,0.0)])      # down at the gun in front
ar_look_t=wcurve([(0,0.0),(38,0.0),(52,1.0),(96,1.0),(118,0.0),(149,0.0)])  # down at the thigh
ar_jolt=wcurve([(0,0.0),(64,0.0),(67,1.0),(74,0.0),(149,0.0)])          # the flinch as it fires
def ar_head(f,c):
    a=-math.radians(12)*ar_look_c(f)-math.radians(26)*ar_look_t(f)+math.radians(5)*ar_jolt(f)
    if abs(a)>1e-4:
        rot_about('bip01_neck',Matrix.Rotation(a*0.45,3,'X').to_quaternion())
        rot_about('bip01_head',Matrix.Rotation(a*0.55,3,'X').to_quaternion())
ar_pole=lambda c: c['sp']+c['tr']*0.6+UP*(-0.2)+c['tf']*(-0.6)   # elbow out and back, clear of the body
build('coop_antirad_0',N,lambda f,c:(r_ar(f,c),rw_ar(f)),lambda f,c:(l_ar(f,c),lw_ar(f)),ar_pole,lpole,
      rfingers=gripf(wcurve([(0,0.0),(8,1.0),(138,1.0),(149,0.0)])),pose_fn=ar_head)

bpy.ops.wm.save_as_mainfile(filepath="C:/Dev/anim_work/authored.blend")
print("AUTHORED OK")
