# Quest audit for co-op (OGSR Gunslinger Addon) — 2026-12-05

Read-only audit of the story and notable side quests, from the unpacked game files in
`C:\Games\OGSR Gunslinger Addon\_appdata_\` (scripts + config) and the co-op overrides in
`C:\Dev\ogsr-coop\gamedata\scripts\` plus the engine source under `C:\Dev\ogsr-coop\engine\`.

Paths: `scripts\X.script:N` = `_appdata_\scripts\X.script` line N. `cfg\...` = `_appdata_\config\...`.
Task names are the English titles from `cfg\text\eng\*.xml`; ids are the `<game_task id>`.

**Limits**
- Many restrictors and NPCs keep their logic inside `all.spawn` (packed, not unpacked here). Only logic in
  `cfg\scripts\`, `cfg\misc\` and `cfg\dsh\` was read. Some info portions (e.g. `agr_knockdown`, `pri_what_the_fuck`,
  `sar_monolith_go`) and a few teleport effects (`xr_effects.garb_teleport_base`, `puzir_*`, `ds_zapravka_port`) have
  no caller in the unpacked files, so they are probably set from `all.spawn`.
- Quest ORDER is **inferred** from task/info ids, completion conditions and the usual Shadow of Chernobyl plot.
  No web guides were used. Lines marked *(inferred)* are not shown directly by a script.

## 0. What the co-op mod actually covers (checked in the source)

Some of the "known gaps" in the brief are already fixed in the loose overrides:

| Check | Status | Where |
|---|---|---|
| `on_actor_dist_le/ge(_nvis)` (xr_logic switch conditions) | **party-aware** (nearest player) | `gamedata\scripts\xr_logic.script:607-621` |
| `dist_to_actor_le/ge`, `see_actor` (xr_conditions) | **party-aware** | `gamedata\scripts\xr_conditions.script:57-66, 628-631` |
| `hit_by_actor` / `killed_by_actor` | **party-aware** (hit/death storage stores `coop_zones.party_id`) | `xr_hit.script:16`, `xr_death.script:17`, `mob_death.script:23` |
| `on_actor_in_zone`, `on_actor_not_in_zone`, `on_actor_inside`, `on_actor_outside` | **HOST ONLY** | `gamedata\scripts\xr_logic.script:636-655` |
| `actor_in_zone` / `actor_out_zone` condlist functions | **HOST ONLY** | `scripts\xr_conditions.script:119-128` |
| `actor_has_item`, `db.actor:object(sect)` | party-aware **only while a dialog runs**; host only in restrictor logic, task checks and use-callbacks | HANDOFF.md 3c; `scripts\xr_conditions.script:536` |
| Inventory walks (`db.actor:object(i)`, `iterate_inventory`, `ogse.transfer_items_to_box`) | **HOST ONLY** (HANDOFF/FEATURES say so) | `scripts\ogse.script:1463-1483` |
| Item pick-up / use / belt / drop quest hooks (`on_take`, `on_use`, `on_item_to_belt`, `on_drop`) | **HOST ONLY**. The guest's player binder runs only 31 personal modules; none of the quest modules (`jekan_update`, `jekan_work`, `jekan_books`, `tasks_functor`, `quest_deadcity`, `ogse`) | `scripts\coop_guest_player.script:10-42, 279` |
| `sr_cutscene` entry | host only (`self.object:inside(actor:center())`, actor = host) | `scripts\sr_cutscene.script:67-89` |
| Cars / BTR (`ogse_car_control.current_car`) | host only (HANDOFF: cars not on guests) | `scripts\ogse_quests.script:64-96, 132-145, 272-285, 313-320` |
| `set_actor_position` during a GUEST's dialog step | moves **only that guest**, the host stays | `engine\...\xrGame\script_game_object2.cpp:381-387` |
| `set_actor_position` otherwise | moves host + guests within 25 m of the host's OLD spot | `script_game_object2.cpp:389-391`, `coop_trade.cpp:2817-2833` |
| `level.change_level` from script (guides, Kulgband rides) | sends `M_CHANGE_LEVEL` like a level changer -> **shared** | `engine\...\xrGame\level_script.cpp:817-826` |
| Teleport pads (`bind_mteleport`) / `sr_teleport` zones | per player who steps in | `bind_mteleport.script:23`, `sr_teleport.script:24` |

Two new problem classes came out of this audit:

1. **Pick-up / use triggers (host only).** Many Gunslinger/OGSE steps fire when the player PICKS UP, USES, or
   BELTS an item (flash drives, PDAs, books, flasks, artefacts). If the guest does it, nothing happens. The item
   is now in the guest's bag, so the step is stuck until the guest drops it and the host picks it up.
2. **Split teleports in guest-led dialogs.** A dialog action that calls `set_actor_position` moves the talking
   guest only. Item moves in the same action still go through the host's inventory, and follow-up teleports started
   by a timer (`ogse.start_timer`) move the HOST. A guest-led scene can therefore split the party (e.g. the guest
   is in the arena while the host's gear is in the box).

Risk legend: **none** = dialog/info only. **low** = kill / NPC-proximity / dialog turn-in, all party-aware.
**medium** = a host-only check that the guest cannot satisfy alone (the step waits for the host), or an escort that
follows the host. **high** = teleport/confiscation scene, guest-led split, or a check that blocks progress while the
guest holds the quest item.

## 1. Quests in play order, by level

### Cordon (l01_escape)
| Quest (id) | How it advances | Risk | Why |
|---|---|---|---|
| Kill Strelok (`storyline_eliminate_gunslinger`) | main thread; fails by design at `cit_fail_first_task` (Doctor knockout, see Agroprom) | high | ends in the knockout/jail scene |
| Find survivors after the helicopter attack (`tutorial_help_wounded_ogse`) | dialog with Tolik | none | |
| Bring a "Blood Stone" artifact (`escape_trader_artifact_task`) | item: `pma_escape.have_artefact` (`pma_escape.script:54`) sets `artefact_gain`; dialog turn-in | low | mid objective ticks only if the HOST holds it; turn-in sees guest items |
| Get Wolf the dynamite (`esc_rma_dinamit_to_volk`) | item: `pma_escape.have_esc_dynamite` (`pma_escape.script:438`) + dialog | low | same as above |
| Learn something about Strelok from Fox (`esc_help_wounded_from_raid`) | kill dogs + dialog | low | |
| Kill the bandits at the car park / Get information from the scout (`esc_dinamit_to_volk`, `esc_flash_task`) | kill + dialog | low | kills party-aware |
| Steal the box from the army outpost (`esc_blockpost_case_to_trader`) | item: `escape_tasks.script:40-43` gives `escape_blockpost_case_have` | medium | host inventory only |
| Protect the rookie camp from the Mercs (`esc_defend_lager`) | kill | low | |
| Get to the railroad embankment (`find_railroad_passage`) | dialog | low | |
| Work for the trader (`esc_trader_job`) | info | none | |
| Peacefully free the captive at the ATP (`atp_band_cheat`) | outfit check `xr_conditions.actor_wears_bandit_outfit`; failure -> `atp_proval` -> timer `atpbox2` -> `jekan_work.vikin_vasyu_na_moroz` teleport (`jekan_work.script:3809`) | high | host outfit only; failure teleports the host out |
| Inspect the tunnel / Cheburashka (`esc_tunnel_task`) | pick-up `cheb` (`jekan_update.script:274`), use `cheb` (`:68`), zone `esc_cheb_story_place1.ltx:5,10` | medium | pick-up/use host only |
| Help your fellow rookies / Protect the youngest brother (`brother_trap_task`, `defend_bro2`) | freezer use (`jekan_work.is_near_freezer`, `jekan_work.script:2929`, host distance) | medium | |
| Mystery of the old house (`secret_villager_task`) | items `jekan_work.have_bone_N` | medium | host inventory |
| Find the artifact for the wounded stalker / Stone Flower (`lekar_*`) | item + dialog | low | |
| Get the 1st..5th part of the map, Klondike last spurt (`find_flash_1..5`, `klondaik_ending_task`) — Gunslinger thread | `jekan_work.fleshka_N_find` / `klondaik_key_find` (`jekan_work.script:567-579, 4813`) give `fleshka_N_find`/`klondaik_key_find` | **high** | flash drives count only in the HOST's bag; later Kulgband steps gate on these infos |
| Last request chain (`esc_kvest_help_to_scoryi_*`, OGSE) | dialogs; Sitnik knockout teleport (`tasks_functor.script:2735`); Orlov prison teleport (`:2803`); overhear zone `cfg\scripts\kvests\val_orlov_space_restrictor.ltx:5`; laptop + bandit-outfit checks; GAZ-66 drive | **high** | two scripted teleports + host-only zone/outfit/car |
| Healing chain (`esc_kvest_iscelenie_*`) | escort Preobrazhensky (`tasks_functor.guid_preobr_to_yan`, `:3071`); two PDAs in X16 (`search_diggers_in_x16`, `:3140`); kill Snake | medium | escort and PDA check follow the host |
| Guest at the elevator (`esc_kvest_qest_on_elevator_*`) | host position (`esc_qest_on_elevator_go_to`); zone `gost_na_elevatore.ltx:5` | medium | |
| Mercenaries at the Cordon (`esc_kvest_killers_mined_lager_*`) | host within 37 m (`tasks_functor.script:992`) + kill | medium | |
| The deal with the military / Drive the vehicle closer (`esc_kvest_sdelka_with_mils*`) | car (host) | medium | cars host only |
| The military at the anomaly (`esc_kvest_know_do_mils_near_anomaly*`) | host distance (`tasks_functor.script:770,787`) | medium | |
| Catch a unique bloodsucker / pseudo-dog | `xr_conditions.sleep_*_on_place` | low | |

### Garbage (l02_garbage)
| Quest | How | Risk | Why |
|---|---|---|---|
| Meet with Seriy (`garbage_meet_stalker`) | dialog | none | |
| Repel the bandit raid / Respond to the call (`gar_help_dymon`, `gar_car_graveyard_quest`) | kill + dialog | low | |
| Help the Duty checkpoint (`gar_kill_boars`) | kill | low | |
| A strange anomaly ("Bubble", `arthunter_task`) | pick-up `af_puzir` destroys it (`jekan_update.script:325`); `have_af_puzir` (`jekan_work.script:1076`) | medium | pick-up hook + check host only; a guest can carry the artefact the script expects to be gone |

### Agroprom + underground (l03_agroprom, l03u_agr_underground)
| Quest | How | Risk | Why |
|---|---|---|---|
| Find the militaries' documents (`agroprom_get_military_documents`) | item `agroprom_tasks.have_quest_case_02` (`agroprom_tasks.script:80`) gives `agroprom_military_case_have`, which gates dialogs `dialogs_bar.xml:4295`, `dialogs_garbage.xml:488-498`, `cfg\misc\gulag_escape.ltx:390` | **high** | if the guest picks up the case, the info never comes and the turn-in dialogs stay hidden |
| Save Mole / Help the stalkers (`agr_help_krot`, `agr_help_stalkers`) | zones `agr_krot_combat_trigger.ltx:8`, `agr_factory_assault_trigger.ltx:7` (on_actor_inside) + kill | medium | fight starts only when the host enters |
| Find Strelok's group's stash (`agroprom_find_gunslinger_cache`) | `agroprom_tasks.have_gunslingers_flash` (`agroprom_tasks.script:99-102`) gives `agr_find_gunslinger_cache_final` + `agr_find_ghost_start` | **high** | main-story blocker if the guest takes the flash drive |
| Find Mole's ammo boxes (`agr_help_krot_ammo_box_*`) | dialog/info | low | |
| Help the deserter / Find a report about the transition (`agr_dezerter_quest`, `agr_help_krot_give_info_about_lc`) | USE `bp_mily_otschet` (`tasks_functor.script:90`) gives `agr_dezerter_report_read`, which opens the Marsh level changers (`ogse_lc_mngr.script:358-363`) | medium | use hook host only |
| Resolve the prisoner at Agroprom (`captive_on_agr_mill_base_*`) | `restrictor:inside(db.actor)` (`tasks_functor.script:1510`), captive within 15 m of host (`:1556`), zone `captive_on_agr_mill_base_guard_zone.ltx:5` | medium | |
| Meet with Doctor (`doctor_meet`) | knockout scene `cfg\scripts\agr\agr_knockdown.ltx:11-20`: cam effects, `=teleport_actor(kat_teleport_to_dark_city_position:...)`, gives `esc_find_doctor_done +cit_fail_first_task +cit_jail_actor_wake`; then wake in the Dead City jail *(inferred; the trigger `agr_knockdown` is set from all.spawn)* | **high** | story teleport; guest more than 25 m away is left behind; the move to Dead City is not visible in unpacked files |

### Dark Valley + X18 (l04_darkvalley, l04u_labx18)
| Quest | How | Risk | Why |
|---|---|---|---|
| Make your way into the underground lab (`bar_darklab_documents`) | infos `val_actor_has_borov_key`/`val_actor_has_barman_key`; door `val_underground_door.ltx:7` (info-gated, so the guest can open it); `val_opendoor_start_zone.ltx:5` (on_actor_inside) | medium | start zone host only |
| Find the documents in X-18 (`bar_darklab_documents2`) | `darkvalley_tasks.has_darklab_documents` (`darkvalley_tasks.script:104`) needs ALL documents in the host's bag, gives `bar_darklab_document_gain` -> Barkeep turn-in `dialogs_bar.xml:4214` | **high** | documents split between players, or carried by the guest, block the turn-in |
| Open the codelocked doors (`dar_codedoor_1/2`) | info from corpse PDA + code | low | |
| X18 monsters (poltergeist, burer, giant) | `gulag_labx18.ltx:23,29,40`, `dar_burer_*.ltx` (on_actor_in_zone) | low | monsters key on the host's floor only |
| Free the Dutyer from prison (`val_prisoner_help`) | `val_prisoner_captive.ltx:66-147` (on_actor_in_zone) | medium | |
| Free the Dutyer / escort (`val_captive_help`) | ambush zones `val_ambush_t1/t2/t3*.ltx` (on_actor_in_zone) + kill | medium | ambush starts on the host only |
| Kill Friar / Kill Bullet / Skull's SVD / Barkeep's documents to Borov | kill / item | low | |
| Get out of the Dark Valley (`val_come_to_trader`) | level changer | none | shared |

### Bar / Rostok / Wild Territory (l05_bar, l06_rostok)
| Quest | How | Risk | Why |
|---|---|---|---|
| Work for Barkeep 1-3 (`bar_barman_job_1..3`) | dialog | none | |
| Register at the Duty guard (`bar_dolg_base_rules`) | dialog | low | |
| Arena fights (`bar_dolg_test_quest`, infos `bar_arena_fight_1..8`) | `bar_arena_combat_triger.ltx:8-29` -> `xr_effects.bar_arena_teleport` (`xr_effects.script:1229-1237`: host gear to box) + `sr_cutscene` teleport to `t_way` | **high** | guest within 25 m is pulled INTO the arena with its own gear; only the host is stripped |
| Arena stakes/tournament (aem) | `aem_manager.script:1190` (start_stake) / `:1219` (finish) | **high** | same |
| Kill bandit Kaligula (`voronin_kaligula_task`) | dialog `dialogs_bar.xml:6516-6528` -> `jekan_work.kaligula_fight_*` (`jekan_work.script:2478,2521,2531`: teleport + HOST gear to box + weapon); exit by PICK-UP of `af_ray` (`jekan_update.script:296`) | **FIXED** (coop_quests arena wrappers, test `arena` PASS) | host fights: guests stay outside. Guest fights: only that guest goes in, only ITS bag is boxed, it gets the fight weapon; af_ray brings it out with its gear back (the host is not moved); a fighter that leaves -> its gear to the host |
| Retrieve your stuff (`return_our_items`) — Duty capture (Gunslinger) | PICK-UP `klondaik_flash_2_fake` -> `jekan_work.actor_dolg_zahvat` -> `actor_reshetka_perenos` (`jekan_work.script:1255`: cell teleport + host gear to `barman_seif`); execution scene `actor_rasstrel_travel` (`:1281`, from info `info_l07rostok.xml:504`); `actor_afterstraf_travel` dialog (`dialogs_bar.xml:5695` -> `:1361`) | **high** | three teleports, host-only pick-up trigger, guest-led release dialog moves only the guest out of the cell |
| Anomaly in the tower (`voronin_tower_task`) | info/zone | low | |
| Find the family rifle / Kill the mad veterans / Eliminate the Mercs | item checks (`bar_rostok_tasks.has_*`) + dialog | low | turn-in is party-aware |
| Meet Kruglov / Lead Kruglov to Yantar (`bar_resque_information*`) | escort; Rostok heli scene `bar_crush_spam.ltx:5,38` (on_actor_inside, actor_in_zone) | medium | escort + scene follow the host |
| Barkeep's room scene | `bar_barman.ltx:17-53`, `bar_bar_room.ltx:5`, `bar_barman_guard.ltx:14,37` | low | flavour |
| Weak signal / sick stalkers / Bring back Gorbovsky (`meet_izgoy_company`, `help_bar_scientist*`) | dialogs; `jekan_work.goto_camp` teleport (`jekan_work.script:1699`) — its timer is commented out (`:1708`), so it no longer runs | low | |
| Find the "Beehive" (`find_af_uley`) | PICK-UP `af_uley` packs it (`jekan_update.script:403`); container effect (`:376`) | medium | host-only hooks |
| Meet Oneeyed / Take Oneeyed's flash (`meet_odnoglaziy`, `find_bar_band_shron`) | `fleshka_2_find` (host bag) | **high** | flash thread |
| Open Petrenko's safe (`seif2_task`) | safe use + info | low | |
| Bartender friend (`bar_kvest_friend_of_barman*`) | host within 3 m (`tasks_functor.script:1167`), PICK-UP `pda_friend_barman` (`:25`) | medium | |
| Duty's deal with the mercenaries | host distance (`tasks_functor.script:1389,1401`) | medium | |
| Find the anomalous bolts (`anom_bolts_task`) | item turn-in | low | |

### Yantar + X16 (l08_yantar, l08u_brainlab)
| Quest | How | Risk | Why |
|---|---|---|---|
| Help for the scientists / Take radiation measurements (`yan_scientist_job`, `yan_find_scientist*`) | dialog + escort Kruglov | medium | escort follows the host |
| Get inside the lab (`yan_find_vasilyev_task`) | zone/info | medium | |
| Turn off psi-emission (`yan_kill_brain_task`) | 4 switches (Use, relayed to the host) | low | psy damage per guest is covered |
| Take the documents (`yan_find_ghost_task`) | `yantar_tasks.has_labx16_documents` (`yantar_tasks.script:21-27`) gives `yan_x16_documents_gain` | **high** | main-story blocker if the guest takes the documents |
| Get out of the lab (`yan_find_ghost_task_2`) | zone | low | |
| Ghost dream (info `yan_spawn_ghost`) | `cfg\scripts\yan\yan_sleep_restrictor.ltx:11,14` -> `xr_effects.yan_actor_sleep_1/_sleep` (`xr_effects.script:2171-2180`) | **high** | two teleports + dream camera |
| Dangerous Science chain (`yan_find_scientists`, `yan_find_diplomat`, `check_yan_sign_place`, `get_afscanner`, `yan_sold_final_task`) | DROP of the generator (`jekan_work.check_generator`, `:3160-3171`) -> timer -> `yan_sold_paralyze_actor` (`jekan_work.script:3176-3190`, teleport); USE `kommander_diplomat` (`jekan_update.script:59`); zones `yan_sign_zone2.ltx:5`, `ros_soldier_restrictor.ltx:5` | **high** | drop/use hooks host only + teleport |
| Yantar's secret chain (`yan_kvest_help_to_chuk_*`) | USE flask -> `on_use_kolba_zombie` (`tasks_functor.script:2065`, teleport); host distance (`:2051,2096,2218`); use `af_serdce_yantar` (`:99`) | **high** | |
| Well-wisher chain (`yan_kvest_search_case`, `rad_kvest_dobrozhelatel_*`) | item checks, PICK-UP `zapis_3_a_case`/`pda_monolit` (`tasks_functor.script:31-37`), host distance (`:2456,2468`) | medium | |
| Bring Sakharov the "Goldfish" / anomalous household items | item turn-in; PICK-UP of household items (`quest_deadcity.script:49`) | low | |
| Find out what happened with the post in Darkscape (`yan_find_loschina_lab_task`) | `yantar_tasks.actor_in_labs_zone` (`yantar_tasks.script:9`) | medium | |

### Military (l07_military)
| Quest | How | Risk | Why |
|---|---|---|---|
| Kill the tower sniper / Kill Lukash / Destroy the Duty company | kill + dialog | low | |
| Deal with the snitch (`mil_courier_job`) | infos `mil_actor_in_khutor_zone` (zone) + kill | medium | |
| Assist at Freedom's Barrier / M202 | kill / item | low | |
| Get a flash drive from the crazy sniper (`mil_mad_job`) | PICK-UP `crazy_flash` (`tasks_functor.script:41`) | medium | |
| Help Psycho (`military_psycho_quest`) | USE `psycho_military_note` (`tasks_functor.script:93`) | medium | |
| Freedom leader bodyguards | `mil_freedom_bodyguard1..3.ltx` (on_actor_in_zone + actor_has_weapon) | low | they ignore a guest's weapon (harmless) |
| Get a BTR for the Barrier (`ds_get_btr_for_freedom_*`, 7 steps) | host must SIT in the BTR (`ogse_quests.script:132,272,313`) and drive it within 25 m of the captain (`:64-96`) | **high** (design) | only the host can do it; a guest driving the BTR counts for nothing |
| Rescue the Freedom members (`mil_kvest_spasti_freedomer_on_radar`) | host distance (`tasks_functor.script:1814-1827`) | medium | |

### Radar + X10 (l10_radar, l10u_bunker)
| Quest | How | Risk | Why |
|---|---|---|---|
| Turn off the Brain Scorcher (`bar_radar_deactivate`) | zones `rad_antennas_reached`, `rad_bun_found`, switch (Use); X10 psy timer `bun_psy_timer.ltx:5` (on_actor_inside) | medium | timer/zone on the host; psy zones hurt guests (covered) |
| Prisoners at the Radar / Protect the guides camp / waves / super-controller (`meet_mikluha_band`, `mobs_attack_1..3`, `look_on_door`, `superkontroller_kill`) | kill counts (`jekan_work.kill_radar_wave_N`) + dialog | low | kills party-aware |

### Pripyat (l11_pripyat)
| Quest | How | Risk | Why |
|---|---|---|---|
| Meet the group of stalkers (`pripyat_task_1`) | reach stadium (zone) + waves | medium | |
| Reach the power plant (`rad_get_to_aes`) | zones | low | |
| Kill Arnie / Freedom / Duty leaders (`pri_kill_*`) | kill | low | |
| Old Man's Daughter (`pri_kvest_search_doch_of_starik`) | host distance (`tasks_functor.script:1728`) | medium | |
| Total recall (`what_the_fuck_quest`) | info `pri_what_the_fuck` -> `ogse_quests.prepare_pripyat` (`info_l11pripyat.xml:150`, `ogse_quests.script:750-755` teleport); `pri_talk_about_real_ending` -> flashback/dream scene (`ogse_quests.script:778-811`) | **high** | story teleport after the Wish Granter *(trigger inferred from all.spawn)* |

### CNPP (l12_stancia) / Sarcophagus (l12u_sarcofag) / Control Monolith (l12u_control_monolith)
| Quest | How | Risk | Why |
|---|---|---|---|
| Operation Monolith (`aes_military_task`) | zone `aes_found_sarcofag`; helicopters target the host (`cfg\dsh\logic\aes_helicopter*.ltx`) | low | |
| Wish granter (`sar_monolith`) | approach (zone) -> false ending -> Total recall | **high** | ending + teleport |
| Secret lab (`sar_secret_lab`) | decoder, `sar_decoding.ltx:5` timer 30 s, `sar_teleport.ltx` Monolith spawns | medium | |
| The "Monolith"'s secret / The Zone's secret (`sar_monolith_destroy`, `sar_warlab`) | info | low | |
| C-Consciousness talk (no task id) | decline: `dialogs_aes.osoznanie_decline` (`dialogs_aes.script:2-24`) -> timer `oso` -> HOST teleported to `mon_jump_aes2` (`ogse.script:541-555`); agree: tutorial `mov_join_osoznanie` (ending) | **high** | guest-led dialog teleports the HOST (timer), guest stays; ending path |

### CNPP-2 / Generators (l12_stancia_2, l13_generators_ogse)
| Quest | How | Risk | Why |
|---|---|---|---|
| Prepare the assault on the C-Consciousness lab (`final_assemble_force`) | dialogs | low | |
| Generators ending | fire zones kill only the host: `gen\entrance_on_fire_1/2.ltx:12`, `gen\atomblow_particle.ltx:12` (`=aes_kill_actor`); `ogse_quests.this_is_the_end` -> `set_complete_tasks` (`ogse_quests.script:685-710`: teleport + removes story items from HOST bag); `xr_effects.after_credits` -> console `disconnect` (`xr_effects.script:2377-2382`) | **high** | ending teleport + host disconnect: what does the guest get? |

### Dead City (l09_deadcity_ogse)
| Quest | How | Risk | Why |
|---|---|---|---|
| Doctor/jail chain: Stash in Pripyat (`cit_doctor_task`), `cit_doctor_weapon_task`, `cit_doctor_escape_task`, `cit_documents`, `cit_killers_base` | wake in jail (`cit_jail_scene_zone.ltx:5`), Doctor dialogs, USE `cit_tow_box_keys` (`jekan_update.script:45`) | **high** | follows the knockout teleport; key use host only |
| Owner of the Dead City chain (`deadcity_master_quest`, `_penetrate_lair_`, `_scout_lair_`, `_make_bomb_`, `_kill_master_`, `_evac_colonel_`) | at night leaving `deadcity_master_territory` teleports the host randomly (`cit\master_territory_zone.ltx:10` -> `xr_effects.script:184`); bomb timer teleports (`cit\bomb_timer.ltx:16` -> `xr_effects.script:201-290`); helmet + zone (`cit\master_zone.ltx:7`); bomb plant needs HOST with `bidon_bomb` in zone (`cit\the_master.ltx:10`); psy kill zones (`cit\master_sound.ltx:7-8,15-16`); final scene teleport (`ogse_quests.script:1454-1463`); colonel follows the host (`:1414`) | **high** | most host-only zone checks of any quest + 4 teleport kinds |
| KPSS / Gorkom books | `cit\gorkom.ltx:10,14` (on_actor_outside teleports back) | high | host pulled back, guest free |
| Cheburashka (`cheb_greeting`, `cheb_alltask`) | PICK-UP `af_kolya` while carrying `cheb` (`quest_deadcity.script:29-31`) | medium | |
| Question of immortality 1/2 | PICK-UP of artefacts (`tasks_functor.script:44-62`) | medium | |
| Search Dead City (Kulgband, `kulgband_deadcity_task1/2`) | `city_kulgband_meet_zone.ltx:7,14,23,33,36` (actor_has_item klondaik_key / ds_glavar_bag, on_actor_inside); `klondike_particle_zone.ltx:5`; teleport `actor_set_klondike_direction` (`city_kulgband_glavar2.ltx:68` -> `xr_effects.script:3939-3945`) | **high** | key/bag must be in the host's bag + teleport |

### Darkscape (k01_darkscape_ogse) — OGSE content
| Quest | How | Risk | Why |
|---|---|---|---|
| Talk to Zakharych / gang leader / prof tasks / prisoner (`talk_with_hunter`, `ds_glavar_talk`, `prof_task_1/2`, `yuriy_plenniy_talk`, `plenniy_artnabor_task`, `kill_kulg_band`) | dialog / kill / item turn-in | low | |
| Read Zakharych's book (`read_book_4`) | USE `book_4` (`jekan_books.script:95`); `book_1` gives `infa_about_boltun` (`:92`) | medium | books do not even open for a guest (jekan_books is not a guest module) |
| Meet the Black Stalker / "Light" artifact (`meet_darkstalk`, `af_light_task`) | PICK-UP `af_light` (`jekan_update.script:337`); `dik_release_restrictor.ltx:5` (on_actor_outside) | medium | |
| Get out of the trap (`zapravka_port_task`, gas station) | BELT `af_mayatnik` -> teleport out (`jekan_update.script:308-313`); `xr_effects.ds_zapravka_port` (`xr_effects.script:2649`, caller in all.spawn) | **high** | only the host's belt opens the trap; a trapped guest needs coop_regroup |
| Find the secret bunker / Help the "Cleaners" (`find_bratstvo_9`, `help_ds_agent`) | dialog `vrach_tokarev_door_travel` (`dialogs_darkscape.xml:2727`) -> timer `brat_1` -> `teleport_brat` (`jekan_work.script:2233`); doctor scenes `bratstvo_vrach.ltx:119,129,139` -> `xr_effects.vrach_bunkerport_effect1/3` -> `jekan_work.actor_bunker_teleport` (`:2288`) | **high** | guest-led dialog teleports the HOST via timer |
| Capture the officer / Destroy the BTR escort (`capture_the_officer`, `kill_dar_btr`) | USE `dar_road_detonator` (`jekan_update.script:109`), kill | medium | |
| Moonshine (`hunter_samogon_quest`) | trance: `dar_samogon_trance_zone_all.ltx:5,13` teleport host to zone 1; exit on `on_actor_in_zone` (`:12`) -> `xr_effects.script:3997-4002` | **high** | trance loop + exit host only |
| Examine/Get the unknown artifact (`teleport_trap_catch_art`, `teleport_trap_research_art`) | `ogse_teleport_art_quest.script:62-71` (bring-back on leaving), `journey_step` 6+ random teleports every 5 s (`:353-368`) | **high** | |
| "Pendulum"/magnet artifact | BELT `af_magnit_part1` -> `jekan_work.teleport_to_magnit` (`jekan_update.script:150`, `jekan_work.script:3859-3872`) | medium | player-chosen teleport |
| Joke "kosar" place | `its_a_little_joke.ltx:11` -> `jekan_work.kosar_place_use` (`:4558`) | low | side gag |

### Darkscape / Dark Valley / Military / Dead City — Gunslinger "Kulgband" quests
| Quest | How | Risk | Why |
|---|---|---|---|
| Meet the Godfather (`meet_kulg_band_task`) | dialog; fails on `kulg_band_meet_speech_loose` | low | |
| Bring water / Bleed the sucker (`kulg_band_hutor_vater_task`, `freezer_bandos_kill_newbie_task`) | item / knife kill | low | |
| Kill Chuhan (`kulgband_kill_looser_task`) | ride dialog `dialogs_darkscape.xml:4430,4581` -> `jekan_work.spawn_kulgband_car1` (`:4962-4970`, teleport) | **high** | guest-led: only the guest rides |
| Would-be huckster (`kulgband_trader_task`) | ride dialog `:4816` -> `spawn_kulgband_trader_company1` (`:5038-5049`, teleport) | **high** | same |
| Dude, where's my car? (`kulgband_trader_car_task`) | car key use `dar_kulg_band_trader_car_static.ltx:15` (actor_has_item on_use) -> `xr_effects.script:3437-3442` teleport; `actor_gaz66car_evacuation_fix` (`dar_kulg_band_trader_car_snd_zone.ltx:15` -> `:3529-3533`) | **high** | key in host bag + teleport |
| Shakedown / Open the door to the cache (`kulgband_filin_task`, `dar_kulgband_assistant_task`) | `dar_filin_shron_door_zone.ltx:5,11` (actor_has_item `val_filin_diary`), `dar_farm_assistant.ltx:26` (`af_medusa_special`) | medium | item must be on the host |
| Dirty business (`kulgband_scout_task`) | ride dialog `:5458` -> `spawn_kulgband_car2` -> timer -> `actor_teleport_to_military1` (`jekan_work.script:5147-5164`, level change) | low | scripted level change is shared |
| Sniper (`kulgband_strelka_task`, `_task2`) | bridge `dar_kulgband_bridge_zone.ltx:13` (on_actor_inside), :21 timer + dialog `:6311` -> `spawn_dar_deadband_company2` (`:5358`, teleport), :41 `on_actor_dist_ge_nvis = 70` -> `kulgband_strelka_task_actor_goback` (`xr_effects.script:3634`, teleport); PDA `:45` (actor_has_item) | **high** | teleports + host-only zone/item |
| Burglar in the attic (`kulgband_hutor_house_seif_task`) | safe `kulgband_hutor_house_seif.ltx:13` (on_use + actor_has_item key), `kulgband_seif_dead_man_zone.ltx:5` | medium | key must be on the host |
| ??? / Reincarnation / Trolled (`kulgband_bridge_scout_pda_task`, `kulgband_scout_task2`, `kulgband_informer_task`) | `kulgband_informer_zone.ltx:5-14` (actor_has_item ×5); dialog `:6683` -> `spawn_dar_deadband_company3` -> `actor_teleport_to_darkval1` (`jekan_work.script:5418`, level change); `dialogs_darkscape.xml:5965` -> `spawn_dar_deadband_company1` (`:5310`, teleport) | **high** | |
| Reputation (`kulgband_trader_reputation_task`) | dialogs/info | low | |
| Klondike (`klondaik_ending_task`, Search Dead City) | see Dead City | **high** | |

### Marsh (l22_marsh), X9 (l23_x9)
No quest scripts or task xml reference these levels. Marsh level changers open when the deserter's report is
READ (host only, `tasks_functor.script:90` -> `ogse_lc_mngr.script:358-363`). The Radar->X9 changer unlock is
commented out (`ogse_lc_mngr.script`, `mikluha_final_reward` block). Risk: none found (beyond the report).

## 2. Every scripted move of the player

Handling codes: **F25** = moves host; guests within 25 m of the host come along. **DLG** = in a dialog action: if a
GUEST is talking, ONLY that guest moves, while item moves still use the host's bag. **TMR** = runs later from a timer
or callback (never in dialog context), so it moves the HOST even if a guest started it. **PAD** = each player moved
on stepping in (covered). **LVL** = shared level change (covered). **NPC** = NPC only, no player effect.

| # | file:line | Function / trigger | Quest / level | Handling |
|---|---|---|---|---|
| 1 | `bind_mteleport.script:23` | `teleportate`, pads `cfg\zones\zone_teleport.ltx` (`m_teleport_*`, `garb_fake_port_1`, `smert_zone_port_*`) | anomaly teleports, many levels | PAD (solo flag `:22`) |
| 2 | `sr_teleport.script:52` | sr_teleport zones (configs in all.spawn) | various | PAD (`coop_zones.teleport_zone`, `:24`) |
| 3 | `sr_cutscene.script:101` -> `xr_effects.script:117-123` | camera flights `jek@n\restrictions\cam_flight_atp/deadzone/to_dark_mercs/to_iskatel.ltx`, arena `bar_arena_combat_triger.ltx:31-79`, `bar_territory_zone.ltx:16` | Darkscape/Cordon flights, Bar arena | F25; entry is host only |
| 4 | `xr_effects.script:117` `teleport_actor` | `agr\agr_knockdown.ltx:20` | Doctor knockout, Agroprom -> Dead City jail *(inferred)* | F25 |
| 5 | `xr_effects.script:117` | `cit\gorkom.ltx:14` (on_actor_outside) | Dead City, Gorkom | F25; only the host is caught |
| 6 | `xr_effects.script:184-190` | `cit\master_territory_zone.ltx:10` (on_actor_outside) | Owner of the Dead City | F25; random camp |
| 7 | `xr_effects.script:232-290` | `cit\bomb_timer.ltx:16` (`check_actor_need_teleport`, `teleport_actor_final_point_lair`) | Kill the Master | F25 |
| 8 | `xr_effects.script:1229-1237` + sr_cutscene | `bar_arena_teleport` | Bar arena | F25; HOST gear boxed only |
| 9 | `xr_effects.script:1315-1319` | `bar_arena_teleport_2` | Bar arena | no caller found |
| 10 | `xr_effects.script:2171-2180` | `yan_actor_sleep`, `_1` (`yan\yan_sleep_restrictor.ltx:11,14`) | Yantar Ghost dream | F25 |
| 11 | `xr_effects.script:2504-2566` | `garb_teleport_base`, `puzir_secret_portal_1..4`, `puzir_obman_portal_1` | Garbage "Bubble" portals | callers not in unpacked config (all.spawn?) — F25 |
| 12 | `xr_effects.script:2649-2650` | `ds_zapravka_port` | Darkscape gas-station trap | F25 (caller in all.spawn) |
| 13 | `xr_effects.script:2666-2705` -> `jekan_work.script:2288-2289` | `vrach_bunkerport_effect1/3` from `bratstvo\bratstvo_vrach.ltx:119,139` | Help the Cleaners | F25 |
| 14 | `xr_effects.script:3437-3442` | `dar_kulg_band_trader_car_respawn` (`dar_kulg_band_trader_car_static.ltx:18`) | Dude, where's my car? | F25 |
| 15 | `xr_effects.script:3529-3533` | `actor_gaz66car_evacuation_fix` (`dar_kulg_band_trader_car_snd_zone.ltx:15`) | same | F25 |
| 16 | `xr_effects.script:3634-3635` | `kulgband_strelka_task_actor_goback` (`dar_kulgband_bridge_zone.ltx:41`, nearest player > 70 m) | Sniper | F25 (fires only when BOTH players are away, which is fine) |
| 17 | `xr_effects.script:3939-3945` | `actor_set_klondike_direction` (`city_kulgband_glavar2.ltx:68`) | Klondike, Dead City | F25 |
| 18 | `xr_effects.script:3997-4002` | samogon trance (`dar_samogon_trance_zone_all.ltx:5,12,13`) | Moonshine | F25; exit zone host only |
| 19 | `jekan_update.script:296-298` | PICK-UP `af_ray` | Kaligula arena exit | host-only trigger, F25 |
| 20 | `jekan_update.script:308-312` | BELT `af_mayatnik` | Get out of the trap | host-only trigger, F25 |
| 21 | `jekan_work.script:1255-1256` | `actor_reshetka_perenos` via PICK-UP `klondaik_flash_2_fake` (`jekan_update.script:282`) | Duty capture | host-only trigger, F25; host gear to `barman_seif` |
| 22 | `jekan_work.script:1281-1288` | `actor_rasstrel_travel` (info action `info_l07rostok.xml:504`) | execution scene | F25 |
| 23 | `jekan_work.script:1361-1362` | `actor_afterstraf_travel` (`dialogs_bar.xml:5695`) | Retrieve your stuff | **DLG** |
| 24 | `jekan_work.script:1699-1700` | `goto_camp` (timer `goto_izgoy_camp`, start commented out `:1708`) | Gorbovsky | inactive |
| 25 | `jekan_work.script:2233-2237` | `teleport_brat` (dialog `dialogs_darkscape.xml:2727` -> timer `brat_1`, `ogse.script:680`) | Find the secret bunker | **TMR** (dialog starts it, host moves) |
| 26 | `jekan_work.script:2270-2289` | `vrach_orujeinik_away`, `vrach_jeka_away` | Cleaners | no caller found |
| 27 | `jekan_work.script:2478/2521/2531` | `kaligula_fight_pistol/knife/obrez` (`dialogs_bar.xml:6516-6528`) | Kill Kaligula | **DLG**; host gear boxed regardless |
| 28 | `jekan_work.script:3176-3190` | `yan_sold_paralyze_actor` (DROP generator -> timer `yan_sold_move_actor`, `ogse.script:655`) | Dangerous Science | host-only trigger, TMR |
| 29 | `jekan_work.script:3591-3596` | `sold_beforetravel_port1` | Dangerous Science | no caller found |
| 30 | `jekan_work.script:3809-3810` | `vikin_vasyu_na_moroz` (`atp_lider.ltx:71` -> `atp_proval` -> timer `atpbox2`, `ogse.script:848`) | ATP infiltration failure | TMR, F25 |
| 31 | `jekan_work.script:3859-3872` | `teleport_to_magnit` (BELT `af_magnit_part1`) | magnet artefact | host-only trigger, F25 |
| 32 | `jekan_work.script:4558-4560` | `kosar_place_use` (`its_a_little_joke.ltx:11`) | joke | F25 |
| 33 | `jekan_work.script:4962-4970` | `spawn_kulgband_car1` (`dialogs_darkscape.xml:4430,4581`) | Kill Chuhan | **DLG** |
| 34 | `jekan_work.script:5038-5049` | `spawn_kulgband_trader_company1` (`:4816`) | Would-be huckster | **DLG** |
| 35 | `jekan_work.script:5147-5148` | `actor_teleport_to_military1` (timer from `spawn_kulgband_car2`, dialog `:5458`) | Dirty business | LVL |
| 36 | `jekan_work.script:5310-5311` | `spawn_dar_deadband_company1` (`:5965`) | Kulgband | **DLG** |
| 37 | `jekan_work.script:5358-5359` | `spawn_dar_deadband_company2` (`:6311` DLG; `dar_kulgband_bridge_zone.ltx:21` F25) | Sniper | DLG / F25 |
| 38 | `jekan_work.script:5417-5418` | `actor_teleport_to_darkval1` (timer from `spawn_dar_deadband_company3`, `:6683`) | Trolled | LVL |
| 39 | `tasks_functor.script:2065-2067` | `on_use_kolba_zombie` (cam-effector callback after USE flask) | Yantar's secret | host-only trigger, F25 |
| 40 | `tasks_functor.script:2735-2738` | `actor_look_at_sitnik_hit_to_actor_2` (cam callback `:2690`) | Last request (Sitnik) | F25 |
| 41 | `tasks_functor.script:2803-2808` | `orlov_and_actor_teleport_to_fab_2` (cam callback `:2783`) | Last request (Orlov) | F25 |
| 42 | `ogse_quests.script:693-701` | `set_complete_tasks` (`this_is_the_end`) | Generators ending | F25; host bag purge |
| 43 | `ogse_quests.script:750-755` | `prepare_pripyat` (info `pri_what_the_fuck`) | Total recall | F25 (probably right after a level change, so guests land at the changer spot, not near the host) |
| 44 | `ogse_quests.script:1454-1463` | `final_scene_master_end` (timer) | Owner of the Dead City finale | TMR, F25 |
| 45 | `ogse.script:541-549` | timer `oso` from `dialogs_aes.osoznanie_decline` | C-Consciousness decline | **TMR** (guest-led dialog moves the host) |
| 46 | `ogse_teleport_art_quest.script:62-71, 353-368` | bring-back + journey teleports | unknown artifact, Darkscape | F25 (a guest that stays within 1.5 m keeps following) |
| 47 | `guiders.script:51-57` | `start_teleport` (guide dialog) | guides, all levels | same level: **DLG**; other level: LVL |
| 48 | `aem_manager.script:1190, 1219` | arena stake start/finish | Bar arena extension | F25 |
| 49 | `ogse_lc_mngr.script:77-90` | `create_actor_teleporter` / `teleport_actor_to_level` | used by #35, #38, #47 | LVL |
| 50 | `jekan_work.script:3183, 3595`; `tasks_functor.script:3385`; `xr_companion.script:529`; `dsh_walking_stalkers.script:37,204`; `ogse_fixes.script:83,100`; `ogse_sleep_mgr.script:437` | `alife():teleport_object` | NPCs/items | NPC |

## 3. Host-only triggers on the critical path

If the guest does any of these alone, the step does **not** advance until the host does it (or the item moves into
the host's bag). Party-aware checks (`on_actor_dist_*`, `see_actor`, kills, hits, dialog turn-ins) are left out.

**A. Quest item must be in the HOST's bag (task `function_complete`, runs outside dialogs)**
| file:line | Check | Effect if the guest holds the item |
|---|---|---|
| `agroprom_tasks.script:80` | `quest_case_02` | no `agroprom_military_case_have`; Barkeep/Garbage dialogs gated on it stay hidden |
| `agroprom_tasks.script:99-102` | `gunslinger_flash` | Strelok's stash never completes; Ghost thread does not start |
| `darkvalley_tasks.script:104-107` | X18 documents (all) | no `bar_darklab_document_gain`; Barkeep turn-in hidden (`dialogs_bar.xml:4214`) |
| `yantar_tasks.script:21-27` | `lab_x16_documents` | no `yan_x16_documents_gain` |
| `jekan_work.script:567-579, 4813` | `klondaik_flash_1/2`, `klondaik_key` | Gunslinger map thread stalls |
| `escape_tasks.script:40-43`; `pma_escape.script:54,438` | blockpost case, Blood Stone, dynamite | middle objectives do not tick (turn-in still works) |
| `tasks_functor.script:3140` | `pda_gribnik` + `pda_leshyi` | Healing chain stalls |

**B. Pick-up / use / belt / drop hooks (host's player binder only)**
| file:line | Item -> effect |
|---|---|
| `jekan_update.script:282` | `klondaik_flash_2_fake` -> Duty capture scene |
| `jekan_update.script:296` | `af_ray` -> leave the Kaligula arena + get gear back |
| `jekan_update.script:308` | `af_mayatnik` on belt -> leave the gas-station trap |
| `jekan_update.script:274, 68` | `cheb` pick-up/use -> Cheburashka quest |
| `jekan_update.script:59, 109, 86-118` | `kommander_diplomat`, `dar_road_detonator`, PDAs (`diggers_pda`, `knyaz_pda`, `robber_pda`, `bratstvo_agent_pda`, `dar_merc_planshet`, `zona_bro2_pda`) -> infos |
| `jekan_update.script:325, 337, 376, 403` | `af_puzir`, `af_light`, `af_container_full`, `af_uley` |
| `jekan_work.script:3160-3171` | DROP `yan_sold_generator` -> Dangerous Science paralyze scene |
| `jekan_books.script:92, 95` | `book_1` -> `infa_about_boltun` (find_flash_4); `book_4` -> `book_4_info` |
| `tasks_functor.script:25-62` | `pda_friend_barman`, `zapis_3_a_case`, `pda_monolit`, `crazy_flash`, `af_muten/firefly/chameleon` |
| `tasks_functor.script:90-105` | USE `bp_mily_otschet` (opens Marsh), `psycho_military_note`, `kolba_dummy`, `af_serdce_yantar`, `case_use_rub`, `antena` |
| `quest_deadcity.script:29, 49` | `af_kolya` (+`cheb`), household items |
| `ogse.script:1163-1170` | `wpn_montirovka` (Rostok), `book_1` |

**C. Zone / position checks (host only)**
| file:line | Check | Quest |
|---|---|---|
| `cfg\scripts\agr\agr_krot_combat_trigger.ltx:8`, `agr_factory_assault_trigger.ltx:7` | on_actor_inside | Save Mole / factory assault |
| `cfg\scripts\val_opendoor_start_zone.ltx:5`; `val_prisoner_captive.ltx:66-147`; `val_ambush_t1/t2/t3*.ltx` | zone | X18 entry, Dutyer prisoner, escort ambush |
| `cfg\scripts\bar_crush_spam.ltx:5,38`; `bar_crush_danger_zone.ltx:5` | zone | Rostok heli / Kruglov scene |
| `cfg\scripts\jek@n\restrictions\yan_sign_zone2.ltx:5`; `ros_soldier_restrictor.ltx:5` | on_actor_inside | Dangerous Science |
| `yantar_tasks.script:9` | `actor_in_zone(darkscape_lab_space_restrictor)` | Darkscape post |
| `cfg\scripts\bun_psy_timer.ltx:5` | on_actor_inside | X10 |
| `cfg\scripts\cit\master_zone.ltx:7,9`; `the_master.ltx:5,10`; `bomb_timer.ltx:17-18`; `master_sound.ltx:7-8` | zone + helmet / bomb on the host | Owner of the Dead City |
| `cfg\scripts\jek@n\restrictions\city_kulgband_meet_zone.ltx:7,14,23,33,36`; `klondike_particle_zone.ltx:5` | zone + item | Klondike |
| `cfg\scripts\jek@n\restrictions\dar_kulgband_bridge_zone.ltx:13,45`; `kulgband_informer_zone.ltx:5-14`; `dar_filin_shron_door_zone.ltx:5,11`; `kulgband_seif_dead_man_zone.ltx:5` | zone + item | Kulgband |
| `cfg\scripts\jek@n\restrictions\dar_samogon_trance_zone_all.ltx:12` | on_actor_in_zone (trance exit) | Moonshine |
| `cfg\scripts\kvests\val_orlov_space_restrictor.ltx:5`; `gost_na_elevatore.ltx:5`; `captive_on_agr_mill_base_guard_zone.ltx:5` | on_actor_inside | OGSE side quests |
| `tasks_functor.script:729,770,787,878,893,992,1167,1210,1389,1401,1510,1556,1728,1814-1827,1979,2051,2096,2177,2218,2456,2468,2862,3071,3700` | `db.actor:position()` distance | OGSE side quests (Last request, Healing, Yantar's secret, Well-wisher, Bartender friend, ...) |
| `ogse_quests.script:64-96, 132-145, 272-285, 313-320` | host in the BTR | BTR for Freedom |
| `ogse_quests.script:1001, 1414-1425` | gorkom safe distance; colonel follows host | Dead City |
| `xr_conditions.script:1138-1159` | `bar_arena_actor_inside/fight/outside` | Bar arena |
| `xr_conditions.script:1615, 1690, 1795, 1807, 1830` | klondike / car / filin door distance | Kulgband |
| `jekan_work.script:2929` | `is_near_freezer` | Help your fellow rookies |

**D. Item checks on Use of a physics object (ph_idle/ph_door `on_use`; runs outside dialogs, so host bag only)**
`dar_kulg_band_trader_car_static.ltx:15` (car key), `kulgband_hutor_house_seif.ltx:13` (safe key),
`door_metal_small_locked_key.ltx:12,22` (`arsenal_key`). A guest who holds the key cannot open these.

**E. Host-only damage/kill effects**
`=aes_kill_actor` in `gen\entrance_on_fire_1/2.ltx:12`, `gen\atomblow_particle.ltx:12`, `cit\master_sound.ltx:7-8`
kills only the host (the guest standing in the same fire/psy zone survives, except where `sr_aes_deadzone` /
`sr_psy_antenna` already hurt guests).

## 3b. Fixed (co-op 1.7)
- **Story items go to the host** (any guest pick-up of a `devices\quest_items\` item, except the repair kit and the
  psy helmets, plus the items with pick-up hooks in 3B such as `af_ray`): the server makes the host's player take it
  (`coop_story_item`, xrServer_process_event_ownership.cpp), so every 3A check and 3B pick-up hook runs as in
  single-player; both players get a notice. The guest can't give story items away either (give/trade skip them).
- **Duty capture (Rostok):** every guest is taken along to the cell, the execution spot and the release, wherever it
  is (`coop_quests.script` wraps `jekan_work.actor_reshetka_perenos / actor_rasstrel_travel / actor_afterstraf_travel`).
  Only the host's gear goes to the Barkeep's safe and comes back; the guest keeps its own. Test part `dutycapture`
  (run with `-JumpTo l05_bar`): PASS 2026-12-05 (guest 31 m away picks up the fake drive -> host captured; guest
  0.8 / 1.6 / 0.8 m from the host at cell / execution / release; host items 25 -> 3 (safe 22) -> 25; guest 11 -> 11).

- **Story teleports take every guest along** (not only guests within 25 m): `xr_effects.teleport_actor` (Doctor
  knockout -> jail and every other logic-script teleport; the Bar arena pit keeps guests out), Yantar dream
  (`yan_actor_sleep*`), Moonshine trance, Dead City lair teleports, `ogse_quests.prepare_pripyat` (Total recall),
  `set_complete_tasks` (Generators wake-up), the gas-station trap exit (`af_mayatnik` on the belt) and the
  C-Consciousness decline timer (`oso`). Not inside a guest's own dialog (that moves only the guest).
  `af_mayatnik`, `af_light`, `af_uley` are story items now (a guest pick-up goes to the host's bag). Test part
  `scenetp` (`-JumpTo l03_agroprom`): PASS 2026-12-06 (guest 61 m away picks up `af_mayatnik` -> host's bag; real
  knockout teleport with the guest 70 m away -> 0.9 m from the host; wrapped belt hook in the signal list once).
  Left out on purpose: `af_firefly/muten/chameleon` (ordinary artefacts; Question of immortality stays host-only).

- **Bar arena (Arnie's fights, the arena extension `aem_manager`):** the whole party fights. Guests go into the pit
  with the host, their banned items (`aem_manager.ltx [remove_items]`) are held and given back at the exit, arena
  pick-ups removed. Each fight is scaled: per guest, half the fight's opponents again (rounded up; at most the
  original count and 6 extra), same spawns at the same places, and the kill counter includes them. Bets and
  tournaments (the host watches from the stands) unchanged. The classic 8-fight opponents do not exist in this game
  (the extension replaced Arnie). Test part `bararena` (`-JumpTo l05_bar`): PASS 2026-12-06 (guest 40 m -> 0.8 m in
  the pit, banned grenade held and back; 4 boars + 2 extra, fight done only after all 6; each player's gear the same
  at the exit, guest 0.9 m from the host).

## 4. Top 10 to test first

1. **Duty capture -> execution -> "Retrieve your stuff" (Rostok, Gunslinger).** Host picks up `klondaik_flash_2_fake`
   with the guest 10 m and 40 m away. Check: who lands in the cell, whose gear goes to `barman_seif`, whether the
   execution scene and release work. Then repeat with the GUEST talking in the release dialog: only the guest
   leaves the cell (DLG), so the host should be stuck.
2. **Kaligula arena + Bar arena fights.** Host-led and guest-led `kaligula_fight_*`. Check: whose gear is boxed,
   who is in the arena, that Kaligula is hostile to the fighter, that the `af_ray` exit works (host only), and that a
   guest within 25 m of the arena manager is NOT pulled in armed.
3. **Main-story quest items held by the guest:** military case (Agroprom), Strelok's flash drive, X18 documents, X16
   documents. Have the GUEST pick each up. Expected: the task stalls and the turn-in dialog stays hidden until the
   item is dropped and the host picks it up. Decide whether to make task checks party-aware.
4. **Doctor knockout -> Dead City jail.** Guest near and far. Check where the guest ends up, whether the jail scene
   locks both, and that the escape chain works for both.
5. **Darkscape gas-station trap (`zapravka_port_task`).** Both in the trap; only the host's belted `af_mayatnik`
   frees anyone. Check that a nearby guest is taken out, and that `coop_regroup` rescues a far one.
6. **Owner of the Dead City.** At night, the host leaves the territory (random teleports), bomb timer teleports,
   helmet/zone checks, bomb planting with the bomb in the GUEST's bag (expected stall), colonel escort to the
   Cordon, finale teleport.
7. **Guest-led dialogs with timer teleports:** Cleaners doctor (`vrach_tokarev_door_travel`), C-Consciousness
   "decline" (`oso`), Kulgband rides (`spawn_kulgband_car1`, `trader_company1`, `deadband_company1/2`). Check
   that the party is not split and that the level-change rides (Military, Dark Valley) take both players.
8. **Endings.** Wish Granter -> Total recall (`prepare_pripyat`), C-Consciousness agree (tutorial ending),
   Generators (`set_complete_tasks` + `after_credits` `disconnect`). Check: the guest's screen, whether the guest is
   dropped cleanly, and items purged only from the host.
9. **Dangerous Science (Yantar) + Yantar's secret.** Generator drop paralyze/teleport (host only), diplomat use,
   flask use -> zombie teleport (`on_use_kolba_zombie`). Repeat with the guest doing the drop/use: expected nothing.
10. **Yantar Ghost dream + Moonshine trance + teleport-trap artifact.** Three repeated-teleport scenes. Check that
    the guest follows each hop, and that a trance or journey ends for both (the exit zone checks only the host).

Also worth one pass: BTR for Freedom (only the host can drive it), Marsh unlock (the host must read the
deserter report), and Kulgband key-gated car/safe (the key must be in the host's bag).
