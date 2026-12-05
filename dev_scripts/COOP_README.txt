================================================================================
 OGSR GUNSLINGER ADDON - CO-OP (development build)
================================================================================

WHAT THIS IS
  A 2-player co-op project for the OGSR:GA campaign. Host-authoritative:
  the host's world is the real one, the guest receives a copy over the
  network (direct IP, UDP port 5445 by default).

  The co-op engine build lives in bin_x64_coop\ - your normal game in
  bin_x64\ is untouched and can always be played as before.

CURRENT STATUS  (Milestone 1 of 3)
  [done] Engine builds from source and runs the game (M0)
  [now ] Real network transport (ENet) under the engine's client/server
         layer, with a localhost self-test (M1)
  [next] Guest joins host's world and gets its own second actor (M2)
  [then] Campaign playability: shared level transitions, no pause,
         quest/script guards (M3)

  IMPORTANT: until M2 is finished, the guest instance connects and receives
  the host's world data, but does NOT yet get its own character and will not
  display the host's world correctly. Right now the two-instance mode is a
  DEVELOPMENT HARNESS, not a playable co-op session. The NetTest is the
  meaningful validation today.

--------------------------------------------------------------------------------
 THE LAUNCHERS (all in this folder; each game window gets its own log console)
--------------------------------------------------------------------------------

  Start Coop NetTest (self test).bat
      One instance. Its own client is routed through a real socket on
      127.0.0.1 instead of the in-memory shortcut. Fully automatic: it
      starts a new game on Cordon by itself. If the game loads in and
      plays normally, the network transport works.

  Start Coop (Host + Guest).bat
      Two instances on this PC.
      1) The HOST window opens first. YOU: start a New Game or load a save.
      2) The launcher watches for the host's port to open, then starts the
         GUEST automatically. The guest auto-starts its own game and
         connects during loading. Alt+Tab switches between the two
         fullscreen windows.

  Start Coop Host Only.bat
      Host for a friend on another PC. Start/load a game, tell your friend
      your IP (LAN, or a VPN address like Tailscale/Radmin for internet play).

  Start Coop Guest.bat
      Asks for the host's IP, then connects to it.

  PowerShell direct (more options):
      .\Coop-Launch.ps1 -Mode both|host|guest|nettest
                        [-HostAddress <ip>] [-Port <n>]
                        [-AutoStartHost] [-NoAutoStartGuest]

--------------------------------------------------------------------------------
 IN-GAME: WHAT TO DO
--------------------------------------------------------------------------------

  NETTEST (today's validation)
    - Do nothing: it loads a new game on Cordon by itself.
    - In the log console watch for, in order:
        "XRNET: listening on port [5445]"
        "XRNET: connecting to [127.0.0.1:5445]..." then "connected"
        "XRNET: peer [2] connected as [...]"
        "client : connection accepted - <OGSR coop: connected>"
        "- Game configuring : Finished"
        "* End of synchronization"
    - If the game then plays normally, M1 passes: every packet of the
      session went through a real UDP socket.

  HOST + GUEST (dev harness until M2 lands)
    - HOST window: start New Game or load your campaign save.
    - Guest launches itself once you are in-game; watch both log consoles:
        host:  "XRNET: peer [2] connected as [player]"
        guest: "XRNET: connected to [127.0.0.1:5445]"
    - Connection + world replication traffic is what is being tested here.
      Do not expect a playable second character yet (that is M2).

  TWO REAL PCs
    - Both PCs need the same game version and this same co-op build
      (copy the whole "OGSR Gunslinger Addon" folder, or at minimum
      bin_x64_coop\ and the launcher files).
    - Host: allow xrEngine.exe (bin_x64_coop) through Windows Firewall,
      UDP port 5445 inbound - Windows will prompt on first launch.
    - Internet play without port forwarding: both install Tailscale (or
      Radmin VPN), guest connects to the host's VPN IP.

--------------------------------------------------------------------------------
 FILES / FOLDERS THIS SETUP CREATES
--------------------------------------------------------------------------------
  bin_x64_coop\        the co-op engine build (self-built from source)
  fsgame_guest.ltx     guest profile config (auto-created on first launch)
  _appdata_guest_\     guest logs/saves/settings - separate from yours
  COOP_README.txt      this file

  Logs: _appdata_\logs\ (host), _appdata_guest_\logs\ (guest). The launcher
  opens a live console for each automatically.

  Engine source + co-op code: OGSR-Engine-main\ (transport module at
  ogsr_engine\xr_3da\NET_Server_Trash\NET_ENet.*)
================================================================================
