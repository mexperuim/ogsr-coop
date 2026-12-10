# >>> 2026-12-09 - THE HOST DRIVES THE QUESTS (user rule) <<<

A quest item a guest picks up (ground, stash or body) goes into the HOST's bag (`coop_story_item`,
xrServer_process_event_ownership.cpp): devices\quest_items\ spawns, anything with quest_item = true, the scripts'
pick-up-hooked items, and unique unmarked ones (cherep_svd, hunters_toz, box_amm_1-4, first_neutral_planshet, book_2).
Not moved: the tools each player uses (repair kit, psy helmets, afscanner, art_analyzer, accum_*), and generic items a
quest also wants (artefacts, vodka, medkits) - those count from the guest's bag (PR #7). The host can't give quest items
to a guest (coop_item_shareable). Test part `questpickup`. Add a new unique quest item to `hooked` when a test finds one.

# >>> 2026-12-09 - DEBUG MENU (F8) / coop_debug - use it in tests <<<

One set of debug actions (`gamedata/scripts/coop_debug.script`), three ways in - all run ON THE HOST for whoever asked:
- F8 in game (host or guest): `ui_coop_debug.script` + `config/ui/ui_coop_debug.xml` - item search + Give, Heal, Rest,
  +10000 RU, Psi storm, Where am I, Guest cheats, and a command line. (F7 is the game's quickload.)
- console: `coop_debug <action> <args>`, `;` between commands; `coop_debug help` lists them.
- tests/tools: `-coop_debug_run spawn+wpn_ak74+2;money+5000` (`+` = space) runs once in game (host 3 s, guest 10 s
  after the first update); `menu+ak` opens the window, searches and screenshots it.
Actions: spawn, money, heal, sleep, tp (player or x y z), pos, npc, time, weather, storm, info, noinfo, hasinfo,
guests on|off, help. A guest's request goes through `coop.guest_ask("debug")` and is refused unless the host ran
`coop_debug guests on` (kept in the host's save, off by default - the security gate stays closed for guests).
Each action logs `* COOP debug: [who] <command> -> <result>`. Engine: `coop.add_money`, `coop.item_sections`,
console command `coop_debug`. Test parts: debug (host runs, guest refused), debugguest (allowed), debugmenu.
Add new actions with `action(name, usage, world, fn)`; tests should trigger events this way, never wait on time.
# >>> 2026-12-09 - NETWORK SECURITY HARDENING (branch fix/net-hardening) <<<

User priority: exploits over the network that could lead to code execution (RCE) on a host or guest. DD Co-op did
the first review (guest message whitelist, guest event gate, bounded r_stringZ, visual/launcher/spawn checks, ENet
limits); this session finished its open items and ran two memory-safety audits of every network reader.
Fixed (all on the branch):
- heap overflow: actor UPDATE dead-body block sized from the network into a 1 KB buffer (guest->host and
  host->guest) - the one realistic RCE; use-after-free when the host destroys an object a guest still holds
  (GE_DESTROY now detaches children/holder first)
- out-of-range indexes: weapon next-ammo type (state events, net_Spawn), hit type, community team/relation tables
- NET_Packet: r_seek clamps + flags overflow, r_elapsed never wraps, 16 pad bytes after the buffer; no
  M_EVENT_PACK inside a pack; guest side checks empty/overrun pack entries
- guest event gate (xrServer_process_event.cpp coop_guest_event_ok): item moves only for items (never NPCs,
  players, cars) into/out of the guest, what it carries, a stash or dead body; hits must name the guest/its
  weapon/a grenade it threw or land on the guest; kill credit must name the guest; destroy / weapon state on what it
  carries or last carried (coop_guest_may_destroy); GE_TRANSFER_AMMO no longer taken from guests
- flood limits: per-peer queue cap 2048 (kick), half-open ENet peer evicted when slots run out, Steam peer LRU,
  connection-data request deduped; gear/kit/reward/task-need/ride/talk/stash-put bounds (coop_trade, coop_kit,
  coop_tasks, coop_party, coop_talk, coop_zones)
Verified on the rig: `-coop_net_survey` pass (logs "would be DROPPED" without dropping) over fire, phys, rules,
pickup, trade, ammo, grenade, ride, stash, outfit, exofit, car, drive, relations, names, guestplayer, guest level
jump, rejoin -> every legit gap widened; then the same parts with blocking ON: all PASS, no malformed/kick lines.
Still dropped on purpose (seen in play, correct): events a guest's COPY of another player/NPC sends (DIE/REJECT/HIT
on the host's actor [0], kill credit for an NPC another NPC killed), and guest M_SPAWN (guests get items via
ctSpawnItem). Network version unchanged (host-side checks); hosts are protected once they run the fixed build.
Accepted by the user, not fixed: exoskeleton counts as "eatable" for ctSpawnItem respawn ("more like cheating").
Left (crash/DoS or cheating only, no memory corruption): free stash_place backpack; offline password guessing from a
captured hello2 (needs PAKE or long passwords); host-forced client_data load on guests, unbounded counts, strcat
aborts, unknown info ids, the F_entity_Create assert; npctrade duplicate ids / price wrap; guests editing the host's
map marks. Lua: no network string reaches loadstring/console/dynamic function names (checked).

Quests (2026-12-09, PR #7 merged): items a GUEST carries now count for the story's item checks (task objectives,
dialogs, on_take callbacks via coop_quests.guest_took) - all 85 quest tests PASS (the 29 KNOWN are gone).

# >>> 2026-12-08 - QUEST TESTS (regression suite, one test per quest) <<<

`Coop-QuestTests.ps1` (rig) runs every test in `gamedata/scripts/coop_qtest.script`, each as its own host+guest
session on the test's save (`Coop-AutoTest.ps1 -Quest <id>`, part `qt`). A test is data: save, task, steps (give an
info to start the quest, put the quest item in the GUEST's bag, the guest talks / kills, wait for the info, expect
task states). The guest's dialog runs through the real host talk path (`coop.test_talk_start/choices/pick/end`,
coop_talk.cpp). After the verdict the harness checks the guest's PDA shows the host's last states of the task.
Results: PASS / KNOWN (fails on a gap the test names in `known = "..."`) / FAIL (a regression). Summary in
`_appdata_\coop_questtest_last.txt`. `-Only a,b` runs some; `-List` lists them. Add quests in play order.
A test that fails on an NPC it can't find logs the stalkers near the guest - pick the name from that list.

2026-12-09 first full run (85 tests): 0 FAIL, 56 PASS, 29 KNOWN. Every KNOWN is one gap class: the quest's check looks in
the host's bag only (`db.actor:object(...)` / host-only callbacks), so an item the GUEST carries never ticks the step.
Fixed the same day (PR #7): those 29 now PASS.
Real bugs the suite found and fixed: host's drawn weapon made NPCs refuse talk to everyone (xr_meet use_wpn ->
use in host mode + RunTalkDialog check); the guest's talk was cut when the HOST stood >3 m from the NPC (xr_meet);
guest talk window toggled itself shut after a long frame and ended the talk (coop_talk.cpp g_opening).
Test-only: `-coop_test_god` (no player dies, guests too on the host); `goodwill` step; NPC match by profile name.

# >>> 2026-12-06 - CO-OP 1.9.1 RELEASED <<<

