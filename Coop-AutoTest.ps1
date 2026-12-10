<#
  OGSR co-op AUTO-TEST: unattended host + guest run with a pass/fail report.

  Stages (each waits on a log/process state; the timeout is only a watchdog that reports failure):
    1. HOST   launches with -coop_listen and auto-starts a game -> waits for "End of synchronization"
    2. GUEST  launches with -coop_connect 127.0.0.1             -> waits for "End of synchronization"
    3. SOAK   both run together for -SoakSec seconds, watching for crashes / disconnects
  Then both are closed and a report is printed + written to _appdata_\coop_autotest_last.txt.

  Examples:
    .\Coop-AutoTest.ps1                       # new game (Cordon), 60 s soak
    .\Coop-AutoTest.ps1 -Save cooptest        # load a save from _appdata_\savedgames (name without .sav)
    .\Coop-AutoTest.ps1 -SoakSec 180 -KeepRunning   # leave both games open afterwards
  Exit code: 0 = PASS, 1 = FAIL.
#>
param(
    [string]$Save = "cooptest",  # save name in _appdata_\savedgames (no .sav); "" = new game (has an intro cutscene)
    [int]$SoakSec = 60,
    [int]$StageTimeoutSec = 300,
    [int]$Port = 5445,
    [switch]$KeepRunning,
    [string]$ShotDir = "",       # if set: screenshot host + guest windows at the end of the soak into this folder
    [switch]$NoTile,             # full screen instead of host left / guest right at half width
    [switch]$MinimizeOthers,     # with -ShotDir: minimize every window first, so the game window is what gets captured
    [switch]$NoSaveCheck,        # skip stage 4 (host saves during the session; that save must load in single-player)
    [switch]$NoReconnect,        # skip the guest leave + rejoin stage
    [string]$GuestName = "",     # the guest joins under this name (-coop_name; ASCII)
    [string]$RejoinName = "",    # ... and rejoins under this one (its kit must follow its key, not its name)
    [string[]]$Tests = @(),      # test parts to run: fire, phys, rules, pickup, trade, ammo (default: all but ammo)
                                 # e.g. -Tests trade,ammo ; -Tests none = no feature hooks (stages/trace only)
    [string]$Only = "",          # old name for a single part (same as -Tests <part>)
    [string]$JumpTo = "",        # shared level change to this level (e.g. l01_escape) before the soak
    [ValidateSet("host", "guest")]
    [string]$JumpBy = "host",    # who triggers it
    [ValidateSet("", "eng", "rus", "ukr")]
    [string]$Lang = "",          # co-op text language for both sides this run (-coop_lang_rus / -coop_lang_ukr)
    [string[]]$HostExtra = @(),  # extra command-line switches for the host (e.g. -coop_car_20hz), to compare variants
    [string[]]$GuestExtra = @(), # ... and for the guest
    [string]$Quest = "",         # one quest test from gamedata\scripts\coop_qtest.script (part qt; Coop-QuestTests.ps1 runs them all)
    [string]$Connect = "127.0.0.1" # the guest joins this (an IP, or a Steam code steam:<appid>:<id>: then the host needs -HostExtra -coop_steam,<appid>)
)

