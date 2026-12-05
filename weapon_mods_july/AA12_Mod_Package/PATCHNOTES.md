# AA-12 Weapon Add-on for OGSR: Gunslinger Addon

A personal addition that ports the AA-12 (MPS AA-12) full-auto 12-gauge
shotgun into OGSR:GA, using ammo the base game already has.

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
   `g_spawn_to_inventory wpn_aa12`

## What's included / what changed

**New weapon config** - `gamedata\config\weapons\gans\w_aa12_gans.ltx`
- New section `[wpn_aa12]` / `[wpn_aa12_hud]`, ammo class
  `ammo_12x70_kart, ammo_12x76_zhekan` (the two 12-gauge types GA's other
  shotguns already use).
- Ballistics/handling stats carried over from Rearmed's original config.
- Inherits `base_wpn_shotgun` in addition to the usual parent sections -
  this supplies GA's multi-pellet spread/ballistics logic. Missing this
  would have made the gun fire like a single-slug weapon despite using
  shotgun ammo.
- Hip-fire positioning tuned live in-game via the engine's `hud_adjust_mode`
  debug tool to match this specific model's pivot.
- Animation set does NOT reuse Rearmed's own `animation_slot` (3, GA's
  pump-action slot, shared with the Toz-34/BM-16 - those use a shell-count-
  tracked animation scheme specific to tube-fed weapons). The AA-12 is
  magazine-fed, mechanically closer to a rifle, so it's placed on GA's
  slot 8 instead (Bizon, Groza, P90, MP5, AK-74u, UMP45, Saiga-12). Motion
  names follow Saiga-12's own recipe exactly, since it's the only actual
  shotgun on that slot: AK-74u's motions (`aks74u_*`) for general handling
  (draw/idle/walk/sprint/reload - Saiga-12 itself borrows these, it has no
  unique reload animation either), and Saiga-12's own motion (`saiga12_*`)
  for the shoot states specifically, its one genuinely shotgun-specific
  animation. Every motion name used was cross-checked against AK-74u's and
  Saiga-12's actual working configs before testing.
- `hidden_bones` hides the model's own baked-in arm/hand skeleton (built for
  Rearmed's older, non-separated-hands system) so it doesn't double-render
  alongside GA's arms.

**Modified** - `gamedata\config\weapons\gans\w_saiga12_gans.ltx`
- Added a single `#include "w_aa12_gans.ltx"` line at the top. This is how
  the new weapon's config actually gets loaded (GA has no unpacked master
  include file to hook into, so it's tacked onto an already-loaded one
  instead). Nothing else in this file was touched.

**Modified** - `gamedata\config\text\eng\string_table_enc_weapons.xml`
- Added `gunsl_wpn_aa12` / `gunsl_wpn_aa12_descr` entries for the in-game
  name and encyclopedia description.

**New assets** (copied from OGSR Rearmed, unmodified)
- `gamedata\meshes\weapons\aa12\wpn_aa12.ogf` (world model)
- `gamedata\meshes\weapons\aa12\wpn_aa12_hud.ogf` (first-person model)
- `gamedata\textures\wpn\eft_aa12\*` (full material set - adapter, ammo,
  barrel, guts, mag, mag cap, metal, muzzle, silencer mount, stock
  variants, etc.)
- `gamedata\sounds\weapons\aa_12\*.ogg` (firing/reload/partial reload)
- `gamedata\sounds\weapons\generic_draw.ogg`, `generic_holster.ogg`,
  `gen_empty.ogg` (shared sounds this weapon references - only added if you
  don't already have them from another mod)

**Not included in this package** - `gamedata\textures\ui\ui_icon_equipment.dds`
- Left out to keep the archive under 10MB (it's a ~35MB uncompressed shared
  atlas file). Without it the AA-12 has no custom inventory icon (shows a
  blank/placeholder slot instead) - purely cosmetic, doesn't affect the
  weapon itself. If you also have the TT-33 or Gauss Pistol personal
  add-ons installed, this file already exists in your `gamedata` from those
  packages, but it won't contain the AA-12's icon specifically since that
  addition wasn't carried over here.
- Separately: while investigating this, found that inheriting
  `base_wpn_shotgun` (needed for correct pellet-spread ballistics - see
  above) may override the icon grid position via that parent section's own
  `icon_section` redirect - unconfirmed, but flagged as the likely reason
  the icon wasn't displaying in the inventory grid even when the atlas was
  included. Worth revisiting if the icon matters more than the file size
  later.

## Known limitations

- **No custom inventory icon** in this package (see above).
- **Hand/arm animation is generically AK-74u's/Saiga-12's, not AA-12-
  specific.** No unique drum-magazine reload flourish, jam-clear animation,
  etc.
- Kill-feed icon (small icon in the on-screen kill notification) uses
  Rearmed's original coordinate, unverified against GA's kill-feed icon strip.

## Credits

- **Weapon model, textures, sounds:** OGSR Rearmed team
- **Base game/engine:** OGSR: Gunslinger Addon, OGSR-Engine
