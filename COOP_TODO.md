# OGSR co-op — to-do

HANDOFF.md is the up-to-date list; this file only tracks the milestones.

## Decisions (user, 2026-12-08)
- Death stays as it is: the host reloads a save (no revive / respawn).
- The guest's armour bar is NOT missing (old note closed).
- The small shake for a guest in a moving car is acceptable (closed).
- Exoskeletons get an auto-test: put on and take off, both players.
- Steam join: under a STALKER game the host owns on Steam (SoC, Clear Sky, CoP, STALKER 2; maybe Spacewar last);
  the join code carries which one; the guest must own the same game. IP join stays.

## Now (M3)
- [x] **Guest can shoot** — loadout copied from host's weapons; guest hits NPCs, host and gets shot (confirmed 2026-11-23)
- [x] Host sees the guest's shots (weapon state events; auto-tested)
- [x] NPCs / monsters move on the guest (20 Hz multi-packet world updates + remote interpolation; auto-tested)
- [x] Items / physics objects move on the guest (2026-11-28; host-authoritative, rest pose matches exactly - auto-tested)
- [x] (done, in the 1.x releases) Shared level transitions (either player exits -> both travel)
- [x] No pause anywhere; saves made by the host only (2026-11-28: every pause request is skipped in a co-op level;
      guest save/load commands are refused with an on-screen message - auto-tested)
- [x] PDA messages sync (back 2026-12-03): host news/tips/NPC PDA messages and the PDA beep go to guests.
      Tasks and map marks sync on their own (quest sync).
- [x] Grenades sync (2026-12-04): thrown and under-barrel, either player; the host explodes them (damage once), both
      see them at the same spot. Test part `grenade`. Not yet seen in real play.

## Bugs
- [x] (DONE 2026-12-05: the game was reinstalled fresh after the 2026-12-04 wipe; every restore test ran on that clean
      install) (user 2026-11-30) **Test on an unmodded OGSR Gunslinger Addon.** The dev install is modded (weapon packs AA12 /
      Gauss / MP40 / TT33 in loose gamedata, S.G.C. texture archives, mods\ folder, OptiScaler in bin_x64). Every test
      so far ran on it. Needs a clean GA install (no clean installer or backup on this PC as of 2026-11-30 - only
      OGSR Pre-GA 1.0.11 and OGSR Rearmed, which are other builds): install GA fresh, extract the release zip, run the
      full autotest + a manual session.
- [x] (DONE 2026-11-28, test part `blowout` PASS 2026-12-05: weather, effects, sounds and damage reach the guest) **Emissions (blowouts) don't sync** (reported 2026-11-23) — blowouts are script-driven on the host; the guest
      runs no scripts, so it never gets the sky/weather change, effects, sounds or the damage. Likely fix: sync the
      host's weather + game time to the guest, and send blowout start/stop + damage as events.
- [ ] (LIMITATION, user 2026-12-03, accepted) A stalker reacts to one player aiming at it only while the other player
      is far away. Campfire stalkers never react to aiming (same in single-player).