$ErrorActionPreference = "Stop"
$Root = Split-Path -Parent $MyInvocation.MyCommand.Path
$Bin = Join-Path $Root "bin_x64_coop"
$Exe = Join-Path $Bin "xrEngine.exe"
# guest profile (own saves/logs/settings): the engine makes it on the first join from the Co-op panel; a fresh install
# has none yet - make it the same way (fsgame.ltx with _appdata_\ -> _appdata_guest_\, player settings copied once)
$fsGuest = Join-Path $Root "fsgame_guest.ltx"
if (-not (Test-Path $fsGuest)) {
    $t = [IO.File]::ReadAllText((Join-Path $Root "fsgame.ltx"), [Text.Encoding]::Default)
    [IO.File]::WriteAllText($fsGuest, $t.Replace('_appdata_\', '_appdata_guest_\'), [Text.Encoding]::Default)
}
$udGuest = Join-Path $Root "_appdata_guest_\user.ltx"
if (-not (Test-Path $udGuest) -and (Test-Path (Join-Path $Root "_appdata_\user.ltx"))) {
    New-Item -ItemType Directory -Force (Join-Path $Root "_appdata_guest_") | Out-Null
    Copy-Item (Join-Path $Root "_appdata_\user.ltx") $udGuest
}
$HostLogDir = Join-Path $Root "_appdata_\logs"
$GuestLogDir = Join-Path $Root "_appdata_guest_\logs"
$ReportFile = Join-Path $Root "_appdata_\coop_autotest_last.txt"

if ($Save) { $StartCmd = "server($Save/single/alife/load)client(localhost)" }
else       { $StartCmd = "server(all/single/alife/new)client(localhost)" }
$portArgs = @(); if ($Port -ne 5445) { $portArgs = @("-coop_port", "$Port") }
$tileHost = @("-coop_background"); $tileGuest = @("-coop_background")  # test windows open behind whatever the user is doing
if (-not $NoTile) { $tileHost += @("-coop_tile", "left"); $tileGuest += @("-coop_tile", "right") }
$saveArgs = @(); if (-not $NoSaveCheck) { $saveArgs = @("-coop_test_save") }
# ---- test parts. Each part = an engine hook (host and/or guest) + a report check; unselected parts don't run and
# don't count toward PASS. Stages (save-load, rejoin, level jump) have their own switches.
$AllParts = [ordered]@{
    fire   = @{ Host = @();                   Guest = @("-coop_test_fire") }    # guest bot shoots + reloads
    artbelt = @{ Host = @("-coop_test_artbelt"); Guest = @("-coop_test_artbelt") } # host gives the guest over-the-limit artefacts, guest wears them: it must get burned
    teleport = @{ Host = @("-coop_test_teleport"); Guest = @() } # host: a script moves the host 20 m - the guest next to it must come along
    hud = @{ Host = @("-coop_test_hud"); Guest = @() } # host: a script shows a shared message (guest must show it) and a personal one (must not)
    scene = @{ Host = @("-coop_test_scene"); Guest = @() } # host: a story scene locks/hides/flashes every guest, then ends; a personal lock stays on the host
    monsterfx = @{ Host = @("-coop_test_monsterfx"); Guest = @() } # host: spawns a controller/pseudogiant/bloodsucker, aims each special attack at the guest (its machine plays them)
    autodoc = @{ Host = @("-coop_test_autodoc"); Guest = @("-coop_test_autodoc") } # host gives the guest an autodoctor + cartridge, then hurts it: the guests autodoctor must heal it
    devices = @{ Host = @("-coop_test_devices"); Guest = @("-coop_test_sleepask") } # host: pretend deep water drains the guest's air (it then drowns, with the underwater screen/sounds), one sleep restores its power; guest asks the host to sleep
    lang   = @{ Host = @("-coop_test_shot"); Guest = @("-coop_test_shot") } # with -Lang: co-op notices come out in that language (no raw ids); each side screenshots its own render
    integrity = @{ Host = @("-coop_test_integrity"); Guest = @("-coop_test_integrity") } # truncated message each way (logged, ignored); guest replays a reliable message (host drops it, it reconnects)
    suicide = @{ Host = @("-coop_test_suicide"); Guest = @() } # host: the stalker nearest the guest runs the game's suicide effect (Monolith scenes): guest must see its headshot particle
    relations = @{ Host = @("-coop_test_relations"); Guest = @() } # host: a quest makes an NPC hostile to the host's player - it must be hostile to the guest too (shared party relations)
    lamps = @{ Host = @("-coop_test_lamps"); Guest = @() } # host: a script switches a lamp off and on - the guest follows both
    guestplayer = @{ Host = @(); Guest = @("-coop_test_guestplayer") } # RUN ALONE (trade/pickup parts move its items). guest: its own player features run - quick slot key eats an item with its use animation, night vision key
    debug = @{ Host = @("-coop_debug_run", "spawn+medkit+2;money+1000;pos"); Guest = @("-coop_debug_run", "spawn+bread+1") } # debug menu commands: the host's run; a guest's is refused (guest cheats off)
    debugguest = @{ Host = @("-coop_debug_run", "guests+on"); Guest = @("-coop_debug_run", "spawn+bread+2;money+500;heal;tp+host") } # the host allows guest cheats: the guest's commands run on the host for it
    debugmenu = @{ Host = @("-coop_debug_run", "menu+ak"); Guest = @("-coop_debug_run", "menu+bread") } # the F8 window opens on both, lists items, screenshots itself
    f8 = @{ Host = @("-coop_test_f8"); Guest = @("-coop_test_f8") } # F8 pressed through the real input path: the debug menu opens and stays open, F8 again closes it
    mouseturn = @{ Host = @("-coop_test_mouseturn", "-coop_test_mouseturn_fast", "-coop_test_mouseturn_shots", "-coop_no_bg_cap", "-coop_debug_run", "spawn+wpn_toz34;slot+2"); Guest = @("-coop_test_mouseturn", "-coop_test_mouseturn_fast", "-coop_test_mouseturn_shots", "-coop_no_bg_cap", "-coop_debug_run", "held") } # the same fast mouse turning on both, same shotgun, uncapped (engine input path): gun-vs-view lines + 25 frames each in screenshots\coop_turn_*
    turn = @{ Host = @(); Guest = @("-coop_test_turn") } # the guest turns its view slowly for 30 s; read the "frame pacing" lines of both logs (user: turning stutters on the guest)
    sleep = @{ Host = @("-coop_test_lua", "sleep"); Guest = @("-coop_test_sleep") } # the host sleeps 3 h: the guest's clock follows and its need for sleep goes DOWN (it slept too)
    stash = @{ Host = @(); Guest = @("-coop_test_stash") } # guest: sets a backpack down, opens it (host keeps what is inside), puts an item in and takes it out; the empty backpack comes back
    car = @{ Host = @("-coop_test_car"); Guest = @("-coop_test_car") } # host: a car appears and is shoved - the guest must see it move to the same place
    ride = @{ Host = @("-coop_test_ride"); Guest = @("-coop_test_ride") } # guest gets into a car as the passenger, the host pushes it: the guest rides along (and is seated on the host), then gets out
    # script-only parts (-coop_test_lua <name> -> coop_zones.test_<name>, which logs "test <name>: PASS|FAIL ...")
    ambient = @{ Host = @("-coop_test_lua", "ambient"); Guest = @() } # host: a guest walks into a zone sound's zone alone - it must hear the sound
    loopfx = @{ Host = @("-coop_test_lua", "loopfx"); Guest = @() } # host: a script starts, moves and stops a looped effect - the guest follows all three
    drive  = @{ Host = @("-coop_test_lua", "drive"); Guest = @("-coop_test_drive") } # guest gets into a car nobody drives: it gets the wheel, starts it, drives 4 s, brakes, gets out
    hostride = @{ Host = @("-coop_test_lua", "drive", "-coop_test_hostride"); Guest = @("-coop_test_drive") } # guest drives; the host gets in as its passenger, takes the wheel when the guest gets out
    hostdrive = @{ Host = @("-coop_test_lua", "drive", "-coop_test_hostfirst", "-coop_test_hostdrive"); Guest = @("-coop_test_hostfirst", "-coop_test_hostdrive") } # hostfirst, then the host drives ~25 s with the guest along: the guest logs every jump of its view
    hostfirst = @{ Host = @("-coop_test_lua", "drive", "-coop_test_hostfirst"); Guest = @("-coop_test_hostfirst") } # the host gets into a car first, then the guest presses Use beside it: guest in as the passenger, the car not taken by the host's character on the guest, seats on opposite sides
    npcview = @{ Host = @(); Guest = @() } # guest's copies of NPCs: traders animate from the start (not only after "hello"), stalkers hold what they hold on the host (run with -Save "day 1. 07-10. cordon" for the trader)
    meetcheck = @{ Host = @("-coop_test_lua", "meetcheck"); Guest = @() } # host: lists nearby stalkers' relation to the host and whether their meet scheme is on (diagnostic)
    aimreact = @{ Host = @("-coop_test_lua", "aimreact"); Guest = @() } # host aims at a neutral stalker: its meet logic switches to the weapon warning
    aimguest = @{ Host = @("-coop_test_lua", "aimguest"); Guest = @("-coop_test_draw") } # the guest stands in front of a neutral stalker, the host far away: its meet logic picks the guest and warns about the weapon
    hostawayold = @{ Host = @("-coop_test_lua", "hostaway", "-coop_no_viewer_sched"); Guest = @() } # same, with the old scheduling (to compare; expected to show jumps)
    grenade = @{ Host = @("-coop_test_lua", "grenade", "-coop_test_throw", "-coop_trace"); Guest = @("-coop_test_throw") } # both players throw a grenade and fire a launcher; read the explosion lines in both logs (also sends a PDA message)
    hostjump = @{ Host = @("-coop_test_lua", "hostjump"); Guest = @() } # the host jumps ~250 m: NPCs there come online on both games (logs "slow spawn here" per spawn over 15 ms)
    martyr = @{ Host = @("-coop_test_lua", "martyr"); Guest = @() } # a wounded Monolith soldier cries "Monolith!" and blows his grenade when the guest walks up
    invuse = @{ Host = @("-coop_test_lua", "invuse"); Guest = @("-coop_test_invuse") }
    bolt = @{ Host = @("-coop_test_lua", "invuse", "-coop_test_bolt"); Guest = @("-coop_trace") } # the host throws its bolt twice, facing the guest; the guest logs the bolt states + the host's torso animations
    invbread = @{ Host = @("-coop_test_lua", "invuse", "-coop_test_invuse_give", "bread"); Guest = @("-coop_test_invuse", "-coop_test_invuse_use", "bread") } # same, eating bread
    invenergy = @{ Host = @("-coop_test_lua", "invuse", "-coop_test_invuse_give", "energy_drink"); Guest = @("-coop_test_invuse", "-coop_test_invuse_use", "energy_drink") } # same, an energy drink (its own can, held like the bottle)
    invpills = @{ Host = @("-coop_test_lua", "invuse", "-coop_test_invuse_give", "dix"); Guest = @("-coop_test_invuse", "-coop_test_invuse_use", "dix") } # same, pills (coop_pills_0)
    invantirad = @{ Host = @("-coop_test_lua", "invuse", "-coop_test_invuse_give", "antirad"); Guest = @("-coop_test_invuse", "-coop_test_invuse_use", "antirad") } # same, antirad (injection, coop_medkit_0)
    invcanned = @{ Host = @("-coop_test_lua", "invuse", "-coop_test_invuse_give", "conserva"); Guest = @("-coop_test_invuse", "-coop_test_invuse_use", "conserva") } # same, canned food (coop_canned_0: can + spoon)
    invsmoke = @{ Host = @("-coop_test_lua", "invuse", "-coop_test_invuse_give", "sigaret"); Guest = @("-coop_test_invuse", "-coop_test_invuse_use", "sigaret") } # same, a cigarette (coop_smoke_0)
    invrepair = @{ Host = @("-coop_test_lua", "invuse", "-coop_test_invuse_give", "repair_kit"); Guest = @("-coop_test_invuse", "-coop_test_invuse_use", "repair_kit") } # same, a repair kit (coop_repair_0)
    invpda = @{ Host = @("-coop_test_lua", "invuse"); Guest = @("-coop_test_pda") } # the guest opens its PDA, then puts it away: the host sees it hold the PDA (coop_pda_0) and stop
    invguitar = @{ Host = @("-coop_test_lua", "invuse", "-coop_test_invuse_give", "guitar_f"); Guest = @("-coop_test_invuse", "-coop_test_invuse_use", "guitar_f", "-coop_test_invuse_stop") } # the guest plays the guitar (coop_guitar_0), then draws its rifle: the loop stops
    invharmonica = @{ Host = @("-coop_test_lua", "invuse", "-coop_test_invuse_give", "harmonica_f"); Guest = @("-coop_test_invuse", "-coop_test_invuse_use", "harmonica_f", "-coop_test_invuse_stop") } # same, the harmonica (coop_harmonica_0)
    dutycapture = @{ Host = @("-coop_test_lua", "dutycapture"); Guest = @("-coop_test_takesect", "klondaik_flash_2_fake") } # run with -JumpTo l05_bar: the guest picks up the Duty fake flash drive 30 m from the host; the host is captured, the guest taken along, both players' gear taken and given back
    dutyreturn  = @{ Host = @("-coop_test_lua", "dutyreturn"); Guest = @("-coop_test_talk", "-coop_test_talk_name", "major", "-coop_test_talk_pick", "major_items_dialog") } # run with -JumpTo l05_bar: both players' gear taken, save + load, the guest asks the Major for it back; each gets exactly its own
    banditcheat = @{ Host = @("-coop_test_lua", "banditcheat"); Guest = @() } # Cordon: the diplomatic bandit-coat task starts and both players get the coat (crashed the host in 1.6)
    scenetp     = @{ Host = @("-coop_test_lua", "scenetp"); Guest = @("-coop_test_takesect", "af_mayatnik") } # run with -JumpTo l03_agroprom: a far guest picks up the trap artefact (-> host bag), then the Doctor knockout teleport takes it along
    bararena    = @{ Host = @("-coop_test_lua", "bararena"); Guest = @() } # run with -JumpTo l05_bar: an arena fight (4 boars) with a far guest - it fights too (banned items held), 2 extra boars, each gets its own gear back
    ending      = @{ Host = @("-coop_test_lua", "ending"); Guest = @() } # an ending disconnects the host: the guest goes back to its panel ("the host's game ended"), no reconnect attempts
    killzone    = @{ Host = @("-coop_test_lua", "killzone"); Guest = @() } # run with -JumpTo l13_generators_ogse: a guest in the warlab exit fire (freeplay) dies like the host would
    zonetrigger = @{ Host = @("-coop_test_lua", "zonetrigger"); Guest = @() } # a zone waiting for "the actor" switches when only a guest walks in (safe zones only; ones that act on the player stay host-only)
    zoneunsafe  = @{ Host = @("-coop_test_lua", "zoneunsafe"); Guest = @() } # run with -JumpTo l13_generators_ogse: the zone switches that kill "the actor" are found host-only (a guest walking in must not kill the host)
    anomaly     = @{ Host = @("-coop_test_lua", "anomaly"); Guest = @() } # the guest is put into the nearest damaging anomaly (host far away): it must be hurt, the host not
    forcedtalk  = @{ Host = @("-coop_test_lua", "forcedtalk"); Guest = @() } # a stalker that starts the talk itself meets the guest (host far away): the talk opens for the guest, the host is not pulled in
    btrquest    = @{ Host = @("-coop_test_lua", "btrquest"); Guest = @("-coop_test_drive") } # BTR for Freedom: a guest in the quest BTR (host outside) counts as sitting in it, its control module is used from the guest bag
    decline     = @{ Host = @("-coop_test_lua", "decline", "-coop_test_no_changers"); Guest = @() } # run with -JumpTo l12u_control_monolith: a guest declines the C-Consciousness; the host keeps its input, the teleport takes the guest along
    arena       = @{ Host = @("-coop_test_lua", "arena"); Guest = @() } # run with -JumpTo l05_bar: Kaligula's arena - the host fights alone (guest stays out), then a guest fights (only its bag boxed, host not moved, gear back on af_ray)
    deathload   = @{ Host = @("-coop_test_lua", "deathload"); Guest = @() } # host saves, dies, loads the last save: the guest must follow and both play on
    guestdeath  = @{ Host = @("-coop_test_lua", "guestdeath"); Guest = @("-coop_test_deadload") } # host saves; the guest is shot dead and presses "load last save" (must stay dead); the host loads: the guest comes back alive with its saved kit
    focus       = @{ Host = @("-coop_test_focus"); Guest = @("-coop_test_focus") } # focus messages count (a script sends them, see tools): sound must survive losing and regaining focus
    traderfar   = @{ Host = @("-coop_test_lua", "traderfar"); Guest = @() } # guest by Sidorovich, host far outside: his animation must keep changing on the guest
    invmedkit = @{ Host = @("-coop_test_lua", "invuse", "-coop_test_invuse_give", "medkit"); Guest = @("-coop_test_invuse", "-coop_test_invuse_use", "medkit") } # same, a medkit
    invbandage = @{ Host = @("-coop_test_lua", "invuse", "-coop_test_invuse_give", "bandage"); Guest = @("-coop_test_invuse", "-coop_test_invuse_use", "bandage") } # same, a bandage
    invsausage = @{ Host = @("-coop_test_lua", "invuse", "-coop_test_invuse_give", "kolbasa"); Guest = @("-coop_test_invuse", "-coop_test_invuse_use", "kolbasa") } # same, eating sausage # the guest drinks from its open inventory (crash 2026-12-05: exo button module)
    exofit = @{ Host = @("-coop_test_lua", "exofit"); Guest = @("-coop_test_exofit") } # the guest fits an exoskeleton onto its outfit (its own player scripts)
    banditcoat = @{ Host = @("-coop_test_lua", "banditcoat"); Guest = @("-coop_test_wear", "bandit_plash") } # the guest wears the bandit coat: Wolf's task step counts it; a bandit fighting the guest ignores him, one fighting the host (no coat) does not
    medkit = @{ Host = @("-coop_test_lua", "medkit"); Guest = @("-coop_test_talk", "-coop_test_talk_medkit") } # the guest gives a wounded loner a medkit from its own bag
    martyrrun = @{ Host = @("-coop_test_lua", "martyrrun"); Guest = @() } # the same, but the guest runs off when the pin is pulled: unhurt
    knifeslot = @{ Host = @("-coop_test_lua", "knifeslot", "-coop_test_knifeslot"); Guest = @() } # a PM is moved into the knife slot (pistol configs slot = 0, 1)
    regroup = @{ Host = @("-coop_test_lua", "regroup"); Guest = @("-coop_test_regroup") } # guest far away: its coop_regroup, then the host's, bring it back next to the host
    radiation = @{ Host = @("-coop_test_lua", "radiation"); Guest = @() } # host: the guest stands in a radioactive zone; its radiation must rise
    radhost = @{ Host = @("-coop_test_lua", "radhost"); Guest = @() } # host stands in the radioactive zone: the single-player radiation rate
    blowouthide = @{ Host = @("-coop_test_lua", "blowout", "-coop_test_blowout_hide"); Guest = @() } # the host shelters in a hideout, the guest steps in (shelter icon on) then out: it must still be hurt
    blowout = @{ Host = @("-coop_test_lua", "blowout"); Guest = @() } # host: a blowout starts now; both players stand outside; the guest must be hurt (fx relay counted in the report)
    hostaway = @{ Host = @("-coop_test_lua", "hostaway"); Guest = @() } # host goes 180-400 m away: NPCs near the guest must still move smoothly there (no jumps over 0.5 m per update)
    story  = @{ Host = @("-coop_test_lua", "story"); Guest = @() } # host: a guest's kill/hit counts as the player's, NPC "sees/near the actor" counts the guest
    zonehit = @{ Host = @("-coop_test_zonehit"); Guest = @() } # host: zone helper script hurts the guest every 5 s (guest hp drops)
    fireaimed = @{ Host = @();                Guest = @("-coop_test_fire", "-coop_test_fire_aimed") } # same, each burst aimed down the sights (host log: "aimed")
    phys   = @{ Host = @("-coop_test_phys");  Guest = @() }                     # host shoves items; rest pose on guest
    rules  = @{ Host = @("-coop_test_rules"); Guest = @("-coop_test_rules") }   # no pause, guest can't save
    questpickup = @{ Host = @("-coop_test_questpickup"); Guest = @("-coop_test_questpickup") } # guest picks up quest items -> host's bag; a vodka stays with the guest
    pickup = @{ Host = @("-coop_test_pickup"); Guest = @("-coop_test_pickup") } # guest picks up / drops a vodka
    trade  = @{ Host = @("-coop_test_trade"); Guest = @("-coop_test_trade") }   # give items/money, trade window
    ammo   = @{ Host = @("-coop_test_ammo");  Guest = @("-coop_test_ammo") }    # guest switches round type (Y)
    hostammo = @{ Host = @("-coop_test_hostammo"); Guest = @("-coop_test_hostammo") } # host switches round type (Y)
    gear   = @{ Host = @("-coop_test_gear");  Guest = @("-coop_test_gear") }    # holo sight, laser, flashlights, head torches
    cond   = @{ Host = @();                   Guest = @("-coop_test_cond") }    # guest health/radiation kept across rejoin (needs rejoin)
    talkfx = @{ Host = @("-coop_test_talkfx"); Guest = @("-coop_test_talk") } # guest talks; each dialog step hurts the actor + plays an effect: the guest gets them, not the host
    talkarmed = @{ Host = @("-coop_test_armed"); Guest = @("-coop_test_talk", "-coop_test_armed") } # guest asks to talk with a weapon out: the NPC may refuse ("put your weapon away")
    talk   = @{ Host = @();                   Guest = @("-coop_test_talk") }    # guest opens a dialog with the nearest NPC
    talkstalker = @{ Host = @("-coop_test_host_away"); Guest = @("-coop_test_talk", "-coop_test_talk_stalker") } # same, with the nearest stalker (not a trader)
    talkvillage = @{ Host = @();              Guest = @("-coop_test_talk", "-coop_test_talk_stalker", "-coop_test_talk_village", "-coop_test_talk_generic") } # same, with a rookie village stalker (host stays put)
    heli   = @{ Host = @("-coop_test_heli");   Guest = @() } # host spawns a helicopter that circles + shoots at the guest, then is shot down
    helirockets = @{ Host = @("-coop_test_heli", "-coop_test_heli_rockets"); Guest = @() } # same, rockets only, aimed 8 m beside the guest
    npctrade = @{ Host = @("-coop_test_npctrade"); Guest = @("-coop_test_talk", "-coop_test_npctrade") } # guest buys + sells with the trader (-Save cooptalk)
    reward = @{ Host = @("-coop_test_reward"); Guest = @("-coop_test_reward") } # turn-in rewards to both + guest's reward picker (-Save cooptalk)
    rewardview = @{ Host = @("-coop_test_reward"); Guest = @("-coop_test_reward_view") } # same, but the guest's picker stays open to look at (-KeepRunning)
    look   = @{ Host = @("-coop_test_look_trader"); Guest = @("-coop_test_look_trader") } # guest steps up to the nearest trader and looks at it (with -ShotDir)
    outfit = @{ Host = @("-coop_test_outfit"); Guest = @("-coop_test_outfit") }  # guest puts on an outfit: both machines show its model
    marks  = @{ Host = @("-coop_test_marks"); Guest = @("-coop_test_marks") }  # shared map markers: add / rename / remove both ways
    names  = @{ Host = @(); Guest = @("-coop_name", "Tester_One") }  # guest joins under its own name (claimed with its key). NOTE: saves that name as the guest's default (coop_identity.ltx)
    qt     = @{ Host = @("-coop_test_lua", "qt", "-coop_test_god"); Guest = @("-coop_test_god") }               # one quest test (-Quest <id>, coop_qtest.script): the guest does the quest step, the quest moves on; the guest PDA mirrors it
    quest  = @{ Host = @("-coop_test_quest"); Guest = @() }                    # host gets + finishes a 2-step quest; guest's PDA mirrors it
}
if ($Only) { $Tests = @($Only) }
if ($Quest -and (-not $Tests -or $Tests.Count -eq 0)) { $Tests = @("qt") }
if (-not $Tests -or $Tests.Count -eq 0) { $Tests = @("fire", "phys", "rules", "pickup", "trade", "quest") }  # ammo: run alone, the fire bot interrupts its reload
$Tests = @($Tests | ForEach-Object { $_ -split ',' } | ForEach-Object { $_.Trim().ToLower() } | Where-Object { $_ -and $_ -ne "none" })
foreach ($t in $Tests) { if (-not $AllParts.Contains($t)) { throw "unknown test part '$t' (parts: $($AllParts.Keys -join ', '))" } }
$saveArgs += @("-coop_trace"); $tileGuest += @("-coop_trace")
foreach ($t in $Tests) { $saveArgs += $AllParts[$t].Host; $tileGuest += $AllParts[$t].Guest }
if ($Tests -contains "qt") { if (-not $Quest) { throw "part qt needs -Quest <id>" }; $saveArgs += @("-coop_qtest", $Quest) }
if (@($Tests | Where-Object { $_ -in "fire", "fireaimed", "ammo", "guestplayer", "stash" }).Count) { $saveArgs += "-coop_test_kit" }  # parts that need the guest to carry a gun + food: a guest with none (a save where the host carries none) gets a rifle, ammo, bread once
if ($GuestName) { $tileGuest += @("-coop_name", $GuestName) }
$saveArgs += $HostExtra; $tileGuest += $GuestExtra
Write-Host "[autotest] parts     : $(if ($Tests.Count) { $Tests -join ', ' } else { 'none' })"
if ($JumpTo) { if ($JumpBy -eq "host") { $saveArgs += @("-coop_test_jump", $JumpTo) } else { $tileGuest += @("-coop_test_jump_guest", $JumpTo) } }
$TestSave = Join-Path $Root "_appdata_\savedgames\coop_autotest.sav"

# ---------------------------------------------------------------- helpers
function Read-Shared([string]$Path) {
    # the game keeps its log open for writing
    $fs = [IO.File]::Open($Path, 'Open', 'Read', 'ReadWrite')
    try { (New-Object IO.StreamReader($fs)).ReadToEnd() } finally { $fs.Dispose() }
}
function Find-NewLog([string]$Dir, [datetime]$Since) {
    Get-ChildItem $Dir -Filter *.log -ErrorAction SilentlyContinue |
        Where-Object { $_.CreationTime -gt $Since } | Sort-Object CreationTime -Descending | Select-Object -First 1
}
function Stop-Coop {
    Get-Process xrEngine -ErrorAction SilentlyContinue | Where-Object { $_.Path -eq $Exe } |
        ForEach-Object { try { Stop-Process -Id $_.Id -Force -ErrorAction Stop } catch {} }
    # the engine's crash handler opens the log in Notepad
    Get-Process notepad, notepad++ -ErrorAction SilentlyContinue | Where-Object { $_.MainWindowTitle -match 'xray_.*\.log' } |
        ForEach-Object { try { Stop-Process -Id $_.Id -Force -ErrorAction Stop } catch {} }
}
function Save-WindowShot($Proc, [string]$File) {
    $File = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($File)  # .NET resolves relative paths against another folder
    # brings the game window to the front, then grabs its screen rectangle
    if (-not ("CoopShot" -as [type])) {
        Add-Type -ReferencedAssemblies System.Drawing @'
using System; using System.Runtime.InteropServices; using System.Drawing;
public static class CoopShot {
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int L, T, R, B; }
  [DllImport("user32.dll")] static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] static extern bool ShowWindow(IntPtr h, int c);
  [DllImport("user32.dll")] static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] static extern void SwitchToThisWindow(IntPtr h, bool altTab);
  public static void Front(IntPtr h) { ShowWindow(h, 9); SwitchToThisWindow(h, true); SetForegroundWindow(h); }
  public static void Grab(IntPtr h, string file) {
    RECT r; GetWindowRect(h, out r);
    using (var b = new Bitmap(r.R - r.L, r.B - r.T)) {
      using (var g = Graphics.FromImage(b)) g.CopyFromScreen(r.L, r.T, 0, 0, b.Size);
      b.Save(file, System.Drawing.Imaging.ImageFormat.Png);
    }
  }
}
'@
    }
    $Proc.Refresh(); $h = $Proc.MainWindowHandle
    if ($h -eq [IntPtr]::Zero) { return "no window" }
    if ($MinimizeOthers) { (New-Object -ComObject Shell.Application).MinimizeAll(); Start-Sleep -Milliseconds 800 }
    [CoopShot]::Front($h); Start-Sleep -Milliseconds 2500
    [CoopShot]::Grab($h, $File); return $File
}
$CrashPattern ='FATAL ERROR|Unhandled exception stack trace|\[LogStackTrace\]'

