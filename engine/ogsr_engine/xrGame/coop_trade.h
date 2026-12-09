#pragma once
// COOP: giving items/money to the other player and a two-sided trade window between players.
// Host-authoritative: every player (the host's own one included) sends its request to the host; the host checks it
// against its world (owner, distance, money) and moves items with the normal SELL/BUY ownership events, which every
// machine applies. Money lives on the host's copy of each actor and is pushed to the guests.

class CActor;
class CObject;
class NET_Packet;

enum ECoopTradeOp : u8
{
    // player -> host
    ctGive = 1, // u16 to, u8 n, u16 ids[n]
    ctGiveMoney, // u16 to, u32 amount
    ctRequest, // u16 to
    ctOffer, // u32 money, u8 n, u16 ids[n]
    ctAccept, // u8 on
    ctClose,
    ctKitState, // guest: u8 n, per item: u16 id, float cond, u16 count, u8 ammo_type, u8 addons, u8 in_slot (coop_kit.cpp)
    ctGear, // u8 n, per item: u16 id, u8 kind (ECoopGear), u8 value - what the sender's player has on its gear
    ctAddon, // guest: u16 weapon, u8 attach; attach: u16 addon item, detach: stringZ addon section - the host does it
    ctTaskNeed, // guest: u16 n, stringZ task ids[n] - quest tasks it lacks / holds an old copy of (coop_tasks.cpp)
    ctTalkStart, // guest: u16 npc - talk to it (the host runs the dialog for the guest; coop_talk.cpp)
    ctTalkPick, // guest: stringZ topic dialog id / phrase id the guest picked
    ctTalkEnd, // guest closed its talk window
    ctNpcTradeOpen, // guest, in its dialog: trade with the NPC (coop_talk.cpp)
    ctNpcDeal, // guest: u16 n sell ids, u16 n buy ids, u32 expected price - its deal with the NPC
    ctNpcTradeClose, // guest closed its trade window
    ctMarkEdit, // guest: u8 kind (0 add: stringZ type, level, vec3, stringZ hint; 1 rename: u16 id, stringZ hint; 2 remove: u16 id)
    ctRewardPick, // guest: u8 money, u8 n, n x (stringZ section, u32 count) - its pick from a reward offer (coop_party.cpp)
    ctVisual, // stringZ: the model its player wears (an outfit's actor_visual, or its own)
    ctUse, // guest: u16 object - it pressed Use on a scripted object (a door, a switch): the host runs that object's use
    ctHeldMine, // guest: u16 item (0xffff = empty hands) - what its player holds (the host shows it in the guest's hands)
    ctSleepAsk, // guest used a sleeping bag: game time is shared, so the host is asked to sleep (it decides)
    ctSpawnItem, // guest: stringZ section, float condition - its player scripts give it an item (a consumable back, or one paid for by
                 // items it just destroyed: exoskeleton on/off, repair-kit parts; host checks and spawns it)
    ctRide, // guest: u16 car (0xffff = got out), vec3 pos - it gets into a car (the host seats its character, and
            // makes it the driver when nobody drives: ctRideRole)
    ctTraderAsk, // guest: u16 trader - ours has no animation yet: the host answers with ctTraderAnim
    ctDriveKey, // guest: u16 car, u8 key (EGameActions), u8 pressed - the driving guest's keys; the host runs the car
    ctLuaAsk, // guest: stringZ op, stringZ args - its player scripts ask the host's coop_zones.guest_ask (a fixed list of ops)
    ctUseAnim, // guest: stringZ item section - its player used (ate, drank, smoked, healed with) an item: the others see it
    // host -> player
    ctOpen = 128, // u16 partner (host -> player ops start here: 1..127 are free for player -> host requests)
    ctPartnerOffer, // u32 money, u8 n, u16 ids[n]
    ctAcceptState, // u8 mine, u8 partner
    ctClosed, // u8 reason (ECoopTradeClose)
    ctNotice, // string
    ctMoney, // u16 actor, u32 money
    ctEquip, // u8 n, u16 ids[n]: restored kit items to put back into slots
    ctCondition, // 6 floats: health, radiation, psy health, satiety, thirst, power (restored kit)
    ctHeld, // u16 actor, u16 item (0xffff = empty hands): what the host's player holds
    ctGearFwd, // same as ctGear: another player's gear, from the host
    ctTask, // one quest task of the host's (coop_tasks.cpp)
    ctTaskList, // u16 total, u16 start, u16 n, n x (stringZ id, u32 crc), stringZ active task, u16 active objective
    ctTalk, // the guest's dialog: u8 status (ECoopTalk), u16 npc, then per status (coop_talk.cpp)
    ctNpcTradePrices, // u32 npc money, u8 infinite, u16 n npc items (u16 id, u32 price), u16 n guest items (u16 id, u32 price, u8 buys)
    ctMarks, // the shared map markers: u16 n, n x (u16 id, stringZ type, stringZ level, vec3 pos, stringZ hint)
    ctReward, // a quest reward offer: stringZ task, u32 money, u8 n, n x (stringZ section, u32 count, u32 price)
    ctVisualFwd, // u16 actor, stringZ model: another player's model (ctVisual, from the host)
    ctItemCond, // u16 item, float condition: the real durability of an item the guest now carries (coop_kit.cpp)
    ctTraderAnim, // u16 trader, stringZ animation: what a trader (Sidorovich) plays on the host (scripts pick it there)
    ctRocketLaunch, // u16 rocket, matrix xform, vec3 velocity: how a helicopter's rocket leaves (host)
    ctNpcAnim, // u16 n, n x {u16 stalker, 5 x stringZ animation (script, global, head, torso, legs)}: what NPCs play on the host
    ctMonsterAnim, // u16 n, n x {u16 monster, u8 restart seq, 3 x stringZ animation (global, legs, torso), float speed}
    ctMonsterHitFx, // u16 monster, vec3 hit dir, vec3 local dir, float damage: a monster's blow landed on this player
    ctNpcSound, // u16 object, stringZ sound file, stringZ bone, u16 delay ms: an NPC/monster starts a sound (host)
    ctWorldSound, // u8 sub (0 start: u32 id, stringZ file, vec3 pos, u32 flags, float delay/vol/freq/min/max; 1 move: u32 id, vec3; 2 set: u32 id, float vol, freq; 3 stop: u32 id): scripted 3D sounds
    ctTeleport, // vec3 position, float yaw (-1000 = keep): a script moves this player (host)
    ctCondDelta, // 4 floats: health, power, radiation, psy health - a script changes this player's condition (host)
    ctHudStatic, // u8 sub (0 show: stringZ id, stringZ text, float seconds left (-1 = until removed); 1 hide: stringZ id): a script's on-screen message (host)
    ctScene, // u8 op (0 lock input, 1 unlock, 2 hide HUD, 3 show HUD, 4 start tutorial: stringZ name, 5 stop tutorial, 6 hide weapon, 7 give it back): a host story scene (host)
    ctMonsterFx, // u16 monster, u8 kind (ECoopMonsterFx), float v, float v2: a monster's special attack hits this player (host)
    ctHeliPos, // u16 helicopter, vec3 position, vec3 heading/pitch/bank: where a helicopter is on the host (scripts fly it)
    ctLuaAnswer, // stringZ op, stringZ args: the host's script answers a guest (coop_guest_player.host_answer)
    ctZones, // u16 n, n x {u16 zone, u8 enabled}: anomaly zones (campfire flames too) the host's scripts switched
    ctLamps, // u16 n, n x {u16 lamp, u8 on}: lamps the host's scripts switched (and all of them for a new guest)
    ctNpcParticle, // u16 object, stringZ particle, vec3 pos, vec3 dir, vec3 up: a script plays a one-shot effect on an NPC (host)
    ctRideFwd, // u16 rider, u16 car (0xffff = got out), vec3 where it stands, u8 driver: another player in a car (host)
    ctNpcHeld, // u16 n, n x {u16 stalker, u16 item (0xffff = empty hands)}: what NPCs hold on the host
    ctRideRole, // u16 car, u8 driver: the host's answer to ctRide - this guest drives the car (1) or rides along (0)
    ctLoopParticle, // u8 sub (0 start: u32 id, stringZ name, vec3 pos/dir/up; 1 move: u32 id, vec3 pos/dir/up; 2 stop: u32 id): looped scripted effects (host)
    ctMissileThrow, // u16 missile, matrix xform, vec3 direction, float force, u16 thrower: a hand grenade/bolt leaves a hand (either way; the host forwards)
    ctLauncherShot, // u16 rocket, matrix xform, vec3 velocity, u16 shooter, stringZ grenade ammo: a player fired an under-barrel grenade (either way; the host forwards)
    ctUseAnimFwd, // u16 actor, stringZ item section: another player uses an item - play its body animation (host)
    ctNames, // guest -> host: empty (send me the names); host -> guest: u8 n, n x {u16 actor, stringZ name}: every player's chosen name
};