v1.9.1 tagged and on GitHub (network version 10, joins 1.9). New since 1.9: first-person smoking (coop_items.ltx
merged into the game's settings at start), antirad animation into the left forearm (injector held like a pistol),
drink/pills/canned/PDA fixes, xrCore Params buffer 512 -> 4096 (long command lines aborted the game).
Discord showcase: release/ogsr_coop_1.9.1_showcase.mp4 + release/discord_post_1.9.1.md (git-ignored).
Animation / prop / sound / video know-how: tools/anim/README.md "Know-how" - read it before touching animations.
Weapons add-on work runs in its own session (stock engine bin_x64; keep launch command lines short anyway).

# >>> 2026-12-05 - RESTORED AFTER THE WIPE - READ THIS FIRST <<<

The game folder (and the repo inside it) was wiped 2026-12-04 by an installer. Source now lives in C:\Dev\ogsr-coop
(private GitHub repo), rebuilt from the session logs; `tools/deploy.sh` installs only built files into the game.

## Installs (2026-12-08) - three OGSR installs, each with one job
- `C:\Games\OGSR Gunslinger Addon` = the USER'S OWN GAME (stock GA + co-op 1.9.1 release). Never deploy, test or capture there.
- `C:\Games\OGSR_DevRig` = the test rig: `sh tools/deploy.sh` (default target), Coop-AutoTest.ps1, clip capture, weapon/SEVA tests
  (`Run-WpnAnimTest.ps1 -GameDir "C:\Games\OGSR_DevRig"`). Unpacked GA files for reference are in its `_appdata_`.
- `C:\Games\OGSR_Fresh` = clean stock GA 07.04.2026, no mods. Copy it to make a new rig; never mod it.
- The three share the gamedata.db_* files by hardlink (no extra disk).
- Removed: `C:\Games\_FreshOGSR`, `C:\Games\OGSR`; the user's campaign mods (S.G.C., OptiScaler) and saves are in
  `C:\Games\_OGSR_saved_for_new_game`.

## Verified on the rebuilt engine (2026-12-05, user's saves "day 1. 06-05. cordon" / "...blood stone artifact")
PASS one by one: fire, fireaimed, phys, rules, pickup, trade, quest, ammo, hostammo, gear, outfit, marks, names,
integrity, artbelt, teleport, hud, scene, monsterfx, autodoc, devices, zonehit, suicide, relations, lamps, story,
loopfx, ambient, guestplayer, stash, car, ride, drive, hostride, hostfirst, hostdrive, aimreact, grenade, hostjump,
hostaway, heli, helirockets, npcview, talk, talkstalker, talkvillage, talkfx, talkarmed, npctrade, reward, lang
(rus + ukr), cond + rejoin, save-load, level jump by host and by guest, Co-op panel host + join on a fresh profile.

## Lost in the replay, restored by hand
- Story-scene call sites (input lock / HUD hide / tutorials / weapon hide never reached guests): recovery/hand/03_scene.py.
- Post-1.2 coop_zones.script aim-test edits, newest HANDOFF/TODO/audit, make_strings.py, dev start scripts.

## Fixed while verifying (all committed)
- A guest's launcher grenade could vanish on reload: another player's weapon copy now replays a reload for show
  without spending ammo (WeaponMagazined.cpp `coop_replay`). The host's copy used to win the race for the VOG.
- Truncated guest messages handled on the main thread (trade etc.) are now caught as malformed too.
- Harness: autodoc regex hang; guest profile created on a fresh install; tests that need a gun get one
  (`-coop_test_kit`, ammo/aim/gear) - the user's day-1 save has only a knife.

## Fixed after the restore (2026-12-05)
- NPCs could not see a guest in the dark: the renderer samples light only for the view entity and on-screen objects,
  so an off-screen guest kept 0 light (daylight sun-shadow passes happened to refresh it). Actor.cpp now refreshes
  another player's light sample every frame (IRender_ObjectSpecific::force_update). aimguest PASS twice at 06:05.
  Debug: host `-coop_trace_lum` logs each player's light and each NPC's sight value per second.
- Regular build menu: the Co-op button caption is its own English text ("Co-op", a string id only the co-op build
  translates), so the regular game shows "Co-op", not an id. Checked on screen: regular "Co-op", co-op rus "Кооператив".

- The "test on an unmodded GA install" item is done: the game was reinstalled fresh after the wipe and all of the
  above ran on it.

- Blowout test part `blowout` (host `-coop_test_lua blowout`): sets the weather manager's next surge to now; the
  surge starts ~2 min later, deadly stage ~4 min; both players kept outside; PASS when the guest is hurt. Run with
  `-SoakSec 300`. PASS 2026-12-05 (77 hits on the guest, fx 28/28). It found a host CRASH: coop_send_env wrote a null
  string while the blowout's weather effect played (empty shared_str c_str) - fixed there and in NET_Packet::w_stringZ.
- Join checks re-run 2026-12-05: right password joins; wrong password and `-coop_test_files_differ` are refused with
  the right message.

## Added later 2026-12-05 (all committed + pushed)
- Level sweep: all 23 campaign levels join, jump and soak clean (one level per run, never repeated).
- `coop_regroup` console command: the guest is moved 2 m from the host (the guest asks the host via ctLuaAsk).
- Weather: per-frame wind/sun rays and the sky frames go in M_COOP_ENV (no reset glitch); wind gusts are host-rolled
  and relayed (eCoopFxAmbient); the guest's loading screen waits for the host's weather (10 s watchdog).
- Guest gets a detector on join (no detector = no radiation HUD; radiation itself always worked).
- Pistols fit the knife slot (engine rule in inventory_item.cpp Load; weapon mods can't undo it). Test `knifeslot`.
- Monolith martyrdom (coop_zones.script, from dsh_monster_attack.attach): 33% of wounded Monolith soldiers play dead;
  a player within 2.2 m -> sounds\coop\monolith_cry.ogg (the user's original cry, pin included), F-1 blows 3 s after
  the cry starts. Tests `martyr` (stay: hurt) and `martyrrun` (run 15 m at the pin: unhurt). User tests in game.
- Guest-led dialogs: `actor:object(section)` looks in the talking guest's bag first (medkit for a wounded stalker,
  turn-ins), then the host's, then any player's. Test `medkit` PASS (guest 1 -> 0, host unchanged); user also gave a
  medkit by hand. Dialog item rewards ("in") are copied to every player (not quest items), e.g. Petruha's bandit
  jacket (Wolf's rescue quest, negotiation) -> both get one.
- Exoskeleton onto armor on the guest: test `exofit` PASS (rookie outfit + exo1 -> novice_outfit_exo1, worn, host
  shows the exo model). Taking the exo off (inventory button) not tested.
- QUEST_AUDIT.md (static read): high-risk quests are deferred by the user - they need custom patches. Note: the
  "wear the bandit jacket" step (xr_conditions.actor_wears_bandit_outfit) checks the host's outfit only.
- README.md for GitHub; showcase/ (weapons sheet + one picture per weapon via tools/make_weapon_showcase.py; weapons
  use icon_group 2 = textures\ui\ui_icon_equipment_2.dds; screenshots picked from earlier sessions).

## Known, not fixed
- The fire bot shoots the nearest NPC: on the Cordon save Sidorovich's guards fight back and can kill both players
  (then a combined run's kit check sees the dropped gun). Run `fire` alone there.

# 2026-12-04 - (before the wipe)

## Where it stands
- All committed. Release zip `release\OGSR-GA-Coop-1.2.zip` rebuilt 2026-12-04 from 3ca1cc0's engine + current
  gamedata (README lists xr_meet.script for uninstall; username check passed), extracted into C:\Games\_FreshOGSR.
- User 2026-12-04: grenades visually sync in play.
- Full regression 2026-12-04 PASS: fire,phys,rules,pickup,trade,quest,suicide,relations,lamps,npcview (save-load +
  rejoin), aimreact+aimguest, grenade, drive, ride. Run drive and ride SEPARATELY (together both report NOT RUN).

## Test fixes 2026-12-04 (committed)
- aimreact/aimguest PASS again: the test moved the player in front of the stalker every second while unseen (sight
  needs a moment - it never built up); and in aimguest it moved the guest before the host, and moving the host drags
  a nearby guest along (story teleports) - host first now.
- npc-sync compares only NPCs both sides logged twice+ (each side logs NPCs within 60 m of its own player; parts that
  move a player away read as FROZEN).
- env check: a host line within 6 s with the same weather counts (the host's weather can change between the lines).
- rules test: passes alone; its blank in a combined run came from the level jump in that run.

## Done 2026-12-03/04 (committed)
1. **PDA messages go to the guest again**: `coop_relay_news` / `CLevel::coop_apply_news` (M_COOP_NEWS), call in
   `CActor::AddGameNews`, `g_coop_news_local_only` around `coop_notice`, PDA beep (`pda_sound` in `coop_relay_fx`).
   Text sent as it is (the old "garbled" note was false - user). TESTED: test message + a real Duty message arrived.
2. **Grenades** - the explosion always belongs to the host (it deals damage once; the guest's copy explodes at the
   same spot for show, same initiator). Two bugs fixed:
   - Hand grenades: the thrower's aim/strength never reached the other copies (a guest's grenade, which the host
     explodes, dropped ~6 m ahead). Now `CMissile::Throw` sends ctMissileThrow (matrix, direction, force, thrower)
     before the release event; the receiving copy uses it in `activate_physic_shell` (`coop_set_throw`). Guest ->
     host (forwarded to other guests), host's player and NPCs -> guests.
   - Launcher (VOG): other copies never got launch params, so the host's copy of a guest's VOG exploded at 0,0,0
     with no shooter. Now ctLauncherShot (xform, velocity, shooter, ammo) is sent before GE_LAUNCH_ROCKET.
   - Test part `grenade` (judged automatically): both players moved outside (spot 40+ m from stalkers, 30 m open
     ground ahead), each throws an RGD-5 and fires a VOG; all 4 must explode at the same spot on both machines,
     10+ m out, nobody dies. PASS: 25/23 m throws, 51 m VOGs. (npc-sync can say FROZEN in that part: only a far
     animal is shared out there - not a bug.)
   - Not checked visually yet: the user should look at a guest's grenade on both screens.

## Next steps
1. Rebuild the 1.2 zip from the commit.
2. User: grenades in play (thrown + launcher, both players; NPC grenades on the guest's screen).

# 2026-12-03 END OF DAY (superseded by the section above)

## Where it stands
- Last commit `48b6101` (cars). Everything below is UNCOMMITTED, built + deployed to `bin_x64_coop` (22:02).
- Release zip is still a42ae27 - rebuild it from the next commit (add xr_meet.script to the README uninstall list).

## Done today, uncommitted
1. **PDA messages go to the guest again** (user: duty chat on host not guest). Restored what cae7dfa removed:
   `coop_relay_news` / `CLevel::coop_apply_news` (Level_network.cpp, M_COOP_NEWS), the call in
   `CActor::AddGameNews`, `g_coop_news_local_only` around `coop_notice`, and the PDA beep (`pda_sound` in
   `coop_relay_fx`). Text is sent as it is. The old "garbled text" note was false (user) and is removed everywhere.
   TESTED: a test message and a real Duty message ("Skilled stalkers wanted...") arrived on the guest.
2. **Grenade investigation** - new test part `grenade` (Lua `test_grenade` moves both players outdoors, gives each an
   RGD-5, an AK-74 with launcher and VOGs, sends a PDA message; engine `-coop_test_throw` on both sides: throw, then
   launcher key -> reload -> fire). `-coop_trace` explosion lines now give position and initiator.
   `coop.spawn_for_guest` now also accepts the host's own actor id (test use).
   Findings:
   - **Hand grenades**: the flying grenade belongs to the HOST once it leaves the hand (also a guest's). The host
     explodes it and deals the damage once; the guest's copy explodes at the same spot "for show". Initiator is
     right (guest's grenade credited to the guest).
   - **User saw: the guest's view of a grenade "did not go off"** although its log says it exploded there for show.
     Open - check what the guest sees/hears (particles, sound) for a host-owned grenade.
   - **Launcher (guest fired; user saw it shoot)**: BUG - the VOG ([wpn_fake_missile]) exploded at 0,0,0 on BOTH
     sides with itself as the initiator, so the real hit spot gets no explosion/damage and no kill credit.
     The guest's launch is local to it (CWeaponMagazinedWGrenade::SwitchState -> LaunchRocket + GE_LAUNCH_ROCKET); the
     host's copy of the rocket never gets launch params (compare the heli fix: ctRocketLaunch sends xform + velocity).
     Likely fix: the same relay, guest -> host, for launcher grenades. Host-fired launcher not tested yet (host died).
   - Test problems: the chosen outdoor spot put the host in front of a fence, so its grenade bounced back and killed
     it. Pick a spot with open space ahead (or throw upward) before trusting the part.

## Next steps
1. Fix the launcher VOG (above), then rerun `-Tests grenade -SoakSec 75 -GuestExtra "-coop_trace"`.
2. Ask the user to look at grenades on the guest's screen (explosion visible?).
3. Commit, rebuild the 1.2 zip.

# 2026-12-03 (earlier): fixes from the user's manual test, all CONFIRMED by the user in play

## Where it stands
- Last commit `a42ae27`. Release zip `release\OGSR-GA-Coop-1.2.zip` = a42ae27 (NOT the work below). `bin_x64_coop`
  = current source (built + deployed 2026-12-03 16:44).
- User rule (2026-12-03): closing the game to deploy/test is fine unless the user says otherwise.
- The guest's kit in the user's save was wiped when kits moved from names to name+key ids (user: expected, not a bug).

## Uncommitted (in the working tree) - user confirmed each in play
1. **NPC weapons on the guest** (ctNpcHeld): what each stalker holds AND whether it is on its back (strapped: walking,
   camp) - packet is id, item, u8 strapped. Guest: `coop_npc_strapped()` overrides the copy's own AI in
   object_handler.cpp (weapon_bones / actualize_strap_mode). CInventory::Activate refuses for a guest's CAI_Stalker
   unless `g_coop_npc_held_apply` (Inventory.cpp). Guest trace: "npc weapons here: N drawn, M held but not drawn;
   B on the back, W not as on the host" (W = 0 in tests).
2. **Choppy / stepping NPCs on the guest - FIXED** (user: "completely gone"). Three causes, all fixed:
   (a) the host's NPC AI scheduling followed the host's camera only -> `CCustomMonster::shedule_Scale` uses the nearest
   viewer (`g_coop_viewers`; `-coop_no_viewer_sched` = old); (b) NPCs got a per-frame UpdateCL only near the host's
   camera -> `CCustomMonster::AlwaysTheCrow` true within 60 m of a guest; (c) THE BIG ONE: CCustomMonster/CAI_Stalker
   net_Export sent NET.back() (the AI's ~10 Hz snapshot), not the current position -> with a guest in they export
   Position() + movement().m_body.current. Also: the host sends its clock (u32 after net_Export_GameTime in each coop
   M_UPDATE header, xrServer.cpp) and the guest stamps NPC samples by it (Level_network.cpp coop_import_entities)
   instead of arrival time. Traces: guest "npc steps near us: ... stops mid-walk (host ms ...)" (was ~50% stops, now 0;
   worst step 0.22 -> 0.06 m), guest "npc frames near us: N, out of host samples in S" (S = 0), host "host frames X per
   s; walking npcs near a guest moved in M of N frames".
3. **Stalkers react to a guest's raised weapon** - loose override `gamedata/scripts/xr_meet.script` (from the original
   in `_appdata_\scripts\`; MUST be `git add -f`ed): the meet scheme's "actor" is `coop_zones.meet_player(npc)` -
   of the players it sees, the nearest one pointing a weapon at it (`coop_zones.player_aims_at`: host by camera, guest
   by its character's facing), else the nearest; the host's player while it talks. Distance, weapon, relation, aim,
   look-at victim and the hostile hit use that player; dialogs/conditions stay the host's.
   **LIMITATION (user, 2026-12-03, accepted): stalkers react to the host's or the guest's aimed weapon only while the
   other player is far away.** Not to fix now. Campfire stalkers (meet precond "usability") never react to aiming -
   also in single-player.
4b. **Choppy car on the guest (riding or driving) - fix BUILT, tests PASS, user to confirm.** The guest's copy of a
   moving car ran its own physics (no driver input -> braked) and was snapped to the host's state 20x/s. Now
   (Level_network.cpp): every M_COOP_PHYS starts with the host's clock (u32); a moving CCar's states are buffered on the
   guest (`s_coop_cars`, stamped by `SCoopHostClock`) and each frame `coop_phys_guest_frame` (from CLevel::OnFrame) sets
   every element to the blend of the two host states around now - NET_Latency (slerp; past the newest: along its speed,
   max 0.2 s). No new state for 0.3 s -> left exactly at the newest state, still. `-coop_no_car_smooth` = old behaviour.
   Guest trace: "car frames here: N, past the host's newest state in M" (M ~0 while driving). `drive`, `ride` PASS
   (car rest gap 0.00 m); the test car moves only 3 m - fast driving not tested.
   User then saw (17:20): still choppy + both players jumping in the car + the host could not get into a car a guest
   was already in. Fixed (17:24, drive/hostride/ride PASS, user to confirm): the per-frame car state now has ZERO
   velocities (the 50 Hz physics step carried it on by up to one step between frames -> drawn ahead on some frames);
   CActor::coop_net_ImportCSE no longer moves a riding player to its network spot (it flicked out of the seat 20x/s);
   CCar::Use on the host: while a guest drives (m_coop_driver set), our player may get in from within Radius()+1.5 m
   of the car (the doors here are also toggled by the guest's own Use, so the door check kept refusing). NOTE the
   hostride test attaches the host directly, so it does not cover the Use/door path.
   17:35: the guest too gets in from beside the car (xrnet_is_guest() in that CCar::Use branch; it pressed Use 17x
   with the host driving). Host ctUse on a CCar from a guest is no longer run (the car's use script opened the car's
   trunk on the HOST's screen, a moment later - past the window check). drive/ride PASS.
   17:45: a guest could not get into a car the host sat in: its aim hit the host's seated character, so Use was a
   trade request (ActorUse partner branch). Now Use on a player with m_coop_ride_car set = GEG_PLAYER_ATTACH_HOLDER for
   that car. The beside-the-car rule in CCar::Use now applies whenever coop_session_active(). drive/hostride PASS.
   OPEN: user saw the host's character in the PASSENGER seat on the guest's screen while the guest's log said
   "rides in ... as the driver" - not explained yet; need a screenshot of that moment.
4. Harness: parts `aimguest` (guest side `-coop_test_draw`) and `aimreact` are UNRELIABLE now (the stalker walks off
   and never sees the player; aimreact fails the same with the original xr_meet). `aimguest` also only draws slot 1-2
   weapons (the user keeps a pistol in the knife slot). Fix both before relying on them. `npcview` PASS.

## 18:20 car fix + test fix (uncommitted, built + deployed)
- ROOT CAUSE of "guest can't get in while the host is in" AND "host shown in the passenger seat on the guest": the
  server broadcasts every GEG_PLAYER_ATTACH_HOLDER; the guest's copy of the host really got into the guest's car
  (mirrored = passenger seat) and became its Owner, so the car was taken. Fix: Actor_Events.cpp ignores attach/detach
  holder events for any actor but our own (other players are seated by ctRide/ctRideFwd).
- Harness was lying: a requested part that is NOT RUN no longer passes; the drive/ride test car fell ~35 m (spawned
  8 m ahead of the host) - now placed on the AI graph 4 m from the guest (coop_zones test_car_spot); tests get in/out
  through the real Use event (coop_test_enter_car) instead of a direct attach. New part `hostfirst`.
- Results: drive OK, ride OK; hostfirst: every get-in/seat check OK; the HOST's final get-out through the Use event is
  flaky in hostfirst/hostride (CCar::Use exit needs the camera on an open door - the test can't aim). Not seen in play.

## 18:30 guest driving stutter (user: "small stuttering on guest when driving") - uncommitted, deployed
- Car states are now stamped with the host's time of the physics step they come from (Device.dwTimeGlobal minus
  ph_world->m_frame_time), not the frame's time (up to 20 ms off). `-coop_no_step_stamp` (host) = old.
  Measured in `drive`: state time error 2.6-2.9 ms avg / 11 max -> 1.5-2.1 avg / 5-7 max.
- New guest traces (-coop_trace), on the "car frames here" line + "car moved by our own physics between frames"
  (0.3 mm avg in `drive`: the guest's own physics isn't it). The test drive looks smooth by these numbers; the
  user's stutter is not reproduced yet - read these lines from a real guest drive.
- 18:40: user: much better, but "a slight almost teleport" on the guest in a car. Their 13 s ride logged clean (0.9 ms
  avg, never past the newest state). New guest trace while our player is in a car: "car we ride: N frames, J jumps"
  + "car jump here: moved X m in T ms, Y expected ...; smoothed: 0/1; <what was put in place at once just now>"
  (coop_trace_ride_frames, Level_network.cpp). drive/ride tests: 0 jumps. Suspect: a car the host calls at rest is
  snapped to its final pose at once (~0.1 s ahead of where the guest draws it). Read the trace from a real drive.
- 19:05 FOUND (user's 70 s drive, 43 jumps up to 0.76 m): every jump = one frame the car barely moves, the next
  catches up (sum right). Cause: the guest timed cars by timeServer() (a live clock read mid-frame) - after an in-frame
  hitch it ran ahead of the frame. Now arrival stamps and the blend use Device.dwTimeGlobal (the frame's time);
  `-coop_car_async_clock` = old. drive / ride / hostfirst PASS, 0 jumps (tests never showed jumps - needs the user).
  Not the "at rest" snap (never seen in the trace).
- 19:35 user: still choppy, "slightly worse". Their trace: same stall-then-catch-up. FINDINGS (autonomous, user away):
  * The jump check was flawed: it compared a frame's move against the NEXT frame's length, so any long frame read
    as a jump. Fixed (coop_trace_ride_frames: the view vs the time its placement was for). With that, the guest's car
    placement is right every frame - 0 jumps even with forced 40 ms hitches (`-coop_test_hitch`, guest).
  * What the user sees = the guest's own long frames (in a moving car the whole view stops, then jumps). In their
    drive each lined up with an NPC coming online there ("npc [x] animates as on the host" = just spawned).
  * New part `hostjump` (host teleports 246 m next to offline stalkers, there/back/there): NPCs coming online cost
    the HOST and the GUEST the same (4 long frames, worst ~100 ms; esc_specnaz1 spawn ~60 ms) - an engine trait,
    single-player too. Trace "slow spawn here: [name] [section] N ms" (Level_network_spawn.cpp), "frames over 25 ms
    here" (host + guest).
  * FIX: vis_prefetch.ltx (models preloaded at level load, grows with every model used) was only saved on a normal
    exit - force-closed games (every test, and the user's guest, closed by us) never kept a model. The guest's file
    was from Nov 29. Now saved whenever a new model is added (Layers/xrRender/ModelPool.cpp). Second hostjump run:
    guest 2 long frames worst 35 ms (was 4-6, ~100 ms); the 60 ms specnaz spawn gone on both.
  * Also (no measurable effect, kept): the ridden car is drawn + camera updated right after the guest places it
    (CHolderCustom::UpdateEx in coop_phys_guest_frame; `-coop_no_car_frame_update` = old). Car states stamped by
    frame time (`-coop_car_async_clock` = old).
  * New parts: `hostdrive` (host drives 25 s back and forth with the guest along; guest view jumps), `hostjump`.
- 20:40 FOG FIXED (COOP_TODO minor item): the sky blends between two frames (CEnvironment::Current[0]/[1]); the host's
  weather script sets them from other weathers than the "current" one (coop_car save: current cloudy3, both frames
  foggy_nosun). Co-op sent only the current name -> guest fog 360 m vs host 128 m. Now M_COOP_ENV also carries the
  cycles of both frames (coop_env_cycle_of, xrServer.cpp) and the guest picks its frames from them
  (CEnvironment::coop_set_frames). Traces: COOP_ENV ... next= fog=dist,density; COOP_SKY c0= c1= w= mod=. The harness
  env check now also compares next weather + fog (10% / 15 m). coop_car + cordon saves: fog equal (128.4 / 120).
  Not tested during a blowout (the frame sync is skipped while an effect plays). Wind / sun-shaft strength are still
  random per side (visual only).
- 20:50 test fixes: `lamps` was BROKEN only because its lamp was already off (morning save) - now switched on first;
  PASS (guest follows all 3). Guest trace per lamp in small ctLamps messages. Aim tests still BROKEN (in progress):
  both now follow the walking stalker; aimreact moves the guest 60 m away; the guest draw hook takes any firearm (the
  PM goes to slot 0) - the guest now holds the pistol, but the stalker "sees" neither player after the teleports
  (sees false, meets host). Next: check npc:see after coop.teleport_guest / set_actor_position (facing? distance?).
- Wider regression 20:43 (fire,phys,rules,pickup,trade,quest,suicide,relations,lamps,npcview): all OK but lamps
  (fixed since); `rules` printed no line - check.

## 21:30 car shake at speed on the guest (user: better, but "shaky" / micro teleports at speed) - uncommitted
- Ride trace now also: "speed wobble X% avg, Y% max" and "body turn rate off its smoothed rate" (deg/s).
- Car state times: physics step count * fixed_step (exact; `-coop_frame_stamp` = frame-clock stamp).
- Guest blends positions along the host's velocities (Hermite; `-coop_car_linear` = straight lines).
- ROOT of the remaining shake: samples were mapped to guest time ON ARRIVAL by SCoopHostClock (creeps 0.1 ms per
  packet, snaps back when one arrives early) -> a few ms of noise in every sample. Now cars use SCoopSmoothClock:
  samples keep the host time; the offset is applied when drawing and slews <= 2 ms/s (`-coop_car_old_clock` = old).
- Moving cars are sent at every physics step (50/s, others stay 20/s; `-coop_car_20hz` = old). Without the smooth
  clock 50/s was much worse (wobble up to 150%).
- hostdrive (5 m/s): worst speed wobble 15-21% -> 6-8%; body turn shake 19-33 -> 11-19 deg/s. Awaiting the user's eyes.
- NPCs still use SCoopHostClock (mapped on arrival) - same noise; consider SCoopSmoothClock there too.
- 21:34 user: "jittering got worse". Their trace: the view stepped ~6.6 cm (one physics step) every few frames =
  drawn on the OLDEST buffered sample: the smooth clock started too far behind (a late first sample) and slewed only
  2 ms/s, while 16 samples at 50/s cover only 320 ms. Fixed: snap when >40 ms off, buffer 48. New trace field
  "before the oldest kept in N" (frames). Test unchanged (it never started behind). Awaiting the user again.
- 21:40 user: worse at max speed (1 m teleports). Trace: the clock SNAPPED (placement time +110 ms in one frame) -
  the host's physics clock falls behind real time for good after a hitch, and the guest followed by snapping. Now it
  catches up by playing up to 8% faster/slower (half the gap per second, min 2 ms/s); snaps only past 1 s or on the
  first draw. target follows later arrivals at 2%/packet. User: "no more glitching at high speeds".
- **LIMITATION (user, 2026-12-03, accepted): a small shake remains on the guest in a moving car (the host is
  smoother - it simulates the car itself). Parked for a deeper look later.** Ideas if it comes back: SCoopSmoothClock
  for NPCs too; interpolate rotation with the host's angular velocity (squad); render-time vs frame-start timing.
- 22:00 visual A/B in hostdrive (harness -HostExtra/-GuestExtra), user's ranking: V1 current (50/s, smooth clock,
  curve) best, ~tied with V4 (old clock, 20/s); then V5 (pre-tonight: frame stamps, old clock, lines, 20/s); V3
  (straight lines); V2 (20/s) worst. Kept V1. Numbers (worst per 5 s): V1 speed 7-8%, turn 11-15 deg/s; V2 7-8% /
  18-28; V3 7-8% / 12-22; V4 7-12% / 19-33; V5 16-33% / 19-29.

## Next steps
1. Quick regression: `-Tests fire,phys,rules,pickup,trade,quest,suicide,relations,lamps,npcview -SoakSec 40
   -JumpTo l01_escape -JumpBy host` + `drive,hostride,ride` alone + `npcview` with `-Save "day 1. 07-10. cordon"`.
2. Commit (git add -f gamedata/scripts/xr_meet.script), rebuild the 1.2 zip (python zipfile: Play Co-op.bat,
   README-COOP.txt, bin_x64_coop\xrEngine.exe, every git-tracked gamedata file; check no Windows username inside), extract
   into C:\Games\_FreshOGSR. Add xr_meet.script to the README's uninstall list.
3. CLOSED (user 2026-12-08: not missing): HUD blue (armor) bar missing on the guest - probably only because the guest has no suit; check with one.

## State right now
- Committed 2026-12-01 (see git log): passenger seat, guest player items, backpack, story triggers, zone sounds,
  looped particles, autodoctor leftovers, test-data fixes. `bin_x64_coop` = current source.
- Build: run `build_engine.cmd` by its full path (this shell sets NoDefaultCurrentDirectoryInExePath).
- New loose script overrides MUST be `git add -f`ed (the .gitignore whitelists only a few root files; the release zip
  is built from git-tracked files): xr_conditions, xr_logic, xr_death, xr_hit, mob_death, sr_sound.

## Done 2026-12-01 (each with an autotest part, all PASS; full regression PASS)
- **Story triggers (user's split)**: combat and NPCs noticing count every player; story zones stay the host's.
  Loose overrides: xr_death / xr_hit / mob_death record a guest's kill/hit as the host player's
  (`coop_zones.party_id`), so killed_by_actor / hit_by_actor / actor_enemy count guests. xr_conditions see_actor,
  dist_to_actor_le/ge, fighting_actor(_v2) and xr_logic on_actor_dist_le/ge(_nvis) use the nearest player
  (`coop_zones.nearest_player_dist` / `nearest_seen_player_dist`). on_actor_in_zone / inside / outside stay host-only.
  Test part `story`.
- **Zone sounds** (sr_sound, loose override): each guest gets the zone's enter rule; its copy is a separate sound
  object (3D -> world sound relay; play_at_actor -> coop.guest_sound in its head). Zone state/signals stay the host's.
  Test part `ambient`.
- **Looped scripted particles** (ctLoopParticle, script_particles.cpp + coop_trade.cpp): start/move/stop by id to every
  guest; a guest joining later gets all still playing. Test part `loopfx`.
- **Passenger seen by other guests** (ctRideFwd): the host forwards each ride in/out to the other guests (+ late
  joiners). Test `ride` checks it with the host's character as a pretend second passenger.
- **Autodoctor on guests** (coop_kit.cpp): long-exposure anti-rad (radiation >= ad_threshold_r_min for longer than
  ad_max_rad_seconds) and bleeding heal (a tenth of the starting bleeding every 300 ms after a heal). Test `autodoc`.
- **Test harness**: `-coop_test_lua <name>` (engine, host) calls `coop_zones.test_<name>()` each second until true -
  new script-side parts need no engine change. Harness `$LuaParts` / `$LuaGuestCheck` grade them.
  gear (host gets an mp5 if its save has none), heli (only a NEW helicopter, not the save's), trade (host falls back
  to wpn_pm and adds a pistol ammo box, so cooptalk passes) fixed.

- **Guest driving** (2026-12-01, test part `drive`; user saw it on screen): a guest that gets into a car nobody
  drives gets the wheel. The host decides (ctRide -> ctRideRole); the guest's copy moves to the driver seat with its own
  view (`CCar::coop_guest_set_driver`); its drive keys (move, brake, gears, engine, lights) go to the host
  (ctDriveKey) and the host runs the car (`CCar::coop_remote_drive` / `coop_remote_key`); the car's moves come back by
  the physics sync. The host gets in as its passenger (item 3 below). Out / left ->
  the host lets go (handbrake). The ride test keeps the guest a passenger. The car in the test stops at 3 m: a truck.

- **Fixes from the user's manual test (2026-12-01, test part `npcview`, run with -Save "day 1. 07-10. cordon")**:
  - Sidorovich only appeared up close on the guest, and some stalkers had no weapons: the relays that send "everything"
    once to a new guest (trader animation, NPC held items, lamps, anomalies, looped effects, riders, helicopters,
    NPC/monster animations) counted a guest as done while it was still loading - coop_send_to_actor drops those.
    Now only guests whose client is ready count (`coop_ready_guests`). A guest whose trader still has no animation asks
    the host for it (ctTraderAsk). The trader's animation name is kept as a copy (`m_coop_anim_global`; the engine's
    m_anim_global points into a freed script string).
  - NPC weapons were never relayed at all: ctNpcHeld (what each stalker holds; changes + all to a new guest).
  - Guest couldn't move the view in a car: the guest's car is Remote, so CCar's mouse/view keys returned early.
    `coop_guest_view` lets them through for our own player's car. The `drive` test checks the view turns.

## Next steps (in order)
1. DONE 2026-12-01: release 1.2 (`release\OGSR-GA-Coop-1.2.zip`, rebuilt with guest driving), extracted into _FreshOGSR.
2. OPEN (user): manual test (driving: steering, speed, lag over the internet); test on an unmodded GA install.
3. DONE 2026-12-01 (test part `hostride`): the host rides along in a car a guest drives - the car's occupant (Owner)
   on the mirrored side with the passenger view, its drive keys go nowhere (ActorInput), the guest's keys drive
   (coop_remote_key no longer turns the occupant's wheel hands); getting out leaves the car running; when the guest gets
   out the host moves over and takes the wheel (coop_remote_drive(-1) -> coop_seat_owner). The host's player in any car
   is forwarded to guests (coop_host_ride -> ctRideFwd), so guests see it seated (driver or passenger).
   The string `coop_car_host_only` is unused again.

## Done 2026-11-30 (committed 2026-12-01) - each tested with its own autotest part (run alone, ~30 s soak)
1. **Item credit for guest player scripts** (exoskeleton on/off, repair-kit dismantling): host ledger in
   coop_trade.cpp (`coop_guest_item_credit`, hooked in xrServer_process_event_destroy.cpp; `coop_host_spawn_request`;
   ctSpawnItem is now `section + condition`). Consumables: allowed (20/min). Other items: must be paid for by items
   the guest just destroyed (cost x condition, 1.25 slack, last 8 destroys); a request waits if its destroy is late.
   Spawned below full condition -> `coop_spawn_watch_update` finds the new item in the guest's inventory, sets the
   condition and `coop_kit_cond_needed` pushes it (otherwise the guest's kit report resets it to 1.0).
   Guest side (coop_guest_player.script): alife():create is queued one frame (`pending`, `flush_pending`) so a
   script's `client_spawn_manager():add` can set the condition on a proxy first. `remkit_main` and
   `ui_ogse_exo_control` added to the guest module list. Test part `guestplayer` (RUN ALONE) also takes a weapon apart
   for a novice_outfit at 0.50 (PASS) and asks for an unpaid exo_outfit (held back, PASS).
   The exo and repair-kit windows themselves have not been clicked through in play.
2. **Backpack** (dsh_rukzak "magic backpack" = a placeable stash; its contents live in the host's ogse storage):
   - Host ctUse: a guest's Use on a backpack -> `coop_zones.guest_ask(guest, "stash_open")`. Any OTHER guest Use whose
     script opens a window on the host now closes it and tells the guest "Only the host can use that."
     (Before: it opened on the host's screen.)
   - New guest -> host script channel: `coop.guest_ask(op, args)` -> ctLuaAsk -> host `coop_zones.guest_ask`
     (ops: stash_open / stash_take / stash_put / stash_place); host -> guest: `coop.answer_guest` -> ctLuaAnswer ->
     `coop_guest_player.host_answer`.
   - Takes spawn with the new `coop.spawn_for_guest(guest, sect, cond, rounds, addons, ammo_type)` (Level spawn_item
     with the guest as parent). alife():create into a guest does NOT work: guests are not A-Life objects.
   - Guest window = `guest_stash`, a subclass of dsh_rukzak.ui_rukzak. Test part `stash`: PASS.
3. **Cars**: a car the host's world moves already syncs to the guest (physics sync). Test part `car`: PASS
   (car moved 3 m, guest's copy 0.01 m off).
4. **Passenger seat - DONE 2026-12-01, test part `ride` PASS** (user asked: the guest rides on the passenger side):
   - Guest: `use_Holder` no longer refuses cars; CCar::attach_Actor mirrors the driver seat (x -> -x) on a guest;
     CarCameras.cpp mirrors the camera; ActorInput.cpp `coop_passenger_blocks` lets only kCAM_1..3 reach the car
     (no driving). attach/detach_Vehicle send ctRide(car / 0xffff, position) to the host.
   - Getting out: `CCar::coop_exit_near` puts the passenger just outside the car's side its seat is on (a door's exit
     point assumes an open door; with it closed the spot was inside the body). The host rebuilds the puppet's capsule at
     the position ctRide carries (rebuilding it in the seat shoved the car ~1 m).
   - Host: `CActor::coop_set_ride` (ActorVehicle.cpp) removes the puppet's capsule and plays the car idle pose;
     `coop_ride_update` puts it in the mirrored seat every frame (Actor.cpp puppet branch); ImportCSE skips SetPosition.
   - Test `ride`: car spawned 8 m ahead of the host (as in `car`; next to the guest it was pushed into something and
     never moved). Car 3.01 m, guest 2.98 m, out 2.0 m from the car, the car not moved by the exit.
   - Other guests see the passenger too (ctRideFwd, 2026-12-01). The string `coop_car_host_only` is unused.
   - 2026-12-01: the 19:41 exe on disk was all zeros (cut-off link) - rebuilt.
5. Strings added (tools/make_strings.py, regenerated): coop_use_host_only, coop_car_host_only, coop_stash_busy.

# OGSR co-op — handoff (2026-11-23)

Read this first, then `COOP_TODO.md`. Memory notes: `~/.claude/projects/C--Games-OGSR-Gunslinger-Addon/memory/ogsr-coop-project.md`.

## Where things stand
Two players (host + guest, direct IP over ENet UDP 5445) play the OGSR Gunslinger campaign together.
**Working and auto-tested:** join, both players visible, guest starting loadout (copies host's weapons),
guest shoots NPCs/host and gets shot, host sees guest's shots/reload, NPCs/monsters move on the guest,
deaths sync, saves made during co-op load in single-player, guest leave + rejoin (also after a host save),
**shared level change led by either player** (both travel, guest reconnects to the host's new level),
**weather + blowouts** (2026-11-28: host sends weather cycle/weather effect; during a host blowout its screen effects,
blowout sounds and damage are relayed to the guest; every PDA news message too - see `coop_send_env`, `coop_relay_fx`,
`coop_relay_news` in Level_network.cpp), **loose items/physics objects** (host sends awake shells 20 Hz + final rest
pose, `coop_send_physics`; test hook `-coop_test_phys` shoves/spawns an item near the host), **no pause in co-op + host-only saves**
(`CRenderDevice::Pause`, `coop_guest_blocked`; hook `-coop_test_rules`), **guest pickup/drop** (old MP ownership
events still work; hook `-coop_test_pickup`), **give/trade between players** (`coop_trade.cpp`,
`ui/UICoopTradeWnd.cpp`; host-authoritative M_COOP_TRADE; items move with SELL/BUY events and `coop_item_parent_changed`
hands control to whoever carries them; hook `-coop_test_trade`, `Coop-AutoTest.ps1 -Only trade` runs just that hook), **guest kit persists** (`coop_kit.cpp`: recorded on leave and
on every host save into `<save>.coop`, restored on rejoin; the auto-test compares the guest's kit before/after rejoin). Auto-test windows open behind the user's (`-coop_background`).
**User-confirmed in play:** gunfights, muzzle flash, reload, animations, corpses.

## Layout
- Engine source: `OGSR-Engine-main\` (git repo at the game root, branch `main`, local only — never pushed).
  Baseline commit `b0f4589` = untouched upstream zip, so `git diff b0f4589` = all co-op work.
- Co-op build: `bin_x64_coop\xrEngine.exe` (the shipped `bin_x64\` is never touched; single-player unaffected).
- Launchers: `Start Coop (Host + Guest).bat` (host left / guest right, half screen each, minimized log consoles),
  `Start Coop Host Only.bat`, `Start Coop Guest.bat`, `Coop-Launch.ps1`.

## Build / deploy / test loop (do this without asking the user)
1. Build: `build_engine.cmd` (repo root): VS2022 BuildTools + msbuild Release x64 on n-1 cores (user rule: never all
   cores), TEMP inside the repo so xrEngine.pdb holds no username (release rule). Output: `OGSR-Engine-main\bin_x64\`.
2. Deploy: kill co-op `xrEngine` processes, copy `xrEngine.exe` + `.pdb` to `bin_x64_coop\`.
   (Check first that the user isn't mid-playtest — deploying closes their session.)
3. Test: `.\Coop-AutoTest.ps1 [-SoakSec N] [-JumpTo l01_escape -JumpBy host|guest] [-ShotDir _appdata_\coop_shots]`
   Stages: host load (save `cooptest`, Garbage) -> guest join -> optional level jump -> soak -> guest leave+rejoin
   -> host saves during session and that save must load in single-player. Reports npc-sync (guest-measured gap),
   guest-fire (+reload refill), combat/deaths/bodies. Exit 0 = PASS. Report also in `_appdata_\coop_autotest_last.txt`.
   **Test parts** - pick only what you are testing: `-Tests fire,phys,rules,pickup,trade,ammo,hostammo,gear` (default: the first five;
   `-Tests none` = stages + trace only). Unpicked parts don't run and don't count. Stages: `-NoSaveCheck`, `-NoReconnect`,
   `-JumpTo`. Examples: `-Tests ammo -SoakSec 25 -NoSaveCheck -NoReconnect`; jump only: `-Tests none -JumpTo l01_escape
   -SoakSec 15 -NoSaveCheck -NoReconnect`. `ammo` must run alone (the fire bot interrupts its reload).
   Last full run (40 s, host-led jump, rejoin, save-load, all default parts): **PASS** (2026-11-28 15:03, before health/reconnect).
4. Screenshots: only into `_appdata_\coop_shots` (scratchpad deletes are blocked); delete after viewing.

## Test-only engine switches
`-coop_trace` (NPC positions/deaths/bodies every 5 s — also on in normal "both" launches), `-coop_test_save`,
`-coop_test_fire` (guest bot aims at NPCs in line of sight + bursts + reloads), `-coop_test_quest` (host: 2-step quest;
the game autosaves on quest events - the harness deletes those "co-op test quest" saves), `-coop_test_jump <lvl>` (host),
`-coop_test_jump_guest <lvl>`, `-coop_tile left|right`, `-coop_dump scripts\` (dump every packed script to
`_appdata_\scripts\` and exit - game logic lives there). The `cooptest` save + `-JumpTo l01_escape` runs into a blowout
~1 min after the jump; `-SoakSec 300` covers the whole blowout. Tell the user before a bot run: the guest "teleports"
its aim and fires by itself.

## Rule: no time-based fixes
Sync on state (acks, an object existing / in a state on the other machine, failure messages, disconnects), never on
elapsed time ("wait N s then go ahead"). A timer may only be a local watchdog that reports a failure.

## Recurring bug classes (check these first)
- Engine->Lua calls on the guest (it runs **no** scripts) — gate with `xrnet_is_guest()`.
- 2026-12-09 GUEST GUN JUMPED WHEN TURNING (fixed): the other player's CActor::shedule_Update called
  Device.OnCameraUpdated(true) first (scheduler order - on the guest only), so the frame's render/HUD matrices were
  built from the camera before it turned (OnCameraUpdated runs once a frame); the gun, placed for the turned camera,
  was drawn a frame's turn off (2-3.6 deg at fast turns, uneven with a real mouse). Only Level().CurrentEntity() calls
  it now (`-coop_old_cam_order` = old). Trace (-coop_trace): "gun placed-vs-drawn view gap", "camera moved after this
  frame's matrices were built" (+ caller stack; resolve offsets against xrEngine.pdb with dbghelp). Test part
  `mouseturn` (+_fast, _shots): guest gap 0.034 rad avg -> 0.0002 (= host).
- Code assuming "any CActor == the local player" (HUD, g_player_hud, inventory UI) — gate with
  `== Actor()` / `== Level().CurrentEntity()`.
- Host work triggered by guest messages runs on the network/worker thread; anything touching Lua/A-Life must be
  queued to the main thread (`ProceedPendingConnects`, `m_coop_pending_main_msgs`).
- Guest-owned entities must be non-local on the host (`g_coop_guest_owned`) and never A-Life-registered
  (`m_bALifeControl = false`) or saves break.
- The guest has no `Server`: any `Server->...` on shared client paths needs a guest branch.
- Server entities built in code (`entity_Create`, never `Spawn_Read`) need `m_wVersion = SPAWN_VERSION`, or their saved
  client data is misread on the next load (IReader overrun in `PHLoadState`).

## Next (user's order, 2026-11-28) - the user playtests only after ALL of these are done
0. DONE 2026-11-28 (user watched both directions): ammo switch = reload animation, both ways (`ammo`, `hostammo`
   parts; visual: add `-coop_test_ammo_loop` / `-coop_test_hostammo_loop`). Also done + tested: the guest sees what the
   host holds (ctHeld: by item id, the guest's copy can have items in other slots), weapon attachments / laser / weapon
   flashlight / head torch both ways (ctGear/ctGearFwd, `gear` part), NPC vision crash when the other player's head
   torch is on (visual_memory_manager: observer is a player), guest attach/detach of weapon addons (ctAddon: the
   host does it on its copy - ScopeRespawn falls back to the server entity, since guest-carried items aren't in A-Life).
1. DONE (`cond` part, needs rejoin): **Guest health/condition with the kit**. Guest reports health/radiation/psy/
   satiety/thirst/power every 2 s (end of ctKitState); recorded with the kit (file format v2), restored on rejoin
   (CSE fHealth + ctCondition -> `coop_kit_apply_condition`); left dead = back at full health. Test: `-Tests trade`
   with rejoin; check the guest-rejoin log for "COOP kit: condition restored" matching the recorded values.
2. **Guest follows the host always** (user rule): `CLevel::coop_guest_check_connection` - a guest that loses the host
   mid-game reconnects (follows it to its level). Built; jump test passed but that run didn't hit the lost-message
   race, so the fallback itself isn't exercised yet.
3. DONE 2026-11-28 (`quest` part): **Quest sync** (`coop_tasks.cpp`). The host sends its task list (key + checksum +
   active task) on change and every 2 s (ctTaskList); the guest asks for what it lacks or holds an old copy of
   (ctTaskNeed) and gets each task as ctTask. Key = task id, plus "#n" for a repeatable task held twice. The guest
   runs no UpdateTasks (also fixed: a puppet actor on the host stole the shared task-update timer), can't pick the
   active task (PDA double-click -> notice), adds quest map markers only for objects it has.
3b. DONE 2026-11-28 (`talk` part - run it with `-Save cooptalk`, the user's save next to Sidorovich; on `cooptest` the bandits refuse = NO PARTNER): **guest talks to NPCs**
   (`coop_talk.cpp`). The host runs the guest's dialog with ITS OWN player as the speaker (info portions / quests are
   the host's = shared), the NPC's talk partner is the guest's puppet; NPC lines that would go to the host's talk
   window are captured and sent (ctTalk), the guest's window shows them and sends picks (ctTalkPick). One dialog at a
   time for the whole party (host's player is busy). Guest never runs dialogs or UI info hints locally (scripts
   crash without a world). Character info on the guest = its copy of the host's entity (`CLevel::coop_cse`).
   Guest NPC trading (`npctrade` part, -Save cooptalk): DONE - the host prices everything (NPC trades with the host's
   player; the guest's items judged by the host player's trade settings), sends ctNpcTradePrices on open and whenever
   an inventory changes; the guest's normal trade window uses them and sends ctNpcDeal; the host re-checks and moves
   items + money. Each player has OWN inventory/money (user rule: no shared trade box).
3c. DONE 2026-11-28 (`reward` part, `-Save cooptalk`, NOT together with `talk` - the host's own dialog blocks the
   guest's, by the one-dialog rule; `rewardview` keeps the guest's picker open to look at):
   **turn-ins and rewards for the whole party** (user rule: if either player has the turn-in item it counts; rewards
   to BOTH; the guest picks from the SAME offer). `coop_party.cpp`, host side, while a dialog runs (host's own or a
   guest's) and a guest is in: `db.actor:object(sect)` also finds a guest's item, `transfer_item` takes it from
   whoever holds it; `give_money` and `alife():create(..., actor id)` into the host's player are copied to every guest
   (not quest items; not the host's own picker pick). OGSR's reward picker: patched copy
   `gamedata\scripts\ui_ogse_random_reward_choose_item.script` (loose file overrides the packed one) sends its offer
   (level.coop_reward_offer_*) -> guest's `CUICoopRewardWnd` (same rules: budget, 3 kinds, money / Esc = money) ->
   ctRewardPick -> host checks it against the offer and spawns for the guest. The guest window is built from the
   original's own layout (ui_ogse_random_reward_choose_item_wnd.xml, same rows/fonts/icon); looks the same as the
   host's. In the half-size tiled test windows both overlap (text does not shrink) - fine full screen.
   Not covered: scripts counting items by iterating the inventory (only `object(sect)` looks at the guest).
4. DONE 2026-11-28 (`marks` part): **Shared map markers** (`coop_marks.cpp`). User spots live on the host (saved
   with it); guest add/rename/remove -> ctMarkEdit -> host does it; host sends the list (ctMarks) on change + every 2 s,
   the guest's map mirrors it. (A guest marker used to need the server: AddUserLocation ID gen + FreeID on remove.)
   Original note: if a player can place a map marker in normal play, it is shared, either player can change or
   remove it, synced both ways.
5. DONE 2026-11-28 (`names` part; refusal checked by hand): **player names** (`coop_names.cpp`). Guest: `-coop_name <name>`
   (else last used, else "player") + random claim key, saved in `_appdata_guest_\coop_identity.ltx`; sent in the
   ENet hello (proto v2). Host: `_appdata_\coop_names.ltx` [claims] name = key; refuses a name in use / claimed by
   another key / invalid (1-24 of letters digits space - _) via Kick(peer, reason) -> guest stops retrying, logs the
   reason (`coop_kick_text`). Kits are kept per name. The panel (6.) should get a name box + show the refusal reason.
6. DONE 2026-11-28: **Co-op panel**.
   - Where: a "Co-op" entry in the main menu, in the menu's own unused btn_multiplayer slot. Loose copies of
     `gamedata\config\ui\ui_mm_main.xml` and `gamedata\scripts\ui_main_menu.script`.
   - The window: `ui_coop_panel.script` + `ui_mm_coop.xml`, built from the game's own save-dialog styles (user: use the
     game's GUI). It has a name box, a host address box (IP or IP:port), and Host / Join / Cancel.
   - Host and Join restart the game in that mode (`coop.launch_*`, coop_names.cpp). The co-op mode is fixed per
     process by its command-line switches.
   - A refused or unreachable guest restarts into the menu with the panel open and the reason in red
     (`coop_guest_back_to_panel`). Not under `-coop_background`.
   - Saved data: name, address and last refusal in `_appdata_guest_\coop_identity.ltx`. Values are quoted, because
     .ltx drops spaces; host claims spell a space as `%20`.
   - The name never defaults to the Windows user name (`/name=` is ignored).
   - Test hooks: `-coop_test_panelshot` (the game screenshots its own panel, then quits) and `-coop_test_panel_join`
     (presses Join as "Panel Test" to 127.0.0.1).
   - The refused-join chain was run by hand: panel -> guest -> refused -> panel with the reason.
7. DONE 2026-11-28 (`outfit` part): **Guest models**.
   - Before: the guest got a random stalker profile's model (a generic hood).
   - Now: it starts in the host player's own no-outfit model (the Gunslinger hero). The model is set on its server
     entity after its profile is picked (xrServer_CL_connect.cpp).
   - Outfits: each machine sends its own player's model on change and every 2 s (ctVisual and ctVisualFwd;
     player->host ops are 1..127, host->player ops start at 128 = ctOpen, net protocol v3). The other machines put that model on that player (coop_trade.cpp).
   - Test: the host gives the guest `exo_outfit`, the guest wears it, and the host shows the exoskeleton model.
8. DONE 2026-11-29: **Guest spawn spot** (xrServer_CL_connect.cpp), first match wins:
   - its own spot: where it was when its kit was recorded (kit file v3 keeps level + position + facing), same level only;
   - a new game (`g_coop_new_game`, set in CLevel::net_Start from "/new"; the server options lose it later): the
     marked spot for the level in `gamedata\config\coop_spawns.ltx`, while the host is within 100 m of it. Mark one: stand
     there as host, console `coop_spawn_here` (or load a save made there with `-coop_mark_spawn`). l01_escape is marked
     (user-picked, in Sidorovich's bunker corridor);
   - the newest spot the host walked over (on the ground) 1.5-12 m away with room for a player;
   - an AI node behind the host with room and a clear straight walk from the host; else the host's own position.
   Also PDA messages: game hosted / you joined / X joined / X left (`coop_news_update`).
8b. DONE 2026-11-29: **Encryption, join password, files check** (NET_ENet.cpp, protocol v4).
   - Handshake: ECDH P-256 public keys both ways (Windows CNG, bcrypt.lib), then a SHA-256 KDF over the shared secret
     with the password appended. Everything after is AES-256-GCM: [u64 counter][ciphertext][tag]; the nonce is the
     direction plus the counter. The password never crosses the network.
   - Wrong password: the host can't open the guest's encrypted hello2 -> kick 4.
   - Files check: hello2 carries 3 fingerprints - the co-op exe, gamedata.db* (names + sizes) and loose gamedata\ files
     (paths + sizes, contents of files up to 1 MB; config\coop_spawns.ltx is skipped). Any differ -> kick
     5 | (mask << 8); the guest sees which part. Another protocol version -> kick 6.
   - Panel: a password box, hidden until "Show password" is ticked (SetPasswordMode exported to scripts). Saved in
     coop_identity.ltx; `-coop_password <pw>` overrides it.
   - Test switches: `-coop_password`, `-coop_test_files_differ`. Wrong password, files differ and right password were
     each run by hand (host on cooptest + guest).
10. **User playtest bugs (2026-11-29)** - fixed + built + deployed, NOT yet confirmed in play:
   - Guest's PDA opened when the host's did: Pda.cpp treated any actor holder as the local player (`coop_local_owner`).
   - Guest can't open doors: Use on a CUsableScriptObject runs a script; on the guest it now sends ctUse to the host,
     which checks distance (5 m) and calls `use(guest puppet)` (UsableScriptObject.cpp, coop_trade.cpp).
   - Picked-up item at 100% durability: the host sends ctItemCond for every item a guest takes and resends each 1 s
     until the guest's kit report flags it (bit 2 of the slot byte); after that the guest's wear is copied to the host's
     copy. The join snapshot also writes each item's live condition into its CSE (coop_kit.cpp, xrServer_CL_connect.cpp).
   - Pistol (PM) and TOZ shotgun shots/muzzle flash not seen by the other player: single shots are eFire then eIdle at
     once; both arrived in one frame and the shot never happened. CWeaponMagazined::coop_defer_remote_state holds the
     next state until m_iShotNum > 0. Not auto-tested (the fire bot uses an AK) - add a weapon switch to the fire test.
   - Host saw the guest with empty hands (a gun the guest picked up wasn't in a slot in the host's copy of its
     inventory): the guest now sends what it holds by item id (ctHeldMine); the host applies it with the same
     coop_held_apply the guest uses for the host's player (moves the item into its slot, activates it). Tests pass; the
     host log shows "guest [id] holds item [id]"; not seen on screen yet.
   - The other player's body pose ignored aiming down the sights (hip pose while the host fires aimed): the zoom state
     rides the gear sync (cgZoom) -> CWeapon::m_coop_remote_zoom -> ActorAnimation picks the aimed torso anims.
   FIXED 2026-11-29 (second batch; auto-tested, not seen in play yet):
   - Sidorovich invisible on the guest: traders are animated by scripts (host only), so the guest's copy had no
     animation and lay flat under his desk. The host sends each trader's current animation (ctTraderAnim, on change +
     to each new guest); CTraderAnimation::coop_set_remote_anim plays it. Test part `look` screenshots him at his desk.
   - Guest's NPC dialogs closing at once: the guest's Use on a living NPC also ran the NPC's scripted use callback on
     the host (ctUse -> U->use), which is written for db.actor and called stop_talk. ctUse now skips living NPCs (the
     talk request handles them). The talk test now presses Use first, like a player. Parts `talkstalker` (bunker guard,
     host far away) and `talkvillage` (rookie village stalker) pass; a dialog ends only on a goodbye phrase.
   - Helicopters: flown by scripts on the host only, so the guest's copy sat at its spawn (couldn't be seen or shot).
     The host sends each helicopter's position/heading, gun firing state, target and death (ctHeliPos, 20/s while it
     moves); the guest's copy glides there, fires the same bursts for show (its bullets send no hits - the host's
     bullets do the damage, as for NPC fire) and crashes when the host's is shot down. Guest bullets hitting it reach
     the host's copy like any hit. Part `heli` (-coop_test_heli): spawns one that attacks; seen: follows, fires, killed
     the guest (same death on both), shot down on both.
   - Helicopter rockets: the guest's copy no longer spawns its own; the host sends each launch (ctRocketLaunch: xform +
     velocity, before the launch event) so the guest's rocket flies the same way and explodes for show. Explosions in
     general (CExplosive::Explode): only the side where the explosive is local sends shrapnel hits - the other copy only
     shows it (was: both sent hits -> a guest took grenade/rocket shrapnel twice). Part `helirockets`: every rocket
     seen on the guest, guest damage only from the host's explosions. Log noise: 'UpdateEngine called, but
     false==getVisible()' for a few frames after a guest-side rocket explodes.
   FIXED 2026-11-29 (third batch; auto-tested, not seen in play yet):
   - NPC animations on the guest (ctNpcAnim): the host sends each stalker's 5 layers (script/global/head/torso/legs, by
     motion name) on change; CStalkerAnimationManager::coop_update_remote plays exactly those. Camp sitting/squatting,
     scripted poses and walking now show (were: standing / sliding).
   - Guest gets its own device_pda on join (no PDA item = flat 2D PDA). Map spots on the guest (no A-Life) placed by
     the client object (CMapLocation::Update); "actor_location" only for the local player.
   - Cyrillic player names (windows-1251; UTF-8 input converted; %XX in coop_names.ltx keys); Cyrillic keys type on a
     non-Russian Windows (DikToChar). rus coop_strings now windows-1251 (UTF-8 showed as garbage).
   - Guest kits follow the guest's KEY, not its name: kit id = "#" + SHA-256(key) (coop_kit_id); renaming keeps the
     kit; a name-filed kit from an older save moves to the id on first join under that name. Two guests from one PC at
     once: the second is filed by name. Harness: -GuestName / -RejoinName.
   - Window no longer forces focus / topmost while starting or loading (-focus_on_load = old behaviour). Borderless
     and widescreen were already there (window style 0 unless -draw_borders; UI kx scales any aspect; fov console).
   - Diagnostic: "gear: [wpn] aimed/lowered" when another player's zoom arrives (guest's aim looked wrong on the host:
     hip pose / sideways fire - cause not found yet; read the host log after the guest aims).
   FIXED 2026-11-29 (after the 1.0 release):
   - Another player's aim/fire pose: SMGs (animation_slot 8) and pump shotguns (9) are Gunslinger's first-person
     slots with no proper body poses; another player's body uses the rifle poses (slot 2) for them (ActorAnimation.cpp).
     Trace: -coop_trace logs "remote torso [id] -> [motion]". Not seen in play yet.
   - Host PDA news is relayed to guests again (2026-12-03, user).
     Co-op's own notices (joined/left, refusals) still show on each machine. M_COOP_NEWS id kept, unused.
   - Guest crash in physics sync (R_ASSERT in CPhysicItem::activate_physic_shell): waking a loose item now builds or
     re-activates its shell in place (coop_phys_wake), not the drop-from-hands path.
   - Sync gaps closed (2026-11-29, tested by hook logs, not seen in play): psy zones turn a guest's game volume down
     (eCoopFxSndVolume, back to normal when it leaves / on level unload); underwater screen + dive/underwater/surfacing
     sounds + drowning choke/heartbeat on the guest (coop_zones.water_fx; ended when it drowns); a guest's sleeping bag
     asks the host (ctSleepAsk, PDA notice "X wants to sleep" - time is shared, the host sleeps for all); burer gravi
     glow + wave drawn on every guest (mfxBurerGraviPrepare/mfxBurerGravi, visual only - the host hits). Pseudogiant
     step quake already ran on the guest (its monster copy's step manager). Test parts: devices (+ -coop_test_sleepask
     on the guest), zonehit, monsterfx.
   - Host crash when a guest left: guests' packets were handled on the net worker thread (seqFrameMT) and the leave
     path calls Lua (A-Life create -> can_save). xrServer::ProceedCoopNetEvents now runs on the main thread only
     (CLevel::OnFrame). Guest crash on a guest-led exit with a pt_move_if_reject path: the guest has no patrol paths.
   OPEN (not fixed):
   - (fixed 2026-11-29: npc-sync now also reads the rejoined guest's trace - no more false FROZEN after a rejoin.)
   - Test part `gear` fails on cooptest: "host's mp5 never ready (0)" - the host has no mp5 in that save (test data).
   - Test part `heli`: picks the save's own helicopter (stationary_pkm33774 in cooptest) instead of the spawned one.
   - Test part `trade` on the cooptalk save fails ("no item section [weapon]") - that save's guest kit has no weapon;
     on cooptest it passes.
   Intended: only the host saves (quicksaves included); the guest's kit/position is in <save>.coop.
   FIXED 2026-11-29 (fourth batch = `COOP_SYNC_AUDIT.md` items; auto-tested, not seen in play yet). Pattern: scripts run
   on the host only, so each thing a script does to `db.actor` is either repeated per guest by an edited loose script
   (`gamedata\scripts\*.script` overrides + `coop_zones.script`, Lua API `coop.guest_*`) or relayed by the engine:
   - Voices/sounds of NPCs + monsters (ctNpcSound), scripted 3D world sounds (ctWorldSound).
   - Zone damage (psy antenna, AES dead zone, ogsm psy zones) per guest + psy antenna screen effect per guest
     (`coop.guest_fx`); artefact overload burn per guest (guest reports its belt, `coop.guest_belt`); plague-zombie
     insects sting guests.
   - Teleports: a scripted move of the host takes guests within 25 m along; pads/zones move a guest who steps in.
   - Devices: deep water drowns guests (per-guest air), host's sleep restores guests' power (`coop.guest_condition`,
     ctCondDelta); the guest's engine runs the autodoctor rule itself (charges in its `coop_autodoc.ltx`).
   - HUD statics from host scripts (quest timers, story thoughts) shown on guests (ctHudStatic; personal ones denied).
   - Dialog consequences (hits, condition, teleports, screen effects) land on the TALKING guest
     (`coop_talk_acting_guest`); NPCs refuse an armed guest like the host's player (meet use_wpn).
   - Story scenes (input lock, hidden HUD, tutorials/dreams, scene effects, weapon hide): `coop_story_caller()` walks
     the Lua stack - story scripts relay to guests, personal ones (death, sleep, hints, knockdowns) don't (ctScene).
   - Monster special attacks aimed at a guest play on its machine (ctMonsterFx / `CBaseMonster::coop_play_fx`):
     controller tube/control/stamina, pseudogiant stomp, psy dog phantom, bloodsucker grab (was on the HOST), anti-aim
     + burer blow (guest's look dir from its torso angles: `CActor::coop_look_dir`), burer tele/shield, poltergeist.
   - Crash fix: a guest's stray destroy of a host object (psy dog phantom timing out there) is ignored, not R_ASSERT.
   - Fix: a stray `return` (dialog batch) had blocked every coop_relay_fx incl. blowout effects - removed.
   Test parts added: voices/wsound via trace, zonehit, artbelt, teleport, devices, hud, talkfx, scene, monsterfx,
   autodoc, talkarmed. Still open: see the bottom of COOP_SYNC_AUDIT.md rows 3/6/10.
10. DONE 2026-11-29 (after 1.0): **integrity checks** (COOP_TODO "Later"; test part `integrity`) - see COOP_TODO.
    Found by them: the server's weapon entity read 4 bytes of the 3-byte weapon state event (upstream; fixed).
    NET_Packet: reads past the end give zeros + `r_overflow`, position stays at the end (a save script copies a
    full 8 KB packet byte by byte until r_eof - clamping short of the end hung the load once). Protocol v5.
11. DONE 2026-11-29: **Russian / Ukrainian checked in game** (test part `lang` with `-Lang rus|ukr`; screenshots of each
    side's own render + the panel via `-coop_test_panelshot`): text, Ukrainian letters and panel widths are fine.
    Findings: this game has ONE language slot ("eng"); a Russian install has Russian text in text\eng. The co-op text
    now follows the game's real language (most game strings Cyrillic -> text\rus; + Ukrainian on a Ukrainian
    Windows; `-coop_lang_rus/-coop_lang_ukr` force it for tests). The locale archive (gamedata.db_xxlocale) is left out
    of the join files check, so players with the game in different languages can play together (it was refusing
    them as "other files"). The HUD "CO-OP HOST/GUEST" label is translated. This install has English text loose in
    gamedata\config\text\eng + later archives, so swapping the locale archive does NOT make it Russian - don't.
9. DONE (see 11) (user, 2026-11-29): **Russian and Ukrainian support**. Done (built, not tested in Russian):
   - `tools\make_strings.py` generates `gamedata\config\text\{eng,rus}\coop_strings.xml` and
     `rus\coop_strings_ukr.xml` (69 strings). CStringTable::Init loads them (string_table.cpp); Ukrainian replaces
     Russian when the game is in Russian and Windows' UI language is Ukrainian (the game has no Ukrainian text).
   - All co-op messages that cross the network are sent as `coop_msg(id, {args})` ("@id\x01arg..."; "@id" args are
     translated, "#section" = that item's name) and translated on the machine that shows them (coop_msg_render).
   - Panel/menu XML use ids; Lua uses game.translate_string.
   Still to do: Cyrillic player names (name_ok is ASCII-only; check the edit box input with a Russian layout, the .ltx
   key encoding in coop_names.ltx), test with the game in Russian (font has і/ї/є/ґ?), panel button widths in Russian.
9-orig. TODO (user, 2026-11-29): **Russian and Ukrainian support** (the secondary audience; other co-op mods broke on
   other languages' quirks).
   - Our text (panel, PDA messages, refusal reasons, notices) needs translations through the game's string tables
     instead of hard-coded English. The user speaks neither language: Claude writes the Russian and Ukrainian text
     (keep it plain and in the game's own terms; reuse the game's existing strings where one fits).
   - Player names must allow Cyrillic. `name_ok` only accepts ASCII letters and digits today, and names travel as
     single-byte text: check the game's code page (cp1251) and the .ltx files that store names.
   - Test on a Russian/Ukrainian Windows, or with the game set to Russian: number/decimal formats, file paths with
     Cyrillic (a user name in the path), keyboard layout in the panel's text boxes.
Then: user playtest of everything.
FIXED 2026-11-30: scripted one-shot particles now reach guests (ctNpcParticle): entity-action particles on NPCs
(script_entity.cpp - e.g. xr_effects.suicide's headshot) and particles_object:play_at_pos at a spot (script_particles.cpp
- e.g. the exploding zombie's blast). Looped ones are not relayed. Test part `suicide` (-coop_test_suicide: the stalker
nearest the guest runs xr_effects.suicide; the guest must log its headshot particle). xr_effects.suicide's shot sound
(weapons\walther_shoot) is missing from the game itself - silent on the host too.
Monolith "surrender then grenade" scene (Military, mil_monolith_man1-3, configs dumped to _appdata_\config with
`-coop_dump config\`): the last one lies wounded, a dialog gives mil_monolith_man_suicide -> suicider_grenade spawned +
"grenade_think" HUD static (relayed) -> hit_obj explodes it 21 s later -> he dies. A guest can run the dialog (coop talk);
its triggers on_actor_dist_le / hit_by_actor / killed_by_actor only see the HOST's player. Not played through in co-op.
Build note: this shell sets NoDefaultCurrentDirectoryInExePath - run build_engine.cmd by its full path.
Release 2026-11-30: user installs on a fresh OGSR, plays over the internet; README says so; Play Co-op.bat has no
-multi_instances (the engine's own restarts add it). The launcher stays (user: "bat file is fine").

FIXED 2026-11-30 (second script sweep, COOP_SYNC_AUDIT.md "Second sweep"): party-shared NPC relations (test part
`relations`), lamps + anomaly zones switched by scripts (ctLamps/ctZones, test part `lamps`), underground render flag on
the guest. Guest player features DONE the same day: coop_guest_player.script (29 OGSE player modules on the guest's own player;
engine hook in script_binder.cpp; test part `guestplayer`, run alone). Still host-only: cars, backpack, exo control,
repair kits. OPEN (user): test on an unmodded GA install (COOP_TODO Bugs).

Release layout (user, 2026-11-29: "way too convoluted" - keep it this simple): release\OGSR-GA-Coop-<ver>.zip =
bin_x64_coop\xrEngine.exe + the git-tracked gamedata files + release_src\"Play Co-op.bat" (copies the game's DLLs
from bin_x64 on first run, starts the game) + release_src\README-COOP.txt (short). No other launchers, no
fsgame_guest.ltx (the engine makes it), no Coop-Launch.ps1. The Start Coop*.bat files are dev tools, not shipped.
Release rule (user): nothing shipped may contain the user's Windows user name or personal paths (check PDBs, logs and
configs; engine screenshots are named ss_<user>_...). Testing: precise, only the parts being changed (`-Tests ...`), full run before commit.
Accepted as-is by the user: bodies land ~1-3 m apart per screen (snapping was tried and reverted).

## Steam join (2026-12-08, not yet tested between two Steam accounts)
- Engine: `xr_3da/NET_Server_Trash/NET_Steam.cpp` carries ENet's datagrams over ISteamNetworkingMessages (Steam relay);
  the co-op protocol is unchanged. `steam_api64.dll` (Valve redistributable, `engine/redist/`) is loaded at run time;
  deploy.sh and make_release.py ship it in `bin_x64_coop`.
- Join code `steam:<appid>:<steamid64>`. Host tries SoC 4500, CS 20510, CoP 41700, STALKER 2 1643320, then Spacewar 480;
  the guest must own the code's game. The main menu starts Steam (not with -coop_background); hosting then adds
  `-coop_steam <appid>`; the guest relaunches with `-coop_connect steam:...`. Panel: "Steam code" button (copies it).
  Rich presence `connect` = the code, so friends get Join Game / Invite in the Steam friends list (their co-op game
  must already be open; no Shift+Tab overlay, since Steam didn't launch the exe).
- One PC can't test the Steam hop (Steam refuses a self-connection). `-coop_steam_fake` swaps the hop for local UDP:
  `Coop-AutoTest.ps1 -HostExtra -coop_steam,0,-coop_steam_fake -GuestExtra -coop_steam_fake -Connect steam:480:1`
  (PASS incl. rejoin). The user owns SoC on Steam, so codes here are `steam:4500:...`.
- Still to do: a real test with a friend on another PC and Steam account.
