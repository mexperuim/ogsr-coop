# measures how deep the arm/hand vertices sink into the torso, per frame
import sys; sys.path.insert(0,"C:/Dev/anim_work")
from common import *
from mathutils.bvhtree import BVHTree
bpy.ops.wm.open_mainfile(filepath=sys.argv[sys.argv.index('--')+1])
arm=[o for o in bpy.data.objects if o.type=='ARMATURE'][0]
meshes=[o for o in bpy.data.objects if o.type=='MESH']
ARMB=('upperarm','forearm','hand','finger','clavicle')
ONLY=sys.argv[sys.argv.index('--')+2].split(',') if len(sys.argv)>sys.argv.index('--')+2 else None
for an in [a.name for a in bpy.data.actions if a.name.startswith('coop_') and (not ONLY or a.name in ONLY)]:
    worst=[]
    for f in range(0,int(bpy.data.actions[an].frame_range[1])+1,4):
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
    bad=[w for w in worst if w[1]>20]
    top=max(worst,key=lambda w:w[1])
    print("SUMMARY %-18s frames_clipping %2d/%2d  worst frame %3d: %4d verts, %.3f m deep, %s" % (an,len(bad),len(worst),top[0],top[1],top[2],top[3]))