- [x] (FIXED 2026-12-03: both sky frames' weathers are synced now) (minor, user 2026-12-03) Fog could differ: the host's dsh_cop_weather script sets fog/wind/sun shafts on top of the
      weather (e.g. 'veryfoggy' on load); co-op only sends the weather name. Visual only - no effect on sync or AI.
- [x] (MEASURED 2026-12-06, not reproduced) Bodies land in different spots per player (each machine ragdolls on its
      own; 1.5-3.2 m apart measured earlier). Kill runs (`fire` part, 3 bodies): the guest's body 0.07-0.12 m from the
      host's position; one body logged on both sides settled 0.07 m apart. Small sample - reopen if seen in play.

## Secondary
- [x] Guest picks up and drops world items (2026-11-28, auto-tested; host saves fine while the guest holds one).
      The guest's kit persists (2026-11-28, auto-tested): when it leaves, its items + money are recorded on the host
      (per guest name, written next to every host save as <save>.coop) and removed from the world; when it rejoins -
      same session, after a level change, or another day from that save - the same items come back (condition, rounds
      in the magazine and boxes, attachments, worn armour). First join = starter loadout. Health/condition: written, untested
- [x] Ammo type switch (Y) syncs: the other player sees the reload, same round type ends up loaded (auto-tested)
- [x] (done, in the 1.x releases) Quest sync (guest task list mirrors host, host picks the active one) + shared editable map markers
- [x] **Give / trade between players** (2026-11-28, auto-tested): inventory right-click "Give (one / stack) to co-op
      partner" within 10 m; Use key on the partner = trade request (both ask -> window opens for both). Trade window =
      your offer (items + typed money) vs the partner's; both Accept, the host swaps atomically; any change clears both
      accepts; closes past 15 m. Anything but quest items. Guest money is kept with its kit.
      Guests can also put items into stashes and bodies (xrMPE-style shared loot; not separately tested)

## Later
- [x] (DONE 2026-12-06, test part `ride` OK: shotgun out, view 0.52 m out of the window, shot fired, weapon away, host saw the lean) **Passengers can shoot from a vehicle and lean out of the window** (user 2026-12-05): a player riding as the
      passenger aims and fires their weapon from the seat, leaning out of the side window to do it.
      Plan (2026-12-05, not started): local passenger - a weapon slot key (1-6) sets CCar::m_coop_lean: allowWeapon()
      returns it (the engine's mounted-gun path then lets inventory keys and the weapon HUD work), SetWeaponHideState
      (INV_STATE_CAR, false), first-eye camera moved ~0.5 m out of the passenger window in CCar::cam_Update; putting
      the weapon away (or getting out) ends it. Keys are intercepted before coop_guest_car_key (ActorInput.cpp). Other
      player's screen - a passenger (m_coop_ride_car, not driver) with a weapon in hand is drawn ~0.35 m out of the
      window, turned to r_torso.yaw, torso aim cycle on the torso part over the seat pose (coop_ride_update). Shots
      already sync as normal weapon fire. Test part: extend `ride` (guest leans out and fires).
- [x] (DONE 2026-12-06: bread / sausage rebuilt - the food held close at the chest, three bites, checked in game) **More item-use animations seen by the other player** (user 2026-12-05). DONE: drinks show their own model
      (energy drink, beer, kefir, water, moonshine) in the vodka animation; pills (coagulant, psy-blocker,
      radioprotector, antidote: coop_pills_0, tube in the left hand); antirad = the injection (coop_medkit_0); items that
      are not food or medicine get no animation (they got the medkit one); standing drink / eat / bread animations
      (coop_drink_0 / coop_eat_0 / coop_bread_0: the campfire arm motion, left fist on the hip or holding the food at
      the belly instead of hanging); canned food (coop_canned_0: the can in the left hand, a spoon to the mouth); smoking
      (coop_smoke_0, the game's cigarette "sigaret"); the repair kit (coop_repair_0: the tool box in the left hand, the
      right hand works in it). LEFT (refine later): clips of eating bread / sausage (checked by log + Blender only).
- [x] (2026-12-06, 1.8 + after) Quest patches done: Duty capture (both players' gear), Kaligula + Bar arena (party,
      scaled), story teleports take every guest, trap artefacts, endings send guests back to the panel, kill zones
      hit guests too. (DONE 2026-12-06: zone triggers - a guest walking into a zone that waits for "the actor" starts it, unless the switch would kill / hurt / teleport / lock the player, then it stays host-only; test parts `zonetrigger` + `zoneunsafe` PASS. Anomalies hurt guests: part `anomaly` PASS.) BTR for Freedom DONE 2026-12-06: a guest in the quest BTR counts as the player in it, parts from either bag, the
      Barrier step measured from the guest; test part `btrquest` PASS (battery and Barrier steps not tested in-game). (DONE 2026-12-06: C-Consciousness "decline" by a guest no longer freezes the host's input; test part `decline` PASS.)
- [x] (DONE by 1.9: every quest on the list handled) **Quest patches (deferred by the user 2026-12-05, "later, with quests")**: the high-risk quests in
      QUEST_AUDIT.md (Duty capture, Kaligula/arena, Doctor knockout, Darkscape trap, Owner of the Dead City, endings,
      Yantar, BTR). (DONE 2026-12-05: Wolf's rescue quest "wear the bandit jacket" - the task step counts any player's coat, and each
      bandit's combat_ignore_cond checks the coat of the player he fights; test part `banditcoat` PASS.)
- [x] (done, in the 1.x releases) **Connection security**: encrypt the co-op traffic; a server password the host sets and the guest must enter to join
- [x] (2026-11-29, HANDOFF 8b) **Integrity checks**: detect corrupt / truncated / out-of-order packets and dropped connections and handle them
      cleanly (reject the packet, resync, or reconnect) instead of crashing or desyncing
- [x] (done, in the 1.x releases) **Custom player name** set before connecting; it is the player's unique ID in saves (the host files each guest's
      kit under it). Names are claimed: the host remembers every name that has joined (with its saves) and refuses a
      duplicate, online or not, so nobody can join under another player's name and take their kit. On first join the
      guest's game makes a random key (kept in a file on that PC) and sends it with the name; from then on the host only
      accepts that name with that key. Until then the guest is known by its
      Windows user name, so two guests both called e.g. "User" would share one kit
- [x] (done, in the 1.x releases) **Co-op panel** (like the MENACE co-op mod's): in-game UI to host / join (direct IP), a lobby
      showing connected players, and starting or continuing a co-op campaign — replaces the .bat launchers

## Done
- [x] M0 engine builds from source; M1 ENet transport; M2 guest joins with own actor
- [x] Both players visible to each other; guest stable through hits, physics splits, suit equips
- [x] Coop-AutoTest.ps1 (unattended host+guest run, report, screenshots)
- [x] Guest reload, intro skipped, saves during co-op load fine, guest leave/rejoin (incl. after a host save)
