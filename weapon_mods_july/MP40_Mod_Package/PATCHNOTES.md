# MP-40 Weapon Add-on for OGSR: Gunslinger Addon

A personal addition that ports the MP-40 (Erma "DOI" model) WWII submachine
gun into OGSR:GA, using ammo the base game already has.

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
   `g_spawn_to_inventory wpn_mp40`

## What's included / what changed

**New weapon config** - `gamedata\config\weapons\gans\w_mp40_gans.ltx`
- New section `[wpn_mp40]` / `[wpn_mp40_hud]`, ammo class
  `ammo_9x19_fmj, ammo_9x19_pbp` (the two 9x19 types GA already has).
- Ballistics/handling stats carried over from Rearmed's original config.
- Placed on GA's slot 8 (Bizon, Groza, P90, MP5, AK-74u, UMP45, Saiga-12) -
  magazine-fed SMGs share this animation slot. All hand-rig motion names
  (`aks74u_*`) borrowed from AK-74u's own working config, cross-checked
  line-by-line before use, including the `_sil` (suppressed) variants -
  AK-74u itself has no separate suppressed motions, its `_sil` keys just
  reuse the normal shoot/aim-shoot names, so this pack does the same rather
  than inventing new motion names that don't exist in the hand rig.
- `hidden_bones` hides the model's own baked-in arm/hand skeleton (built for
  Rearmed's older, non-separated-hands system) so it doesn't double-render
  alongside GA's arms. This model uses yet another distinct bone-naming
  convention from the previous three ports (`l_clavicle`/`l_foretwist1-5`/
  etc, no `bi02` or `bip01` prefix) - confirmed via a fresh bone-name scan
  of the raw `.ogf`, not assumed from the earlier ports.
- Hip-fire positioning tuned live in-game via the engine's `hud_adjust_mode`
  debug tool to match this specific model's pivot.

**Modified** - `gamedata\config\weapons\gans\w_ak74u_gans.ltx`
- Added a single `#include "w_mp40_gans.ltx"` line at the top. This is how
  the new weapon's config actually gets loaded (GA has no unpacked master
  include file to hook into, so it's tacked onto an already-loaded one
  instead). Nothing else in this file was touched.

**Modified** - `gamedata\config\text\eng\string_table_enc_weapons.xml`
- Added `gunsl_wpn_mp40` / `gunsl_wpn_mp40_descr` entries for the in-game
  name and encyclopedia description. Shipped as the full file (matching
  what's already live in this install, including previous add-ons' own
  entries) since it's meant to be dropped in as a merge, not hand-edited.

**Modified** - `gamedata\textures\ui\ui_icon_equipment.dds`
- Grown shared icon atlas with the MP-40's inventory icon added at cell
  (10, 41), the next open slot in the same row used by the TT-33, Gauss
  Pistol, and AA-12 add-ons.

**New assets** (copied from OGSR Rearmed, unmodified)
- `gamedata\meshes\weapons\mp40\wpn_mp40.ogf` (world model)
- `gamedata\meshes\weapons\mp40\wpn_mp40_hud.ogf` (first-person model)
- `gamedata\meshes\weapons\anim_smg\mp40_doi_animation.omf` - this weapon's
  own motions live in a separate external file rather than being baked into
  the HUD model (same pattern as the Gauss Pistol). Not actually used by
  this config (everything reuses AK-74u's hand-rig motions instead), but
  the engine still requires the file to exist on disk or it refuses to load
  the HUD item at all - crashed with `Can't find motion file` until this
  was copied over.
- `gamedata\textures\swmt\mp40\*` (body material - diffuse + bump)
- `gamedata\textures\swmt\upgrade\sil_silencerco_hybrid46_multi*` and
  `gamedata\textures\swmt\custom\sling_leather_brown_doi*` (cosmetic
  silencer/sling materials the model references; without them the engine
  falls back to a default bump map, which is harmless but was fixed anyway)
- `gamedata\sounds\swmt_sounds\mp40\*.ogg` (firing/reload/partial reload/
  empty click, several variants)

## Known limitations

- **Hand/arm animation is generically AK-74u's, not MP40-specific.** No
  unique bolt-slide draw flourish, magazine-well reload detail, etc. - the
  weapon's own baked animations exist in the copied `.omf` but aren't used,
  since testing on earlier ports (TT-33) showed a source weapon's own baked
  motion doesn't blend cleanly as an overlay on top of GA's separated-hands
  rig.
- Kill-feed icon (small icon in the on-screen kill notification) uses
  Rearmed's original coordinate, unverified against GA's kill-feed icon strip.

## Credits

- **Weapon model, textures, sounds:** OGSR Rearmed team
- **Base game/engine:** OGSR: Gunslinger Addon, OGSR-Engine
