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

## Know-how (2026-12-06)

Running order after any change: `author.py` -> `author_food.py` -> `clip_check.py -- authored.blend clip1,clip2`
(comma list) -> `export.py` -> copy `coop_use_animation.omf` to `gamedata/meshes/actors/`. The clip checker always
reports some overlap at the shoulders/armpits: about 0.14 m deep is normal for every accepted clip.

Animation clips (author.py)
- In game only the upper body plays the clip; the legs are the game's own. Place targets relative to the chest
  (`sp`, `tr`, `tf` in ctx), never to thigh or leg bones (a thigh injection read as dangling arms in game).
- `build(..., rhand=, lhand=)` turns a hand after the arm's IK (`turn_hand`); use it to aim a held object. Fingers:
  `grab_fingers(<base anim>, frame, side)` + `fingers(G, weight_curve)`. Good sources: `norm_torso_1_aim_0` (right
  hand round a pistol grip), `norm_facer_0_1` (closed left fist; `fist_find.py` ranks every anim by closed hand).
- Antirad (`coop_antirad_0`): the injector sits in the right fist like a pistol, needle along the hand's +x, tip at
  (0.332, 0.107, -0.020) in the hand frame; the hand is aimed so the tip lands on the inside of the left forearm.
  `props_ar.py -- close` prints `TIPGAP` per frame (tip-to-skin distance) and `ROUNDTRIP` (must be 0).

Prop offsets (xform.py)
- `mat_to_hpb` had a gimbal-lock bug at pitch +-90 deg (garbled h/b, the prop drew in the wrong place). Fixed; always
  check the round trip `prop_world(hand, ofs(*hpb))` == the intended matrix before copying numbers to the engine.
- Render previews with the same `prop_world(...)` the engine uses, or the picture can lie.
- `fist_find.py`, `ar_showcase.py` (antirad frames with the injector), `sheet_arc.py` (close-up sheet).
- `grip_test.py` tries grip positions/orientations of a prop in a hand pose; `FLIP=0/1` picks the needle direction.

First-person items (GA hands)
- GA plays item use with `ogsr_items_anims.script`: an item needs `snd_use_anm`, `hud`, `cam_effect` (and
  `item_used_timing`). The hud section names `item_visual` + `anm_use` (a motion in the shared hands omf); the item
  model attaches at the hands' `lead_gun` bone.
- Co-op adds lines to the game's settings from `gamedata/config/coop_items.ltx` at start (`InitSettings` in
  `x_ray.cpp`): a line the game already has wins; no `[x]:parent` sections (write every line); child sections of
  an item (e.g. `sigaret_quest`) do NOT get the added lines.
- Cigarette: `make_sigaret_hud.py` puts GA's cigarette mesh on the sausage's hud skeleton (keeps its motion refs) so
  the hands play `kolbasa_eat`. In `sigaret.ogf` the glowing tip is mesh 01 at +y 0.07, the filter at y 0.

Sound and video without ffmpeg
- OGG: `gen_smoke_sound.py` (numpy/scipy WAV) -> `wav_to_ogg.py` (Blender's `aud` module; the sequencer mixdown
  wrote silent files). The game logs "Invalid ogg-comment version" for such files: harmless, defaults are used.
- MP4: PNG frames -> Blender sequencer; Blender 5 needs `image_settings.media_type='VIDEO'` before
  `file_format='FFMPEG'`. CRF `MEDIUM` gave 6.4 MB for 36 s at 1280x720 (Discord free upload limit is 10 MB).

Testing in game (`tools/anim/capture/`, not shipped; clips go to `%TEMP%\coop_clips` or `$env:COOP_CLIPS`)
- `runclip_pw.ps1 -Test invantirad -Name x -Sec 16` runs `Coop-AutoTest.ps1` (the guest uses the item) and films the
  host's window with PrintWindow in the background (no focus stealing); `runclip_pwg.ps1` films the guest's own view.
  `sc_assets.py` / `discord_video.py` + `encode_mp4.py` turn the frames into the showcase clips / video. To film the guest's own first-person view, capture the process whose
  command line lacks `coop_listen`; the guest's logs are in `_appdata_guest_\logs`, not `_appdata_\logs`.
- Turn `hud_info off` in `_appdata_\user.ltx` while filming (the target label hides the body), back it up first
  and restore it in a `finally`.
- The Read tool caches images by path: write a new file name for each look.
- Never run `cat > file` without a heredoc in the agent shell: it waits on stdin and hangs.
