# Co-op player animations (Blender)

Source of `gamedata/meshes/actors/coop_use_animation.omf`: the standing item-use animations the other player sees
(`coop_medkit_0`: a jab to the neck, `coop_bandage_0`: wrapping the left forearm). The engine adds this file to every
model that uses `actors\stalker_animation.omf`.

Needs Blender 5 and the X-Ray add-on (io_scene_xray). Work folder `C:/Dev/anim_work` holds `stalker_sviter.ogf` and
`stalker_animation.omf` (dumped from the game). `probe.blend` = that model with the animations imported.

1. `blender -b --factory-startup --python author.py`: two-bone IK on both arms over the standing idle
   (`norm_torso_0_idle_0`), baked to keyframes -> `authored.blend`
2. `blender -b --factory-startup --python preview.py -- coop_medkit_0 0,50,70 q`: preview renders
3. `blender -b --factory-startup --python export.py`: -> `coop_use_animation.omf` (bone parts from stalker_animation)

Run with `BLENDER_USER_SCRIPTS` pointing at the folder that holds `addons/io_scene_xray`.