# Waits until $Done appears in the side's log. Fails on crash text, process exit, or watchdog timeout.
function Wait-Stage($Side, [string]$Done, [int]$TimeoutSec) {
    $t0 = Get-Date
    while ($true) {
        if (-not $Side.Log) { $Side.Log = Find-NewLog $Side.LogDir $Side.Since }
        if ($Side.Log) {
            $txt = Read-Shared $Side.Log.FullName
            if ($txt -match $CrashPattern) { return "CRASH" }
            if ($Done -and $txt -match [regex]::Escape($Done)) { return "OK" }
        }
        if ($Side.Proc.HasExited) { Start-Sleep 2; return "EXITED" }
        if (((Get-Date) - $t0).TotalSeconds -gt $TimeoutSec) { return "TIMEOUT" }
        Start-Sleep -Milliseconds 700
    }
}

function Get-Summary($Side) {
    $out = New-Object Collections.Generic.List[string]
    if (-not $Side.Log) { $out.Add("  (no log file was created)"); return $out }
    $out.Add("  log: $($Side.Log.FullName)")
    $lines = (Read-Shared $Side.Log.FullName) -split "`r?`n"

    # error block
    $err = $lines | Where-Object { $_ -match '^\[error\]|^\s*\[ABORT\]|LUA error|SCRIPT ERROR|lua_pcall_failed' } | Select-Object -First 12
    if ($err) { $out.Add("  -- error:"); $err | ForEach-Object { $out.Add("     " + $_.Trim()) } }

    # stack: function + file:line, project frames only, first 10
    $frames = $lines | Where-Object { $_ -match '^! Module: .*Fun: \[(.+?)\].*File-->Line: \[(.+?)\]' -and $_ -notmatch 'stacktrace_collector|xrDebugNew|BuildStackTrace|LogStackTrace' } |
        ForEach-Object { if ($_ -match 'Fun: \[(.+?)\].*File-->Line: \[(.+?)-->(\d+)\]') { "     {0}  ({1}:{2})" -f $matches[1], (Split-Path $matches[2] -Leaf), $matches[3] } } |
        Select-Object -First 10
    if ($frames) { $out.Add("  -- stack (top first):"); $frames | ForEach-Object { $out.Add($_) } }

    # co-op milestones
    $coop = $lines | Where-Object { $_ -match 'XRNET|COOP|End of synchronization|connection accepted' -and $_ -notmatch '^! Module' } | Select-Object -Last 14
    if ($coop) { $out.Add("  -- co-op trace:"); $coop | ForEach-Object { $out.Add("     " + ($_ -replace '^\[[^\]]+\] \[\d+\] ', '')) } }

    # whole-log sweep: warning/error lines grouped with digits normalised
    $warn = $lines | Where-Object { $_ -match '^\[[^\]]+\] \[\d+\] (!|~)' -and $_ -notmatch 'Unknown command|is too slow' } |
        ForEach-Object { ($_ -replace '^\[[^\]]+\] \[\d+\] ', '') -replace '\d+', '#' } |
        Group-Object | Sort-Object Count -Descending | Select-Object -First 8
    if ($warn) { $out.Add("  -- warning sweep (count x line):"); $warn | ForEach-Object { $out.Add(("     {0,4} x {1}" -f $_.Count, $_.Name.Substring(0, [Math]::Min(150, $_.Name.Length)))) } }
    return $out
}

# ---------------------------------------------------------------- run
if (-not (Test-Path $Exe)) { Write-Host "[!] Not found: $Exe" -ForegroundColor Red; exit 1 }
if ($Save -and -not (Test-Path (Join-Path $Root "_appdata_\savedgames\$Save.sav"))) {
    Write-Host "[!] Save not found: _appdata_\savedgames\$Save.sav" -ForegroundColor Red; exit 1
}
Stop-Coop; Start-Sleep 1
New-Item -ItemType Directory -Force $GuestLogDir | Out-Null

$scenario = $(if ($Save) { "load '$Save'" } else { "new game" })
$result = [ordered]@{ Host = "not run"; Guest = "not run"; Soak = "not run"; Env = "n/a"; Relay = "n/a" }
$t = Get-Date
Write-Host "[autotest] $($t.ToString('HH:mm:ss'))  scenario: $scenario, soak ${SoakSec}s" -ForegroundColor Cyan

# -Lang: the co-op text in that language on both sides (the game itself stays as installed)
if ($Lang -in "rus", "ukr") { $saveArgs += @("-coop_lang_$Lang"); $tileGuest += @("-coop_lang_$Lang") }
$H = @{ Name = "HOST"; LogDir = $HostLogDir; Since = (Get-Date).AddSeconds(-1); Log = $null }
$script:IdSaved = $null
if ($Tests -contains "names" -or $GuestName -or $RejoinName) { $idf0 = Join-Path $Root "_appdata_guest_\coop_identity.ltx"; if (Test-Path $idf0) { $script:IdSaved = Get-Content $idf0 -Raw } }
$H.Proc = Start-Process -FilePath $Exe -WorkingDirectory $Bin -PassThru -ArgumentList (@("-multi_instances", "-coop_listen") + $portArgs + $tileHost + $saveArgs + @("-start", $StartCmd))
$result.Host = Wait-Stage $H "End of synchronization" $StageTimeoutSec
Write-Host "[autotest] host load : $($result.Host)"

$G = @{ Name = "GUEST"; LogDir = $GuestLogDir; Since = (Get-Date).AddSeconds(-1); Log = $null; Proc = $null }
if ($result.Host -eq "OK") {
    $script:GuestArgList = @("-multi_instances", "-fsltx", "fsgame_guest.ltx", "-coop_connect", $Connect) + $portArgs + $tileGuest + @("-start", "server(all/single/alife/new)client(localhost)")
    $G.Proc = Start-Process -FilePath $Exe -WorkingDirectory $Bin -PassThru -ArgumentList $script:GuestArgList
    $result.Guest = Wait-Stage $G "End of synchronization" $StageTimeoutSec
    Write-Host "[autotest] guest join: $($result.Guest)"
}

# shared level change: both logs must reach a second "End of synchronization" (= loaded the new level)
$result.Jump = "skipped"
if ($JumpTo -and $result.Guest -eq "OK") {
    $t0 = Get-Date; $result.Jump = "TIMEOUT"
    while (((Get-Date) - $t0).TotalSeconds -lt 360) {
        $hTxt = Read-Shared $H.Log.FullName; $gTxt = Read-Shared $G.Log.FullName
        if ($hTxt -match $CrashPattern -or $H.Proc.HasExited) { $result.Jump = "HOST CRASH"; break }
        if ($gTxt -match $CrashPattern -or $G.Proc.HasExited) { $result.Jump = "GUEST CRASH"; break }
        $hn = ([regex]::Matches($hTxt, 'End of synchronization')).Count; $gn = ([regex]::Matches($gTxt, 'End of synchronization')).Count
        if ($hn -ge 2 -and $gn -ge 2) {
            $lvl = [regex]::Matches($gTxt, 'COOP: host level is \[([^\]]+)\]') | Select-Object -Last 1
            $result.Jump = "OK (by $JumpBy, guest now on $($lvl.Groups[1].Value))"; break
        }
        Start-Sleep 1
    }
    Write-Host "[autotest] level-jump: $($result.Jump)"
}

if ($result.Guest -eq "OK" -and $result.Jump -notmatch 'CRASH|TIMEOUT') {
    $t0 = Get-Date; $result.Soak = "OK"
    $discBefore = ([regex]::Matches((Read-Shared $H.Log.FullName), 'XRNET: peer \[\d+\] disconnected')).Count
    while (((Get-Date) - $t0).TotalSeconds -lt $SoakSec) {
        foreach ($s in $H, $G) {
            if ((Read-Shared $s.Log.FullName) -match $CrashPattern) { $result.Soak = "$($s.Name) CRASH" }
            elseif ($s.Proc.HasExited) { $result.Soak = "$($s.Name) EXITED" }
        }
        # only disconnects during the soak count (a level change legitimately drops + re-adds the guest before it;
        # the integrity part drops it on purpose - its own check makes sure the guest comes back)
        if ($Tests -notcontains "integrity" -and $Tests -notcontains "deathload" -and $Tests -notcontains "guestdeath" -and $Tests -notcontains "dutyreturn" -and $Tests -notcontains "ending" -and $Tests -notcontains "killzone" -and ([regex]::Matches((Read-Shared $H.Log.FullName), 'XRNET: peer \[\d+\] disconnected')).Count -gt $discBefore) { if ($result.Soak -eq "OK") { $result.Soak = "GUEST DISCONNECTED" } }
        if ($result.Soak -ne "OK") { break }
        # a quest test is over once it says so (and the guest had a few seconds to get the last task update)
        if ($Tests -contains "qt") { if ($null -eq $qtDone) { if ((Read-Shared $H.Log.FullName) -match 'test qt: (PASS|FAIL)') { $qtDone = Get-Date } } elseif (((Get-Date) - $qtDone).TotalSeconds -ge 5) { break } }
        Start-Sleep 2
    }
    Write-Host "[autotest] soak      : $($result.Soak)"
}

$shots = @()
if ($ShotDir) {
    New-Item -ItemType Directory -Force $ShotDir | Out-Null
    foreach ($s in $H, $G) {
        if ($s.Proc -and -not $s.Proc.HasExited) {
            $r = Save-WindowShot $s.Proc (Join-Path $ShotDir ("coop_{0}.png" -f $s.Name.ToLower()))
            $shots += "$($s.Name): $r"; Write-Host "[autotest] screenshot $($s.Name): $r"
        }
    }
}

$runStart = $t

# reconnect: guest leaves -> host must remove its actor and keep running -> a new guest joins again
$result.Reconnect = "skipped"; $result.Kit = "n/a"; $result.Cond = "n/a"
if (-not $NoReconnect -and $result.Soak -eq "OK") {
    $guestArgs = $script:GuestArgList | Where-Object { $_ -notin "-coop_test_fire", "-coop_test_trade", "-coop_test_ammo", "-coop_test_cond" }
    if ($RejoinName) {
        $ga = @(); $skip = $false
        foreach ($a in $guestArgs) { if ($skip) { $skip = $false; continue }; if ($a -eq "-coop_name") { $skip = $true; continue }; $ga += $a }
        $guestArgs = $ga + @("-coop_name", $RejoinName)
    }
    Stop-Process -Id $G.Proc.Id -Force
    $t0 = Get-Date; $left = $false
    while (((Get-Date) - $t0).TotalSeconds -lt 60) {
        $hTxt = Read-Shared $H.Log.FullName
        if ($hTxt -match $CrashPattern -or $H.Proc.HasExited) { break }
        if ($hTxt -match 'COOP: guest \[[^\]]*\] left - removing') { $left = $true; break }
        Start-Sleep -Milliseconds 700
    }
    if (-not $left) { $result.Reconnect = $(if ($H.Proc.HasExited -or ((Read-Shared $H.Log.FullName) -match $CrashPattern)) { "HOST CRASHED ON LEAVE" } else { "GUEST NOT REMOVED" }) }
    else {
        Start-Sleep 3
        $G2 = @{ Name = "GUEST-REJOIN"; LogDir = $GuestLogDir; Since = (Get-Date).AddSeconds(-1); Log = $null }
        $G2.Proc = Start-Process -FilePath $Exe -WorkingDirectory $Bin -PassThru -ArgumentList $guestArgs
        $rj = Wait-Stage $G2 "End of synchronization" $StageTimeoutSec
        if ($rj -eq "OK") {
            Start-Sleep 15
            if ((Read-Shared $H.Log.FullName) -match $CrashPattern -or $H.Proc.HasExited) { $rj = "HOST CRASH AFTER REJOIN" }
            elseif ((Read-Shared $G2.Log.FullName) -match $CrashPattern -or $G2.Proc.HasExited) { $rj = "GUEST CRASH AFTER REJOIN" }
        }
        $result.Reconnect = $(if ($rj -eq "OK") { "OK" } else { "REJOIN $rj" })
        # the guest gets back exactly what it carried when it left (coop_kit.cpp): last kit line before vs the kit after the rejoin
        if ($rj -eq "OK") {
            $before = @([regex]::Matches((Read-Shared $G.Log.FullName), 'COOP kit: guest carries: ([^\r\n]*)'))
            $after = @([regex]::Matches((Read-Shared $G2.Log.FullName), 'COOP kit: guest carries: ([^\r\n]*)'))
            $b = if ($before.Count) { $before[-1].Groups[1].Value.Trim() } else { "" }
            # the kit as handed back: a line after the rejoin that matches (the last line can be later than a
            # death - a dead player drops the gun in its hands - or a pickup test); else the first line after the rejoin
            $al = @($after | ForEach-Object { $_.Groups[1].Value.Trim() })
            $a = if ($al -contains $b) { $b } elseif ($al.Count) { $al[0] } else { "" }
            $result.Kit = $(if (-not $b) { "NOT RUN" } elseif ($a -eq $b) { "OK" } else { "MISMATCH" }) + " (left with $(($b -split ' ').Count - 2) items + money $(($b -split '\| ')[-1]); back with $(($a -split ' ').Count - 2) items + money $(($a -split '\| ')[-1]))"
            # killed after the rejoin (the camp the combat test shot at fires back) before the kit could be read: a dead player
            # drops the gun in its hands, so the host's own record decides - what it handed back vs what it recorded
            if ($result.Kit -match '^MISMATCH') {
                $ht = Read-Shared $H.Log.FullName
                $rs = [regex]::Matches($ht, 'COOP kit: restored \[[^\]]*\]: (\d+) items, (\d+) RU')
                if ($rs.Count) {
                    $last = $rs[$rs.Count - 1]
                    $rec = [regex]::Matches($ht.Substring(0, $last.Index), 'COOP kit: recorded \[[^\]]*\]: (\d+) items, (\d+) RU')
                    $died = $ht.Substring($last.Index) -match 'COOP: guest \[[^\]]*\] \(\d+\) died'
                    if ($died -and $rec.Count -and $rec[$rec.Count - 1].Groups[1].Value -eq $last.Groups[1].Value -and $rec[$rec.Count - 1].Groups[2].Value -eq $last.Groups[2].Value) {
                        $result.Kit = "OK (guest killed after the rejoin; the host handed back $($last.Groups[1].Value) of $($last.Groups[1].Value) recorded items + money $($last.Groups[2].Value))"
                    }
                }
            }
            if ($result.Kit -match '^MISMATCH') { $result.Kit += "`n    before: $b`n    after : $a" }
            Write-Host "[autotest] guest kit : $($result.Kit)"
            # guest condition (-coop_test_cond): the guest's real health/radiation (COOP_ENV trace) just before it left
            # must come back after the rejoin (first trace after "condition restored")
            $gT1 = Read-Shared $G.Log.FullName; $gT2 = Read-Shared $G2.Log.FullName
            if ($gT1 -match 'test cond: guest sets') {
                $lastBefore = [regex]::Matches($gT1, 'COOP_ENV [^\r\n]* hp=([\d.]+) rad=([\d.]+)')
                $ri = $gT2.IndexOf('condition restored')
                $bh = $lastBefore[$lastBefore.Count - 1].Groups[1].Value; $br = $lastBefore[$lastBefore.Count - 1].Groups[2].Value
                # the restore lands over the next update(s): any trace after it with both values back counts
                $firstAfter = $null
                if ($ri -ge 0) {
                    foreach ($m in [regex]::Matches($gT2.Substring($ri), 'COOP_ENV [^\r\n]* hp=([\d.]+) rad=([\d.]+)')) {
                        $firstAfter = $m
                        if ([math]::Abs([double]$bh - [double]$m.Groups[1].Value) -le 0.05 -and [math]::Abs([double]$br - [double]$m.Groups[2].Value) -le 0.05) { break }
                    }
                }
                $ok = $firstAfter -and [math]::Abs([double]$bh - [double]$firstAfter.Groups[1].Value) -le 0.05 -and
                      [math]::Abs([double]$br - [double]$firstAfter.Groups[2].Value) -le 0.05
                $result.Cond = $(if ($ok) { "OK" } else { "BROKEN" }) + " (left with health $bh rad $br; after rejoin $(if ($firstAfter) { "health $($firstAfter.Groups[1].Value) rad $($firstAfter.Groups[2].Value)" } else { 'nothing restored' }))"
                Write-Host "[autotest] condition : $($result.Cond)"
            }
        }
    }
    Write-Host "[autotest] reconnect : $($result.Reconnect)"
}

