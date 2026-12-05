# measures how deep the arm/hand vertices sink into the torso, per frame
import sys; sys.path.insert(0,"C:/Dev/anim_work")
from common import *
from mathutils.bvhtree import BVHTree
bpy.ops.wm.open_mainfile(filepath=sys.argv[sys.argv.index('--')+1])
arm=[o for o in bpy.data.objects if o.type=='ARMATURE'][0]
meshes=[o for o in bpy.data.objects if o.type=='MESH']
ARMB=('upperarm','forearm','hand','finger','clavicle')
for an in ('coop_medkit_0','coop_bandage_0'):
    worst=[]
    for f in range(0,108,3):
        use(arm,an,f)
        dg=bpy.context.evaluated_depsgraph_get()
        body_tris=[];bv=[];armpts=[]
        for o in meshes:
            ev=o.evaluated_get(dg); me=ev.to_mesh()
            gn={g.index:g.name for g in o.vertex_groups}
            def is_arm(v):
                best=max(v.groups,key=lambda g:g.weight,default=None)
                return best is not None and any(k in gn[best.group] for k in ARMB)
            flags=[is_arm(v) for v in me.vertices]
            co=[o.matrix_world@v.co for v in me.vertices]
            base=len(bv); bv+=co
            for p in me.polygons:
                if not any(flags[i] for i in p.vertices) and all('spine' in gn.get(max(me.vertices[i].groups,key=lambda g:g.weight).group,'') or 'pelvis' in gn.get(max(me.vertices[i].groups,key=lambda g:g.weight).group,'') or 'neck' in gn.get(max(me.vertices[i].groups,key=lambda g:g.weight).group,'') for i in p.vertices if me.vertices[i].groups):
                    body_tris.append([base+i for i in p.vertices])
            armpts+=[(c,gn[max(v.groups,key=lambda g:g.weight).group]) for c,v,fl in zip(co,me.vertices,flags) if fl]
            ev.to_mesh_clear()
        bvh=BVHTree.FromPolygons(bv,body_tris)
        inside=0; deep=0; who={}
        for c,g in armpts:
            loc,nrm,idx,d=bvh.find_nearest(c)
            if loc is not None and (c-loc).dot(nrm)<0 and d<0.15:
                inside+=1; deep=max(deep,d); who[g]=who.get(g,0)+1
        worst.append((f,inside,round(deep,3),sorted(who.items(),key=lambda x:-x[1])[:3]))
    for w in worst:
        if w[1]>20: print("CLIP",an,w)
    print("DONE",an)
