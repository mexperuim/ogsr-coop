# OGSR Gunslinger co-op — feature inventory

Everything the co-op mod does, gathered from the session logs and the recovered HANDOFF / SYNC_AUDIT / TODO
(2026-12-04, after the dev folder was wiped). Purpose: if any piece can't be recovered from the logs, it can be
rebuilt from this. Each entry: **what** it does, **how** (message / op, main files), **test** part.

Ground rules of the design:
- **Host-authoritative.** Only the host runs A-Life, AI and game scripts. Guests run no scripts for the world; anything
  a host script does to "the actor" or that only the host's machine sees must be relayed or repeated per guest.
- Transport: ENet UDP 5445, direct IP. Messages `M_COOP_ENV / FX / NEWS / PHYS / TRADE` (COMMON_AI/xrMessages.h).
  `M_COOP_TRADE` carries sub-ops (`ECoopTradeOp`, xrGame/coop_trade.h): 1..127 player -> host, 128+ host -> player.
- No time-based fixes: sync on state (acks, objects existing, failures); timers only as local watchdogs.
- Saves: host only (quicksaves too); each guest's kit + position goes into `<save>.coop`.
- Co-op exe lives in `bin_x64_coop\` (the shipped `bin_x64\` is untouched, single-player unaffected).

---

## 1. Network, session, security
| Feature | How | Test |
|---|---|---|
| ENet transport under the engine's client/server interfaces; host's own client stays in-memory | xr_3da/NET_Server_Trash/NET_ENet.cpp/.h, ENet 1.3.18 in xr_3da/enet | every run |
| Guest joins host world, gets its own actor (`xrServer::spawn_coop_actor`), world replicated | xrServer_CL_connect.cpp, Level_network*.cpp | join stage |
| Guest packets handled on the main thread (Lua/A-Life touching work queued: `ProceedPendingConnects`, `m_coop_pending_main_msgs`, `ProceedCoopNetEvents` from CLevel::OnFrame) | xrServer.cpp | leave/rejoin |
| Encryption: ECDH P-256 (Windows CNG, bcrypt.lib) + SHA-256 KDF (password mixed in) -> AES-256-GCM, [u64 counter][ct][tag]; password never sent | NET_ENet.cpp (protocol v4) | by hand |
| Join password (wrong -> kick 4), files check (exe / gamedata.db* names+sizes / loose gamedata files; locale archive and coop_spawns.ltx skipped; differ -> kick 5 + mask), protocol version (kick 6) | NET_ENet.cpp, `-coop_password`, `-coop_test_files_differ` | by hand |
| Integrity checks: malformed message detection per peer, drop after repeated bad messages, size limits; NET_Packet reads past end return zeros + `r_overflow` | xrServer.cpp, NET_ENet.cpp, NET_Packet (protocol v5) | `integrity` |
| Player names + claim keys (`-coop_name`, `_appdata_guest_\coop_identity.ltx`; host `_appdata_\coop_names.ltx`), refusals with reasons (`coop_kick_text`), Cyrillic names (cp1251, %XX keys) | coop_names.cpp | `names` |
| Guest follows the host: lost host mid-game -> reconnect, follow to its level | `CLevel::coop_guest_check_connection` | jump |
| Shared level change led by either player | Level_network / level changer paths | `-JumpTo ... -JumpBy host|guest` |
| Co-op panel in the main menu (name, address, password + show, Host/Join/Cancel; restarts game in that mode; refusal shown in red) | ui_coop_panel.script, ui_mm_coop.xml, ui_mm_main.xml, ui_main_menu.script, coop.launch_* | `-coop_test_panelshot`, `-coop_test_panel_join` |
| PDA notices: hosted / joined / X joined / X left | `coop_news_update` | — |
| Window: no forced focus/topmost while loading (`-focus_on_load` = old) | | — |

## 2. Guest player
| Feature | How | Test |
|---|---|---|
| Spawn spot: own saved spot (kit v3: level+pos+facing) > new-game marked spot (`coop_spawns.ltx`, `coop_spawn_here`, `-coop_mark_spawn`) > newest spot the host walked > AI node behind host | xrServer_CL_connect.cpp, `g_coop_new_game` | — |
| Model: host player's own no-outfit model; outfits sent on change + every 2 s | ctVisual / ctVisualFwd | `outfit` |
| Starting loadout copies host's weapons | | join |
| Own PDA device on join; map spots placed by client object | | — |
| Kit persistence: recorded on leave + every host save into `<save>.coop`, restored on rejoin; kit id = "#"+SHA-256(key) (rename keeps kit); condition (health/rad/psy/satiety/thirst/power) every 2 s in ctKitState, restored via ctCondition | coop_kit.cpp | `cond`, rejoin |
| Item durability: host sends ctItemCond for every taken item until the guest's kit report flags it | coop_kit.cpp | — |
| Guest-owned entities are non-local on the host and never A-Life registered | `g_coop_guest_owned`, `m_bALifeControl=false` | save check |
| Autodoctor rule runs on the guest's engine (heal / stimulator / anti-rad / long-exposure anti-rad / bleeding heal; charges in `coop_autodoc.ltx`) | coop_kit.cpp | `autodoc` |
| Guest player scripts (29 OGSE player modules on the guest's own player) + item credit ledger for exo/repair-kit (spawn requests paid by just-destroyed items; consumables 20/min) | coop_guest_player.script, script_binder.cpp, `coop_guest_item_credit`, `coop_host_spawn_request`, ctSpawnItem | `guestplayer` |
| Lua channel guest<->host: `coop.guest_ask(op,args)` -> ctLuaAsk -> `coop_zones.guest_ask`; `coop.answer_guest` -> ctLuaAnswer -> `coop_guest_player.host_answer` | coop_trade.cpp, level_script.cpp | `stash` |
| Backpack (dsh_rukzak stash): guest window `guest_stash`, ops stash_open/take/put/place, takes via `coop.spawn_for_guest` | coop_zones / coop_guest_player scripts | `stash` |

## 3. Players seeing each other
| Feature | How | Test |
|---|---|---|
| Position, torso/look angles, body anims; aimed pose (cgZoom -> `m_coop_remote_zoom`); SMG/shotgun use rifle body poses | ActorAnimation.cpp | fire |
| Held item by id both ways (ctHeld host->guest, ctHeldMine guest->host, `coop_held_apply`) | coop_trade.cpp | — |
| Gear: weapon addons/laser/flashlight, head torch, zoom (ctGear/ctGearFwd, ECoopGear); guest attach/detach addons (ctAddon, host does it) | coop_trade.cpp | `gear` |
| Remote weapon fire / reload / ammo-type switch (reload anim both ways); single-shot weapons fixed (`coop_defer_remote_state`) | Weapon*.cpp | `fire`, `ammo`, `hostammo` |
| Guest shots hit NPCs/host, guest gets shot; deaths, corpses | | fire |
| Other player in a car seated (ctRide / ctRideFwd); attach/detach holder events ignored for other actors | Actor_Events.cpp | `ride` |

## 4. World sync (host -> guests)
| Feature | How | Test |
|---|---|---|
| NPC/monster positions: export current Position() (not AI 10 Hz snapshot); host clock stamp per M_UPDATE; AI scheduling by nearest viewer (`g_coop_viewers`, `shedule_Scale`); UpdateCL within 60 m of a guest (`AlwaysTheCrow`) | CCustomMonster, CAI_Stalker, xrServer.cpp, Level_network.cpp | `npcview`, npc-sync |
| NPC animations, 5 layers (ctNpcAnim, `coop_update_remote`), monster animations (ctMonsterAnim) | stalker_animation_manager*.cpp | — |
| NPC weapons held + strapped (ctNpcHeld, `coop_npc_strapped`, `g_coop_npc_held_apply`) | object_handler.cpp, Inventory.cpp | `npcview` |
| Trader animation (ctTraderAnim, `coop_set_remote_anim`, ctTraderAsk when missing) | CTraderAnimation | `look` |
| "Everything once" to a new guest only when its client is ready (`coop_ready_guests`) | coop_trade.cpp | `npcview` |
| Loose items / physics objects: awake shells 20 Hz + rest pose (M_COOP_PHYS, `coop_send_physics`, `coop_phys_wake`) | Level_network.cpp | `phys` |
| Cars: physics sync + guest-side smoothing: host clock per M_COOP_PHYS, buffered states, Hermite blend, physics-step stamps, SCoopSmoothClock (slew, snap >1 s), moving cars at 50/s; ridden car drawn right after placement | Level_network.cpp `coop_phys_guest_frame`, `s_coop_cars` | `drive`, `ride`, `hostdrive` |
| Helicopters (ctHeliPos 20/s, fire for show, crash on shoot-down), rockets (ctRocketLaunch) | | `heli`, `helirockets` |
| Explosions: only the side owning the explosive sends shrapnel hits | CExplosive::Explode | `helirockets` |
| Hand grenades (ctMissileThrow: xform, dir, force, thrower; applied in `activate_physic_shell` via `coop_set_throw`) and under-barrel grenades (ctLauncherShot: xform, velocity, shooter, ammo; before GE_LAUNCH_ROCKET); guest->host, host forwards; host's explosion does the damage | Missile.cpp/.h, WeaponMagazinedWGrenade.cpp, coop_trade.cpp | `-coop_test_throw` |
| Weather cycle + effect + both sky frames (fog fix, `coop_set_frames`), blowouts (effects, sounds, damage) | M_COOP_ENV, M_COOP_FX, `coop_send_env`, `coop_relay_fx` | env check |
| PDA news / tips relayed to guests (removed 11-29 on a false "garbled text" report — the text was the blowout effect; restored 12-04) | M_COOP_NEWS, `coop_relay_news` | — |
| NPC/monster sounds (ctNpcSound), scripted 3D world sounds (ctWorldSound), zone sounds per guest, 2D sound in one guest's head (`coop.guest_sound`) | CSoundPlayer, script_sound.cpp, sr_sound.script | `ambient` |
| Particles: one-shot on NPCs/at spots (ctNpcParticle), looped by id (ctLoopParticle, late joiners get running ones) | script_entity.cpp, script_particles.cpp | `suicide`, `loopfx` |
| Lamps (ctLamps) and anomaly zones/campfires (ctZones) switched by scripts; underground render flag | | `lamps` |
| Doors / switches: guest Use -> ctUse, host checks 5 m and runs `use`; windows opened on the host by a guest's Use are closed ("only the host") | UsableScriptObject.cpp | — |

## 5. Rules
| Feature | How | Test |
|---|---|---|
| No pause in co-op; host-only saves/loads (guest refused) | `CRenderDevice::Pause`, `coop_guest_blocked` | `rules` |
| Sleep: guest asks (ctSleepAsk), host decides; host sleep restores guests' power | ogse_sleep_mgr, ctCondDelta | `devices` |
| Pickup / drop via MP ownership events; give items/money between players; player-to-player trade window | coop_trade.cpp, ui/UICoopTradeWnd.cpp | `pickup`, `trade` |

## 6. Quests, talk, rewards, markers
| Feature | How | Test |
|---|---|---|
| Quest sync: task list + checksums + active task (ctTaskList, ctTaskNeed, ctTask); guest runs no UpdateTasks | coop_tasks.cpp | `quest` |
| Guest talks to NPCs: host runs the dialog with its own player as speaker, lines captured and sent (ctTalk/ctTalkStart/Pick/End); one dialog at a time | coop_talk.cpp | `talk`, `talkstalker`, `talkvillage` |
| Dialog consequences land on the talking guest (`coop_talk_acting_guest`: hits, condition, teleports, screen fx) | script_game_object*.cpp, level_script.cpp | `talkfx` |
| Guest NPC trading priced by the host (ctNpcTradePrices / ctNpcDeal) | coop_talk.cpp | `npctrade` |
| Party turn-ins + rewards to everyone, guest picks from the same offer (ctReward / ctRewardPick, `CUICoopRewardWnd`, patched ui_ogse_random_reward_choose_item.script) | coop_party.cpp | `reward` |
| Shared map markers (ctMarks / ctMarkEdit) | coop_marks.cpp | `marks` |
| Party-shared NPC relations | | `relations` |

## 7. Story, scripts, monsters (host scripts repeated/relayed per guest)
| Feature | How | Test |
|---|---|---|
| HUD statics from host scripts (ctHudStatic; personal ones denied, `coop_hud_personal`) | UIGameCustom_script.cpp | `hud` |
| Story scenes: input lock, HUD hide, tutorials, scene effects, weapon hide/restore (ctScene; `coop_story_caller` walks the Lua stack) | coop_trade.cpp | `scene` |
| Teleports: scripted host move takes guests within 25 m (ctTeleport); pads/zones move a guest who steps in; `coop.solo_teleport` | bind_mteleport, sr_teleport | `teleport` |
| Zone damage per guest (psy antenna, AES dead zone, ogsm psy zones) + psy screen effect (`coop.guest_fx`) + volume ducking; artefact burn per guest (`coop.guest_belt`); plague insects | sr_psy_antenna, sr_aes_deadzone, ogsm_effector, inventory, dsh_monster_attack, coop_zones | `zonehit`, `artbelt` |
| Deep water: per-guest air, drowning, underwater screen/sounds | ogse_water_restrictor, `coop_zones.water_fx` | `devices` |
| Story triggers count every player for combat/notice (killed_by_actor, hit_by_actor, see_actor, distances via nearest player); story zones stay host's | xr_death, xr_hit, mob_death, xr_conditions, xr_logic | `story` |
| Stalkers react to the nearest player aiming at them (meet scheme "actor" = `coop_zones.meet_player`) | xr_meet.script | `aimguest`/`aimreact` (unreliable) |
| NPCs refuse an armed guest like the host's player | | `talkarmed` |
| Monster special attacks aimed at a guest play on its machine (ctMonsterFx, `CBaseMonster::coop_play_fx`): controller tube/control/stamina, pseudogiant stomp, psy dog phantom, bloodsucker grab, anti-aim + burer blow (`coop_look_dir`), burer tele/shield, poltergeist, burer gravi visuals; monster blows (ctMonsterHitFx) | ai/monsters/* | `monsterfx` |

## 8. Vehicles
| Feature | How | Test |
|---|---|---|
| Guest as passenger (mirrored seat + camera, only camera keys reach the car, exit beside its side `coop_exit_near`; host seats the puppet `coop_set_ride`) | CCar, CarCameras.cpp, ActorInput.cpp, ActorVehicle.cpp | `ride` |
| Guest driving: host decides (ctRide -> ctRideRole), guest in driver seat with own view, keys to host (ctDriveKey), host runs car (`coop_remote_drive`/`coop_remote_key`) | CCar | `drive` |
| Host rides along with a guest driver; host takes the wheel when the guest leaves | | `hostride`, `hostfirst` |
| Get in from beside the car during a session; Use on a seated player = attach to that car | CCar::Use, ActorUse | `hostfirst` |

## 9. Localization
| Feature | How | Test |
|---|---|---|
| Co-op text in eng / rus / ukr (tools/make_strings.py -> coop_strings*.xml); network messages sent as ids + args, translated on the receiving machine (`coop_msg`, `coop_msg_render`); language follows the game's real text; Ukrainian on Ukrainian Windows | string_table.cpp, `-coop_lang_rus/ukr` | `lang` |

## 10. Performance / misc
- vis_prefetch.ltx saved whenever a new model is added (was only on clean exit) — fewer hitches when NPCs come online (Layers/xrRender/ModelPool.cpp).
- Diagnostic traces under `-coop_trace` (NPC positions/steps, car frames/jumps/wobble, env/sky, slow spawns, long frames).

## 11. Test harness (Coop-AutoTest.ps1)
Host+guest on one PC, tiled windows behind the user's (`-coop_background`). Stages: host load -> guest join -> optional
level jump -> soak -> guest leave + rejoin -> host save loads in single-player. Parts via `-Tests a,b,...`; Lua-side parts
via `-coop_test_lua <name>` -> `coop_zones.test_<name>()` (`$LuaParts`, `$LuaGuestCheck`). `-HostExtra/-GuestExtra`,
`-GuestName/-RejoinName`, `-Lang`. Engine test switches: `-coop_test_*` (fire, fire_aimed, phys, rules, pickup, trade, ammo,
hostammo, gear, quest, talk*, npctrade, reward, marks, outfit, heli, heli_rockets, suicide, devices, sleepask, zonehit,
monsterfx, teleport, hud, scene, autodoc, artbelt, lamps, relations, drive, ride, hostdrive, hostfirst, hostride, hitch,
integrity, throw, draw, look_trader, ...), `-coop_dump`, `-coop_dump_scripts`, `-coop_tile`, `-coop_trace`.

## 12. Known limitations (accepted by the user)
- A stalker reacts to one player's aimed weapon only while the other player is far away (2026-12-03).
- A small shake remains on the guest in a moving car (2026-12-03).
- Scripts counting items by iterating the inventory only see the host's (only `object(sect)` looks at guests).

## Appendix: protocol
- Messages: `M_COOP_ENV` (weather), `M_COOP_FX` (effectors/2D sounds), `M_COOP_NEWS` (PDA news), `M_COOP_PHYS` (physics,
  starts with the host clock), `M_COOP_TRADE` (all ops below).
- Player -> host ops: ctGive, ctGiveMoney, ctRequest, ctOffer, ctAccept, ctKitState, ctGear, ctAddon, ctTaskNeed,
  ctTalkStart, ctTalkPick, ctTalkEnd, ctNpcTradeOpen, ctNpcDeal, ctNpcTradeClose, ctMarkEdit, ctRewardPick, ctVisual,
  ctUse, ctHeldMine, ctSleepAsk, ctSpawnItem, ctRide, ctTraderAsk, ctDriveKey, ctLuaAsk.
- Host -> player ops (from 128): ctOpen, ctPartnerOffer, ctAcceptState, ctClosed, ctNotice, ctMoney, ctEquip, ctCondition,
  ctHeld, ctGearFwd, ctTask, ctTaskList, ctTalk, ctNpcTradePrices, ctMarks, ctReward, ctVisualFwd, ctItemCond,
  ctTraderAnim, ctRocketLaunch, ctNpcAnim, ctMonsterAnim, ctMonsterHitFx, ctNpcSound, ctWorldSound, ctTeleport,
  ctCondDelta, ctHudStatic, ctScene, ctMonsterFx, ctHeliPos, ctLuaAnswer, ctZones, ctLamps, ctNpcParticle, ctRideFwd,
  ctNpcHeld, ctRideRole, ctLoopParticle, ctMissileThrow, ctLauncherShot (the last two go both ways).
- Packet layouts: comments on each op in xrGame/coop_trade.h.
- Lua API (module `coop`): guest_count, guest_id, guest_belt, teleport_guest, solo_teleport, guest_condition, guest_fx,
  guest_sound, guest_item_spawn, guest_item_release, guest_ask, answer_guest, guest_item_cond, spawn_for_guest;
  saved_name, saved_address, take_refusal, panel_requested, mode, launch_host, launch_guest, saved_password,
  set_password. `level.coop_reward_*` for the reward picker.