# weather + game time (-coop_trace COOP_ENV): each guest session's last env line must match the host's line logged
# closest to it in wall-clock time (the host keeps running while the guest rejoins)
function Get-EnvTrace([string]$Path) {
    $rx = '\[(\d\d)\.(\d\d)\.(\d\d) (\d\d):(\d\d):(\d\d)\.(\d+)\][^\r\n]*COOP_ENV t=\d+ time=(\d+):(\d+) weather=(\S+) wfx=(\S+)(?: hp=\S+ rad=\S+ next=(\S+) fog=([\d.]+),([\d.]+))?'
    @([regex]::Matches((Read-Shared $Path), $rx) | ForEach-Object { $g = $_.Groups
        [pscustomobject]@{ At = (New-Object DateTime (2000 + [int]$g[3].Value), ([int]$g[2].Value), ([int]$g[1].Value), ([int]$g[4].Value), ([int]$g[5].Value), ([int]$g[6].Value)); Min = [int]$g[8].Value * 60 + [int]$g[9].Value; Clock = "$($g[8].Value):$($g[9].Value)"; Weather = $g[10].Value; Wfx = $g[11].Value; Next = $g[12].Value; Fog = $(if ($g[13].Success) { [double]$g[13].Value } else { $null }) } })
}
if ($result.Guest -eq "OK" -and $H.Log) {
    $hEnv = Get-EnvTrace $H.Log.FullName
    $parts = @(); $bad = $false
    foreach ($gs in @($G, $G2)) {
        if (-not $gs -or -not $gs.Log) { continue }
        $gEnv = Get-EnvTrace $gs.Log.FullName
        if (-not $gEnv.Count -or -not $hEnv.Count) { $parts += "$($gs.Name): NO TRACE"; continue }
        $ge = $gEnv[$gEnv.Count - 1]
        # (the host's weather can change between the two lines: a host line within 6 s that matches counts - the
        # guest gets the change in its next update)
        $near = @($hEnv | Where-Object { [Math]::Abs(($_.At - $ge.At).TotalSeconds) -le 6 -and $_.Weather -eq $ge.Weather -and $_.Wfx -eq $ge.Wfx })
        $he = if ($near.Count) { $near | Sort-Object { [Math]::Abs(($_.At - $ge.At).TotalSeconds) } | Select-Object -First 1 } else { $hEnv | Sort-Object { [Math]::Abs(($_.At - $ge.At).TotalSeconds) } | Select-Object -First 1 }
        $dm = [Math]::Abs($he.Min - $ge.Min); if ($dm -gt 720) { $dm = 1440 - $dm }
        $issues = @()
        if ($he.Weather -ne $ge.Weather) { $issues += "weather" }
        if ($he.Wfx -ne $ge.Wfx) { $issues += "wfx" }
        if ($dm -gt 15) { $issues += "time" }
        # the sky blends to the same next weather, and the fog is about the same (they were logged up to 2.5 s apart)
        if ($he.Next -and $ge.Next -and $he.Next -ne $ge.Next) { $issues += "next weather" }
        if ($he.Fog -ne $null -and $ge.Fog -ne $null -and [Math]::Abs($he.Fog - $ge.Fog) -gt [Math]::Max(15, 0.1 * $he.Fog)) { $issues += "fog" }
        if ($issues.Count) { $bad = $true }
        $parts += "$($gs.Name): $(if ($issues.Count) { 'MISMATCH ' + ($issues -join '+') } else { 'OK' }) (host $($he.Clock) $($he.Weather) next $($he.Next) fog $($he.Fog) wfx $($he.Wfx) | guest $($ge.Clock) $($ge.Weather) next $($ge.Next) fog $($ge.Fog) wfx $($ge.Wfx))"
    }
    $result.Env = $(if ($bad) { "MISMATCH" } elseif ($parts.Count) { "OK" } else { "NO TRACE" }) + " | " + ($parts -join " | ")
    Write-Host "[autotest] env       : $($result.Env)"
}

# blowout / scripted fx relay: what the host sent vs what the first guest session received (informational)
if ($result.Guest -eq "OK" -and $H.Log -and $G.Log) {
    $hT = Read-Shared $H.Log.FullName; $gT = Read-Shared $G.Log.FullName
    $result.Relay = "fx sent $(([regex]::Matches($hT, 'COOP: fx -> guest')).Count) / got $(([regex]::Matches($gT, 'COOP: fx <- host')).Count); blowout wave hits on guest $(([regex]::Matches($hT, 'blowout wave hits guest')).Count)"
    Write-Host "[autotest] relay     : $($result.Relay)"
}

# physics objects (-coop_test_phys shoves one near the host every 15 s): where each came to rest on the guest vs the host
$result.Phys = "n/a"
if ($result.Guest -eq "OK" -and $H.Log -and $G.Log) {
    $shoves = ([regex]::Matches((Read-Shared $H.Log.FullName), 'COOP: test shove')).Count
    $hRest = ([regex]::Matches((Read-Shared $H.Log.FullName), 'COOP_REST host')).Count
    # only until a player dies: after that the host must load a save, and what the dead player dropped lands its own way
    $gT = Read-Shared $G.Log.FullName; $dm = [regex]::Match($gT, 'died\. Load a save'); if ($dm.Success) { $gT = $gT.Substring(0, $dm.Index) }
    $gaps = @([regex]::Matches($gT, 'COOP_REST guest [^\r\n]* gap=([\d.]+)') | ForEach-Object { [double]$_.Groups[1].Value })
    $worst = if ($gaps.Count) { ($gaps | Measure-Object -Maximum).Maximum } else { -1 }
    $verdict = if ($shoves -eq 0) { "NOTHING TO SHOVE" } elseif ($gaps.Count -eq 0) { "NOT SYNCED" } elseif ($worst -gt 0.5) { "DRIFT" } else { "OK" }
    $result.Phys = "$verdict (shoves $shoves, host rests $hRest, guest checked $($gaps.Count), worst gap ${worst}m)"
    Write-Host "[autotest] physics   : $($result.Phys)"
}

# co-op rules (-coop_test_rules): the host's pause request must be skipped, the guest's save refused (no file written)
$result.Rules = "n/a"
if ($result.Guest -eq "OK" -and $H.Log -and $G.Log) {
    $paused = (Read-Shared $H.Log.FullName) -match 'COOP: pause \[coop_test_rules\] skipped'
    $refused = (Read-Shared $G.Log.FullName) -match 'COOP: guest tried to save'
    $file = Test-Path (Join-Path $Root "_appdata_guest_\savedgames\coop_guest_must_not_save.sav")
    $result.Rules = $(if ($paused -and $refused -and -not $file) { "OK" } elseif (-not $paused -and -not $refused) { "NOT RUN" } else { "BROKEN" }) + " (host pause skipped: $paused, guest save refused: $refused, guest save file: $file)"
    Write-Host "[autotest] rules     : $($result.Rules)"
}

# guest pickup/drop (-coop_test_pickup): host drops a vodka at the guest; guest picks it up and drops it again
# quest items a guest picks up go to the host (the host drives the quests); a vodka stays with the guest
# F8: on each side the menu opened once (and stayed open: no close before the second press) and closed once
$result.F8 = "n/a"
if ($Tests -contains "f8" -and $H.Log) {
    $parts = @()
    foreach ($side in @(@("host", $H), @("guest", $G))) {
        $txt = if ($side[1].Log) { Read-Shared $side[1].Log.FullName } else { "" }
        $o = ([regex]::Matches($txt, 'COOP debug: menu opened')).Count; $c = ([regex]::Matches($txt, 'COOP debug: menu closed')).Count
        $parts += "$($side[0]) opened $o closed $c"
    }
    $result.F8 = $(if (($parts | Where-Object { $_ -notmatch 'opened 1 closed 1' }).Count -eq 0) { "OK" } else { "BROKEN" }) + " ($($parts -join '; '))"
    Write-Host "[autotest] f8       : $($result.F8)"
}
$result.QuestPickup = "n/a"
if ($Tests -contains "questpickup" -and $H.Log) {
    $hT = Read-Shared $H.Log.FullName
    $got = @{}; foreach ($m in [regex]::Matches($hT, 'test questpickup: \[(\w+)\] -> ([\w ]+)')) { $got[$m.Groups[1].Value] = $m.Groups[2].Value.Trim() }
    $want = @{ chinook_wheel = "host"; box_amm_1 = "host"; cherep_svd = "host"; dynamite = "host"; vodka = "guest" }
    $bad = @($want.Keys | Where-Object { $got[$_] -ne $want[$_] } | ForEach-Object { "$_ in $($got[$_]) (want $($want[$_]))" })
    $result.QuestPickup = $(if ($got.Count -eq 0) { "NOT RUN" } elseif ($bad.Count -eq 0) { "OK" } else { "BROKEN" }) + " ($(($got.Keys | Sort-Object | ForEach-Object { "$_=$($got[$_])" }) -join ', '))"
    Write-Host "[autotest] q-pickup : $($result.QuestPickup)"
}
$result.Pickup = "n/a"
if ($result.Guest -eq "OK" -and $H.Log -and $G.Log) {
    $gT = Read-Shared $G.Log.FullName; $hT = Read-Shared $H.Log.FullName
    $steps = @()
    if ($hT -match 'test pickup: host dropped') { $steps += "dropped-by-host" }
    if ($gT -match 'is in the guest''s inventory') { $steps += "guest-has-it" }
    if ($hT -match 'host sees \[vodka\] id\[\d+\] in the guest''s inventory') { $steps += "host-sees-it" }
    if ($gT -match 'dropped back into the world') { $steps += "guest-dropped" }
    $fail = [regex]::Match($gT, '! COOP: test pickup: [^\r\n]*').Value
    $result.Pickup = $(if ($steps.Count -eq 4) { "OK" } elseif ($steps.Count -eq 0) { "NOT RUN" } else { "BROKEN" }) + " ($($steps -join ' > '))$(if ($fail) { ' ' + $fail })"
    Write-Host "[autotest] pickup    : $($result.Pickup)"
}

# give/trade between players (-coop_test_trade): host gives vodka + 500 RU, guest gives an ammo box back, then
# a trade-window swap (guest: vodka + 200 RU, host: bread)
$result.Trade = "n/a"
if ($result.Guest -eq "OK" -and $H.Log -and $G.Log) {
    $gT = Read-Shared $G.Log.FullName; $hT = Read-Shared $H.Log.FullName
    $steps = @()
    if ($gT -match 'test trade: guest got \[kolbasa\] id\[\d+\] local=1') { $steps += "give-item" }
    if ($gT -match 'test trade: guest money (\d+)' -and [int]$Matches[1] -ge 500) { $steps += "give-money" }
    if ($gT -match 'guest ammo box now with the host' -and $hT -match 'host has ammo box id\[\d+\] local=1') { $steps += "give-back" }
    if ($hT -match 'COOP trade: opened' -and $gT -match 'test trade: window open') { $steps += "window" }
    if ($hT -match 'COOP trade: done') { $steps += "swap" }
    if ($gT -match 'guest result: bread got local=1, kolbasa gone' -and $hT -match 'host result: kolbasa back local=1, bread gone') { $steps += "items-right" }
    $fail = [regex]::Match($hT + $gT, '! COOP[: ]+(test )?trade[^\r\n]*').Value
    # one of each kind players share reached the guest and is driven by it (local=1):
    # 3 medkits (given as one + a stack of 2), repair kit, armour, a weapon
    $kinds = [ordered]@{ "medkit" = 3; "repair_kit" = 1; "novice_outfit" = 1; "wpn_" = 1 }
    $missing = @()
    foreach ($k in $kinds.Keys) {
        $n = ([regex]::Matches($gT, "guest received \[$k[^\]]*\] id\[\d+\] local=1")).Count
        if ($n -lt $kinds[$k]) { $missing += "$k $n/$($kinds[$k])" }
    }
    if ($missing.Count -eq 0) { $steps += "kinds" } elseif ($steps.Count) { $fail += " missing: $($missing -join ', ')" }
    $result.Trade = $(if ($steps.Count -eq 7) { "OK" } elseif ($steps.Count -eq 0) { "NOT RUN" } else { "BROKEN" }) + " ($($steps -join ' > '))$(if ($fail) { ' ' + $fail })"
    Write-Host "[autotest] trade     : $($result.Trade)"
}

# ammo switch (-coop_test_ammo): the guest presses Y (next round type); the host must see the reload and end up with
# the same round type loaded in its copy of the weapon
$result.Ammo = "n/a"
if ($result.Guest -eq "OK" -and $H.Log -and $G.Log) {
    $gT = Read-Shared $G.Log.FullName; $hT = Read-Shared $H.Log.FullName
    $am_g = [regex]::Match($gT, "test ammo: guest's \[([^\]]+)\] id\[(\d+)\] has \[([^\]]+)\] loaded")
    $am_h = [regex]::Match($hT, "test ammo: host's copy of \[[^\]]+\] id\[(\d+)\] has \[([^\]]+)\] loaded")
    $seen = $hT -match 'remote weapon \[[^\]]+\] id\[\d+\] reloads \(loaded \d+, next \d+\)'
    $result.Ammo = $(if (-not ($gT -match 'test ammo: guest switches')) { "NOT RUN" } elseif ($seen -and $am_g.Success -and $am_h.Success -and $am_g.Groups[3].Value -eq $am_h.Groups[2].Value) { "OK" } else { "BROKEN" }) +
        " (host saw reload: $seen; guest loaded $($am_g.Groups[3].Value), host's copy $($am_h.Groups[2].Value))"
    Write-Host "[autotest] ammo      : $($result.Ammo)"
}
# host ammo switch (-coop_test_hostammo): the host presses Y; the guest must see the reload and its copy of the host's
# weapon must end up with the round type the host has loaded
$result.HostAmmo = "n/a"
if ($result.Guest -eq "OK" -and $H.Log -and $G.Log) {
    $gT = Read-Shared $G.Log.FullName; $hT = Read-Shared $H.Log.FullName
    $ha_h = [regex]::Matches($hT, "test hostammo: host's \[[^\]]+\] id\[(\d+)\] has \[([^\]]+)\] loaded")
    $ha_g = [regex]::Matches($gT, "test hostammo: guest's copy of the host's \[[^\]]+\] id\[(\d+)\] has \[([^\]]+)\] loaded")
    $seen = $gT -match 'remote weapon \[[^\]]+\] id\[\d+\] reloads'
    $hl = $(if ($ha_h.Count) { $ha_h[$ha_h.Count - 1].Groups[2].Value } else { "" })
    $gl = $(if ($ha_g.Count) { $ha_g[$ha_g.Count - 1].Groups[2].Value } else { "" })
    $result.HostAmmo = $(if (-not ($hT -match 'test hostammo: host switches')) { "NOT RUN" } elseif ($seen -and $hl -and $hl -eq $gl) { "OK" } else { "BROKEN" }) +
        " (guest saw reload: $seen; host loaded $hl, guest's copy $gl)"
    Write-Host "[autotest] hostammo  : $($result.HostAmmo)"
}
# gear (-coop_test_gear): host attaches a holo sight to its MP5 and switches laser + weapon flashlight on; both switch
# their head torch on. The guest's copy of the host's MP5 must end with the host's final flags; each side must see the
# other's torch go on.
$result.Gear = "n/a"
if ($result.Guest -eq "OK" -and $H.Log -and $G.Log) {
    $gT = Read-Shared $G.Log.FullName; $hT = Read-Shared $H.Log.FullName
    $fin = [regex]::Match($hT, "test gear: host's final \[([^\]]+)\] id\[(\d+)\] flags ([0-9a-f]+)")
    $gflags = ""
    if ($fin.Success) {
        $m = [regex]::Matches($gT, "gear: \[[^\]]+\] id\[$($fin.Groups[2].Value)\] flags [0-9a-f]+ -> ([0-9a-f]+)")
        if ($m.Count) { $gflags = $m[$m.Count - 1].Groups[1].Value }
        elseif ($gT -match "other player \[[^\]]+\] takes \[$([regex]::Escape($fin.Groups[1].Value))\] id\[$($fin.Groups[2].Value)\]") { $gflags = "(spawned with them)" }
    }
    $hTorch = $hT -match 'gear: torch \[[^\]]+\] id\[\d+\] on'   # host saw the guest's torch
    $gTorch = $gT -match 'gear: torch \[[^\]]+\] id\[\d+\] on'   # guest saw the host's torch
    $att = $(if ($hT -match "host puts \[[^\]]+\] on \[[^\]]+\] id\[\d+\]: ok") { "ok" } else { "no" })
    $gAtt = $gT -match "guest now carries \[wpn_mp5_eotech\]"     # the guest's own attach, done by the host
    $result.Gear = $(if (-not $fin.Success) { "NOT RUN" } elseif ($gflags -eq $fin.Groups[3].Value -and $hTorch -and $gTorch -and $gAtt) { "OK" } else { "BROKEN" }) +
        " (host sight off+on: $att; guest attach: $gAtt; host's $($fin.Groups[1].Value) flags $($fin.Groups[3].Value), guest's copy $gflags; torch seen by host: $hTorch, by guest: $gTorch)"
    Write-Host "[autotest] gear      : $($result.Gear)"
}

