# Co-op player animations and props (Blender)

What the other player sees when someone uses an item: `gamedata/meshes/actors/coop_use_animation.omf`
(`coop_medkit_0`: the kit in the left hand, the right hand takes a syringe and injects the left upper arm;
`coop_bandage_0`: the right hand wraps a bandage roll round the left forearm) and the props in
`gamedata/meshes/actors/coop_props/` (`coop_syringe` from GA's first-person medkit model, `coop_bandage_roll` built
here with GA's bandage texture). The engine adds the omf to every model that uses `actors\stalker_animation.omf`
and draws the props on the hand bones (`CActor::coop_use_anim_start`, offsets printed by `props.py`).

Needs Blender 5 and the X-Ray add-on (io_scene_xray); run with `BLENDER_USER_SCRIPTS` pointing at the folder that
holds `addons/io_scene_xray`, as `blender -b --factory-startup --python <script>`. Work folder `C:/Dev/anim_work` holds
`stalker_sviter.ogf` / `stalker_animation.omf` (dumped from the game, `probe.blend` = both imported) and `props/`
(GA's `medkit_hud.ogf`, `bandage_hud.ogf`, `game/dev_*.ogf`).

1. `make_props.py`: the two prop models -> `props/out/*.ogf` (one-bone skinned: a static model breaks the
   tessellated model shader)
2. `author.py`: two-bone IK on both arms over the standing idle, baked to keyframes -> `authored.blend`
2b. `author_food.py` (always right after author.py: run on its own output again, the results drift): `coop_drink_0` / `coop_eat_0` / `coop_bread_0` - the right arm, neck and head
   copied (relative to the chest) from the NPCs' sitting campfire animations item_4 / item_1 / item_2 onto the standing
   idle, the left arm by IK (fist on the hip / food held at the belly); the props keep the game's `vodka_a` /
   `kolbasa_a` / `bread_a` offsets. `prev_food.py` renders them with the props. It also makes `coop_smoke_0` (item_3, two drags) and, by IK,
   `coop_canned_0` (can + the game's spoon `equipments\item_lozhka`) and `coop_repair_0` (the repair kit's box);
   `props_more.py` prints their prop offsets
3. `props.py`: places the props in the hands, prints their bone offsets (HPB + position, X-Ray space), renders
   previews to `prev/`. `xform.py` = the Blender <-> X-Ray bone-space conversion (`validate.py` checks it with the
   game's own bottle / bread / sausage props)
4. `clip_check.py authored.blend`: how many arm vertices sink into the torso, per frame
5. `export.py`: -> `coop_use_animation.omf` (bone parts copied from stalker_animation)