enum ECoopGear : u8
{
    cgWeaponFlags = 0, // scope / silencer / grenade launcher attached, laser on, weapon flashlight on (CWeapon addon flags)
    cgTorch, // head torch on
    cgWeaponFlagsOwn, // host -> the guest that carries the weapon: its flags after the host attached/detached for it
    cgZoom, // the weapon is aimed down the sights (the other machines show the aimed body pose)
};

enum ECoopTradeClose : u8
{
    ctcCancelled = 0, // the partner closed the window
    ctcDone,
    ctcFailed, // items/money changed under the deal
    ctcTooFar,
};

constexpr float COOP_GIVE_RANGE = 10.f; // metres: give / start a trade
constexpr float COOP_TRADE_KEEP_RANGE = 15.f; // a trade window closes when the players drift further apart

// is this a co-op level with another player in it (host or guest side)
bool coop_session_active();
class CInventoryItem;
// what players can hand each other: anything but quest items
bool coop_item_shareable(CInventoryItem* I);
// the other players' actors within range of the local actor (alive)
void coop_partners_in_range(xr_vector<CActor*>& out, float range);
// every frame: our player's model (it changes with the outfit worn) -> the others; -coop_test_outfit
void coop_visual_update();
void coop_names_update(); // every player's chosen name on its character (host: sets and answers; guest: asks)
// every frame: PDA messages - game hosted / joined, players joining and leaving
void coop_news_update();
// guest: Use on a scripted object -> the host does it (true = sent; the guest runs no scripts)
bool coop_guest_use(u16 object);