# talk (-coop_test_talk): the guest steps up to the nearest trader and talks; the host runs the dialog. The guest's
# window must open with choices and NPC lines, picks must get answers, and the dialog must end on both sides.
$result.Talk = "n/a"
if ($result.Guest -eq "OK" -and $H.Log -and $G.Log) {
    $gT = Read-Shared $G.Log.FullName; $hT = Read-Shared $H.Log.FullName
    $who = [regex]::Match($gT, "test talk: guest steps up to \[([^\]]+)\]")
    $open = [regex]::Match($gT, "test talk: window open, (\d+) choices")
    $npcLines = ([regex]::Matches($gT, "COOP talk: line npc")).Count
    $picks = ([regex]::Matches($gT, "test talk: pick \d")).Count
    $ended = $gT -match "test talk: guest closes the window|test talk: the dialog ended"
    $hostDone = $hT -match "COOP talk: guest \[\d+\] done talking"
    $refused = [regex]::Match($gT, "COOP talk: refused: (.*)")
    $result.Talk = $(if (-not $who.Success) { "NOT RUN" } elseif ($refused.Success -and $refused.Groups[1].Value -match "want to talk") { "NO PARTNER" } elseif ($open.Success -and $npcLines -gt 0 -and $picks -gt 0 -and $ended -and $hostDone) { "OK" } else { "BROKEN" }) +
        " (npc $($who.Groups[1].Value); choices $($open.Groups[1].Value); npc lines $npcLines; picks $picks; ended $ended; host done $hostDone$(if ($refused.Success) { "; refused: $($refused.Groups[1].Value.Trim())" }))"
    Write-Host "[autotest] talk      : $($result.Talk)"
}
# reward (-coop_test_reward, -Save cooptalk): in the host's own trader dialog, money + an item given to the host's player
# must reach the guest too, an artifact only the guest carries must be handed in, and the guest's pick from the reward
# picker's offer must be spawned for it.
$result.Reward = "n/a"
if ($result.Guest -eq "OK" -and $H.Log -and $G.Log) {
    $gT = Read-Shared $G.Log.FullName; $hT = Read-Shared $H.Log.FullName
    $ran = $hT -match "test reward: gave the guest"
    $money = $hT -match "COOP party: reward 123 RU -> guest"
    $item = $hT -match "COOP party: reward \[medkit\] -> guest"
    $turnin = $hT -match "test reward: turn-in item found: true" -and $hT -match "artifact left the guest"
    $offer = [regex]::Match($gT, "COOP party: reward offer \[([^\]]*)\] (\d+) RU, (\d+) items")
    $pick = [regex]::Match($hT, "COOP party: guest \[\d+\] takes (\[[^\]]+\] x\d+|\d+ RU)")
    $got = $gT -match "COOP trade: Got"
    $result.Reward = $(if (-not $ran) { "NOT RUN" } elseif ($money -and $item -and $turnin -and $offer.Success -and $pick.Success -and $got) { "OK" } else { "BROKEN" }) +
        " (money copy: $money; item copy: $item; turn-in from guest: $turnin; offer: $(if ($offer.Success) { "$($offer.Groups[1].Value) $($offer.Groups[2].Value) RU / $($offer.Groups[3].Value) items" } else { 'none' }); guest took: $(if ($pick.Success) { $pick.Groups[1].Value } else { 'nothing' }); guest notified: $got)"
    Write-Host "[autotest] reward    : $($result.Reward)"
}

# npctrade (-coop_test_npctrade, -Save cooptalk): the guest buys the cheapest item it can afford from the trader and sells
# one he buys; the host carries out the deal; the guest must see both items move and its money change.
$result.NpcTrade = "n/a"
if ($result.Guest -eq "OK" -and $H.Log -and $G.Log) {
    $gT = Read-Shared $G.Log.FullName; $hT = Read-Shared $H.Log.FullName
    $plan = [regex]::Match($gT, "test npctrade: buy \[(\d+)\] for (\d+), sell \[(\d+)\] for (\d+), money (\d+)")
    $deal = [regex]::Match($hT, "COOP trade: guest \[\d+\] deal with \[\d+\]: (sold \d+ items for \d+, bought \d+ items for \d+)")
    $done = [regex]::Match($gT, "test npctrade: done - bought here (\d), sold away (\d), money (\d+) -> (\d+)")
    $result.NpcTrade = $(if (-not $plan.Success) { "NOT RUN" } elseif ($deal.Success -and $done.Success) { "OK" } else { "BROKEN" }) +
        " (plan: $(if ($plan.Success) { "buy $($plan.Groups[2].Value) / sell $($plan.Groups[4].Value)" } else { '-' }); host: $(if ($deal.Success) { $deal.Groups[1].Value } else { 'no deal' }); guest money: $(if ($done.Success) { "$($done.Groups[3].Value) -> $($done.Groups[4].Value)" } else { 'unchanged' }))"
    Write-Host "[autotest] npctrade  : $($result.NpcTrade)"
}

# outfit (-coop_test_outfit): the host gives the guest an exoskeleton, the guest wears it; the host shows the guest in its model
$result.Outfit = "n/a"
if ($Tests -contains "outfit" -and $result.Guest -eq "OK" -and $H.Log -and $G.Log) {
    $gT = Read-Shared $G.Log.FullName; $hT = Read-Shared $H.Log.FullName
    $worn = [regex]::Match($gT, "COOP visual: our player wears \[([^\]]*exoskeleton[^\]]*)\]").Groups[1].Value
    $seen = $worn -and ($hT -match ("COOP visual: player \[\d+\] (now )?wears \[" + [regex]::Escape($worn) + "\]"))
    $hostModel = [regex]::Match($hT, "gets the host player's own model \[([^\]]*)\]").Groups[1].Value
    $first = [regex]::Match($gT, "COOP visual: our player wears \[([^\]]*)\]").Groups[1].Value
    $startOk = $hostModel -and $first -eq $hostModel
    $result.Outfit = $(if ($gT -notmatch "test outfit: guest puts on") { "NOT RUN" } elseif ($seen -and $startOk) { "OK" } else { "BROKEN" }) + " (guest starts as [$first] = host's own [$hostModel]: $startOk; then wears [$worn]; host shows it: $seen)"
    Write-Host "[autotest] outfit    : $($result.Outfit)"
}

# exofit (-coop_test_lua exofit + -coop_test_exofit): the guest puts an exoskeleton on and takes it off, then the host
# does; each side must show the other's model change (COOP visual: player [id] now wears [...])
$result.Exo = "n/a"
if ($Tests -contains "exofit" -and $result.Guest -eq "OK" -and $H.Log -and $G.Log) {
    $gT = Read-Shared $G.Log.FullName; $hT = Read-Shared $H.Log.FullName
    $gOn = $gT -match "test exofit: PASS"; $gOff = $gT -match "test exofit: off PASS"
    $hOn = $hT -match "test exofit host: fit PASS"; $hOff = $hT -match "test exofit host: off PASS"
    $hSaw = @([regex]::Matches($hT, "COOP visual: player \[\d+\] (?:now )?wears \[([^\]]*)\]") | ForEach-Object { $_.Groups[1].Value })
    $gSaw = @([regex]::Matches($gT, "COOP visual: player \[\d+\] (?:now )?wears \[([^\]]*)\]") | ForEach-Object { $_.Groups[1].Value })
    $ok = $gOn -and $gOff -and $hOn -and $hOff -and @($hSaw -match 'exo').Count -ge 1 -and @($gSaw -match 'exo').Count -ge 1
    $result.Exo = $(if ($hT -notmatch "test exofit: the guest gets") { "NOT RUN" } elseif ($ok) { "OK" } else { "BROKEN" }) +
        " (guest on/off: $gOn/$gOff, host on/off: $hOn/$hOff; host saw the guest wear: $($hSaw -join ' > '); guest saw the host wear: $($gSaw -join ' > '))"
    Write-Host "[autotest] exofit    : $($result.Exo)"
}

# marks (-coop_test_marks): host adds a map marker; the guest adds one, renames the host's and removes its own (via the host)
$result.Marks = "n/a"
if ($result.Guest -eq "OK" -and $H.Log -and $G.Log) {
    $gT = Read-Shared $G.Log.FullName; $hT = Read-Shared $H.Log.FullName
    $ran = $hT -match "test marks: host added"
    $steps = @(); foreach ($p in "adds \[guest mark\]", "renames \[\d+\] to \[renamed by guest\]", "removes \[\d+\]") { if ($hT -match "COOP marks: guest \[\d+\] $p") { $steps += ($p -split ' ')[0] } }
    $done = $gT -match "test marks: done"
    $result.Marks = $(if (-not $ran) { "NOT RUN" } elseif ($done -and $steps.Count -eq 3) { "OK" } else { "BROKEN" }) + " (host did: $($steps -join ' > '); guest saw it all: $done)"
    Write-Host "[autotest] marks     : $($result.Marks)"
}

# suicide (-coop_test_suicide): a stalker near the guest runs xr_effects.suicide; the guest plays its headshot particle + shot sound
$result.Suicide = "n/a"
if ($Tests -contains "suicide" -and $result.Guest -eq "OK" -and $H.Log -and $G.Log) {
    $gT = Read-Shared $G.Log.FullName; $hT = Read-Shared $H.Log.FullName
    $who = [regex]::Match($hT, "test suicide: \[([^\]]+)\]").Groups[1].Value
    $fx = $who -and ($gT -match ("npc particle \[[^\]]*headshot[^\]]*\] on \[" + [regex]::Escape($who) + "\]"))
    # (its shot sound, weapons\walther_shoot, is missing from the game itself - the host plays nothing either)
    $result.Suicide = $(if (-not $who) { "NOT RUN" } elseif ($fx) { "OK" } else { "BROKEN" }) + " ([$who]: guest saw the headshot: $fx)"
    Write-Host "[autotest] suicide   : $($result.Suicide)"
}

# relations (-coop_test_relations): an NPC made hostile to the host's player is hostile to the guest too
$result.Relations = "n/a"
if ($Tests -contains "relations" -and $H.Log) {
    $hT = Read-Shared $H.Log.FullName
    $m = [regex]::Match($hT, "test relations: \[([^\]]+)\] made enemy of the host: host (\w+), guest (\w+) \(guest before (\w+), after reset (\w+)\)")
    $result.Relations = $(if (-not $m.Success) { "NOT RUN" } elseif ($m.Groups[2].Value -eq "enemy" -and $m.Groups[3].Value -eq "enemy" -and $m.Groups[5].Value -ne "enemy") { "OK" } else { "BROKEN" }) + $(if ($m.Success) { " ([$($m.Groups[1].Value)]: host $($m.Groups[2].Value), guest $($m.Groups[3].Value); before $($m.Groups[4].Value), after reset $($m.Groups[5].Value))" } else { "" })
    Write-Host "[autotest] relations : $($result.Relations)"
}

# lamps (-coop_test_lamps): a lamp and an anomaly the host's script switches off and on follow on the guest
$result.Lamps = "n/a"
if ($Tests -contains "lamps" -and $result.Guest -eq "OK" -and $H.Log -and $G.Log) {
    $gT = Read-Shared $G.Log.FullName; $hT = Read-Shared $H.Log.FullName
    $ran = $hT -match "test lamps: \[[^\]]+\] and \[[^\]]+\] on"
    $none = $hT -match "test lamps: no lamp"
    $sw = ([regex]::Matches($gT, "lamps from the host: 1 of 1 switched")).Count
    $zw = ([regex]::Matches($gT, "zones from the host: 1 of 1 switched")).Count
    $result.Lamps = $(if ($none) { "NOT RUN (no lamp/anomaly)" } elseif (-not $ran) { "NOT RUN" } elseif ($sw -ge 2 -and $zw -ge 2) { "OK" } else { "BROKEN" }) + " (guest lamp switches: $sw, anomaly switches: $zw)"
    Write-Host "[autotest] lamps     : $($result.Lamps)"
}

# guestplayer (-coop_test_guestplayer): the guest's own player features (quick slots, item animations, night vision)
$result.GuestPlayer = "n/a"
if ($Tests -contains "guestplayer" -and $result.Guest -eq "OK" -and $G.Log) {
    $gT = Read-Shared $G.Log.FullName
    $started = $gT -match "guest player features started"
    $anim = $gT -match "test guest player: item animation playing"
    $m = [regex]::Match($gT, "test guest player: \[([^\]]+)\] (\d+) -> (\d+)")
    $used = $m.Success -and [int]$m.Groups[3].Value -lt [int]$m.Groups[2].Value
    $done = $gT -match "test guest player: done"
    # (the kit may already hold full ones: any at 0.50 is the one paid for)
    $paid = @([regex]::Matches($gT, "test guest player: got the outfit at ([\d.]+)") | Where-Object { [math]::Abs([double]$_.Groups[1].Value - 0.5) -lt 0.02 }).Count -gt 0
    $held = $gT -match "unpaid exoskeleton held back"
    $err = $gT -match "SCRIPT RUNTIME ERROR"
    $result.GuestPlayer = $(if (-not $started) { "NOT RUN" } elseif ($anim -and $used -and $done -and $paid -and $held -and -not $err) { "OK" } else { "BROKEN" }) + " (started: $started; animation: $anim; item used: $used $(if ($m.Success) { "[$($m.Groups[1].Value) $($m.Groups[2].Value)->$($m.Groups[3].Value)]" }); keys done: $done; paid spawn at 0.5: $paid; unpaid held back: $held; script errors: $err)"
    Write-Host "[autotest] guestplayer: $($result.GuestPlayer)"
}

