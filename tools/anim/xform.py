import math, mathutils
from mathutils import Matrix, Vector
Cm=Matrix(((1,0,0,0),(0,0,1,0),(0,1,0,0),(0,0,0,1)))
MB=Matrix(((1,0,0,0),(0,0,-1,0),(0,1,0,0),(0,0,0,1)))
def hpb(h,p,b):
    sh,ch,sp,cp,sb,cb=math.sin(h),math.cos(h),math.sin(p),math.cos(p),math.sin(b),math.cos(b)
    cc,cs,sc,ss=ch*cb,ch*sb,sh*cb,sh*sb
    i=(cc-sp*ss,-cp*sb,sp*cs+sc); j=(sp*sc+cs,cp*cb,ss-sp*cc); k=(-cp*sh,sp,cp*ch)
    M=Matrix.Identity(4)
    for r in range(3): M[r][0],M[r][1],M[r][2]=i[r],j[r],k[r]
    return M
def ofs(ang,pos):
    O=hpb(*ang); O[0][3],O[1][3],O[2][3]=pos; return O
S=Matrix.Diagonal((1,1,-1,1))
def prop_world(B_b,O): return B_b@S@O@S@MB.inverted()
def ofs_from_world(B_b,Q_b): return S@B_b.inverted()@Q_b@MB@S
def mat_to_hpb(O):
    # inverse of hpb(): k=(-cp*sh, sp, cp*ch), i.y=-cp*sb, j.y=cp*cb
    i=Vector((O[0][0],O[1][0],O[2][0])); j=Vector((O[0][1],O[1][1],O[2][1])); k=Vector((O[0][2],O[1][2],O[2][2]))
    p=math.asin(max(-1,min(1,k.y)))
    if abs(k.y)>0.99999:
        # gimbal lock (pitch +-90): only h+-b is defined - put it all in h (b=0): i=(cos h, 0, +-sin h)
        h=math.atan2(i.z if k.y>0 else -i.z,i.x); b=0.0
    else:
        h=math.atan2(-k.x,k.z); b=math.atan2(-i.y,j.y)
    return (h,p,b),(O[0][3],O[1][3],O[2][3])
