# Gauss Pistol Weapon Add-on for OGSR: Gunslinger Addon

A personal addition that ports the Gauss Pistol into OGSR:GA, using ammo the
base game already has (it shares `ammo_gauss` with GA's existing Gauss Rifle).

**Not an official mod, not for public release.** Shared with a small private
group only. All credit for the original 3D model, textures, and sounds goes
to the **OGSR Rearmed** team - this pack only adapts and reconfigures those
existing assets to work under Gunslinger Addon's engine/config conventions.
If you don't already have the rights/permission to use Rearmed's assets this
way, don't redistribute this further.

## Installation

1. Copy the `gamedata` folder from this package into your OGSR:GA install
   root, merging with the existing one.
2. Launch the game, open the console (`` ` ``), and run:
   `g_spawn_to_inventory wpn_gungauss`

## What's included / what changed

**New weapon config** - `gamedata\config\weapons\gans\w_gausspistol_gans.ltx`
- New section `[wpn_gungauss]` / `[wpn_gungauss_hud]`, ammo class `ammo_gauss`.
- Ballistics/handling stats carried over from Rearmed's original config.
- Hip-fire positioning tuned live in-game via the engine's `hud_adjust_mode`
  debug tool to match this specific model's pivot.
- Animation set reuses the USP's hand-rig motions (`usp_*`), since GA's
  separated-hands system animates the player's arms from a shared rig keyed
  by `animation_slot`, and the Gauss Pistol shares slot 1 with the USP.
  Practical effect: the hand/arm movement is the USP's animation, holding a
  Gauss Pistol model instead.
- `hidden_bones` hides the model's own baked-in arm/hand skeleton (built for
  Rearmed's older, non-separated-hands system) so it doesn't double-render
  alongside GA's arms. The `wpn_scope` sight housing is left visible - it
  originally rendered solid black because its lens/glass textures
  (`swmt\upgrade\lens_scope\collimator_marka`, `glass_default`) weren't
  present; copying that texture folder over from Rearmed fixed it, and the
  sight now renders and looks through properly.
- Reload sound uses the model's own dedicated sound
  (`gauss_pistol_reload.ogg`), not a borrowed one.

**Modified** - `gamedata\config\weapons\gans\w_usp_gans.ltx`
- Added a single `#include "w_gausspistol_gans.ltx"` line at the top. This
  is how the new weapon's config actually gets loaded (GA has no unpacked
  master include file to hook into, so it's tacked onto an already-loaded
  one instead). Nothing else in this file was touched.

**Modified** - `gamedata\config\text\eng\string_table_enc_weapons.xml`
- Added `gunsl_wpn_gauss_pistol` / `gunsl_wpn_gauss_pistol_descr` entries
  for the in-game name and encyclopedia description.

**New assets** (copied from OGSR Rearmed, unmodified)
- `gamedata\meshes\swmt\gauss\wpn_gauss_p.ogf` (world model)
- `gamedata\meshes\swmt\gauss\wpn_gauss_p_hud.ogf` (first-person model)
- `gamedata\meshes\swmt\gauss\wpn_gauss_p_motions.omf` (motion data)
- `gamedata\textures\swmt\gauss_xx\*` (weapon + effect textures, shared
  folder with Rearmed's Gauss Rifle assets)
- `gamedata\textures\swmt\upgrade\lens_scope\*` (sight glass/lens
  materials - needed for the sight housing to render as glass instead of
  solid black)
- `gamedata\sounds\weapons\gauss_pistol\*.ogg` (draw/holster/shoot/empty/
  close/reload, 6 files)

**Modified** - `gamedata\textures\ui\ui_icon_equipment.dds`
- The shared inventory icon atlas was 100% full with no free space, so it
  was grown by one row and the Gauss Pistol's icon placed in the new space.
  Every existing icon's position/pixel data is untouched.
- **Note:** this same atlas file was also grown for a separate personal
  TT-33 weapon add-on. This copy includes both icons merged in. If you don't
  have that other add-on installed, the extra icon is simply unused - it
  isn't tied to any weapon you have and causes no issue. If you do have both
  add-ons, this file is identical between the two packages, so there's no
  conflict either way.
- **Compatibility note:** if you run any other mod that also modifies this
  exact file, only one version can win. This one is additive (grows the
  canvas, doesn't move anything), so if a conflict happens, the safer merge
  is to re-apply just the new bottom row rather than picking one file wholesale.

## Known limitations

- **Sight is not a "real" magnified/zoom scope** - it's a fixed see-through
  glass housing, not GA's full scope-attachment system (which would need a
  fully separate pre-built model). No dedicated reticle overlay or zoom
  magnification, just a properly-rendered glass sight instead of a black box.
- **Hand/arm animation is generically the USP's, not Gauss-Pistol-specific.**
  No unique charge-up flourish, jam-clear animation, etc.
- Kill-feed icon (small icon in the on-screen kill notification) uses
  Rearmed's original coordinate, unverified against GA's kill-feed icon strip.

## Credits

- **Weapon model, textures, sounds:** OGSR Rearmed team
- **Base game/engine:** OGSR: Gunslinger Addon, OGSR-Engine