# stash (-coop_test_stash): a guest's backpack - put in, take out, empty backpack back into its inventory
$result.Stash = "n/a"
if ($Tests -contains "stash" -and $result.Guest -eq "OK" -and $G.Log) {
    $gT = Read-Shared $G.Log.FullName
    $inside = $gT -match "test stash: inside yes"
    $m = [regex]::Match($gT, "test stash: back (\d+) -> (\d+), backpack gone (\w+), backpack item (\d+) -> (\d+), window closed (\w+)")
    $back = $m.Success -and [int]$m.Groups[2].Value -eq [int]$m.Groups[1].Value + 1
    $gone = $m.Success -and $m.Groups[3].Value -eq "true" -and [int]$m.Groups[5].Value -eq [int]$m.Groups[4].Value + 1 -and $m.Groups[6].Value -eq "true"
    $err = $gT -match "SCRIPT RUNTIME ERROR"
    $result.Stash = $(if (-not ($gT -match "test stash: set a backpack down")) { "NOT RUN" } elseif ($inside -and $back -and $gone -and -not $err) { "OK" } else { "BROKEN" }) + " (put in: $inside; taken back: $back; empty backpack returned: $gone; script errors: $err)"
    Write-Host "[autotest] stash     : $($result.Stash)"
}

# car (-coop_test_car): a car the host's world moves ends up in the same place on the guest
$result.Car = "n/a"
if ($Tests -contains "car" -and $result.Guest -eq "OK" -and $H.Log -and $G.Log) {
    $gT = Read-Shared $G.Log.FullName; $hT = Read-Shared $H.Log.FullName
    $hm = @([regex]::Matches($hT, "test car: host \d+ ([-\d.]+),([-\d.]+),([-\d.]+)"))
    $gm = @([regex]::Matches($gT, "test car: guest ([-\d.]+),([-\d.]+),([-\d.]+)"))
    if ($hm.Count -lt 2 -or $gm.Count -lt 1) { $result.Car = "NOT RUN (host samples $($hm.Count), guest samples $($gm.Count))" } else {
        $h0 = $hm[0]; $h1 = $hm[$hm.Count - 1]; $g1 = $gm[$gm.Count - 1]
        $p = { param($m) @([double]$m.Groups[1].Value, [double]$m.Groups[2].Value, [double]$m.Groups[3].Value) }
        $a = & $p $h0; $b = & $p $h1; $c = & $p $g1
        $moved = [Math]::Round([Math]::Sqrt(($a[0]-$b[0])*($a[0]-$b[0]) + ($a[2]-$b[2])*($a[2]-$b[2])), 2)
        $gap = [Math]::Round([Math]::Sqrt(($b[0]-$c[0])*($b[0]-$c[0]) + ($b[1]-$c[1])*($b[1]-$c[1]) + ($b[2]-$c[2])*($b[2]-$c[2])), 2)
        $result.Car = $(if ($moved -lt 1) { "NOT MOVED" } elseif ($gap -lt 1) { "OK" } else { "BROKEN" }) + " (car moved ${moved} m on the host; guest's car ${gap} m from it at the end)"
    }
    Write-Host "[autotest] car       : $($result.Car)"
}

# ride (-coop_test_ride): the guest rides as a car's passenger and gets out again
$result.Ride = "n/a"
if ($Tests -contains "ride" -and $result.Guest -eq "OK" -and $H.Log -and $G.Log) {
    $gT = Read-Shared $G.Log.FullName; $hT = Read-Shared $H.Log.FullName
    $in = $gT -match "test ride: got into \[[^\]]+\]: passenger"
    $m = [regex]::Match($gT, "test ride: car moved ([\d.]+) m, we moved ([\d.]+) m")
    $along = $m.Success -and [double]$m.Groups[1].Value -gt 1 -and [math]::Abs([double]$m.Groups[1].Value - [double]$m.Groups[2].Value) -lt 0.5
    $seated = $hT -match "rides in \[vehicle_niva\d*\] as the passenger"
    $near = @([regex]::Matches($hT, "test ride: host \d+ guest ([\d.]+) m from the car") | ForEach-Object { [double]$_.Groups[1].Value })
    $nearOk = $near.Count -gt 0 -and ($near | Where-Object { $_ -lt 1.5 }).Count -gt 0
    $out = ($gT -match "test ride: out: yes") -and ($hT -match "got out of the car")
    $fwd = ($gT -match "rides in \[vehicle_niva\d*\] as the passenger") -and ($gT -match "got out of the car") # the host's pretend second passenger, forwarded
    # leaning out of the window with a gun: weapon out (first person), view out of the window, a shot, weapon away; the host sees it lean out and back
    $l = [regex]::Match($gT, "test ride: lean: leaning (\d), weapon \[([^\]]+)\], hud (\d), view ([\d.\-]+) m further out")
    $leanOk = $l.Success -and $l.Groups[1].Value -eq "1" -and $l.Groups[2].Value -ne "none" -and $l.Groups[3].Value -eq "1" -and [double]$l.Groups[4].Value -gt 0.3
    $f = [regex]::Match($gT, "test ride: lean: fired: ammo (-?\d+) -> (-?\d+)")
    $fired = $f.Success -and [int]$f.Groups[2].Value -lt [int]$f.Groups[1].Value
    $back = $gT -match "test ride: lean: weapon away - leaning 0"
    $hostSaw = ($hT -match "leans out of the window of \[") -and ($hT -match "sits back from the window of \[")
    $result.Ride = $(if (-not $in -and -not $m.Success) { "NOT RUN" } elseif ($in -and $along -and $seated -and $nearOk -and $out -and $fwd -and $leanOk -and $fired -and $back -and $hostSaw) { "OK" } else { "BROKEN" }) + " (in: $in; rode along: $along $(if ($m.Success) { "[car $($m.Groups[1].Value) m, guest $($m.Groups[2].Value) m]" }); seated on the host: $seated, in the car on the host: $nearOk; lean out: $leanOk $(if ($l.Success) { "[$($l.Groups[2].Value), view $($l.Groups[4].Value) m out]" }), fired: $fired $(if ($f.Success) { "[ammo $($f.Groups[1].Value) -> $($f.Groups[2].Value)]" }), weapon away: $back, host saw it: $hostSaw; out: $out; other passenger seen: $fwd)"
    Write-Host "[autotest] ride      : $($result.Ride)"
}

# names (-coop_name Tester_One): the guest joins under its own name, the host knows it by that name (claimed for its key)
$result.Names = "n/a"
if ($result.Guest -eq "OK" -and $H.Log -and $G.Log) {
    $gT = Read-Shared $G.Log.FullName; $hT = Read-Shared $H.Log.FullName
    $asked = $gT -match "COOP: joining as \[Tester_One\]"
    $known = $hT -match "connected as \[Tester_One\]"
    $claim = $(if ($hT -match "name \[Tester_One\] claimed") { "claimed now" } else { "claimed before" })
    $result.Names = $(if (-not $asked) { "NOT RUN" } elseif ($known) { "OK" } else { "BROKEN" }) + " (host knows the guest as Tester_One: $known; $claim)"
    Write-Host "[autotest] names     : $($result.Names)"
}

# integrity (-coop_test_integrity): a truncated message each way is logged as malformed and the game carries on; a
# replayed reliable message makes the host drop the guest, which reconnects by itself and is let in again
$result.Integrity = "n/a"
if ($result.Guest -eq "OK" -and $H.Log -and $G.Log) {
    $gT = Read-Shared $G.Log.FullName; $hT = Read-Shared $H.Log.FullName
    $ran = $gT -match "test integrity: sent a truncated message"
    $hostBad = $hT -match "malformed message from peer"
    $guestBad = $gT -match "malformed message from the host"
    $dropped = $hT -match "skipped a reliable message - dropping"
    $back = ([regex]::Matches($hT, "connected as \[")).Count -ge 2 -and $gT -match "lost the host - reconnecting"
    $result.Integrity = $(if (-not $ran) { "NOT RUN" } elseif ($hostBad -and $guestBad -and $dropped -and $back) { "OK" } else { "BROKEN" }) + " (host saw malformed: $hostBad; guest saw malformed: $guestBad; replay dropped: $dropped; guest back: $back)"
    Write-Host "[autotest] integrity : $($result.Integrity)"
}

# lang (-coop_test_shot, with -Lang): the co-op notices each side logged are in that language - no raw string ids,
# and (rus/ukr) Cyrillic text; each side took a screenshot of its own render (in its screenshots folder)
$result.Lang = "n/a"
if ($result.Guest -eq "OK" -and $H.Log -and $G.Log) {
    $enc = [Text.Encoding]::GetEncoding(1251)
    $rd = { param($p) $fs = [IO.File]::Open($p, 'Open', 'Read', 'ReadWrite'); try { (New-Object IO.StreamReader($fs, $enc)).ReadToEnd() } finally { $fs.Dispose() } } # the game keeps its log open
    $hT = & $rd $H.Log.FullName; $gT = & $rd $G.Log.FullName
    $notes = @(([regex]::Matches($hT + "`n" + $gT, 'COOP trade: (.*)')) | ForEach-Object { $_.Groups[1].Value.Trim() })
    $raw = @($notes | Where-Object { $_ -match '(^|\W)coop_[a-z_]+' })
    $cyr = @($notes | Where-Object { $_ -match '[\u0400-\u04FF]' })
    $shots = ([regex]::Matches($hT + $gT, 'test screenshot taken')).Count
    $want = $(if ($Lang -in "rus", "ukr") { $cyr.Count -gt 0 } else { $true })
    $result.Lang = $(if ($shots -eq 0) { "NOT RUN" } elseif ($notes.Count -gt 0 -and $raw.Count -eq 0 -and $want) { "OK" } else { "BROKEN" }) + " (lang $(if ($Lang) { $Lang } else { 'as set' }); notices $($notes.Count), raw ids $($raw.Count), Cyrillic $($cyr.Count), screenshots $shots; e.g. [$($notes | Select-Object -Last 1)])"
    Write-Host "[autotest] lang      : $($result.Lang)"
}

# quest (-coop_test_quest): host gets a 2-step quest, finishes step one, then the quest. The guest must hold the host's
# task list and end with the host's final objective states and active task.
$result.Quest = "n/a"
if ($result.Guest -eq "OK" -and $H.Log -and $G.Log) {
    $gT = Read-Shared $G.Log.FullName; $hT = Read-Shared $H.Log.FullName
    $fin = [regex]::Match($hT, "test quest: host final \[coop_test_quest\] states ([0-9,]+), active \[([^\]]*)\] (\d+)")
    $gs = [regex]::Matches($gT, "quest: guest \[coop_test_quest\] states ([0-9,]+)")
    $ga = [regex]::Matches($gT, "quest: guest active \[([^\]]*)\] (\d+)")
    $gst = $(if ($gs.Count) { $gs[$gs.Count - 1].Groups[1].Value } else { "" })
    $gact = $(if ($ga.Count) { "$($ga[$ga.Count - 1].Groups[1].Value) $($ga[$ga.Count - 1].Groups[2].Value)" } else { "" })
    $hact = $(if ($fin.Success) { "$($fin.Groups[2].Value) $($fin.Groups[3].Value)" } else { "" })
    $holds = [regex]::Match($gT, "quest: guest holds the host's (\d+) tasks")
    $dropped = $gT -match "quest: guest dropped \[coop_test_quest\]"   # the host took it away again at the end
    $result.Quest = $(if (-not $fin.Success) { "NOT RUN" } elseif ($holds.Success -and $gst -eq $fin.Groups[1].Value -and $gact -eq $hact -and $dropped) { "OK" } else { "BROKEN" }) +
        " (guest list: $(if ($holds.Success) { $holds.Groups[1].Value } else { 'none' }); states host $($fin.Groups[1].Value) / guest $gst; active host [$hact] / guest [$gact]; dropped after: $dropped)"
    Write-Host "[autotest] quest     : $($result.Quest)"
}

# NPC sync check (-coop_trace): same NPC IDs on both sides; did they move, and how far apart are the two views?
function Get-NpcTrace($Side) {
    $map = @{}
    if (-not $Side.Log) { return $map }
    foreach ($m in [regex]::Matches((Read-Shared $Side.Log.FullName), 'COOP_POS t=(\d+) id=(\d+) pos=([-\d.]+),([-\d.]+),([-\d.]+)')) {
        $id = $m.Groups[2].Value
        if (-not $map.ContainsKey($id)) { $map[$id] = New-Object Collections.Generic.List[object] }
        $map[$id].Add([double[]]@([double]$m.Groups[3].Value, [double]$m.Groups[4].Value, [double]$m.Groups[5].Value))
    }
    return $map
}
function Get-Dist($a, $b) { [Math]::Sqrt(($a[0]-$b[0])*($a[0]-$b[0]) + ($a[1]-$b[1])*($a[1]-$b[1]) + ($a[2]-$b[2])*($a[2]-$b[2])) }
$result.NpcSync = "n/a"
if ($result.Guest -eq "OK") {
    $ht = Get-NpcTrace $H; $gt = Get-NpcTrace $G
    # the host's trace spans the whole run: add the rejoined guest's trace too (an NPC that moves after the first
    # guest left was reported as FROZEN)
    if ($G2 -and $G2.Log) {
        $gt2 = Get-NpcTrace $G2
        foreach ($k in $gt2.Keys) { if (-not $gt.ContainsKey($k)) { $gt[$k] = New-Object Collections.Generic.List[object] }; $gt[$k].AddRange($gt2[$k]) }
    }
    # each side logs only NPCs within 60 m of its own player: compare NPCs both sides watched (2+ samples each) - a
    # test that moves one player away left 1 guest sample per NPC and was reported as FROZEN
    $shared = @($ht.Keys | Where-Object { $gt.ContainsKey($_) -and $ht[$_].Count -ge 2 -and $gt[$_].Count -ge 2 })
    $hMoved = @($shared | Where-Object { (Get-Dist $ht[$_][0] $ht[$_][$ht[$_].Count-1]) -gt 1.0 }).Count
    $gMoved = @($shared | Where-Object { (Get-Dist $gt[$_][0] $gt[$_][$gt[$_].Count-1]) -gt 1.0 }).Count
    # gap = guest's drawn position vs the host's latest reported position, measured by the guest at one instant
    $diffs = @([regex]::Matches((Read-Shared $G.Log.FullName), 'COOP_POS [^\r\n]* gap=([\d.]+)') | ForEach-Object { [double]$_.Groups[1].Value })
    $mean = if ($diffs.Count) { [Math]::Round((($diffs | Measure-Object -Average).Average), 2) } else { -1 }
    $verdict = if ($shared.Count -eq 0) { "NO SHARED NPCS" } elseif ($hMoved -ge 1 -and $gMoved -eq 0) { "FROZEN" } elseif ($mean -gt 2) { "DRIFT" } else { "OK" }
    $result.NpcSync = "$verdict (shared $($shared.Count), moved host $hMoved / guest $gMoved, mean gap ${mean}m)"
    Write-Host "[autotest] npc-sync  : $($result.NpcSync)"

    # guest test bursts (-coop_test_fire) must show up as remote fire on the host
    $gFired = ([regex]::Matches((Read-Shared $G.Log.FullName), 'COOP: test fire')).Count
    $hSeen = ([regex]::Matches((Read-Shared $H.Log.FullName), 'COOP: remote weapon .* fires')).Count
    $result.GuestFire = if ($gFired -eq 0) { "NOT FIRED" } elseif ($hSeen -eq 0) { "NOT SEEN ON HOST" } else { "OK" }
    $gTxtF = Read-Shared $G.Log.FullName
    $reloads = ([regex]::Matches($gTxtF, 'COOP: test reload')).Count
    $firstReload = $gTxtF.IndexOf('COOP: test reload')
    $refilled = $firstReload -ge 0 -and ($gTxtF.Substring($firstReload) -match 'COOP: test fire \[[^\]]+\] \(ammo [1-9]')
    $firedAfter = $firstReload -ge 0 -and ($gTxtF.Substring($firstReload) -match 'COOP: test fire')  # short runs may end before the next burst
    if ($reloads -gt 0 -and $firedAfter -and -not $refilled -and $result.GuestFire -eq "OK") { $result.GuestFire = "NOT RELOADING" }
    $result.GuestFire += " (guest bursts $gFired, seen on host $hSeen, reloads $reloads$(if ($reloads) { if ($refilled) { ' refilled' } else { ' NOT refilled' } }))"
    Write-Host "[autotest] guest-fire: $($result.GuestFire)"

    # combat: guest shots that the host applied, deaths on both sides; a death on one side must happen on the other
    $hTxt = Read-Shared $H.Log.FullName; $gTxt = Read-Shared $G.Log.FullName
    $lm = [regex]::Match($hTxt, 'COOP: guest \[[^\]]*\] left'); if ($lm.Success) { $hTxt = $hTxt.Substring(0, $lm.Index) } # only while the guest was there
    # ...and only on the first level (a level change unloads every body legitimately)
    $cut = $hTxt.IndexOf('- Disconnect'); if ($cut -gt 0) { $hTxt = $hTxt.Substring(0, $cut) }
    $cut = $gTxt.IndexOf('- Disconnect'); if ($cut -gt 0) { $gTxt = $gTxt.Substring(0, $cut) }
    $hHits = ([regex]::Matches($hTxt, 'hit by remote player')).Count
    $hDead = @([regex]::Matches($hTxt, 'COOP_DEATH id=(\d+)') | ForEach-Object { $_.Groups[1].Value } | Sort-Object -Unique)
    $gDead = @([regex]::Matches($gTxt, 'COOP_DEATH id=(\d+)') | ForEach-Object { $_.Groups[1].Value } | Sort-Object -Unique)
    $onlyH = @($hDead | Where-Object { $gDead -notcontains $_ }); $onlyG = @($gDead | Where-Object { $hDead -notcontains $_ })
    $result.Combat = if ($onlyH.Count -or $onlyG.Count) { "DEATH MISMATCH (host-only: $($onlyH -join ','); guest-only: $($onlyG -join ','))" } else { "OK" }
    $result.Combat += " (host applied $hHits guest hits; deaths host $($hDead.Count) / guest $($gDead.Count))"
    # bodies: a corpse removed, or drawn invisible, on either side while the guest was present
    $hGone = @([regex]::Matches($hTxt, 'COOP_GONE id=(\d+)') | ForEach-Object { $_.Groups[1].Value } | Sort-Object -Unique)
    $gGone = @([regex]::Matches($gTxt, 'COOP_GONE id=(\d+)') | ForEach-Object { $_.Groups[1].Value } | Sort-Object -Unique)
    $hInvis = @([regex]::Matches($hTxt, 'COOP_BODY id=(\d+)[^\r\n]*visible=0') | ForEach-Object { $_.Groups[1].Value } | Sort-Object -Unique)
    $gInvis = @([regex]::Matches($gTxt, 'COOP_BODY id=(\d+)[^\r\n]*visible=0') | ForEach-Object { $_.Groups[1].Value } | Sort-Object -Unique)
    $bodyIssues = @()
    if ($hGone.Count) { $bodyIssues += "host removed $($hGone -join ',')" }
    if ($gGone.Count) { $bodyIssues += "guest removed $($gGone -join ',')" }
    if ($hInvis.Count) { $bodyIssues += "host invisible $($hInvis -join ',')" }
    if ($gInvis.Count) { $bodyIssues += "guest invisible $($gInvis -join ',')" }
    if ($bodyIssues.Count -and $Tests -notcontains "deathload" -and $Tests -notcontains "guestdeath" -and $Tests -notcontains "dutyreturn") { $result.Combat = "BODIES: " + ($bodyIssues -join '; ') + " | " + $result.Combat }
    Write-Host "[autotest] combat    : $($result.Combat)"

}
if (-not $KeepRunning -or -not $NoSaveCheck) { Start-Sleep 1; Stop-Coop }

