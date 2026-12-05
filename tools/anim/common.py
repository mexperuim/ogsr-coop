import bpy, addon_utils, math, mathutils
addon_utils.enable("io_scene_xray", default_set=True)
def load():
    bpy.ops.wm.open_mainfile(filepath="C:/Dev/anim_work/probe.blend")
    addon_utils.enable("io_scene_xray", default_set=True)
    return [o for o in bpy.data.objects if o.type=='ARMATURE'][0]
def setup_render(arm):
    sc=bpy.context.scene
    sc.render.engine='BLENDER_WORKBENCH'
    sc.render.resolution_x=360; sc.render.resolution_y=480
    sc.display.shading.light='STUDIO'; sc.display.shading.color_type='MATERIAL'
    sc.render.film_transparent=False
    cam=bpy.data.cameras.new("c"); co=bpy.data.objects.new("cam",cam); sc.collection.objects.link(co); sc.camera=co
    cam.type='ORTHO'; cam.ortho_scale=1.4
    return co
def shoot(co, path, view, center):
    c=mathutils.Vector(center)
    d={'front':mathutils.Vector((0,3,0)),'back':mathutils.Vector((0,-3,0)),'side':mathutils.Vector((3,0,0)),'q':mathutils.Vector((2.0,2.2,0.3)),'ql':mathutils.Vector((-2.0,2.2,0.3))}[view]
    co.location=c+d
    co.rotation_euler=(c-co.location).to_track_quat('-Z','Y').to_euler()
    bpy.context.scene.render.filepath=path
    bpy.ops.render.render(write_still=True)
def use(arm, name, frame=0):
    a=bpy.data.actions[name]; arm.animation_data.action=a
    if hasattr(a,'slots') and len(a.slots): arm.animation_data.action_slot=a.slots[0]
    bpy.context.scene.frame_set(frame); bpy.context.view_layer.update()
