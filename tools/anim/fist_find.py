# which base animation has the most closed left hand (fingertips nearest the palm)
import bpy
bpy.ops.wm.open_mainfile(filepath="C:/Dev/anim_work/authored.blend")
arm=[o for o in bpy.data.objects if o.type=='ARMATURE'][0]; P=arm.pose.bones
res=[]
for a in bpy.data.actions:
    if a.name.startswith('coop_'): continue
    arm.animation_data.action=a
    if len(a.slots): arm.animation_data.action_slot=a.slots[0]
    bpy.context.scene.frame_set(int(a.frame_range[0])); bpy.context.view_layer.update()
    h=P['bip01_l_hand'].head
    palm=h.lerp(P['bip01_l_finger1'].head,0.6)
    d=sum((P[n].tail-palm).length for n in ('bip01_l_finger12','bip01_l_finger22'))+(P['bip01_l_finger02'].tail-P['bip01_l_finger11'].head).length
    res.append((d,a.name))
res.sort()
print("FIST",[(round(d,3),n) for d,n in res[:12]])
print("OPEN",[(round(d,3),n) for d,n in res[-3:]])