# stage 4: the save the host made while the guest was connected must load in plain single-player
$result.SaveLoad = "skipped"
if (-not $NoSaveCheck -and $result.Soak -eq "OK") {
    if (-not ((Test-Path $TestSave) -and (Get-Item $TestSave).LastWriteTime -gt $runStart)) {
        $result.SaveLoad = "NO SAVE MADE"
    } else {
        Start-Sleep 2
        $S = @{ Name = "SAVE-LOAD"; LogDir = $HostLogDir; Since = (Get-Date).AddSeconds(-1); Log = $null }
        $S.Proc = Start-Process -FilePath $Exe -WorkingDirectory $Bin -PassThru -ArgumentList @("-multi_instances", "-coop_background", "-start", "server(coop_autotest/single/alife/load)client(localhost)")
        $result.SaveLoad = Wait-Stage $S "End of synchronization" $StageTimeoutSec
        Start-Sleep 1; Stop-Coop
    }
    Write-Host "[autotest] save-load : $($result.SaveLoad)"
}

# drive (-coop_test_drive): the guest drives a car - its keys move the host's car; it sits in the driver seat there
$result.Drive = "n/a"
if ($Tests -contains "drive" -and $H.Log -and $G.Log) {
    $hT = Read-Shared $H.Log.FullName; $gT = Read-Shared $G.Log.FullName
    $wheel = $gT -match "test drive: we have the wheel"
    $m = [regex]::Match($gT, "test drive: car moved ([\d.]+) m")
    $moved = $m.Success -and [double]$m.Groups[1].Value -gt 1.5 # (a wall ~3 m ahead of the test spot stops it)
    $seated = $hT -match "rides in \[vehicle_niva\d*\] as the driver"
    $out = ($gT -match "test drive: out: yes") -and ($hT -match "lets go of \[vehicle_niva")
    $view = [regex]::Match($gT, "test drive: view turned ([\d.]+)"); $turned = $view.Success -and [double]$view.Groups[1].Value -gt 0.01
    $result.Drive = $(if (-not $wheel -and -not $m.Success) { "NOT RUN" } elseif ($wheel -and $moved -and $seated -and $out -and $turned) { "OK" } else { "BROKEN" }) + " (wheel: $wheel; car moved $(if ($m.Success) { $m.Groups[1].Value } else { '-' }) m; driver seat on the host: $seated; out + car let go: $out; view turns: $turned)"
    Write-Host "[autotest] drive     : $($result.Drive)"
}

# hostride (-coop_test_hostride): the host's player rides along in the car a guest drives (other side), then drives
$result.HostRide = "n/a"
if ($Tests -contains "hostride" -and $H.Log -and $G.Log) {
    $hT = Read-Shared $H.Log.FullName; $gT = Read-Shared $G.Log.FullName
    $in = $hT -match "test hostride: in: yes, passenger 1"
    $seats = @([regex]::Matches($hT, "test hostride: seats: host x (-?[\d.]+) guest x (-?[\d.]+) \(guest drives: 1\)") | ForEach-Object { [double]$_.Groups[1].Value * [double]$_.Groups[2].Value })
    $sides = $seats.Count -gt 0 -and @($seats | Where-Object { $_ -ge 0 }).Count -eq 0
    $m = [regex]::Match($gT, "test drive: car moved ([\d.]+) m")
    $moved = $m.Success -and [double]$m.Groups[1].Value -gt 1.5
    $wheel = $hT -match "test hostride: host has the wheel: 1"
    $seen = $gT -match "rides in \[vehicle_niva\d*\] as the passenger"
    $out = $hT -match "test hostride: out: yes"
    $result.HostRide = $(if (-not $in) { "NOT RUN" } elseif ($sides -and $moved -and $wheel -and $seen -and $out) { "OK" } else { "BROKEN" }) + " (in as passenger: $in; other side of the guest: $sides ($($seats.Count) checks); car moved: $moved; guest saw the host seated: $seen; host took the wheel: $wheel; out: $out)"
    Write-Host "[autotest] hostride  : $($result.HostRide)"
}

# hostdrive: the guest's view in a car the host drives ~25 s - jumps per 5 s (trace "car we ride")
$result.HostDrive = "n/a"
if ($Tests -contains "hostdrive" -and $H.Log -and $G.Log) {
    $gT = Read-Shared $G.Log.FullName
    $w = @([regex]::Matches($gT, "car we ride: (\d+) frames, (\d+) jumps, worst ([\d.]+) m off"))
    $fr = ($w | ForEach-Object { [int]$_.Groups[1].Value } | Measure-Object -Sum).Sum
    $j = ($w | ForEach-Object { [int]$_.Groups[2].Value } | Measure-Object -Sum).Sum
    $worst = ($w | ForEach-Object { [double]$_.Groups[3].Value } | Measure-Object -Maximum).Maximum
    $drove = $gT -match "test hostfirst: in: yes"
    $result.HostDrive = $(if (-not $drove -or $w.Count -lt 3) { "NOT RUN" } elseif ($j -le 2) { "OK" } else { "BROKEN" }) + " (view: $fr frames, $j jumps, worst $worst m off)"
    Write-Host "[autotest] hostdrive : $($result.HostDrive)"
}

# hostfirst (-coop_test_hostfirst): the host sits in a car first; the guest gets in (Use) as the passenger
$result.HostFirst = "n/a"
if ($Tests -contains "hostfirst" -and $H.Log -and $G.Log) {
    $hT = Read-Shared $H.Log.FullName; $gT = Read-Shared $G.Log.FullName
    $hin = $hT -match "test hostfirst: host in: yes, driver 1"
    $seenDriver = $gT -match "test hostfirst: the host sits in \[[^\]]+\] as the driver"
    $checks = @([regex]::Matches($gT, "test hostfirst: in: (\w+); owner here: ([^;]+); seats: us x (-?[\d.]+) host x (-?[\d.]+) \(host in: 1\)"))
    $gin = $checks.Count -gt 0 -and @($checks | Where-Object { $_.Groups[1].Value -ne "yes" -or $_.Groups[2].Value -ne "us" }).Count -eq 0
    $sides = $checks.Count -gt 0 -and @($checks | Where-Object { [double]$_.Groups[3].Value * [double]$_.Groups[4].Value -ge 0 }).Count -eq 0
    $seated = $hT -match "rides in \[vehicle_niva\d*\] as the passenger"
    $out = ($gT -match "test hostfirst: out: yes") -and ($hT -match "test hostfirst: host out: yes \(the guest was in: 1\)")
    $result.HostFirst = $(if (-not $hin) { "NOT RUN" } elseif ($seenDriver -and $gin -and $sides -and $seated -and $out) { "OK" } else { "BROKEN" }) + " (host in as driver: $hin; guest sees the host as driver: $seenDriver; guest in + car its own there: $gin ($($checks.Count) checks); opposite seats: $sides; host sees the guest as passenger: $seated; both out: $out)"
    Write-Host "[autotest] hostfirst : $($result.HostFirst)"
}

# npcview: what the guest sees of NPCs - a trader's animation arrives (it used to be dropped while the guest loaded); NPC weapons in hand
$result.NpcView = "n/a"
if ($Tests -contains "npcview" -and $G.Log) {
    $gT = Read-Shared $G.Log.FullName
    $tr = @([regex]::Matches($gT, "trader \[[^\]]+\] plays \[([^\]]+)\]") | ForEach-Object { $_.Groups[1].Value })
    $hT = if ($H.Log) { Read-Shared $H.Log.FullName } else { "" }
    $traderOk = ($hT -notmatch "trader \[[^\]]+\] here: anim \[[^\]]+\]") -or $tr.Count -gt 0 # a trader animating on the host reaches the guest
    $held = ([regex]::Matches($gT, "takes \[[^\]]+\] in hand \(as on the host\): ok")).Count
    $bad = ([regex]::Matches($gT, "in hand \(as on the host\): refused|not in its inventory here")).Count
    $dr = @([regex]::Matches($gT, "npc weapons here: (\d+) drawn, (\d+) held but not drawn")); $last = if ($dr.Count) { $dr[$dr.Count - 1] } else { $null }
    $drawnOk = $last -and [int]$last.Groups[1].Value -gt 0 -and [int]$last.Groups[2].Value -eq 0
    $result.NpcView = $(if ($traderOk -and $held -gt 0 -and $bad -eq 0 -and $drawnOk) { "OK" } else { "BROKEN" }) + " (trader anims: $($tr.Count), first: $(if ($tr.Count) { $tr[0] } else { '-' }); npc weapons in hand: $held, failed: $bad; on screen: $(if ($last) { $last.Groups[1].Value + ' drawn, ' + $last.Groups[2].Value + ' not drawn' } else { '-' }))"
    Write-Host "[autotest] npcview   : $($result.NpcView)"
}

# hostaway: NPCs near the guest move smoothly while the host is far away (guest's "npc steps near us" lines after
# the host left: no update moves an NPC more than 0.5 m)
$result.HostAway = "n/a"
if (($Tests -contains "hostaway" -or $Tests -contains "hostawayold") -and $G.Log -and $H.Log) {
    $hT = Read-Shared $H.Log.FullName; $gT = Read-Shared $G.Log.FullName
    $gone = $hT -match "test hostaway: PASS"
    $win = @([regex]::Matches($gT, "npc steps near us: (\d+) moving updates, (\d+) jumps over 0.5 m, worst ([\d.]+) m"))
    $tail = @($win | Select-Object -Last 3)
    $mv = ($tail | ForEach-Object { [int]$_.Groups[1].Value } | Measure-Object -Sum).Sum
    $jp = ($tail | ForEach-Object { [int]$_.Groups[2].Value } | Measure-Object -Sum).Sum
    $wr = ($tail | ForEach-Object { [double]$_.Groups[3].Value } | Measure-Object -Maximum).Maximum
    $result.HostAway = $(if (-not $gone) { "NOT RUN" } elseif ($mv -gt 20 -and $jp -eq 0) { "OK" } else { "BROKEN" }) + " (host far: $gone; last 15 s near the guest: $mv moving updates, $jp jumps over 0.5 m, worst $wr m)"
    Write-Host "[autotest] hostaway  : $($result.HostAway)"
}

# debug menu commands (coop_debug.script): every expected "* COOP debug: [who] <command> -> <result>" line in the host's log
$result.Debug = "n/a"
if (($Tests -contains "debug" -or $Tests -contains "debugguest") -and $H.Log) {
    $hT = Read-Shared $H.Log.FullName; $gT = if ($G.Log) { Read-Shared $G.Log.FullName } else { "" }
    $want = if ($Tests -contains "debug") {
        @('\[host\] spawn medkit 2 -> gave 2 x medkit', '\[host\] money 1000 -> money \+1000', '\[host\] pos -> \S+ ', '\] spawn bread 1 -> refused')
    } else {
        @('\[host\] guests on -> guest cheats ON', '\] spawn bread 2 -> gave 2 x bread', '\] money 500 -> money \+500', '\] heal -> healed', '\] tp host -> teleported')
    }
    $miss = @($want | Where-Object { $hT -notmatch $_ })
    $told = $gT -match 'COOP debug: host says'
    $result.Debug = $(if ($miss.Count -eq 0 -and $told) { "OK" } else { "BROKEN" }) + " (missing: $($miss -join ' | '); guest got the answer: $told)"
    Write-Host "[autotest] debug     : $($result.Debug)"
}

# blowout: a forced blowout's deadly stage hurts the guest outside (host's lua verdict) and its effects reached the guest
$result.Blowout = "n/a"
if (($Tests -contains "blowout" -or $Tests -contains "blowouthide") -and $H.Log) {
    $hT = Read-Shared $H.Log.FullName; $gT = if ($G.Log) { Read-Shared $G.Log.FullName } else { "" }
    $hits = ([regex]::Matches($hT, 'blowout wave hits guest')).Count
    $icon = ($gT -match 'shelter icon: inside a hideout') -and ($gT -match 'shelter icon: outside')
    $needIcon = $Tests -contains "blowouthide"
    $fx = "fx sent $(([regex]::Matches($hT, 'COOP: fx -> guest')).Count) / got $(([regex]::Matches($gT, 'COOP: fx <- host')).Count)"
    $m = [regex]::Match($hT, 'test blowout: (PASS|FAIL)[^
]*')
    $result.Blowout = $(if (-not $m.Success) { "NOT RUN" } elseif ($m.Groups[1].Value -eq "PASS" -and (-not $needIcon -or $icon)) { "OK" } else { "BROKEN" }) + " ($($m.Value); wave hits on guest $hits; guest shelter icon on+off: $icon; $fx)"
    Write-Host "[autotest] blowout   : $($result.Blowout)"
}