// local player's actions (any machine)
void coop_give_items(u16 to_actor, const xr_vector<u16>& ids);
void coop_give_money(u16 to_actor, u32 amount);
void coop_trade_request(CActor* partner);
void coop_trade_send_offer(u32 money, const xr_vector<u16>& ids);
void coop_trade_send_accept(bool on);
void coop_trade_send_close();

// network
void coop_trade_host_receive(NET_Packet& P, u16 from_actor); // host, main thread; P read position after the type
void coop_trade_client_receive(NET_Packet& P); // a message from the host to the local player
void coop_trade_host_update(); // host, every frame
void coop_held_guest_update(); // guest, every frame: show the host's player holding what it holds
void coop_gear_update(); // any machine, every frame: report our player's weapon addons / lights / head torch when they change
class CInventoryItem;
// guest: attaching / detaching a weapon addon is done by the host (it may respawn the weapon as another version, and
// spawns the detached addon). true = sent to the host (do nothing locally).
bool coop_guest_addon_request(CInventoryItem* weapon, CInventoryItem* addon, LPCSTR detach_section);

// an item changed parent: decide which machine drives it (the one whose player carries it; the host otherwise)
void coop_item_parent_changed(CObject* item);

// a PDA-style message on this machine only (never relayed to the guest)
void coop_notice(LPCSTR text); // text, or a coop_msg() message (translated here, in this player's language)
// a message for any player's screen, translated on the machine that shows it: string id + arguments.
// An argument "@id" is translated too, "#section" becomes that item's name, anything else is shown as it is.
xr_string coop_msg(LPCSTR id, std::initializer_list<xr_string> args = {});
xr_string coop_msg_render(LPCSTR msg); // -> the text in this player's language
static_assert(ctVisual < ctOpen, "guest -> host ops must stay below ctOpen");

void coop_rocket_launched(u16 rocket, const Fmatrix& xform, const Fvector& vel); // host: a helicopter fired a rocket
void coop_launcher_shot(u16 rocket, const Fmatrix& xform, const Fvector& vel, u16 shooter, LPCSTR ammo); // our player fired a grenade launcher

// COOP: players for monster AI (host): the host's own and every guest's actor, alive
class CActor;
class CObject;
void coop_for_each_player(const std::function<void(CActor*)>& f);
// does this player see the object? The local player: its real visual memory; another player: it faces the object
// (within ~60 degrees) with nothing in between (right_now: no memory, this instant)
bool coop_player_sees(const CActor* player, const CObject* what, bool right_now = false);
// host: a monster struck a guest's player - its machine shows the claw marks / shake / slowdown
void coop_monster_hit_fx(u16 monster, u16 victim, const Fvector& hit_dir, const Fvector& dir, float damage);

