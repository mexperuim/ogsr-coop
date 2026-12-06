================================================================================
 OGSR GUNSLINGER ADDON - CO-OP 1.9.1
================================================================================

Play the OGSR Gunslinger Addon campaign with a friend over the internet:
one HOST, one GUEST. The world, story and saves are the host's; the guest
joins with its own character, inventory and health. Your normal
single-player game is not changed.


 INSTALL (both players)
 ----------------------
 1. Install OGSR Gunslinger Addon and run it once normally.
 2. Extract this zip into the game folder (the one with "bin_x64" and
    "gamedata"). Allow it to merge "gamedata".


 PLAY
 ----
 Both players run "Play Co-op.bat", then click "Co-op" in the main menu.

   HOST:  click "Host new game" (a fresh start) or "Host a save" (pick one of
          your saves). Tell your friend your address (see below).
   GUEST: type a name and the host's address, then click "Join".

 A password is optional; if the host sets one, the guest types the same one.


 CONNECTING OVER THE INTERNET
 ----------------------------
 The guest must reach the host on UDP port 5445. Pick one:

 - EASIEST: both install the same free virtual-LAN app (Tailscale, ZeroTier
   or Radmin VPN) and join the same network. The guest types the host's
   address shown in that app.
 - OR: the host forwards UDP port 5445 on their router to their PC, and
   the guest types the host's public IP (search "what is my IP").

 Allow the game through Windows Firewall when it asks (on the host).


 GOOD TO KNOW
 ------------
 - Only the host saves. The guest's things are kept with the host's save, so
   next time, host that save and the guest gets them back.
 - Both players travel together; the game doesn't pause in co-op.
 - A player died? The HOST loads a save (only the host can); both players
   come back as they were at that save.
 - In a car, the passenger can lean out of the window and shoot: press a
   weapon key (put the weapon away to sit back).
 - Quests, map markers and rewards are shared. Trade with the other player:
   look at them and press Use.
 - Both players need the same co-op version (1.9.1). English and Russian games
   can play together.
 - Mods that change the same scripts as co-op (see Uninstall) will conflict.
 - Guest left behind or stuck (after a story teleport or a cutscene)? Either
   player opens the console (~) and types: coop_regroup
 - Problems: send the log from the game folder's _appdata_\logs (host) or
   _appdata_guest_\logs (guest).


 UNINSTALL
 ---------
 Delete bin_x64_coop\, "Play Co-op.bat", README-COOP.txt, fsgame_guest.ltx,
 _appdata_guest_\, and in gamedata:
   config\coop_spawns.ltx, config\text\eng\coop_strings.xml,
   config\text\rus\coop_strings.xml, config\text\rus\coop_strings_ukr.xml,
   config\ui\ui_mm_coop.xml, config\ui\ui_mm_main.xml,
   scripts\bind_mteleport.script, scripts\coop_guest_player.script,
   scripts\coop_zones.script, scripts\coop_quests.script,
   scripts\dsh_monster_attack.script, scripts\inventory.script,
   scripts\ogse_sleep_mgr.script, scripts\ogse_water_restrictor.script,
   scripts\ogsm_effector.script, scripts\sr_aes_deadzone.script,
   scripts\sr_psy_antenna.script, scripts\sr_teleport.script,
   scripts\ui_coop_panel.script, scripts\ui_main_menu.script,
   scripts\ui_ogse_random_reward_choose_item.script,
   scripts\mob_death.script, scripts\sr_sound.script, scripts\xr_conditions.script,
   scripts\xr_death.script, scripts\xr_hit.script, scripts\xr_logic.script,
   scripts\xr_meet.script, sounds\coop\monolith_cry.ogg,
   meshes\actors\coop_use_animation.omf, meshes\actors\coop_props\
 Co-op saves still load in single-player.
================================================================================