# grenade: both players' hand grenade and launcher grenade (4) explode on the host (damage) and at the same spot on
# the guest (for show), each at least 10 m from where it left; neither player dies
$result.Grenade = "n/a"
if ($Tests -contains "grenade") {
    $hT = if ($H.Log) { Read-Shared $H.Log.FullName } else { "" }
    $gT = if ($G.Log) { Read-Shared $G.Log.FullName } else { "" }
    $hx = @([regex]::Matches($hT, 'explosion \[(grenade_\w+|wpn_fake_missile)\] id\[(\d+)\] at ([-\d.]+),([-\d.]+),([-\d.]+) by \[(\d+)\] deals damage'))
    $gx = @([regex]::Matches($gT, 'explosion \[(grenade_\w+|wpn_fake_missile)\] id\[(\d+)\] at ([-\d.]+),([-\d.]+),([-\d.]+) by \[(\d+)\] for show'))
    $from = @{}
    foreach ($m in [regex]::Matches($hT, '(?:thrown|launcher grenade) \[(\d+)\] (?:by|fired by) \[\d+\] from ([-\d.]+),([-\d.]+),([-\d.]+)')) { $from[$m.Groups[1].Value] = $m }
    $ok = 0; $notes = @()
    foreach ($m in $hx) {
        $id = $m.Groups[2].Value
        $g = $gx | Where-Object { $_.Groups[2].Value -eq $id } | Select-Object -First 1
        $f = $from[$id]
        $fly = if ($f) { [math]::Sqrt([math]::Pow([double]$m.Groups[3].Value - [double]$f.Groups[2].Value, 2) + [math]::Pow([double]$m.Groups[5].Value - [double]$f.Groups[4].Value, 2)) } else { -1 }
        $same = $g -and $g.Groups[3].Value -eq $m.Groups[3].Value -and $g.Groups[5].Value -eq $m.Groups[5].Value -and $g.Groups[6].Value -eq $m.Groups[6].Value
        if ($same -and $fly -ge 10) { $ok++ }
        $notes += "$($m.Groups[1].Value) by $($m.Groups[6].Value): $([math]::Round($fly)) m$(if (-not $same) { ' NOT SAME ON GUEST' })"
    }
    $pids = @("0") + @([regex]::Matches($hT, "into guest \[(\d+)\]'s inventory") | ForEach-Object { $_.Groups[1].Value } | Where-Object { $_ -ne "0" } | Select-Object -Unique)
    $died = @([regex]::Matches($hT, 'COOP_DEATH id=(\d+) ') | Where-Object { $pids -contains $_.Groups[1].Value }).Count -gt 0
    $result.Grenade = $(if (-not ($hT -match 'test grenade: gave')) { "NOT RUN" } elseif ($ok -ge 4 -and -not $died) { "OK" } else { "BROKEN" }) + " ($ok of 4 matched; player died: $died; " + ($notes -join "; ") + ")"
    Write-Host "[autotest] grenade   : $($result.Grenade)"
}

# script-only parts: coop_zones.test_<name> logs "* COOP: test <name>: PASS ..." or "FAIL ..."
$LuaParts = @("btrquest", "forcedtalk", "anomaly", "zoneunsafe", "zonetrigger", "decline", "hostjump", "story", "ambient", "loopfx", "autodoc", "meetcheck", "aimreact", "aimguest", "sleep")
# parts whose result is what the GUEST's log shows after the host's "test <name>:" line
$LuaGuestCheck = @{ autodoc = '(?s)\A(?=.*COOP autodoc: ogse_autodoc_ad_healing_msg_text)(?=.*COOP autodoc: bleeding stopped)(?=.*COOP autodoc: ogse_autodoc_rad_long_exposure_2_text)'; loopfx = '(?s)looped particle \[[^\]]+\] #\d+ plays here.*looped particle #\d+ stopped here'; ambient = 'world sound \[ambient\\fire2\] once' }
$luaRes = [ordered]@{}
foreach ($lp in $LuaParts) {
    if ($Tests -notcontains $lp) { continue }
    $hT = if ($H.Log) { Read-Shared $H.Log.FullName } else { "" }
    $gT = if ($G.Log) { Read-Shared $G.Log.FullName } else { "" }
    if ($LuaGuestCheck.ContainsKey($lp)) {
        $ran = $hT -match "test ${lp}:"
        $ok = $gT -match $LuaGuestCheck[$lp]
        $luaRes[$lp] = $(if (-not $ran) { "NOT RUN" } elseif ($ok) { "OK" } else { "BROKEN" }) + " (guest log: $ok)"
        Write-Host ("[autotest] {0,-10}: {1}" -f $lp, $luaRes[$lp])
        continue
    }
    $m = [regex]::Match($hT + "`n" + $gT, "test ${lp}: (PASS|FAIL)([^`r`n]*)")
    $luaRes[$lp] = $(if (-not $m.Success) { "NOT RUN" } elseif ($m.Groups[1].Value -eq "PASS") { "OK" } else { "BROKEN" }) + $(if ($m.Success) { " (" + $m.Groups[2].Value.Trim() + ")" })
    Write-Host ("[autotest] {0,-10}: {1}" -f $lp, $luaRes[$lp])
}
# qt: the quest test's own verdict, then the guest's PDA must hold the host's last states of that task
$result.QT = "skipped"
if ($Tests -contains "qt") {
    $hT = if ($H.Log) { Read-Shared $H.Log.FullName } else { "" }
    $gT = if ($G.Log) { Read-Shared $G.Log.FullName } else { "" }
    $v = [regex]::Match($hT, "test qt: (PASS|FAIL) ([^`r`n]*)")
    $task = [regex]::Match($hT, "qtest: task \[([^\]]+)\] at the start").Groups[1].Value
    $mirror = "no task"
    if ($task) {
        $hs = @([regex]::Matches($hT, "quest: host \[$([regex]::Escape($task))\] states ([0-9,]+)") | ForEach-Object { $_.Groups[1].Value })
        $gs = @([regex]::Matches($gT, "quest: guest \[$([regex]::Escape($task))\] states ([0-9,]+)") | ForEach-Object { $_.Groups[1].Value })
        $mirror = if (-not $hs.Count) { "task unchanged on the host" } elseif ($gs.Count -and $gs[-1] -eq $hs[-1]) { "guest PDA $($gs[-1]) = host" } else { "guest PDA $(if ($gs.Count) { $gs[-1] } else { 'none' }) != host $($hs[-1])" }
    }
    $mirrorBad = $mirror -match '!='
    $result.QT = $(if (-not $v.Success) { "NOT RUN" } elseif ($v.Groups[1].Value -eq "PASS" -and -not $mirrorBad) { "OK" } else { "BROKEN" }) + " ($(if ($v.Success) { $v.Groups[2].Value.Trim() } else { $Quest }); $mirror)"
    Write-Host "[autotest] qt        : $($result.QT)"
}
$luaBroken = @($luaRes.Values | Where-Object { $_ -match '^(BROKEN|NOT RUN)' }).Count -gt 0

# parts that didn't run are reported as skipped and never fail the run
$partResult = @{ fire = "GuestFire"; phys = "Phys"; rules = "Rules"; pickup = "Pickup"; trade = "Trade"; ammo = "Ammo"; hostammo = "HostAmmo"; gear = "Gear"; cond = "Cond"; quest = "Quest"; talk = "Talk"; reward = "Reward"; npctrade = "NpcTrade"; marks = "Marks"; names = "Names"; outfit = "Outfit"; suicide = "Suicide"; relations = "Relations"; lamps = "Lamps"; guestplayer = "GuestPlayer"; stash = "Stash"; car = "Car"; ride = "Ride"; drive = "Drive"; hostride = "HostRide"; hostfirst = "HostFirst"; hostdrive = "HostDrive"; npcview = "NpcView"; hostaway = "HostAway"; blowout = "Blowout"; blowouthide = "Blowout"; debug = "Debug"; debugguest = "Debug"; questpickup = "QuestPickup"; f8 = "F8"; integrity = "Integrity"; lang = "Lang"; grenade = "Grenade" }
foreach ($k in $partResult.Keys) { $v = $partResult[$k]; if (-not @($partResult.Keys | Where-Object { $partResult[$_] -eq $v -and $Tests -contains $_ }).Count) { $result[$v] = "skipped" } } # (two parts may share one result)
if ($Tests -notcontains "trade") { $result.Kit = $(if ($result.Kit -match '^OK') { $result.Kit } else { "skipped" }) }
$pass = ($result.Host -eq "OK" -and $result.Guest -eq "OK" -and $result.Soak -eq "OK" -and $result.SaveLoad -in "OK", "skipped" -and $result.NpcSync -notmatch '^(FROZEN|DRIFT)' -and $result.GuestFire -notmatch '^NOT' -and $result.Combat -notmatch '^(DEATH MISMATCH|BODIES)' -and $result.Reconnect -in "OK", "skipped" -and $result.Jump -notmatch 'CRASH|TIMEOUT' -and $result.Env -notmatch '^MISMATCH' -and $result.Phys -notmatch '^(NOT SYNCED|DRIFT)' -and $result.Rules -notmatch '^BROKEN' -and $result.Pickup -notmatch '^BROKEN' -and $result.Trade -notmatch '^BROKEN' -and $result.Kit -notmatch '^MISMATCH' -and $result.Ammo -notmatch '^BROKEN' -and $result.HostAmmo -notmatch '^BROKEN' -and $result.Gear -notmatch '^BROKEN' -and $result.Cond -notmatch '^BROKEN' -and $result.Quest -notmatch '^BROKEN' -and $result.Talk -notmatch '^BROKEN' -and $result.Reward -notmatch '^BROKEN' -and $result.NpcTrade -notmatch '^BROKEN' -and $result.Marks -notmatch '^BROKEN' -and $result.Names -notmatch '^BROKEN' -and $result.Outfit -notmatch '^BROKEN' -and $result.Suicide -notmatch '^BROKEN' -and $result.Relations -notmatch '^BROKEN' -and $result.Lamps -notmatch '^BROKEN' -and $result.GuestPlayer -notmatch '^BROKEN' -and $result.Stash -notmatch '^BROKEN' -and $result.Car -notmatch '^BROKEN' -and $result.Ride -notmatch '^BROKEN' -and $result.Drive -notmatch '^BROKEN' -and $result.HostRide -notmatch '^BROKEN' -and $result.HostFirst -notmatch '^BROKEN' -and $result.HostDrive -notmatch '^BROKEN' -and $result.NpcView -notmatch '^BROKEN' -and $result.HostAway -notmatch '^BROKEN' -and $result.Integrity -notmatch '^BROKEN' -and $result.Lang -notmatch '^BROKEN' -and $result.Grenade -notmatch '^BROKEN' -and $result.QT -notmatch '^(BROKEN|NOT RUN)' -and -not $luaBroken)
if ("$($result.Debug)" -match '^BROKEN') { $pass = $false }
if ("$($result.QuestPickup)" -match '^BROKEN') { $pass = $false }
if ("$($result.F8)" -match '^BROKEN') { $pass = $false }
# the game autosaves on quest events: drop the saves the quest test made
# the names test (-coop_name Tester_One) leaves the guest's saved default name and the host's claims as they were
if ($Tests -contains "names" -or $GuestName -or $RejoinName) {
    $idf = Join-Path $Root "_appdata_guest_\coop_identity.ltx"
    if ($script:IdSaved) { Set-Content $idf $script:IdSaved -Encoding ascii -NoNewline }
    $cf = Join-Path $Root "_appdata_\coop_names.ltx"
    $drop = @("Tester_One") + @($GuestName, $RejoinName | Where-Object { $_ })
    if (Test-Path $cf) { (Get-Content $cf) | Where-Object { $l = $_; -not ($drop | Where-Object { $l -match ('^' + [regex]::Escape($_) + '\s*=') }) } | Set-Content $cf -Encoding ascii }
}
Get-ChildItem (Join-Path $Root "_appdata_\savedgames") -Filter "*co-op test quest*" -ErrorAction SilentlyContinue | Remove-Item -Force -ErrorAction SilentlyContinue
$rep = New-Object Collections.Generic.List[string]
# a part asked for that never ran is a failure, not a pass (the car parts reported PASS with no car near the guest)
$notRun = @($partResult.Keys | Where-Object { $Tests -contains $_ -and "$($result[$partResult[$_]])" -match '^NOT RUN' })
$notRun += @($LuaParts | Where-Object { $Tests -contains $_ -and "$($luaRes[$_])" -match '^NOT RUN' })
if ($notRun.Count) { $pass = $false; Write-Host "[autotest] NOT RUN (fails the run): $($notRun -join ', ')" }
$rep.Add("=== OGSR CO-OP AUTOTEST  $($t.ToString('yyyy-MM-dd HH:mm:ss'))  ->  $(if ($pass) {'PASS'} else {'FAIL'})")
$rep.Add("scenario: $scenario | soak ${SoakSec}s | exe $((Get-Item $Exe).LastWriteTime)")
$rep.Add("stages  : host-load=$($result.Host)  guest-join=$($result.Guest)  soak=$($result.Soak)  save-load=$($result.SaveLoad)")
$rep.Add("npc-sync: $($result.NpcSync)")
foreach ($k in $luaRes.Keys) { $rep.Add(("{0,-8}: {1}" -f $k, $luaRes[$k])) }
$rep.Add("g-fire  : $($result.GuestFire)")
$rep.Add("combat  : $($result.Combat)")
$rep.Add("env     : $($result.Env)")
$rep.Add("relay   : $($result.Relay)")
$rep.Add("physics : $($result.Phys)")
$rep.Add("rules   : $($result.Rules)")
$rep.Add("pickup  : $($result.Pickup)")
$rep.Add("trade   : $($result.Trade)")
$rep.Add("kit     : $($result.Kit)")
$rep.Add("ammo    : $($result.Ammo)")
$rep.Add("h-ammo  : $($result.HostAmmo)")
$rep.Add("gear    : $($result.Gear)")
$rep.Add("cond    : $($result.Cond)")
$rep.Add("quest   : $($result.Quest)")
$rep.Add("qt      : $($result.QT)")
$rep.Add("talk    : $($result.Talk)")
$rep.Add("reward  : $($result.Reward)")
$rep.Add("npctrade: $($result.NpcTrade)")
$rep.Add("marks   : $($result.Marks)")
$rep.Add("outfit  : $($result.Outfit)")
$rep.Add("names   : $($result.Names)")
$rep.Add("integrity: $($result.Integrity)")
$rep.Add("lang    : $($result.Lang)")
$rep.Add("grenade : $($result.Grenade)")
$rep.Add("rejoin  : $($result.Reconnect)")
$rep.Add("jump    : $($result.Jump)")
$rep.Add("debug   : $($result.Debug)")
$rep.Add("q-pickup: $($result.QuestPickup)")
$rep.Add("f8      : $($result.F8)")
$shots | ForEach-Object { $rep.Add("shot    : $_") }
$sides = @($H, $G); if ($S) { $sides += $S }
foreach ($s in $sides) {
    if ($s.Proc -or $s.Log) {
        $rep.Add(""); $rep.Add("--- $($s.Name)")
        $dmp = Get-ChildItem $s.LogDir -Filter *.mdmp -ErrorAction SilentlyContinue | Where-Object { $_.CreationTime -gt $s.Since }
        if ($dmp) { $rep.Add("  crash dump: $($dmp[0].FullName)") }
        Get-Summary $s | ForEach-Object { $rep.Add($_) }
    }
}
$rep | Set-Content $ReportFile -Encoding utf8
$rep | ForEach-Object { Write-Host $_ }
exit $(if ($pass) { 0 } else { 1 })