// COOP: NPC / monster sounds (voices, chatter, growls): host relays each one it starts; guests play the same file
// from their copy of the object (from the same bone, following it)
void coop_npc_sound(CObject* who, LPCSTR file, LPCSTR bone, u32 delay_ms); // host
void coop_npc_sound_guest_update(); // guest, every frame
void coop_lua_guest_item_spawn(LPCSTR section, float condition); // guest player scripts: alife():create of a consumable into our inventory
void coop_lua_guest_item_release(u16 id); // guest player scripts: alife():release of one of our own items
void coop_lua_host_item_release(u16 id); // host scripts: remove an item a guest carries (coop.release_item)
void coop_lua_spawn_for_guest(u16 guest, LPCSTR sect, float cond, int rounds, int addons, int ammo_type); // host scripts
void coop_send_ride(u16 car, const Fvector& pos); // guest: in / out of a car as its passenger (pos: where it stands now)
void coop_send_drive_key(u16 car, int cmd, bool pressed); // guest driver: a drive key to the host
void coop_host_ride(u16 car, bool driver); // host: our player in a car (0xffff = got out) -> every guest sees it seated
void coop_lua_guest_ask(LPCSTR op, LPCSTR args); // guest player scripts -> host coop_zones.guest_ask
void coop_lua_answer_guest(u16 guest, LPCSTR op, LPCSTR args); // host script -> that guest's coop_guest_player.host_answer
void coop_lua_add_money(u16 actor, int delta); // debug menu: host adds money to any player
LPCSTR coop_lua_item_sections(LPCSTR filter, int max_n); // debug menu: item sections matching a filter
void coop_npc_particle(CObject* who, LPCSTR name, const Fmatrix& at); // host: a script's one-shot particle on an NPC
u32 coop_loop_ps_start(LPCSTR name, const Fmatrix& at); // host: a script's looped effect starts -> its relay id (0 = not relayed)
void coop_loop_ps_move(u32 id, const Fmatrix& at);
void coop_loop_ps_stop(u32 id);

// COOP teleports (host): a script moved the host's player - guests within 25 m come along (unless the script marked
// it solo: teleport zones/pads move only who stepped in). coop_teleport_guest moves one guest (it owns its position).
void coop_host_teleported(const Fvector& from, const Fvector& to);
void coop_teleport_guest(u16 guest, const Fvector& pos, float yaw); // yaw: -1000 = keep
void coop_solo_teleport(bool solo);

// COOP devices (host scripts): change one guest's health/power/radiation/psy health by these amounts (drowning, sleep)
void coop_guest_condition(u16 guest, float health, float power, float radiation, float psy);

// COOP dialog consequences (host): while the host runs a guest's dialog step, the scripts' db.actor is still the
// host's player. Hits, condition changes, teleports and screen effects aimed at it go to that guest instead.
u16 coop_talk_acting_guest(); // 0xffff = no guest dialog step running
bool coop_talk_redirect_condition(CObject* target, float health, float power, float radiation, float psy);

// COOP story scenes (host): input lock, hidden HUD, tutorials/dreams and screen effects a STORY script starts (cutscene
// zones, xr_effects, quest scripts) reach the guests too; the host's personal ones (its death, sleep dreams, hints,
// knockdowns) don't. In a guest's dialog step they go to that guest only. Each returns true = skip it on the host.
bool coop_story_caller();
bool coop_scene_input(bool lock);
bool coop_scene_hud(bool hide);
bool coop_scene_tutorial(LPCSTR name); // nullptr = stop
bool coop_scene_weapon(bool hide); // a story script hides / gives back the player's weapon

// COOP monster abilities (host): a special attack aimed at a guest's player plays its screen/camera/body effects on
// that guest's machine. coop_monster_fx returns true when it sent them (the host must not play them on its own player).
enum ECoopMonsterFx : u8
{
    mfxStamina = 1, // v: stamina hit (drops the weapon when power runs out)
    mfxControlHit, // controller: psy control blow
    mfxTubePrepare, // controller psy "tube": wind-up sound
    mfxTubeStart, // v: glide time, v2: 1 = block the player's hands/HUD
    mfxTubeEnd,
    mfxKick, // pseudogiant stomp, v: strength 0..1
    mfxPsyDogAppear, // psy dog phantom appears
    mfxVampireGrab, // bloodsucker grabs: hands/HUD blocked
    mfxVampireEffector, // bloodsucker: the sucking camera effect
    mfxVampireDrain, // v: health loss speed (+ start, - stop)
    mfxVampireRelease, // v: wound to add
    mfxAntiAim, // v: effector index - the monster throws the player's aim off
    mfxBurerStamina, // burer: the anti-aim blow (stamina hit by the weapon's weight, may drop it)
    mfxBurerGraviPrepare, // to every guest: v: target player's id, v2: 1 start / 0 stop - the glow on the target
    mfxBurerGravi, // to every guest: v: target player's id - the gravi wave flies at it (particles + sound only)
};
u16 coop_guest_held(u16 actor); // host: the item a guest's player holds (0xffff = none)
bool coop_monster_fx(CObject* monster, const CObject* target, u8 kind, float v = 0.f, float v2 = 0.f);
void coop_monster_fx_all(CObject* monster, u8 kind, float v = 0.f, float v2 = 0.f); // host: to every guest (something they all see)

