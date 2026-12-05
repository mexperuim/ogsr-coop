# TT-33 (Tokarev) Weapon Add-on for OGSR: Gunslinger Addon

A small personal addition that ports the Tokarev TT-33 pistol into OGSR:GA,
chambered in 9x18 Makarov to use ammo the base game already has.

**Not an official mod, not for public release.** Shared with a small private
group only. All credit for the original 3D model, textures, and sounds goes
to the **OGSR Rearmed** team - this pack only adapts and reconfigures those
existing assets to work under Gunslinger Addon's engine/config conventions.
If you don't already have the rights/permission to use Rearmed's assets this
way, don't redistribute this further.

## Installation

1. Back up your own `gamedata\config\weapons\gans\w_pm_gans.ltx` if you've
   modified it yourself (see "Compatibility note" below).
2. Copy the `gamedata` folder from this package into your OGSR:GA install
   root (`C:\Games\OGSR Gunslinger Addon\`), merging with the existing one.
3. Launch the game, open the console (`` ` ``), and run:
   `g_spawn_to_inventory wpn_tt33`

## What's included / what changed

**New weapon config** — `gamedata\config\weapons\gans\w_tt33_gans.ltx`
- New section `[wpn_tt33]` / `[wpn_tt33_hud]`, chambered in `ammo_9x18_fmj` /
  `ammo_9x18_pmm` (not the historical 7.62x25 - GA doesn't have that ammo
  type, and adding it wasn't worth the extra scope for a personal port).
- Full ballistics/handling stats carried over from Rearmed's original TT-33
  config where possible.
- Hip-fire and aim-down-sights positioning tuned live in-game via the
  engine's `hud_adjust_mode` debug tool to match this specific model's pivot.
- Animation set reuses the PM's (Makarov) hand-rig motions, since GA's
  separated-hands system animates the player's arms from a shared rig keyed
  by `animation_slot`, and TT-33 shares slot 1 with PM. Practical effect:
  the hand/arm movement (draw, aim, walk, sprint, reload timing, etc.) is
  literally PM's animation, just holding a TT-33 model instead.
- `hidden_bones` hides TT-33's own baked-in arm/hand skeleton (the model was
  built for Rearmed's older, non-separated-hands system, which bakes a full
  hand rig into every weapon) so it doesn't double-render alongside GA's arms.

**Modified** — `gamedata\config\weapons\gans\w_pm_gans.ltx`
- Added a single `#include "w_tt33_gans.ltx"` line at the top. This is how
  the new weapon's config actually gets loaded (GA has no unpacked master
  include file to hook into, so it's tacked onto an already-loaded one
  instead). Nothing else in this file was touched.

**New assets** (copied from OGSR Rearmed, unmodified)
- `gamedata\meshes\weapons\tt33\wpn_tt33.ogf` (world model)
- `gamedata\meshes\weapons\tt33\wpn_tt33_hud.ogf` (first-person model)
- `gamedata\textures\swmt\tt33\tt33_tokarev.dds` + `_bump.dds`
- `gamedata\sounds\swmt_sounds\pystols\tt33\*.ogg` (shoot/reload/empty, 7 files)
- `gamedata\sounds\swmt_sounds\pystols\draw1.ogg`, `holster1.ogg` (shared
  draw/holster sounds this weapon references - only added if you don't
  already have them from another mod)

**Modified** — `gamedata\textures\ui\ui_icon_equipment.dds`
- The shared inventory icon atlas was 100% full with no free space, so it
  was grown by one row (2048px -> 2150px tall) and the TT-33's icon placed
  in the new space. Every existing icon's position/pixel data is untouched.
- **Compatibility note:** if you run any other mod that also modifies this
  exact file, only one version can win. This one is additive (grows the
  canvas, doesn't move anything), so if a conflict happens, the safer merge
  is to re-apply just the new bottom row rather than picking one file wholesale.

## Known limitations (not fixed - would require actual 3D model editing)

- **No visible magazine on reload.** TT-33's model doesn't have a magazine
  sub-animation compatible with GA's system; the reload sound/timing/ammo
  logic all work correctly, it just doesn't visually show a magazine.
- **Idle sway is exaggerated compared to other weapons.** The hip-fire
  position needed a large corrective offset (`item_position`) because
  Rearmed's model was exported with a different pivot than GA expects. Any
  subtle rotational sway in the shared hand-rig's idle animation gets
  amplified by that offset (basic lever-arm effect) - visible as the gun
  swaying slightly more than the arms while just standing still.
- **Hand/arm animation is generically PM's, not TT-33-specific.** No unique
  slide-racking flourish, jam-clear animation, etc. - it uses PM's motions
  throughout.
- Kill-feed icon (small icon in the on-screen kill notification) uses
  Rearmed's original coordinate, unverified against GA's kill-feed icon strip.

## Credits

- **Weapon model, textures, sounds:** OGSR Rearmed team
- **Base game/engine:** OGSR: Gunslinger Addon, OGSR-Engine
- **Config port and integration:** personal edit, assisted by Claude
