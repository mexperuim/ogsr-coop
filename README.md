# OGSR Gunslinger Addon — Co-op

[![checks](https://github.com/mexperuim/ogsr-coop/actions/workflows/checks.yml/badge.svg)](https://github.com/mexperuim/ogsr-coop/actions/workflows/checks.yml) [![release](https://img.shields.io/github/v/release/mexperuim/ogsr-coop)](https://github.com/mexperuim/ogsr-coop/releases/latest)

> **This mod was made with AI.** If you have a problem with that, feel free to leave. Otherwise, enjoy!

Play the whole **OGSR Gunslinger Addon** campaign (S.T.A.L.K.E.R.: Shadow of Chernobyl on the OGSR engine) with a
friend: one host, one guest, over the internet. The world, story and saves are the host's; the guest joins with its
own character, inventory and health. The normal single-player game is untouched (co-op uses its own exe in
`bin_x64_coop\`).

**Latest version: [1.9.1](../../releases/latest)** (both players need the same version).

![Host and guest in Sidorovich's bunker](showcase/screenshots/20261129T1426_both_views_bunker.jpg)

## What works

- **The full campaign together.** All 23 story levels are checked: join, level change and play, with no errors. Both
  players travel between levels together, led by either one.
- **Story and quests are shared.** Tasks, map marks, dialogs, rewards and cutscenes are shared. The guest can talk to
  NPCs and its kills count for quests. Quest disguises work for either player (the bandit coat in Wolf's rescue at
  the Cordon: the camp's bandits leave whoever wears it alone, only during that mission). Story teleports take a nearby guest along, and `coop_regroup` in the console
  brings the guest to the host if it ever gets left behind.
- **Players see each other fully.** Model, outfit, held weapon and its addons, aim pose, fire, reloads, grenades and
  the grenade launcher, flashlight, riding in cars together, and using items, with the item in hand (see
  [Item animations](#item-animations-new-for-co-op) below).
- **The world is the same for both.** NPCs and their fights, corpses, loot, doors, physics objects, explosions,
  anomalies, blowouts and the psy fields hit both players. Weather, wind, gusts and sun rays match, and the guest's
  loading screen waits for the host's weather.
- **The guest is a full player.** Its own inventory, health, radiation (with a detector), bleeding, food and sleep. It
  can trade with the other player (look at them and press Use), and its kit is saved with the host's save. It can
  fit an exoskeleton onto its armor, and in its own dialogs its own items are used (e.g. a medkit for a wounded
  stalker). Dialog rewards go to both players.
- **Co-op extras:**
  - Pistols fit in the knife slot.
  - **Monolith martyrdom:** a wounded Monolith soldier may play dead, then cry "Monolith!" and blow himself up when
    you walk up to loot him. You get about 3 s to run.
- **The connection is safe.** It is encrypted (ECDH + AES-256-GCM), can have an optional password, and checks that
  both players have the same game files. It is direct IP over UDP 5445 and works with Tailscale, ZeroTier or Radmin
  VPN.

| | |
|---|---|
| ![](showcase/screenshots/20261129T1608_shared_tasks_pda_both.jpg) | ![](showcase/screenshots/20261203T2331_riding_together_car.jpg) |
| Shared tasks (host left, guest right) | Riding together |
| ![](showcase/screenshots/20261129T1612_both_views_campfire.jpg) | ![](showcase/screenshots/20261129T0147_guest_reward_choice_sidorovich.jpg) |
| Same world on both screens | The guest picks a quest reward |

## Item animations (new for co-op)

The base game has no animations for the player using items, so co-op adds its own. When you eat, drink, heal, smoke, open
your PDA or play an instrument, the other player sees it, with the real item in hand (each drink is its own bottle or can). They were made for this
mod: `gamedata/meshes/actors/coop_use_animation.omf`, plus a syringe and a bandage roll model. The Blender pipeline
that makes them is in [tools/anim/](tools/anim/). Each clip below is the guest, seen from the host's screen.

| | | |
|---|---|---|
| ![](showcase/clips/guest_medkit_seen_by_host.gif) | ![](showcase/clips/guest_bandage_seen_by_host.gif) | ![](showcase/clips/guest_pills_seen_by_host.gif) |
| **Medkit / antirad:** kit in the left hand, a syringe shot in the upper arm | **Bandage:** a roll wrapped round the forearm | **Pills:** tipped from the tube, then to the mouth |
| ![](showcase/clips/guest_energy_drink_seen_by_host.gif) | ![](showcase/clips/guest_canned_food_seen_by_host.gif) | ![](showcase/clips/guest_smoking_seen_by_host.gif) |
| **Drinks:** energy drink, vodka, beer, kefir, water, each its own model; the free hand on the hip | **Canned food:** the can in one hand, a spoon to the mouth | **Smoking:** a cigarette, two drags |
| ![](showcase/clips/guest_repair_kit_seen_by_host.gif) | ![](showcase/clips/guest_pda_seen_by_host.gif) | ![](showcase/clips/guest_guitar_seen_by_host.gif) |
| **Repair kit:** the tool box in one hand, working in it with the other | **PDA:** held and tapped for as long as it's open | **Guitar:** played until the music ends (or the player walks off or draws a weapon) |
| ![](showcase/clips/guest_harmonica_seen_by_host.gif) | | |
| **Harmonica:** the same, both hands at the mouth | | |

Bread and sausage have their own standing animations too. Items that aren't food, medicine, the PDA or an instrument (books,
firmware) show nothing.

More in [showcase/](showcase/), including every weapon in the game:
[showcase/weapons/WEAPONS.md](showcase/weapons/WEAPONS.md).

## Install and play

Download the zip from **[Releases](../../releases/latest)** and follow `README-COOP.txt` inside it:

1. Install OGSR Gunslinger Addon and run it once.
2. Extract the zip into the game folder.
3. Both players run `Play Co-op.bat` and click **Co-op** in the main menu. One hosts, the other joins with the host's
   address.

## Console commands

| Command | What it does |
|---|---|
| `coop_regroup` | Moves the guest to the host's side (2 m away, on walkable ground). Use it when a story teleport, a cutscene or a fall left the guest behind or stuck. Either player can type it: open the console with `~`, type `coop_regroup`, press Enter. |

## Community

OGSR Gunslinger Addon itself (downloads, updates, support) lives on the official **[OGSR Discord](https://discord.gg/ogsr-508530704674455562)**.
Questions about the addon go to its English OGSR-GA discussion channel there.

## Repository

| Path | What |
|---|---|
| `engine/` | OGSR engine source with the co-op code (networking in `xr_3da/NET_Server_Trash`, sync in `xrGame`) |
| `gamedata/` | Co-op scripts and configs that ship in the release |
| `release_src/` | `Play Co-op.bat`, `README-COOP.txt` |
| `tools/` | Deploy, release, string-table and showcase helpers; `tools/anim/` = the item animations (Blender) |
| `Coop-AutoTest.ps1` | Automated host + guest test harness (run from the game folder) |
| `FEATURES.md`, `HANDOFF.md`, `COOP_SYNC_AUDIT.md`, `QUEST_AUDIT.md` | Design notes, feature list, audits |

Build: `build_engine.cmd` (Visual Studio 2022, x64 Release). The co-op exe goes to `bin_x64_coop\`.

## Credits

The OGSR engine team; the OGSR Gunslinger Addon authors; GSC Game World for S.T.A.L.K.E.R. This is a fan project and
needs a legal copy of the game and the addon.

## Licence, third-party code and security

Free to download, build and play. **Modifying or redistributing the co-op code (including re-uploading
the mod) needs permission from the owner, mexperuim** — see [`LICENSE`](LICENSE); ask by opening an issue.
The engine is the [OGSR Engine](https://github.com/OGSR/OGSR-Engine) under its own terms ([`engine/LICENSE.md`](engine/LICENSE.md): non-commercial).
Components and their licences: [`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md). Found a security problem? Report it privately — see [`SECURITY.md`](SECURITY.md).
