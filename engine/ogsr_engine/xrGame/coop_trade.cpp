#include "stdafx.h"
u32 coop_level_gen(); // COOP: Level.cpp - a number per level instance (an address can repeat after a rejoin)
#include "../xr_3da/NET_Server_Trash/NET_Steam.h"
#include "ai/trader/ai_trader.h"
#include "ai/trader/trader_animation.h"
#include "Helicopter.h"
#include "Car.h"
#include "script_engine.h"
#include "../xr_3da/CameraBase.h"
#include "ai_space.h"
#include "CustomMonster.h"
#include "script_sound.h"
#include "../Include/xrRender/Kinematics.h"
#include "ai/monsters/basemonster/base_monster.h"
#include "ai/monsters/control_animation.h"
#include "actor_memory.h"
#include "visual_memory_manager.h"
#include "ai/stalker/ai_stalker.h"
#include "stalker_animation_manager.h"
#include "stalker_movement_manager.h"
#include <array>
#include <algorithm>
#include "CustomRocket.h"
#include "ExplosiveRocket.h"
#include "Missile.h"
#include "ParticlesObject.h"
#include "HangingLamp.h"
#include "CustomZone.h"
#include "xrServer_Objects_ALife_All.h"
#include "coop_trade.h"
#include "UsableScriptObject.h"
#include "HudItem.h"
#include "../xr_3da/NET_Server_Trash/NET_ENet.h"
#include "Level.h"
#include "xrServer.h"
#include "Actor.h"
#include "ActorCondition.h"
#include "Inventory.h"
#include "inventory_item.h"
#include "GameObject.h"
#include "HUDManager.h"
#include "UIGameSP.h"
#include "ui/UICoopTradeWnd.h"
#include "game_news.h"
#include "string_table.h"
#include "script_game_object.h"
#include "coop_kit.h"
#include "coop_tasks.h"
#include "coop_talk.h"
#include "coop_party.h"
#include "coop_marks.h"
#include "xrServer_Objects.h"
#include "Weapon.h"
#include "Torch.h"
#include "ai_object_location.h"
static void coop_names_send(u16 to); // the players' names (below)
static void coop_names_receive(NET_Packet& P);

extern bool g_coop_guest_live;
extern xr_set<u16> g_coop_guest_owned;
bool g_coop_news_local_only = false; // read by coop_relay_news: a co-op notice for this machine's player only
static void coop_gear_read_apply(NET_Packet& P, xr_vector<u8>* copy_out, u16 from_guest = u16(-1));
extern bool coop_net_survey(); // xrServer.cpp
static xr_map<u16, u16> g_held; // other players' hands: actor -> item (coop_held_apply)
u16 coop_guest_held(u16 actor)
{
    auto it = g_held.find(actor);
    return it == g_held.end() ? u16(0xffff) : it->second;
}
static void coop_held_apply();
static void coop_host_do_addon(NET_Packet& P, u16 from_actor);

// host: the guests whose world is loaded (client ready). The relays that send "everything" to a new guest once must
// wait for this - sends to a guest still loading are dropped (coop_send_to_actor), and it would count as done.
static void coop_ready_guests(xr_vector<u16>& out)
{
    xr_vector<u16> all;
    Level().Server->coop_for_each_guest([&](CSE_Abstract* E, LPCSTR) { all.push_back(E->ID); });
    for (u16 id : all)
        if (xrClientData* CL = Level().Server->coop_client_of_actor(id); CL && CL->net_Ready)
            out.push_back(id);
}

// host: who rides as a passenger where (rider -> car); every other guest is told, and a guest that joins later too
static xr_map<u16, std::pair<u16, bool>> g_coop_riders; // rider -> (car, drives it)
static xr_set<u16> g_coop_riders_synced;
static u32 g_coop_riders_level = 0;

static void coop_ride_send(u16 to, u16 rider, u16 car, const Fvector& pos, bool driver = false)
{
    NET_Packet P;
    P.w_begin(M_COOP_TRADE);
    P.w_u8(ctRideFwd);
    P.w_u16(rider);
    P.w_u16(car);
    P.w_vec3(pos);
    P.w_u8(driver ? 1 : 0);
    Level().Server->coop_send_to_actor(to, P);
}

static void coop_riders_level_check()
{
    if (g_coop_riders_level != coop_level_gen())
    {
        g_coop_riders.clear();
        g_coop_riders_synced.clear();
        g_coop_riders_level = coop_level_gen();
    }
}

static void coop_ride_forward(u16 rider, u16 car, const Fvector& pos, bool driver)
{
    coop_riders_level_check();
    if (car == u16(-1))
        g_coop_riders.erase(rider);
    else
        g_coop_riders[rider] = {car, driver};
    for (u16 g : g_coop_riders_synced)
        if (g != rider)
            coop_ride_send(g, rider, car, pos, driver);
}

void coop_host_ride(u16 car, bool driver)
{
    if (!g_pGameLevel || !Level().Server || Level().CoopRemote() || !Actor())
        return;
    coop_ride_forward(Actor()->ID(), car, Actor()->Position(), driver);
}

// host: a guest that was driving is gone (left, out of the car): the car stops
static void coop_release_driver(u16 guest)
{
    for (u32 i = 0; i < Level().Objects.o_count(); ++i)
        if (CCar* C = smart_cast<CCar*>(Level().Objects.o_get_by_iterator(i)); C && C->m_coop_driver == guest)
            C->coop_remote_drive(u16(-1));
}

static void coop_riders_host_update()
{
    coop_riders_level_check();
    xr_vector<u16> guests;
    coop_ready_guests(guests);
    for (auto it = g_coop_riders_synced.begin(); it != g_coop_riders_synced.end();)
        it = std::find(guests.begin(), guests.end(), *it) == guests.end() ? g_coop_riders_synced.erase(it) : std::next(it);
    for (auto it = g_coop_riders.begin(); it != g_coop_riders.end();)
    {
        if (std::find(guests.begin(), guests.end(), it->first) != guests.end() || (Actor() && it->first == Actor()->ID()))
        {
            ++it;
            continue;
        }
        coop_release_driver(it->first);
        it = g_coop_riders.erase(it);
    }
    for (u16 g : guests)
    {
        if (g_coop_riders_synced.count(g))
            continue;
        for (auto& [rider, ride] : g_coop_riders)
            if (rider != g)
                if (CObject* R = Level().Objects.net_Find(rider))
                    coop_ride_send(g, rider, ride.first, R->Position(), ride.second);
        g_coop_riders_synced.insert(g);
    }
}
static bool coop_visual_apply(u16 actor, const shared_str& vis);

bool coop_session_active()
{
    if (!g_pGameLevel || !Actor())
        return false;
    if (Level().CoopRemote())
        return true;
    return g_coop_guest_live && Level().Server;
}

bool coop_item_shareable(CInventoryItem* I)
{
    // anything but quest items (a quest item leaving with the guest could break the story)
    return I && !I->IsQuestItem() && !I->m_flags.test(CInventoryItem::FIAlwaysUntradable);
}

static CActor* coop_actor(u16 id)
{
    CObject* O = g_pGameLevel ? Level().Objects.net_Find(id) : nullptr;
    CActor* A = O ? smart_cast<CActor*>(O) : nullptr;
    return A && !A->getDestroy() ? A : nullptr;
}

void coop_partners_in_range(xr_vector<CActor*>& out, float range)
{
    out.clear();
    if (!coop_session_active())
        return;
    for (u32 i = 0; i < Level().Objects.o_count(); ++i)
    {
        CActor* A = smart_cast<CActor*>(Level().Objects.o_get_by_iterator(i));
        if (A && A != Actor() && !A->getDestroy() && A->g_Alive() && A->Position().distance_to(Actor()->Position()) <= range)
            out.push_back(A);
    }
}

xr_string coop_msg(LPCSTR id, std::initializer_list<xr_string> args)
{
    xr_string m = xr_string("@") + id;
    for (const xr_string& a : args)
        m += '\x01' + a;
    return m;
}

static xr_string coop_msg_arg(const xr_string& a)
{
    if (a.size() > 1 && a[0] == '@')
        return CStringTable().translate(a.c_str() + 1).c_str();
    if (a.size() > 1 && a[0] == '#')
    {
        LPCSTR sect = a.c_str() + 1;
        LPCSTR n = pSettings->section_exist(sect) ? READ_IF_EXISTS(pSettings, r_string, sect, "inv_name", sect) : sect;
        return CStringTable().translate(n).c_str();
    }
    return a;
}

xr_string coop_msg_render(LPCSTR msg)
{
    if (!msg || msg[0] != '@')
        return msg ? msg : "";
    xr_vector<xr_string> parts;
    for (const char *b = msg + 1, *e; ; b = e + 1)
    {
        e = strchr(b, '\x01');
        parts.emplace_back(b, e ? size_t(e - b) : strlen(b));
        if (!e)
            break;
    }
    // the translated pattern, its %s filled in order (text only - arguments are never read as a format)
    const xr_string pat = CStringTable().translate(parts[0].c_str()).c_str();
    xr_string out;
    size_t arg = 1;
    for (size_t i = 0; i < pat.size(); ++i)
        if (pat[i] == '%' && i + 1 < pat.size() && pat[i + 1] == 's')
        {
            if (arg < parts.size())
                out += coop_msg_arg(parts[arg++]);
            ++i;
        }
        else
            out += pat[i];
    return out;
}

void coop_notice(LPCSTR raw)
{
    const xr_string rendered = coop_msg_render(raw);
    LPCSTR text = rendered.c_str();
    Msg("* COOP trade: %s", text);
    if (!g_pGameLevel || !Actor())
        return;
    GAME_NEWS_DATA news;
    string1024 buf;
    xr_sprintf(buf, "%%c[255,255,255,0]%s\\n%%c[default]%s", CStringTable().translate("coop_title").c_str(), text);
    news.news_text = buf;
    news.texture_name = "ui\\ui_iconsTotal";
    news.tex_rect.set(498.f, 235.f, 83.f, 47.f);
    news.show_time = 5000;
    g_coop_news_local_only = true;
    Actor()->AddGameNews(news);
    g_coop_news_local_only = false;
}

static CUICoopTradeWnd* coop_trade_wnd()
{
    if (!g_pGameLevel || !HUD().GetUI())
        return nullptr;
    CUIGameSP* g = smart_cast<CUIGameSP*>(HUD().GetUI()->UIGame());
    return g ? g->CoopTradeMenu : nullptr;
}

// ---------------------------------------------------------------------------------------------------------------
// player -> host

static void coop_send_to_host(NET_Packet& P)
{
    if (Level().CoopRemote())
    {
        Level().Send(P, net_flags(TRUE, TRUE));
        return;
    }
    u16 type;
    P.r_begin(type);
    coop_trade_host_receive(P, Actor()->ID());
}

static void coop_begin(NET_Packet& P, ECoopTradeOp op)
{
    P.w_begin(M_COOP_TRADE);
    P.w_u8(op);
}

static void coop_write_ids(NET_Packet& P, const xr_vector<u16>& ids)
{
    const u8 n = u8(_min(ids.size(), size_t(200)));
    P.w_u8(n);
    for (u8 i = 0; i < n; ++i)
        P.w_u16(ids[i]);
}

static void coop_read_ids(NET_Packet& P, xr_vector<u16>& ids)
{
    ids.clear();
    const u8 n = P.r_u8();
    for (u8 i = 0; i < n; ++i)
        ids.push_back(P.r_u16());
}

void coop_give_items(u16 to_actor, const xr_vector<u16>& ids)
{
    if (!coop_session_active() || ids.empty())
        return;
    NET_Packet P;
    coop_begin(P, ctGive);
    P.w_u16(to_actor);
    coop_write_ids(P, ids);
    coop_send_to_host(P);
}

void coop_give_money(u16 to_actor, u32 amount)
{
    if (!coop_session_active() || !amount)
        return;
    NET_Packet P;
    coop_begin(P, ctGiveMoney);
    P.w_u16(to_actor);
    P.w_u32(amount);
    coop_send_to_host(P);
}

// guest player scripts (coop_guest_player.script): what they would do through A-Life, which only the host has
void coop_lua_guest_item_spawn(LPCSTR section, float condition)
{
    if (!section || !*section || !xrnet_is_guest() || !coop_session_active())
        return;
    NET_Packet P;
    coop_begin(P, ctSpawnItem);
    P.w_stringZ(section);
    P.w_float(condition);
    coop_send_to_host(P);
    Msg("* COOP: our player scripts give us [%s] (%.2f) - asked the host", section, condition);
}

void coop_lua_guest_item_release(u16 id)
{
    if (!xrnet_is_guest() || !g_pGameLevel || !Actor())
        return;
    CInventoryItem* I = smart_cast<CInventoryItem*>(Level().Objects.net_Find(id));
    if (!I || !I->object().H_Parent() || I->object().H_Parent() != Actor())
        return; // only our own player's items
    Msg("* COOP: our player scripts remove [%s] id[%u]", I->object().cNameSect().c_str(), id);
    I->object().DestroyObject();
}

// host scripts: remove an item a guest carries (spawned for it outside A-Life, so alife():release can not see it)
void coop_lua_host_item_release(u16 id)
{
    if (xrnet_is_guest() || !g_pGameLevel)
        return;
    CObject* O = Level().Objects.net_Find(id);
    if (!O || !smart_cast<CInventoryItem*>(O))
        return;
    Msg("* COOP: host scripts remove [%s] id[%u] (parent %u)", O->cNameSect().c_str(), id, O->H_Parent() ? O->H_Parent()->ID() : 0xffff);
    if (CGameObject* GO = smart_cast<CGameObject*>(O))
        GO->DestroyObject();
}

// ---- items a guest's player scripts make (host) ----------------------------------------------------------------------
// Consumables they give back (an item use that was refused) are allowed as such. Anything else must be paid for by
// items the guest itself just destroyed from its inventory (price x condition): an exoskeleton fitted to an outfit,
// a weapon taken apart for its addons. A request that arrives before the matching destroy waits for it.
struct SCoopSpawnWant
{
    shared_str sect;
    float cond;
};
struct SCoopCredit
{
    xr_deque<float> paid; // values of the last destroyed items
    xr_vector<SCoopSpawnWant> wants; // waiting for credit
};
static xr_map<u16, SCoopCredit> g_coop_credit;
struct SCoopSpawnWatch
{
    u16 guest;
    SCoopSpawnWant w;
    xr_vector<u16> before; // the guest's items of that kind before the spawn
};
static xr_vector<SCoopSpawnWatch> g_coop_spawn_watch; // items spawned below full condition

static float coop_item_value(LPCSTR sect, float cond)
{
    const float cost = pSettings->line_exist(sect, "cost") ? float(pSettings->r_u32(sect, "cost")) : 0.f;
    return cost * _max(cond, 0.f);
}

static bool coop_item_eatable(const shared_str& sect)
{
    return pSettings->line_exist(sect, "eat_portions_num") || pSettings->line_exist(sect, "eat_health") || pSettings->line_exist(sect, "exoskeleton_type");
}

static void coop_spawn_for_guest(CActor* G, const SCoopSpawnWant& w)
{
    CSE_Abstract* E = Level().spawn_item(w.sect.c_str(), G->Position(), G->ai_location().level_vertex_id(), G->ID(), true);
    if (CSE_ALifeInventoryItem* I = smart_cast<CSE_ALifeInventoryItem*>(E))
        I->m_fCondition = w.cond;
    NET_Packet SP;
    E->Spawn_Write(SP, TRUE);
    Level().Send(SP, net_flags(TRUE));
    F_entity_Destroy(E);
    Msg("* COOP: guest [%u] player scripts: [%s] (%.2f) into its inventory", G->ID(), w.sect.c_str(), w.cond);
    if (w.cond < 0.999f)
    {
        SCoopSpawnWatch sw{G->ID(), w, {}};
        for (PIItem I : G->inventory().m_all)
            if (I && I->object().cNameSect() == w.sect)
                sw.before.push_back(I->object().ID());
        g_coop_spawn_watch.push_back(sw);
    }
}

// a spawned item not at full condition: once it is in the guest's inventory here, it gets that condition and the
// guest is told (its own report would otherwise put back the full condition its copy spawned with)
static void coop_spawn_watch_update()
{
    for (auto it = g_coop_spawn_watch.begin(); it != g_coop_spawn_watch.end();)
    {
        CActor* G = smart_cast<CActor*>(Level().Objects.net_Find(it->guest));
        if (!G)
        {
            it = g_coop_spawn_watch.erase(it);
            continue;
        }
        bool found = false;
        for (PIItem I : G->inventory().m_all)
        {
            if (I && I->object().cNameSect() == it->w.sect && std::find(it->before.begin(), it->before.end(), I->object().ID()) == it->before.end())
            {
                I->SetCondition(it->w.cond);
                coop_kit_cond_needed(I->object().ID(), G->ID());
                found = true;
                break;
            }
        }
        it = found ? g_coop_spawn_watch.erase(it) : std::next(it);
    }
}

static void coop_credit_try(u16 guest)
{
    auto& C = g_coop_credit[guest];
    CActor* G = smart_cast<CActor*>(Level().Objects.net_Find(guest));
    if (!G || !G->g_Alive())
    {
        C.wants.clear();
        return;
    }
    for (auto it = C.wants.begin(); it != C.wants.end();)
    {
        float have = 0.f;
        for (float v : C.paid)
            have += v;
        const float need = coop_item_value(it->sect.c_str(), it->cond) / 1.25f; // a little slack: combined outfits cost more
        if (need > have)
        {
            ++it;
            continue;
        }
        for (float left = need; left > 0.f && !C.paid.empty();) // pay, oldest first
        {
            const float take = _min(left, C.paid.front());
            left -= take;
            C.paid.front() -= take;
            if (C.paid.front() <= 0.f)
                C.paid.pop_front();
        }
        coop_spawn_for_guest(G, *it);
        it = C.wants.erase(it);
    }
}

void coop_guest_item_credit(u16 guest_actor, CSE_Abstract* item)
{
    CSE_ALifeInventoryItem* I = smart_cast<CSE_ALifeInventoryItem*>(item);
    if (!I || !g_pGameLevel || !Level().Server)
        return;
    auto& C = g_coop_credit[guest_actor];
    C.paid.push_back(coop_item_value(item->s_name.c_str(), I->m_fCondition));
    while (C.paid.size() > 8)
        C.paid.pop_front();
    if (!C.wants.empty())
        coop_credit_try(guest_actor);
}

static void coop_host_spawn_request(NET_Packet& P, CActor* from, u16 from_actor)
{
    shared_str sect;
    P.r_stringZ(sect);
    const float cond = std::clamp(P.r_float(), 0.f, 1.f);
    // (co-op security review 2026-12-09: "class" too -- a section without it stopped the host with a FATAL)
    if (!sect.size() || !pSettings->section_exist(sect) || !pSettings->line_exist(sect, "inv_weight") || !pSettings->line_exist(sect, "class") || !from->g_Alive())
    {
        Msg("! COOP: guest [%u] asked for [%s]: not an inventory item", from_actor, sect.c_str());
        return;
    }
    if (coop_item_eatable(sect)) // a consumable given back: not a flood of them
    {
        static xr_map<u16, std::pair<u32, u32>> budget; // guest -> (minute, count)
        auto& b = budget[from_actor];
        const u32 minute = Device.dwTimeGlobal / 60000;
        if (b.first != minute)
            b = {minute, 0};
        if (++b.second <= 20)
        {
            coop_spawn_for_guest(from, {sect, cond});
            return;
        }
    }
    auto& C = g_coop_credit[from_actor];
    if (C.wants.size() >= 16)
    {
        Msg("! COOP: guest [%u] asked for [%s]: refused (too many waiting)", from_actor, sect.c_str());
        return;
    }
    C.wants.push_back({sect, cond});
    coop_credit_try(from_actor);
    if (!C.wants.empty())
        Msg("* COOP: guest [%u] asked for [%s] (%.2f): waits for the items it pays with", from_actor, sect.c_str(), cond);
}

// guest player scripts <-> host scripts: a guest asks (an op from coop_zones.guest_ask's fixed list), the host answers
void coop_lua_guest_ask(LPCSTR op, LPCSTR args)
{
    if (!op || !*op || !xrnet_is_guest() || !coop_session_active())
        return;
    NET_Packet P;
    coop_begin(P, ctLuaAsk);
    P.w_stringZ(op);
    P.w_stringZ(args ? args : "");
    coop_send_to_host(P);
}

// console "coop_regroup": a guest asks the host to bring it over; the host brings every guest (coop_zones.regroup)
void coop_regroup()
{
    if (!g_pGameLevel || !coop_session_active())
    {
        Msg("! COOP: coop_regroup works in a co-op game only");
        return;
    }
    if (xrnet_is_guest())
    {
        Msg("* COOP: regroup - asking the host to bring us to its player");
        coop_lua_guest_ask("regroup", "");
        return;
    }
    luabind::functor<void> f;
    if (ai().script_engine().functor<void>("coop_zones.regroup", f))
        f(-1);
}

void coop_lua_answer_guest(u16 guest, LPCSTR op, LPCSTR args)
{
    if (!op || !g_pGameLevel || !Level().Server || Level().CoopRemote())
        return;
    NET_Packet P;
    P.w_begin(M_COOP_TRADE);
    P.w_u8(ctLuaAnswer);
    P.w_stringZ(op);
    P.w_stringZ(args ? args : "");
    Level().Server->coop_send_to_actor(guest, P);
}

// host scripts (a guest's backpack): an item into a guest's inventory, as it was stored - condition, rounds (a box's
// count or a weapon's magazine), addons, round type. Guests' players are not in A-Life, so not alife():create.
void coop_lua_spawn_for_guest(u16 guest, LPCSTR sect, float cond, int rounds, int addons, int ammo_type)
{
    if (!sect || !g_pGameLevel || !Level().Server || Level().CoopRemote() || !pSettings->section_exist(sect))
        return;
    CActor* G = smart_cast<CActor*>(Level().Objects.net_Find(guest));
    if (!G) // (the host's own player too: test parts)
        return;
    CSE_Abstract* E = Level().spawn_item(sect, G->Position(), G->ai_location().level_vertex_id(), G->ID(), true);
    if (CSE_ALifeInventoryItem* I = smart_cast<CSE_ALifeInventoryItem*>(E))
        I->m_fCondition = std::clamp(cond, 0.f, 1.f);
    if (CSE_ALifeItemAmmo* A = smart_cast<CSE_ALifeItemAmmo*>(E); A && rounds >= 0)
        A->a_elapsed = u16(rounds);
    if (CSE_ALifeItemWeapon* W = smart_cast<CSE_ALifeItemWeapon*>(E))
    {
        if (rounds >= 0)
            W->a_elapsed = u16(rounds);
        if (addons >= 0)
            W->m_addon_flags.assign(u8(addons));
        if (ammo_type >= 0)
            W->ammo_type = u8(ammo_type);
    }
    NET_Packet SP;
    E->Spawn_Write(SP, TRUE);
    Level().Send(SP, net_flags(TRUE));
    F_entity_Destroy(E);
    if (cond < 0.999f)
    {
        SCoopSpawnWatch sw{G->ID(), {sect, cond}, {}};
        for (PIItem I : G->inventory().m_all)
            if (I && I->object().cNameSect() == sect)
                sw.before.push_back(I->object().ID());
        g_coop_spawn_watch.push_back(sw);
    }
    Msg("* COOP: [%s] (%.2f) into guest [%u]'s inventory (host script)", sect, cond, guest);
}

void coop_send_drive_key(u16 car, int cmd, bool pressed)
{
    if (!coop_session_active())
        return;
    NET_Packet P;
    coop_begin(P, ctDriveKey);
    P.w_u16(car);
    P.w_u8(u8(cmd));
    P.w_u8(pressed ? 1 : 0);
    coop_send_to_host(P);
}

void coop_send_ride(u16 car, const Fvector& pos)
{
    if (!coop_session_active())
        return;
    NET_Packet P;
    coop_begin(P, ctRide);
    P.w_u16(car);
    P.w_vec3(pos);
    coop_send_to_host(P);
}

void coop_trade_request(CActor* partner)
{
    if (!coop_session_active() || !partner)
        return;
    NET_Packet P;
    coop_begin(P, ctRequest);
    P.w_u16(partner->ID());
    coop_send_to_host(P);
}

void coop_trade_send_offer(u32 money, const xr_vector<u16>& ids)
{
    NET_Packet P;
    coop_begin(P, ctOffer);
    P.w_u32(money);
    coop_write_ids(P, ids);
    coop_send_to_host(P);
}

void coop_trade_send_accept(bool on)
{
    NET_Packet P;
    coop_begin(P, ctAccept);
    P.w_u8(on ? 1 : 0);
    coop_send_to_host(P);
}

void coop_trade_send_close()
{
    if (!coop_session_active())
        return;
    NET_Packet P;
    coop_begin(P, ctClose);
    coop_send_to_host(P);
}

// ---------------------------------------------------------------------------------------------------------------
// host

namespace
{
struct SCoopTradeSide
{
    u16 actor{0xffff};
    u32 money{};
    xr_vector<u16> items;
    bool accepted{};
};
struct SCoopTrade
{
    SCoopTradeSide side[2];
};
xr_vector<SCoopTrade> g_trades;
struct SCoopTradeRequest
{
    u16 to;
    u32 until;
};
xr_map<u16, SCoopTradeRequest> g_requests; // requester -> partner
} // namespace

// host -> one player (the host's own player is handled in place)
static void coop_send_to_player(u16 actor, NET_Packet& P)
{
    if (Actor() && actor == Actor()->ID())
    {
        u16 type;
        P.r_begin(type);
        coop_trade_client_receive(P);
        return;
    }
    if (Level().Server)
        Level().Server->coop_send_to_actor(actor, P);
}

static void coop_notice_to(u16 actor, LPCSTR text)
{
    NET_Packet P;
    coop_begin(P, ctNotice);
    P.w_stringZ(text);
    coop_send_to_player(actor, P);
}

// a guest picked up a story item and it went to the host (xrServer::Process_event_ownership): both are told
void coop_story_item_notice(u16 guest, LPCSTR sect)
{
    const xr_string item = xr_string("#") + sect;
    coop_notice_to(guest, coop_msg("coop_story_item_to_host", {item}).c_str());
    coop_notice(coop_msg("coop_story_item_from_guest", {item}).c_str());
}

static xr_string coop_player_name(CActor* A) { return A == Actor() ? "@coop_the_host" : "@coop_your_partner"; }

static void coop_set_money(CActor* A, u32 money)
{
    // only the host's own actor is an A-Life object (set_money(.., true) writes its server entity)
    A->set_money(money, A == Actor());
    NET_Packet P;
    coop_begin(P, ctMoney);
    P.w_u16(A->ID());
    P.w_u32(money);
    Level().Server->coop_send_to_guests(P);
}

// ---- debug menu (coop_debug.script) ----------------------------------------------------------------------------
// host: add (or take) money of any player - its own or a guest's (debug "money")
void coop_lua_add_money(u16 actor, int delta)
{
    if (!g_pGameLevel || !Level().Server || Level().CoopRemote())
        return;
    CActor* A = smart_cast<CActor*>(Level().Objects.net_Find(actor));
    if (!A)
        return;
    const s64 now = s64(A->get_money()) + delta;
    coop_set_money(A, u32(std::clamp<s64>(now, 0, 999999999)));
}

// any side: item sections for the debug menu's list - those with an inventory name, whose section or shown name
// contains `filter` (case-insensitive); "section<tab>name" lines, at most `max_n`
LPCSTR coop_lua_item_sections(LPCSTR filter, int max_n)
{
    static xr_string out;
    out.clear();
    xr_string f = filter ? filter : "";
    for (auto& c : f)
        c = char(tolower(u8(c)));
    int n = 0;
    for (const auto& [name, sect] : pSettings->sections())
    {
        if (!sect || n >= max_n)
            continue;
        LPCSTR inv = nullptr, cls = nullptr;
        // (an empty value reads as null)
        if (!sect->line_exist("inv_name", &inv) || !inv || !*inv || !sect->line_exist("class", &cls) || !sect->line_exist("cost"))
            continue;
        const xr_string sname = name.c_str();
        const xr_string shown = CStringTable().translate(inv).c_str();
        if (!f.empty())
        {
            xr_string a = sname, b = shown;
            for (auto& c : a)
                c = char(tolower(u8(c)));
            for (auto& c : b)
                c = char(tolower(u8(c)));
            if (a.find(f) == xr_string::npos && b.find(f) == xr_string::npos)
                continue;
        }
        out += sname;
        out += '\t';
        out += shown;
        out += '\n';
        ++n;
    }
    return out.c_str();
}

static bool coop_item_tradable(CObject* O, CActor* owner)
{
    CInventoryItem* I = O ? smart_cast<CInventoryItem*>(O) : nullptr;
    return I && O->H_Parent() == owner && !O->getDestroy() && coop_item_shareable(I);
}

// the ownership events the old trade code used: SELL from the old owner, BUY into the new one (host = trusted sender)
static void coop_transfer(CObject* item, CActor* from, CActor* to)
{
    NET_Packet P;
    from->u_EventGen(P, GE_TRADE_SELL, from->ID());
    P.w_u16(item->ID());
    from->u_EventSend(P);
    to->u_EventGen(P, GE_TRADE_BUY, to->ID());
    P.w_u16(item->ID());
    to->u_EventSend(P);
}

static SCoopTrade* coop_find_trade(u16 actor, int* idx = nullptr)
{
    for (SCoopTrade& t : g_trades)
        for (int s = 0; s < 2; ++s)
            if (t.side[s].actor == actor)
            {
                if (idx)
                    *idx = s;
                return &t;
            }
    return nullptr;
}

static void coop_close_trade(SCoopTrade* t, ECoopTradeClose reason, u16 skip_actor = 0xffff)
{
    const SCoopTrade copy = *t;
    g_trades.erase(g_trades.begin() + (t - g_trades.data()));
    for (const SCoopTradeSide& s : copy.side)
    {
        if (s.actor == skip_actor)
            continue;
        NET_Packet P;
        coop_begin(P, ctClosed);
        P.w_u8(reason);
        coop_send_to_player(s.actor, P);
    }
    Msg("* COOP trade: closed [%u]<->[%u] reason %u", copy.side[0].actor, copy.side[1].actor, reason);
}

static void coop_send_accept_state(const SCoopTrade& t)
{
    for (int s = 0; s < 2; ++s)
    {
        NET_Packet P;
        coop_begin(P, ctAcceptState);
        P.w_u8(t.side[s].accepted ? 1 : 0);
        P.w_u8(t.side[1 - s].accepted ? 1 : 0);
        coop_send_to_player(t.side[s].actor, P);
    }
}

static void coop_execute_trade(SCoopTrade* t)
{
    CActor* A[2] = {coop_actor(t->side[0].actor), coop_actor(t->side[1].actor)};
    bool ok = A[0] && A[1];
    for (int s = 0; ok && s < 2; ++s)
    {
        if (A[s]->get_money() < t->side[s].money)
            ok = false;
        for (u16 id : t->side[s].items)
            if (!coop_item_tradable(Level().Objects.net_Find(id), A[s]))
                ok = false;
    }
    if (!ok)
    {
        coop_close_trade(t, ctcFailed);
        return;
    }
    u32 n = 0;
    for (int s = 0; s < 2; ++s)
        for (u16 id : t->side[s].items)
        {
            coop_transfer(Level().Objects.net_Find(id), A[s], A[1 - s]);
            ++n;
        }
    const s64 m0 = s64(A[0]->get_money()) - t->side[0].money + t->side[1].money;
    const s64 m1 = s64(A[1]->get_money()) - t->side[1].money + t->side[0].money;
    if (t->side[0].money || t->side[1].money)
    {
        coop_set_money(A[0], u32(m0));
        coop_set_money(A[1], u32(m1));
    }
    Msg("* COOP trade: done [%u]<->[%u]: %u items, money %u / %u", A[0]->ID(), A[1]->ID(), n, t->side[0].money, t->side[1].money);
    coop_close_trade(t, ctcDone);
}

static void coop_launcher_apply(NET_Packet& P, u16 from_guest);
static void coop_missile_apply(NET_Packet& P, u16 from_guest);

void coop_trade_host_receive(NET_Packet& P, u16 from_actor)
{
    if (!coop_session_active() || Level().CoopRemote())
        return;
    CActor* from = coop_actor(from_actor);
    if (!from)
        return;
    const u8 op = P.r_u8();
    switch (op)
    {
    case ctLauncherShot: coop_launcher_apply(P, from_actor); break;
    case ctMissileThrow: coop_missile_apply(P, from_actor); break;
    case ctGive: {
        CActor* to = coop_actor(P.r_u16());
        xr_vector<u16> ids;
        coop_read_ids(P, ids);
        if (!to || to == from || !to->g_Alive() || !from->g_Alive())
            break;
        if (to->Position().distance_to(from->Position()) > COOP_GIVE_RANGE + 2.f)
        {
            coop_notice_to(from_actor, coop_msg("coop_too_far_give").c_str());
            break;
        }
        u32 n = 0;
        shared_str last, last_sect;
        for (u16 id : ids)
        {
            CObject* O = Level().Objects.net_Find(id);
            if (!coop_item_tradable(O, from))
                continue;
            last = smart_cast<CInventoryItem*>(O)->Name();
            last_sect = O->cNameSect();
            coop_transfer(O, from, to);
            ++n;
        }
        if (!n)
            break;
        const xr_string item = xr_string("#") + last_sect.c_str(), cnt = std::to_string(n).c_str();
        const xr_string a = n == 1 ? coop_msg("coop_gave_item", {item}) : coop_msg("coop_gave_items", {cnt, item});
        const xr_string b = n == 1 ? coop_msg("coop_got_item_from", {coop_player_name(from), item}) : coop_msg("coop_got_items_from", {coop_player_name(from), cnt, item});
        coop_notice_to(from_actor, a.c_str());
        coop_notice_to(to->ID(), b.c_str());
        Msg("* COOP trade: give [%u] -> [%u]: %u items", from_actor, to->ID(), n);
    }
    break;
    case ctGiveMoney: {
        CActor* to = coop_actor(P.r_u16());
        const u32 amount = P.r_u32();
        if (!to || to == from || !amount)
            break;
        if (to->Position().distance_to(from->Position()) > COOP_GIVE_RANGE + 2.f)
        {
            coop_notice_to(from_actor, coop_msg("coop_too_far_money").c_str());
            break;
        }
        if (from->get_money() < amount)
        {
            coop_notice_to(from_actor, coop_msg("coop_not_enough_money").c_str());
            break;
        }
        coop_set_money(from, from->get_money() - amount);
        coop_set_money(to, to->get_money() + amount);
        const xr_string sum = std::to_string(amount).c_str();
        coop_notice_to(from_actor, coop_msg("coop_gave_money", {sum}).c_str());
        coop_notice_to(to->ID(), coop_msg("coop_got_money_from", {coop_player_name(from), sum}).c_str());
        Msg("* COOP trade: give money [%u] -> [%u]: %u", from_actor, to->ID(), amount);
    }
    break;
    case ctRequest: {
        CActor* to = coop_actor(P.r_u16());
        if (!to || to == from || !to->g_Alive() || !from->g_Alive())
            break;
        if (coop_find_trade(from_actor) || coop_find_trade(to->ID()))
        {
            coop_notice_to(from_actor, coop_msg("coop_already_trading").c_str());
            break;
        }
        if (to->Position().distance_to(from->Position()) > COOP_GIVE_RANGE + 2.f)
        {
            coop_notice_to(from_actor, coop_msg("coop_too_far_trade").c_str());
            break;
        }
        auto it = g_requests.find(to->ID());
        if (it != g_requests.end() && it->second.to == from_actor && Device.dwTimeGlobal < it->second.until)
        {
            // both asked: open the window on both sides, with both players' money
            g_requests.erase(it);
            g_requests.erase(from_actor);
            SCoopTrade& t = g_trades.emplace_back();
            t.side[0].actor = to->ID();
            t.side[1].actor = from_actor;
            for (CActor* A : {from, to})
            {
                NET_Packet M;
                coop_begin(M, ctMoney);
                M.w_u16(A->ID());
                M.w_u32(A->get_money());
                Level().Server->coop_send_to_guests(M);
            }
            for (int s = 0; s < 2; ++s)
            {
                NET_Packet O;
                coop_begin(O, ctOpen);
                O.w_u16(t.side[1 - s].actor);
                coop_send_to_player(t.side[s].actor, O);
            }
            Msg("* COOP trade: opened [%u]<->[%u]", t.side[0].actor, t.side[1].actor);
            break;
        }
        g_requests[from_actor] = {to->ID(), Device.dwTimeGlobal + 30000};
        coop_notice_to(to->ID(), coop_msg("coop_trade_request_from", {coop_player_name(from)}).c_str());
        coop_notice_to(from_actor, coop_msg("coop_trade_request_sent").c_str());
        Msg("* COOP trade: request [%u] -> [%u]", from_actor, to->ID());
    }
    break;
    case ctOffer: {
        int s;
        SCoopTrade* t = coop_find_trade(from_actor, &s);
        if (!t)
            break;
        SCoopTradeSide& me = t->side[s];
        me.money = _min(P.r_u32(), from->get_money());
        xr_vector<u16> ids;
        coop_read_ids(P, ids);
        me.items.clear();
        for (u16 id : ids)
            if (coop_item_tradable(Level().Objects.net_Find(id), from) && std::find(me.items.begin(), me.items.end(), id) == me.items.end())
                me.items.push_back(id);
        t->side[0].accepted = t->side[1].accepted = false; // any change needs a fresh accept from both
        NET_Packet O;
        coop_begin(O, ctPartnerOffer);
        O.w_u32(me.money);
        coop_write_ids(O, me.items);
        coop_send_to_player(t->side[1 - s].actor, O);
        coop_send_accept_state(*t);
    }
    break;
    case ctAccept: {
        int s;
        SCoopTrade* t = coop_find_trade(from_actor, &s);
        if (!t)
            break;
        t->side[s].accepted = P.r_u8() != 0;
        if (t->side[0].accepted && t->side[1].accepted)
            coop_execute_trade(t);
        else
            coop_send_accept_state(*t);
    }
    break;
    case ctClose: {
        SCoopTrade* t = coop_find_trade(from_actor);
        if (t)
            coop_close_trade(t, ctcCancelled, from_actor);
        g_requests.erase(from_actor);
    }
    break;
    case ctKitState: coop_kit_receive_state(P, from_actor); break;
    case ctAddon: coop_host_do_addon(P, from_actor); break;
    case ctTaskNeed: coop_tasks_host_receive_need(P, from_actor); break;
    case ctTalkStart: coop_talk_host_start(from_actor, P.r_u16()); break;
    case ctTalkPick: coop_talk_host_pick(from_actor, P); break;
    case ctTalkEnd: coop_talk_host_end(from_actor); break;
    case ctRewardPick: coop_reward_host_pick(P, from_actor); break;
    case ctMarkEdit: coop_marks_host_edit(P, from_actor); break;
    case ctNpcTradeOpen: coop_npctrade_host_open(from_actor); break;
    case ctNpcDeal: coop_npctrade_host_deal(from_actor, P); break;
    case ctNpcTradeClose: coop_npctrade_host_close(from_actor); break;
    case ctHeldMine: {
        const u16 item = P.r_u16();
        if (g_held.find(from_actor) == g_held.end() || g_held[from_actor] != item)
            Msg("* COOP: guest [%u] holds item [%u]", from_actor, item);
        g_held[from_actor] = item;
    }
    break;
    case ctUse: {
        const u16 id = P.r_u16();
        CObject* O = Level().Objects.net_Find(id);
        CUsableScriptObject* U = smart_cast<CUsableScriptObject*>(O);
        // close enough to have reached it (Use works within a couple of metres; allow for lag)
        if (!U || O->Position().distance_to(from->Position()) > 5.f)
        {
            Msg("! COOP: guest [%u] Use on [%u]: not usable / too far", from_actor, id);
            break;
        }
        // A living NPC: the guest's Use is a request to talk, which coop_talk runs. Its scripted use callback is
        // written for the host's player (db.actor) and ends the guest's dialog as soon as it opens.
        CEntityAlive* EA = smart_cast<CEntityAlive*>(O);
        if (EA && EA->g_Alive() && smart_cast<CInventoryOwner*>(O) && !smart_cast<CActor*>(O))
        {
            Msg("* COOP: guest [%u] uses [%s] id[%u]: a living NPC - talk only", from_actor, O->cName().c_str(), id);
            break;
        }
        // a car: a guest gets in by itself (ctRide). The car's use script is for the host's player - it opened the
        // car's trunk on the host's screen (a moment later, past the window check below)
        if (smart_cast<CCar*>(O))
        {
            Msg("* COOP: guest [%u] uses car [%s] id[%u]: not run here (getting in is the guest's own)", from_actor, O->cName().c_str(), id);
            break;
        }
        // a backpack (dsh_rukzak): its window runs on the guest; the host's script keeps what is inside
        if (pSettings->line_exist(O->cNameSect(), "script_binding") && !xr_strcmp(pSettings->r_string(O->cNameSect(), "script_binding"), "dsh_rukzak.bind"))
        {
            luabind::functor<void> f;
            string16 sid;
            xr_sprintf(sid, "%u", id);
            if (ai().script_engine().functor<void>("coop_zones.guest_ask", f))
                f(from_actor, "stash_open", (LPCSTR)sid);
            break;
        }
        // the object's script runs here: a window it opens would open on the host's screen - close it, tell the guest
        CUIDialogWnd* before = HUD().GetUI() ? HUD().GetUI()->MainInputReceiver() : nullptr;
        U->use(from);
        CUIDialogWnd* after = HUD().GetUI() ? HUD().GetUI()->MainInputReceiver() : nullptr;
        if (after && after != before)
        {
            HUD().GetUI()->StartStopMenu(after, true);
            coop_notice_to(from_actor, coop_msg("coop_use_host_only").c_str());
            Msg("* COOP: guest [%u] Use on [%s] opened a window on the host - closed", from_actor, O->cName().c_str());
        }
        Msg("* COOP: guest [%u] uses [%s] id[%u]", from_actor, O->cName().c_str(), id);
    }
    break;
    case ctSpawnItem: coop_host_spawn_request(P, from, from_actor); break;
    case ctNames: coop_names_send(from_actor); break;
    case ctRide: {
        const u16 car = P.r_u16();
        Fvector pos;
        P.r_vec3(pos);
        // the guest drives when nobody does (not the host's player, no other guest); else it rides along
        bool driver = false;
        if (car == u16(-1))
            coop_release_driver(from_actor);
        else if (CCar* C = smart_cast<CCar*>(Level().Objects.net_Find(car)); C && C->Position().distance_to(from->Position()) > 15.f &&
                 from->m_coop_ride_car != car)
        {
            // (security review 2026-12-09: getting in needs the guest next to the car, as Use does)
            Msg("! COOP: guest [%u] asks to ride car [%u] from %.0f m away - refused", from_actor, car, C->Position().distance_to(from->Position()));
            break;
        }
        else if (C)
        {
            driver = !C->Owner() && (C->m_coop_driver == u16(-1) || C->m_coop_driver == from_actor) &&
                     !strstr(Core.Params, "-coop_test_ride"); // (the ride test is about the passenger seat)
            if (driver)
                C->coop_remote_drive(from_actor);
            NET_Packet R;
            R.w_begin(M_COOP_TRADE);
            R.w_u8(ctRideRole);
            R.w_u16(car);
            R.w_u8(driver ? 1 : 0);
            Level().Server->coop_send_to_actor(from_actor, R);
        }
        from->coop_set_ride(car, pos, driver);
        coop_ride_forward(from_actor, car, pos, driver);
        // -coop_test_ride: the host's own character pretends to be a second passenger, so the one guest of the test
        // sees what a third player would see (the forwarded seat)
        if (strstr(Core.Params, "-coop_test_ride") && Actor())
            coop_ride_send(from_actor, Actor()->ID(), car, Actor()->Position());
    }
    break;
    case ctTraderAsk: {
        const u16 id = P.r_u16();
        if (CAI_Trader* T = smart_cast<CAI_Trader*>(Level().Objects.net_Find(id)); T && T->animation().m_coop_anim_global.size())
        {
            NET_Packet R;
            R.w_begin(M_COOP_TRADE);
            R.w_u8(ctTraderAnim);
            R.w_u16(id);
            R.w_stringZ(T->animation().m_coop_anim_global.c_str());
            Level().Server->coop_send_to_actor(from_actor, R);
        }
    }
    break;
    case ctDriveKey: {
        const u16 car = P.r_u16();
        const u8 cmd = P.r_u8(), pressed = P.r_u8();
        if (CCar* C = smart_cast<CCar*>(Level().Objects.net_Find(car)); C && C->m_coop_driver == from_actor)
            C->coop_remote_key(cmd, !!pressed);
    }
    break;
    case ctUseAnim: {
        shared_str sect;
        P.r_stringZ(sect);
        if (!sect.size())
            break;
        if (CActor* A = smart_cast<CActor*>(Level().Objects.net_Find(from_actor)))
            A->coop_use_anim_start(sect.c_str());
        NET_Packet F;
        F.w_begin(M_COOP_TRADE);
        F.w_u8(ctUseAnimFwd);
        F.w_u16(from_actor);
        F.w_stringZ(sect);
        Level().Server->coop_for_each_guest([&](CSE_Abstract* E, LPCSTR) {
            if (E->ID != from_actor)
                Level().Server->coop_send_to_actor(E->ID, F);
        });
    }
    break;
    case ctLuaAsk: {
        shared_str op, args;
        P.r_stringZ(op);
        P.r_stringZ(args);
        luabind::functor<void> f;
        if (op.size() && ai().script_engine().functor<void>("coop_zones.guest_ask", f))
            f(from_actor, op.c_str(), args.c_str());
    }
    break;
    case ctSleepAsk: {
        xr_string name = "@coop_a_player";
        Level().Server->coop_for_each_guest([&](CSE_Abstract* E, LPCSTR n) {
            if (E->ID == from_actor && n && *n)
                name = n;
        });
        coop_notice(coop_msg("coop_sleep_wants", {name}).c_str());
        Msg("* COOP: guest [%u] asks to sleep", from_actor);
    }
    break;
    case ctVisual: {
        shared_str vis;
        P.r_stringZ(vis);
        if (!coop_visual_apply(from_actor, vis))
            break;
        NET_Packet F;
        F.w_begin(M_COOP_TRADE);
        F.w_u8(ctVisualFwd);
        F.w_u16(from_actor);
        F.w_stringZ(vis);
        Level().Server->coop_for_each_guest([&](CSE_Abstract* E, LPCSTR) {
            if (E->ID != from_actor)
                Level().Server->coop_send_to_actor(E->ID, F);
        });
    }
    break;
    case ctGear: {
        xr_vector<u8> raw;
        coop_gear_read_apply(P, &raw, from_actor);
        if (raw.empty())
            break;
        NET_Packet F;
        F.w_begin(M_COOP_TRADE);
        F.w_u8(ctGearFwd);
        F.w_u8(u8(raw.size() / 4));
        for (size_t i = 0; i < raw.size(); i += 4)
        {
            F.w_u16(u16(raw[i] | (raw[i + 1] << 8)));
            F.w_u8(raw[i + 2]);
            F.w_u8(raw[i + 3]);
        }
        Level().Server->coop_for_each_guest([&](CSE_Abstract* E, LPCSTR) {
            if (E->ID != from_actor)
                Level().Server->coop_send_to_actor(E->ID, F);
        });
    }
    break;
    default: Msg("! COOP trade: unknown op %u from [%u]", op, from_actor); break;
    }
}

// Traders are animated by scripts, which only the host runs: without this a guest sees Sidorovich in his unanimated
// pose (lying under his counter). Sent when it changes, and the whole set to a guest that has not had it yet.
static void coop_trader_anim_host_update()
{
    static xr_map<u16, shared_str> sent; // trader -> animation last sent
    static xr_set<u16> synced; // guests that have every trader's animation
    xr_vector<u16> guests;
    coop_ready_guests(guests);
    for (auto it = synced.begin(); it != synced.end();)
        it = std::find(guests.begin(), guests.end(), *it) == guests.end() ? synced.erase(it) : std::next(it);
    auto send = [](u16 to, u16 trader, LPCSTR anim) {
        NET_Packet P;
        P.w_begin(M_COOP_TRADE);
        P.w_u8(ctTraderAnim);
        P.w_u16(trader);
        P.w_stringZ(anim);
        Level().Server->coop_send_to_actor(to, P);
    };
    for (u32 i = 0; i < Level().Objects.o_count(); ++i)
    {
        CAI_Trader* T = smart_cast<CAI_Trader*>(Level().Objects.o_get_by_iterator(i));
        if (!T || T->getDestroy())
            continue;
        // the engine moves a model's animation only while it is drawn: a trader the host cannot see (the host outside
        // his bunker) never finishes his animation, never picks the next, and a guest watching him sees the same one
        // over and over. With guests in, every trader's animation runs (once a frame at most - UpdateTracks checks).
        if (!guests.empty())
            if (IKinematicsAnimated* KA = smart_cast<IKinematicsAnimated*>(T->Visual()))
                KA->UpdateTracks();
        LPCSTR anim = T->animation().m_coop_anim_global.c_str();
        static u32 trace_next = 0;
        if (strstr(Core.Params, "-coop_trace") && Device.dwTimeGlobal >= trace_next)
        {
            trace_next = Device.dwTimeGlobal + 5000;
            Msg("* COOP: trader [%s] here: anim [%s] script control %d script anim %d, %.0f m from the host", T->cName().c_str(), anim ? anim : "",
                int(!!T->GetScriptControl()), int(!!T->bfScriptAnimation()), T->Position().distance_to(Actor() ? Actor()->Position() : T->Position()));
        }
        if (!anim || !anim[0])
            continue;
        shared_str& last = sent[T->ID()];
        const bool changed = last != anim;
        last = anim;
        for (u16 g : guests)
            if (changed || !synced.count(g))
                send(g, T->ID(), anim);
    }
    for (u16 g : guests)
        synced.insert(g);
}

// Lamps and anomaly zones (campfire flames too) are switched by scripts (light managers, campfires, quest scenes),
// which only the host runs: guests get each change, and a guest that has not had them yet gets every one's state
template <typename T, typename IsOn>
static void coop_switches_host_update(u8 op, const xr_set<T*>& objects, IsOn is_on, xr_map<u16, u8>& sent, xr_set<u16>& synced)
{
    xr_vector<u16> guests;
    coop_ready_guests(guests);
    for (auto it = synced.begin(); it != synced.end();)
        it = std::find(guests.begin(), guests.end(), *it) == guests.end() ? synced.erase(it) : std::next(it);
    xr_vector<std::pair<u16, u8>> all, changed;
    for (T* O : objects)
    {
        if (O->getDestroy())
            continue;
        const u8 on = is_on(O) ? 1 : 0;
        auto it = sent.find(O->ID());
        const bool diff = it == sent.end() || it->second != on;
        sent[O->ID()] = on;
        all.emplace_back(O->ID(), on);
        if (diff)
            changed.emplace_back(O->ID(), on);
    }
    auto send = [op](u16 to, const xr_vector<std::pair<u16, u8>>& list) {
        for (size_t at = 0; at < list.size(); at += 300) // ~900 bytes per message
        {
            const size_t n = _min(list.size() - at, size_t(300));
            NET_Packet P;
            P.w_begin(M_COOP_TRADE);
            P.w_u8(op);
            P.w_u16(u16(n));
            for (size_t i = at; i < at + n; ++i)
            {
                P.w_u16(list[i].first);
                P.w_u8(list[i].second);
            }
            Level().Server->coop_send_to_actor(to, P);
        }
    };
    for (u16 g : guests)
    {
        if (!synced.count(g))
            send(g, all);
        else if (!changed.empty())
            send(g, changed);
        synced.insert(g);
    }
}

static void coop_lamps_host_update()
{
    static xr_map<u16, u8> lamps_sent, zones_sent;
    static xr_set<u16> lamps_synced, zones_synced;
    coop_switches_host_update(ctLamps, CHangingLamp::coop_all(), [](CHangingLamp* L) { return L->coop_is_on(); }, lamps_sent, lamps_synced);
    coop_switches_host_update(ctZones, CCustomZone::coop_all(), [](CCustomZone* Z) { return Z->IsEnabled(); }, zones_sent, zones_synced);
}

// Helicopters are flown by scripts, which only the host runs: guests get where each one is ~20 times a second
// while it flies (alive and moved since the last send).
void coop_rocket_launched(u16 rocket, const Fmatrix& xform, const Fvector& vel)
{
    if (!g_pGameLevel || !Level().Server)
        return;
    NET_Packet P;
    P.w_begin(M_COOP_TRADE);
    P.w_u8(ctRocketLaunch);
    P.w_u16(rocket);
    P.w_vec3(xform.i);
    P.w_vec3(xform.j);
    P.w_vec3(xform.k);
    P.w_vec3(xform.c);
    P.w_vec3(vel);
    Level().Server->coop_for_each_guest([&](CSE_Abstract* E, LPCSTR) { Level().Server->coop_send_to_actor(E->ID, P); });
}

// Under-barrel grenades: the rocket of a launcher is launched only on the machine whose player fired (it sets where
// it starts, its speed and who fired it). Every other copy got just the detach event, so it flew from 0,0,0 - the
// host's copy of a guest's grenade (the one that explodes for real) went off at the world origin with no shooter.
// Now the shot goes with the launch, before the detach event: guest -> host (which forwards to the other guests),
// host -> guests.
static void coop_launcher_write(NET_Packet& P, u16 rocket, const Fmatrix& xform, const Fvector& vel, u16 shooter, LPCSTR ammo)
{
    P.w_begin(M_COOP_TRADE);
    P.w_u8(ctLauncherShot);
    P.w_u16(rocket);
    P.w_vec3(xform.i);
    P.w_vec3(xform.j);
    P.w_vec3(xform.k);
    P.w_vec3(xform.c);
    P.w_vec3(vel);
    P.w_u16(shooter);
    P.w_stringZ(ammo ? ammo : "");
}

void coop_launcher_shot(u16 rocket, const Fmatrix& xform, const Fvector& vel, u16 shooter, LPCSTR ammo)
{
    if (!g_pGameLevel || !coop_session_active())
        return;
    NET_Packet P;
    coop_launcher_write(P, rocket, xform, vel, shooter, ammo);
    if (Level().CoopRemote())
        Level().Send(P, net_flags(TRUE, TRUE));
    else if (Level().Server)
        Level().Server->coop_for_each_guest([&](CSE_Abstract* E, LPCSTR) { Level().Server->coop_send_to_actor(E->ID, P); });
    Msg("* COOP: launcher grenade [%u] fired by [%u] from %.1f,%.1f,%.1f -> %s", rocket, shooter, VPUSH(xform.c), Level().CoopRemote() ? "host" : "guests");
}

// the other side's shot (r_u8 op already read); from_guest: the host forwards it to the other guests
static void coop_launcher_apply(NET_Packet& P, u16 from_guest)
{
    const u16 id = P.r_u16();
    Fmatrix X;
    X.identity();
    P.r_vec3(X.i);
    P.r_vec3(X.j);
    P.r_vec3(X.k);
    P.r_vec3(X.c);
    Fvector vel;
    P.r_vec3(vel);
    u16 shooter = P.r_u16();
    shared_str ammo;
    P.r_stringZ(ammo);
    if (from_guest != u16(-1))
    {
        // co-op (2026-12-09 security review): from a guest, the shooter is that guest (it could name anyone and
        // pin its kills on them), and the ammo must be launcher ammo -- a made-up section stopped the host, a real
        // non-grenade one was handed out when the grenade "returned" its ammo
        shooter = from_guest;
        if (ammo.size() && (!pSettings->section_exist(ammo) || !pSettings->line_exist(ammo, "fake_grenade_name")))
        {
            Msg("! COOP: launcher grenade [%u] from [%u] names [%s], not launcher ammo - ignored", id, from_guest, ammo.c_str());
            return;
        }
    }
    CCustomRocket* R = smart_cast<CCustomRocket*>(Level().Objects.net_Find(id));
    Msg("* COOP: launcher grenade [%u] fired by [%u] from %.1f,%.1f,%.1f: %s", id, shooter, VPUSH(X.c), !R ? "not here" : R->H_Parent() ? "set" : "set (already loose)");
    if (R)
    {
        R->SetLaunchParams(X, vel, Fvector().set(0, 0, 0));
        if (CExplosiveRocket* E = smart_cast<CExplosiveRocket*>(R))
        {
            E->SetInitiator(shooter);
            if (ammo.size())
                E->SetRealGrenadeName(ammo);
        }
    }
    if (from_guest != u16(-1) && Level().Server)
    {
        NET_Packet F;
        coop_launcher_write(F, id, X, vel, shooter, ammo.c_str());
        Level().Server->coop_for_each_guest([&](CSE_Abstract* E, LPCSTR) {
            if (E->ID != from_guest)
                Level().Server->coop_send_to_actor(E->ID, F);
        });
    }
}

// Hand grenades (and bolts): the thrower's machine knows the aim and strength of the throw; the other copies only
// got the release event and threw from their own idea of it (the host's copy of a guest's grenade - the one that
// really explodes - dropped a few metres ahead). The throw now goes with it, before the release: guest -> host
// (forwarded to the other guests), host (its player and NPCs) -> guests.
static void coop_missile_write(NET_Packet& P, u16 missile, const Fmatrix& m, const Fvector& dir, float force, u16 owner)
{
    P.w_begin(M_COOP_TRADE);
    P.w_u8(ctMissileThrow);
    P.w_u16(missile);
    P.w_vec3(m.i);
    P.w_vec3(m.j);
    P.w_vec3(m.k);
    P.w_vec3(m.c);
    P.w_vec3(dir);
    P.w_float(force);
    P.w_u16(owner);
}

void coop_missile_thrown(u16 missile, const Fmatrix& m, const Fvector& dir, float force, u16 owner)
{
    if (!g_pGameLevel || !coop_session_active())
        return;
    NET_Packet P;
    coop_missile_write(P, missile, m, dir, force, owner);
    if (Level().CoopRemote())
        Level().Send(P, net_flags(TRUE, TRUE));
    else if (Level().Server)
        Level().Server->coop_for_each_guest([&](CSE_Abstract* E, LPCSTR) { Level().Server->coop_send_to_actor(E->ID, P); });
    if (strstr(Core.Params, "-coop_trace"))
        Msg("* COOP: thrown [%u] by [%u] from %.1f,%.1f,%.1f force %.1f -> %s", missile, owner, VPUSH(m.c), force, Level().CoopRemote() ? "host" : "guests");
}

static void coop_missile_apply(NET_Packet& P, u16 from_guest)
{
    const u16 id = P.r_u16();
    Fmatrix m;
    m.identity();
    P.r_vec3(m.i);
    P.r_vec3(m.j);
    P.r_vec3(m.k);
    P.r_vec3(m.c);
    Fvector dir;
    P.r_vec3(dir);
    const float force = P.r_float();
    const u16 owner = P.r_u16();
    CMissile* M = smart_cast<CMissile*>(Level().Objects.net_Find(id));
    if (M)
        M->coop_set_throw(m, dir, force, smart_cast<CGameObject*>(Level().Objects.net_Find(owner)));
    if (strstr(Core.Params, "-coop_trace"))
        Msg("* COOP: thrown [%u] by [%u] from %.1f,%.1f,%.1f force %.1f: %s", id, owner, VPUSH(m.c), force, !M ? "not here" : M->H_Parent() ? "set" : "set (already loose)");
    if (from_guest != u16(-1) && Level().Server)
    {
        NET_Packet F;
        coop_missile_write(F, id, m, dir, force, owner);
        Level().Server->coop_for_each_guest([&](CSE_Abstract* E, LPCSTR) {
            if (E->ID != from_guest)
                Level().Server->coop_send_to_actor(E->ID, F);
        });
    }
}

// -coop_test_heli (host): once a guest is in, spawn a helicopter that circles the host and shoots at the guest, then
// shoot it down 25 s later
static void coop_heli_test_update()
{
    extern bool g_coop_guest_live;
    static int stage = strstr(Core.Params, "-coop_test_heli") ? 0 : 99;
    static u32 t = 0;
    if (stage >= 99 || !g_coop_guest_live || !Actor())
        return;
    CActor* guest = nullptr;
    for (u32 i = 0; i < Level().Objects.o_count() && !guest; ++i)
        if (CActor* A = smart_cast<CActor*>(Level().Objects.o_get_by_iterator(i)); A && A != Actor())
            guest = A;
    static xr_set<u16> before; // helicopters the save already had: not ours
    CHelicopter* H = nullptr; // the one we spawned: the nearest new one to the host
    for (u32 i = 0; i < Level().Objects.o_count(); ++i)
        if (CHelicopter* C = smart_cast<CHelicopter*>(Level().Objects.o_get_by_iterator(i)))
        {
            if (stage == 0)
                before.insert(C->ID());
            else if (!before.count(C->ID()) && C->state() != CHelicopter::eDead &&
                     (!H || C->Position().distance_to(Actor()->Position()) < H->Position().distance_to(Actor()->Position())))
                H = C;
        }
    if (stage == 0)
    {
        Fvector p = Actor()->Position();
        p.y += 35.f;
        Actor()->MoveActor(Fvector().set(p.x + 25.f, p.y - 35.f, p.z), Fvector().set(0, 0, 0)); // out of the guest's line of fire
        CSE_Abstract* E = Level().spawn_item("helicopter", p, Actor()->ai_location().level_vertex_id(), 0xffff, true);
        if (CSE_ALifeHelicopter* SH = smart_cast<CSE_ALifeHelicopter*>(E))
            SH->startup_animation = "idle";
        NET_Packet SP;
        E->Spawn_Write(SP, TRUE);
        Level().Send(SP, net_flags(TRUE));
        F_entity_Destroy(E);
        Msg("* COOP: test heli: spawned a helicopter over the host");
        stage = 1;
        return;
    }
    if (stage == 1 && H)
    {
        Fvector c = Actor()->Position();
        c.y += 35.f;
        H->goByRoundPath(c, 30.f, true);
        H->m_use_mgun_on_attack = !strstr(Core.Params, "-coop_test_heli_rockets");
        H->m_use_rocket_on_attack = true;
        t = Device.dwTimeGlobal + 25000;
        stage = 2;
        Msg("* COOP: test heli: [%s] circles the host", H->cName().c_str());
    }
    if (stage == 2 && H)
    {
        if (guest)
        {
            Fvector e = guest->Position();
            static const bool rockets = !!strstr(Core.Params, "-coop_test_heli_rockets");
            if (rockets) // beside the guest, so it lives to see several
                e.x += 8.f;
            H->SetEnemy(&e);
            static u32 next_rocket = 0;
            if (rockets && Device.dwTimeGlobal >= next_rocket)
            {
                next_rocket = Device.dwTimeGlobal + 4000;
                const u32 n = H->coop_test_rocket();
                Msg("* COOP: test heli: fires a rocket (%u loaded), guest health %.2f", n, guest->GetfHealth());
            }
        }
        if (Device.dwTimeGlobal >= t)
        {
            Msg("* COOP: test heli: host's helicopter shot down");
            H->coop_test_die();
            stage = 99;
        }
    }
}

static void coop_heli_host_update()
{
    coop_heli_test_update();
    static u32 next = 0;
    if (Device.dwTimeGlobal < next)
        return;
    next = Device.dwTimeGlobal + 50;
    static xr_map<u16, Fvector> sent;
    static xr_set<u16> synced, fired, dead_sent;
    xr_vector<u16> guests;
    coop_ready_guests(guests);
    for (auto it = synced.begin(); it != synced.end();)
        it = std::find(guests.begin(), guests.end(), *it) == guests.end() ? synced.erase(it) : std::next(it);
    for (u32 i = 0; i < Level().Objects.o_count(); ++i)
    {
        CHelicopter* H = smart_cast<CHelicopter*>(Level().Objects.o_get_by_iterator(i));
        if (!H || H->getDestroy())
            continue;
        const bool dead = H->state() == CHelicopter::eDead;
        if (dead && dead_sent.count(H->ID()) && !(guests.size() > synced.size()))
            continue;
        const Fvector& pos = H->XFORM().c;
        const bool firing = !dead && H->coop_firing();
        auto f = sent.find(H->ID());
        const bool moved = f == sent.end() || f->second.distance_to_sqr(pos) > 0.0001f || firing != !!fired.count(H->ID()) || (dead && !dead_sent.count(H->ID()));
        sent[H->ID()] = pos;
        if (firing)
            fired.insert(H->ID());
        else
            fired.erase(H->ID());
        if (dead)
            dead_sent.insert(H->ID());
        Fvector hpb;
        H->XFORM().getHPB(hpb.x, hpb.y, hpb.z);
        NET_Packet P;
        P.w_begin(M_COOP_TRADE);
        P.w_u8(ctHeliPos);
        P.w_u16(H->ID());
        P.w_vec3(pos);
        P.w_vec3(hpb);
        P.w_u8((firing ? 1 : 0) | (dead ? 2 : 0));
        P.w_vec3(H->coop_target());
        for (u16 g : guests)
            if (moved || !synced.count(g))
                Level().Server->coop_send_to_actor(g, P);
    }
    for (u16 g : guests)
        synced.insert(g);
}

// What each NPC holds, and whether its weapon is on its back (strapped: walking, sitting at a camp) or in its hands -
// its AI picks both on the host only. Every 200 ms: the changes, and all of them to a guest that has not had them yet.
// The low 16 bits are the item id (0xffff = nothing), bit 16 = strapped.
static void coop_npc_held_host_update()
{
    static u32 next = 0;
    if (Device.dwTimeGlobal < next)
        return;
    next = Device.dwTimeGlobal + 200;
    static xr_map<u16, u32> sent;
    static xr_set<u16> synced;
    static u32 level = 0;
    if (level != coop_level_gen())
    {
        sent.clear();
        synced.clear();
        level = coop_level_gen();
    }
    xr_vector<u16> guests;
    coop_ready_guests(guests);
    if (guests.empty())
        return;
    for (auto it = synced.begin(); it != synced.end();)
        it = std::find(guests.begin(), guests.end(), *it) == guests.end() ? synced.erase(it) : std::next(it);
    xr_vector<std::pair<u16, u32>> all, changed;
    for (u32 i = 0; i < Level().Objects.o_count(); ++i)
    {
        CAI_Stalker* S = smart_cast<CAI_Stalker*>(Level().Objects.o_get_by_iterator(i));
        if (!S || S->getDestroy() || !S->g_Alive())
            continue;
        PIItem I = S->inventory().ActiveItem();
        const CWeapon* W = I ? smart_cast<CWeapon*>(I) : nullptr;
        const u32 held = (I ? I->object().ID() : u32(0xffff)) | (W && W->strapped_mode() ? 0x10000u : 0u);
        auto it = sent.find(S->ID());
        if (it == sent.end() || it->second != held)
            changed.emplace_back(S->ID(), held);
        sent[S->ID()] = held;
        all.emplace_back(S->ID(), held);
    }
    auto send = [](u16 to, const xr_vector<std::pair<u16, u32>>& list) {
        for (size_t at = 0; at < list.size(); at += 200)
        {
            const size_t n = _min(list.size() - at, size_t(200));
            NET_Packet P;
            P.w_begin(M_COOP_TRADE);
            P.w_u8(ctNpcHeld);
            P.w_u16(u16(n));
            for (size_t k = at; k < at + n; ++k)
            {
                P.w_u16(list[k].first);
                P.w_u16(u16(list[k].second & 0xffff));
                P.w_u8(list[k].second & 0x10000u ? 1 : 0);
            }
            Level().Server->coop_send_to_actor(to, P);
        }
    };
    for (u16 g : guests)
    {
        if (!synced.count(g))
            send(g, all);
        else if (!changed.empty())
            send(g, changed);
        synced.insert(g);
    }
}

// guest: whether each NPC's weapon is on its back on the host (object_handler.cpp draws it there or in the hands
// from this, not from the guest copy's own AI)
static xr_map<u16, bool> s_coop_npc_strapped;
static u32 s_coop_npc_strapped_level = 0;
bool coop_npc_strapped(u16 npc, bool own)
{
    if (s_coop_npc_strapped_level != coop_level_gen())
        return own;
    auto it = s_coop_npc_strapped.find(npc);
    return it == s_coop_npc_strapped.end() ? own : it->second;
}

// guest: an NPC holds this item on the host - put it in its hands here (or empty them)
extern bool g_coop_npc_held_apply; // Inventory.cpp: only this relay switches a guest's NPC items
static void coop_npc_held_receive(NET_Packet& P)
{
    struct SApply
    {
        SApply() { g_coop_npc_held_apply = true; }
        ~SApply() { g_coop_npc_held_apply = false; }
    } apply;
    const u16 n = P.r_u16();
    if (strstr(Core.Params, "-coop_trace"))
        Msg("* COOP: what %u npc(s) hold, from the host", n);
    for (u16 k = 0; k < n; ++k)
    {
        const u16 id = P.r_u16(), item = P.r_u16();
        const bool strapped = !!P.r_u8();
        if (s_coop_npc_strapped_level != coop_level_gen())
        {
            s_coop_npc_strapped.clear();
            s_coop_npc_strapped_level = coop_level_gen();
        }
        s_coop_npc_strapped[id] = strapped;
        CAI_Stalker* S = smart_cast<CAI_Stalker*>(Level().Objects.net_Find(id));
        if (!S || !S->g_Alive())
            continue;
        CInventory& inv = S->inventory();
        PIItem cur = inv.ActiveItem();
        if ((cur ? cur->object().ID() : u16(0xffff)) == item)
            continue;
        if (item == u16(0xffff))
        {
            inv.Activate(NO_ACTIVE_SLOT, eGeneral, true, true);
            inv.Update(); // (a guest's NPC copy runs no inventory update of its own: switch now)
            continue;
        }
        PIItem I = nullptr;
        for (PIItem J : inv.m_all)
            if (J && J->object().ID() == item)
                I = J;
        if (!I)
        {
            if (strstr(Core.Params, "-coop_trace"))
                Msg("! COOP: npc [%s] holds item [%u] on the host - not in its inventory here", S->cName().c_str(), item);
            continue;
        }
        const u32 slot = I->GetSlot();
        if (slot == NO_ACTIVE_SLOT)
            continue;
        if (inv.ItemFromSlot(slot) != I)
            inv.Slot(I, true);
        bool ok = inv.Activate(slot, eGeneral, true, true);
        // a guest's NPC copy runs no inventory update of its own (that is where the switch happens and the weapon is
        // shown): do it now, in hand at once (no draw animation), and visible
        inv.Update();
        ok = ok && inv.ActiveItem() == I;
        if (ok)
        {
            if (CHudItem* H = I->cast_hud_item())
                H->Activate(true);
            I->object().setVisible(TRUE);
        }
        if (strstr(Core.Params, "-coop_trace"))
            Msg("* COOP: npc [%s] takes [%s] in hand (as on the host): %s", S->cName().c_str(), I->object().cNameSect().c_str(), ok ? "ok" : "refused");
    }
}

// NPC (stalker) animations: scripts (camp sitting, smart-terrain poses, scripted scenes) and the AI's movement pick them
// on the host only - without this a guest sees them stand in the default pose or slide while they walk. Every 100 ms:
// the stalkers whose layers changed, and all of them to a guest that has not had them yet.
static void coop_npc_anim_host_update()
{
    static u32 next = 0;
    if (Device.dwTimeGlobal < next)
        return;
    next = Device.dwTimeGlobal + 100;
    static xr_map<u16, std::array<u32, 5>> sent;
    static xr_set<u16> synced;
    xr_vector<u16> guests;
    coop_ready_guests(guests);
    if (guests.empty())
        return;
    for (auto it = synced.begin(); it != synced.end();)
        it = std::find(guests.begin(), guests.end(), *it) == guests.end() ? synced.erase(it) : std::next(it);
    const bool someone_new = std::any_of(guests.begin(), guests.end(), [&](u16 g) { return !synced.count(g); });

    struct SOut
    {
        NET_Packet P;
        u16 n = 0;
        u32 n_pos = 0;
    };
    auto begin = [](SOut& o) {
        o.P.w_begin(M_COOP_TRADE);
        o.P.w_u8(ctNpcAnim);
        o.n_pos = o.P.w_tell();
        o.n = 0;
        o.P.w_u16(0);
    };
    SOut changed_out, all_out;
    begin(changed_out);
    begin(all_out);
    auto flush = [&](SOut& o, bool to_new) {
        if (!o.n)
            return;
        o.P.w_seek(o.n_pos, &o.n, sizeof(o.n));
        for (u16 g : guests)
            if (to_new ? !synced.count(g) : !!synced.count(g))
                Level().Server->coop_send_to_actor(g, o.P);
        begin(o);
    };
    auto write = [](SOut& o, CAI_Stalker* S, IKinematicsAnimated* K, const MotionID* ids) {
        o.P.w_u16(S->ID());
        for (int l = 0; l < 5; ++l)
        {
            LPCSTR name = ids[l] ? K->LL_MotionDefName_dbg(ids[l]).first : nullptr;
            o.P.w_stringZ(name ? name : "");
        }
        ++o.n;
    };
    for (u32 i = 0; i < Level().Objects.o_count(); ++i)
    {
        CAI_Stalker* S = smart_cast<CAI_Stalker*>(Level().Objects.o_get_by_iterator(i));
        if (!S || S->getDestroy() || !S->g_Alive())
            continue;
        IKinematicsAnimated* K = smart_cast<IKinematicsAnimated*>(S->Visual());
        if (!K)
            continue;
        CStalkerAnimationManager& A = S->animation();
        const MotionID ids[5] = {A.script().animation(), A.global().animation(), A.head().animation(), A.torso().animation(), A.legs().animation()};
        std::array<u32, 5> v;
        for (int l = 0; l < 5; ++l)
            v[l] = ids[l] ? ids[l].val : u32(-1);
        auto f = sent.find(S->ID());
        const bool changed = f == sent.end() || f->second != v;
        sent[S->ID()] = v;
        if (changed)
        {
            write(changed_out, S, K, ids);
            if (changed_out.P.w_tell() > 6000)
                flush(changed_out, false);
        }
        if (someone_new)
        {
            write(all_out, S, K, ids);
            if (all_out.P.w_tell() > 6000)
                flush(all_out, true);
        }
    }
    flush(changed_out, false);
    flush(all_out, true);
    for (u16 g : guests)
        synced.insert(g);
}

// Monster animations (dogs, boars, flesh, bloodsuckers...): their AI runs on the host only, so a guest's copy would
// pick animations from a body it thinks stands still (sliding). Every 100 ms: monsters whose animations changed (or
// restarted: a new blend), all of them to a guest that has not had them yet.
static void coop_monster_anim_host_update()
{
    static u32 next = 0;
    if (Device.dwTimeGlobal < next)
        return;
    next = Device.dwTimeGlobal + 100;
    struct SLast
    {
        u32 ids[3];
        CBlend* blends[3];
        float speed;
        u8 seq;
    };
    static xr_map<u16, SLast> sent;
    static xr_set<u16> synced;
    xr_vector<u16> guests;
    coop_ready_guests(guests);
    if (guests.empty())
        return;
    for (auto it = synced.begin(); it != synced.end();)
        it = std::find(guests.begin(), guests.end(), *it) == guests.end() ? synced.erase(it) : std::next(it);
    const bool someone_new = std::any_of(guests.begin(), guests.end(), [&](u16 g) { return !synced.count(g); });

    struct SOut
    {
        NET_Packet P;
        u16 n = 0;
        u32 n_pos = 0;
    };
    auto begin = [](SOut& o) {
        o.P.w_begin(M_COOP_TRADE);
        o.P.w_u8(ctMonsterAnim);
        o.n_pos = o.P.w_tell();
        o.n = 0;
        o.P.w_u16(0);
    };
    SOut changed_out, all_out;
    begin(changed_out);
    begin(all_out);
    auto flush = [&](SOut& o, bool to_new) {
        if (!o.n)
            return;
        o.P.w_seek(o.n_pos, &o.n, sizeof(o.n));
        for (u16 g : guests)
            if (to_new ? !synced.count(g) : !!synced.count(g))
                Level().Server->coop_send_to_actor(g, o.P);
        begin(o);
    };
    auto write = [](SOut& o, CBaseMonster* M, IKinematicsAnimated* K, const MotionID* ids, u8 seq, float speed) {
        o.P.w_u16(M->ID());
        o.P.w_u8(seq);
        for (int l = 0; l < 3; ++l)
        {
            LPCSTR name = ids[l].valid() ? K->LL_MotionDefName_dbg(ids[l]).first : nullptr;
            o.P.w_stringZ(name ? name : "");
        }
        o.P.w_float(speed);
        ++o.n;
    };
    for (u32 i = 0; i < Level().Objects.o_count(); ++i)
    {
        CBaseMonster* M = smart_cast<CBaseMonster*>(Level().Objects.o_get_by_iterator(i));
        if (!M || M->getDestroy() || !M->g_Alive())
            continue;
        IKinematicsAnimated* K = smart_cast<IKinematicsAnimated*>(M->Visual());
        if (!K)
            continue;
        MotionID ids[3];
        CBlend* blends[3];
        float speed;
        M->control().animation().coop_get(ids, blends, speed);
        auto f = sent.find(M->ID());
        SLast now{};
        for (int l = 0; l < 3; ++l)
        {
            now.ids[l] = ids[l].valid() ? ids[l].val : u32(-1);
            now.blends[l] = blends[l];
        }
        now.speed = speed;
        bool changed = f == sent.end();
        bool restarted = false;
        if (!changed)
        {
            for (int l = 0; l < 3; ++l)
            {
                changed |= now.ids[l] != f->second.ids[l];
                restarted |= now.ids[l] == f->second.ids[l] && now.ids[l] != u32(-1) && now.blends[l] != f->second.blends[l];
            }
            changed |= restarted || _abs(now.speed - f->second.speed) > 0.05f;
        }
        now.seq = f == sent.end() ? 0 : u8(f->second.seq + (restarted ? 1 : 0));
        sent[M->ID()] = now;
        if (changed)
        {
            write(changed_out, M, K, ids, now.seq, speed);
            if (changed_out.P.w_tell() > 6000)
                flush(changed_out, false);
        }
        if (someone_new)
        {
            write(all_out, M, K, ids, now.seq, speed);
            if (all_out.P.w_tell() > 6000)
                flush(all_out, true);
        }
    }
    flush(changed_out, false);
    flush(all_out, true);
    for (u16 g : guests)
        synced.insert(g);
}

void coop_for_each_player(const std::function<void(CActor*)>& f)
{
    if (!g_pGameLevel)
        return;
    for (u32 i = 0; i < Level().Objects.o_count(); ++i)
        if (CActor* A = smart_cast<CActor*>(Level().Objects.o_get_by_iterator(i)); A && !A->getDestroy() && A->g_Alive())
            f(A);
}

bool coop_player_sees(const CActor* player, const CObject* what, bool right_now)
{
    if (!player || !what)
        return false;
    CActor* A = const_cast<CActor*>(player);
    if (A == Actor())
        return right_now ? A->memory().visual().visible_right_now(smart_cast<const CGameObject*>(what)) :
                           A->memory().visual().visible_now(smart_cast<const CGameObject*>(what));
    // another player: no visual memory here - it faces the object with a clear line between
    Fvector eye = A->Position();
    eye.y += 1.6f;
    Fvector to;
    to.sub(what->Position(), eye);
    to.y += 0.8f;
    const float dist = to.magnitude();
    if (dist < EPS_L)
        return true;
    to.div(dist);
    Fvector look;
    look.setHP(-A->Orientation().yaw, 0.f);
    Fvector flat = to;
    flat.y = 0;
    flat.normalize_safe();
    if (look.dotproduct(flat) < 0.5f) // ~60 degrees either side
        return false;
    collide::rq_result R;
    const BOOL hit = Level().ObjectSpace.RayPick(eye, to, dist, collide::rqtStatic, R, A);
    return !hit || R.range >= dist - 0.5f;
}

bool coop_monster_fx(CObject* monster, const CObject* target, u8 kind, float v, float v2)
{
    if (!monster || !target || target == Actor() || !smart_cast<const CActor*>(target) || !g_pGameLevel || !Level().Server)
        return false;
    NET_Packet P;
    P.w_begin(M_COOP_TRADE);
    P.w_u8(ctMonsterFx);
    P.w_u16(monster->ID());
    P.w_u8(kind);
    P.w_float(v);
    P.w_float(v2);
    Level().Server->coop_send_to_actor(target->ID(), P);
    Msg("* COOP: monster [%s] ability %u -> guest [%u] (%.2f %.2f)", monster->cName().c_str(), kind, target->ID(), v, v2);
    return true;
}

void coop_monster_fx_all(CObject* monster, u8 kind, float v, float v2)
{
    if (!monster || !g_pGameLevel || !Level().Server || !coop_host_live())
        return;
    NET_Packet P;
    P.w_begin(M_COOP_TRADE);
    P.w_u8(ctMonsterFx);
    P.w_u16(monster->ID());
    P.w_u8(kind);
    P.w_float(v);
    P.w_float(v2);
    Level().Server->coop_send_to_guests(P);
}

void coop_monster_hit_fx(u16 monster, u16 victim, const Fvector& hit_dir, const Fvector& dir, float damage)
{
    if (!Level().Server)
        return;
    NET_Packet P;
    P.w_begin(M_COOP_TRADE);
    P.w_u8(ctMonsterHitFx);
    P.w_u16(monster);
    P.w_vec3(hit_dir);
    P.w_vec3(dir);
    P.w_float(damage);
    Level().Server->coop_send_to_actor(victim, P);
}

void coop_npc_sound(CObject* who, LPCSTR file, LPCSTR bone, u32 delay_ms)
{
    if (!who || !file || !*file || !g_pGameLevel || !Level().Server || !smart_cast<CCustomMonster*>(who))
        return;
    NET_Packet P;
    bool any = false;
    Level().Server->coop_for_each_guest([&](CSE_Abstract* E, LPCSTR) {
        if (E->o_Position.distance_to(who->Position()) > 150.f) // beyond any NPC sound's range
            return;
        if (!any)
        {
            P.w_begin(M_COOP_TRADE);
            P.w_u8(ctNpcSound);
            P.w_u16(who->ID());
            P.w_stringZ(file);
            P.w_stringZ(bone ? bone : "");
            P.w_u16(u16(_min(delay_ms, 60000u)));
            any = true;
        }
        Level().Server->coop_send_to_actor(E->ID, P);
    });
}

// guest: the sounds the host's NPCs are playing, on our copies of them
struct SCoopVoice
{
    u16 obj;
    u16 bone;
    u32 start;
    bool started = false;
    ref_sound snd;
};
static xr_vector<SCoopVoice*> g_coop_voices;

static bool coop_voice_pos(SCoopVoice& v, CObject*& O, Fvector& pos)
{
    O = Level().Objects.net_Find(v.obj);
    if (!O || O->getDestroy())
        return false;
    pos = O->Position();
    if (IKinematics* K = smart_cast<IKinematics*>(O->Visual()); K && v.bone != BI_NONE && v.bone < K->LL_BoneCount())
    {
        Fmatrix m;
        m.mul_43(O->XFORM(), K->LL_GetBoneInstance(v.bone).mTransform);
        pos = m.c;
    }
    return true;
}

static void coop_npc_sound_receive(NET_Packet& P)
{
    const u16 id = P.r_u16();
    shared_str file, bone;
    P.r_stringZ(file);
    P.r_stringZ(bone);
    const u16 delay = P.r_u16();
    CObject* O = Level().Objects.net_Find(id);
    if (!O || g_coop_voices.size() > 64)
        return;
    SCoopVoice* v = xr_new<SCoopVoice>();
    v->obj = id;
    v->bone = BI_NONE;
    if (IKinematics* K = smart_cast<IKinematics*>(O->Visual()); K && bone.size())
        v->bone = K->LL_BoneID(bone);
    v->start = Device.dwTimeGlobal + delay;
    v->snd.create(file.c_str(), st_Effect, sg_SourceType);
    if (!v->snd._handle())
    {
        xr_delete(v);
        return;
    }
    v->snd._p->g_object = O;
    g_coop_voices.push_back(v);
    if (strstr(Core.Params, "-coop_trace"))
        Msg("* COOP: npc sound [%s] from [%s]", file.c_str(), O->cName().c_str());
}

// a script's one-shot particle effect on an NPC (a headshot in a suicide scene, ...) or at a spot (who = null: an
// exploding zombie's blast, ...) -> guests near it play it there
void coop_npc_particle(CObject* who, LPCSTR name, const Fmatrix& at)
{
    if (!name || !*name || !g_pGameLevel || !Level().Server || Level().CoopRemote() || !g_coop_guest_live)
        return;
    NET_Packet P;
    P.w_begin(M_COOP_TRADE);
    P.w_u8(ctNpcParticle);
    P.w_u16(who ? who->ID() : u16(0xffff));
    P.w_stringZ(name);
    P.w_vec3(at.c);
    P.w_vec3(at.k);
    P.w_vec3(at.j);
    Level().Server->coop_for_each_guest([&](CSE_Abstract* E, LPCSTR) {
        if (E->o_Position.distance_to(at.c) <= 200.f)
            Level().Server->coop_send_to_actor(E->ID, P);
    });
}

// a script's LOOPED effect (campfire smoke, a glow a quest lights, ...): every guest follows it while it plays -
// start / move / stop by id; a guest that joins later gets every one still playing
struct SCoopLoopPS
{
    shared_str name;
    Fmatrix m;
    Fvector sent_c;
};
static xr_map<u32, SCoopLoopPS> g_coop_lps;
static xr_set<u16> g_coop_lps_synced;
static u32 g_coop_lps_level = 0;
static u32 g_coop_lps_next = 1;

static bool coop_lps_host()
{
    if (!g_pGameLevel || !Level().Server || Level().CoopRemote())
        return false;
    if (g_coop_lps_level != coop_level_gen())
    {
        g_coop_lps.clear();
        g_coop_lps_synced.clear();
        g_coop_lps_level = coop_level_gen();
    }
    return true;
}

static void coop_lps_write_start(NET_Packet& P, u32 id, const SCoopLoopPS& L)
{
    P.w_begin(M_COOP_TRADE);
    P.w_u8(ctLoopParticle);
    P.w_u8(0);
    P.w_u32(id);
    P.w_stringZ(L.name.c_str());
    P.w_vec3(L.m.c);
    P.w_vec3(L.m.k);
    P.w_vec3(L.m.j);
}

static void coop_lps_to_synced(NET_Packet& P)
{
    for (u16 g : g_coop_lps_synced)
        Level().Server->coop_send_to_actor(g, P);
}

u32 coop_loop_ps_start(LPCSTR name, const Fmatrix& at)
{
    if (!name || !*name || !coop_lps_host())
        return 0;
    const u32 id = g_coop_lps_next++;
    SCoopLoopPS& L = g_coop_lps[id];
    L.name = name;
    L.m = at;
    L.sent_c = at.c;
    NET_Packet P;
    coop_lps_write_start(P, id, L);
    coop_lps_to_synced(P);
    if (strstr(Core.Params, "-coop_trace"))
        Msg("* COOP: looped particle [%s] #%u starts at %.0f %.0f %.0f", name, id, at.c.x, at.c.y, at.c.z);
    return id;
}

void coop_loop_ps_move(u32 id, const Fmatrix& at)
{
    if (!id || !coop_lps_host())
        return;
    auto it = g_coop_lps.find(id);
    if (it == g_coop_lps.end())
        return;
    it->second.m = at; // (a guest joining later gets this)
    if (it->second.sent_c.distance_to(at.c) < 0.05f)
        return; // direction-only changes go with the next move
    it->second.sent_c = at.c;
    NET_Packet P;
    P.w_begin(M_COOP_TRADE);
    P.w_u8(ctLoopParticle);
    P.w_u8(1);
    P.w_u32(id);
    P.w_vec3(at.c);
    P.w_vec3(at.k);
    P.w_vec3(at.j);
    coop_lps_to_synced(P);
}

void coop_loop_ps_stop(u32 id)
{
    if (!id || !coop_lps_host())
        return;
    if (!g_coop_lps.erase(id))
        return;
    NET_Packet P;
    P.w_begin(M_COOP_TRADE);
    P.w_u8(ctLoopParticle);
    P.w_u8(2);
    P.w_u32(id);
    coop_lps_to_synced(P);
    if (strstr(Core.Params, "-coop_trace"))
        Msg("* COOP: looped particle #%u stops", id);
}

// host, each frame: a guest that joined gets every looped effect still playing
static void coop_lps_host_update()
{
    if (!coop_lps_host())
        return;
    xr_vector<u16> guests;
    coop_ready_guests(guests);
    for (auto it = g_coop_lps_synced.begin(); it != g_coop_lps_synced.end();)
        it = std::find(guests.begin(), guests.end(), *it) == guests.end() ? g_coop_lps_synced.erase(it) : std::next(it);
    for (u16 g : guests)
    {
        if (g_coop_lps_synced.count(g))
            continue;
        for (auto& [id, L] : g_coop_lps)
        {
            NET_Packet P;
            coop_lps_write_start(P, id, L);
            Level().Server->coop_send_to_actor(g, P);
        }
        g_coop_lps_synced.insert(g);
    }
}

// guest: the host's looped effects playing here
static xr_map<u32, CParticlesObject*> g_coop_lps_here;
static u32 g_coop_lps_here_level = 0;

static void coop_loop_particle_receive(NET_Packet& P)
{
    if (g_coop_lps_here_level != coop_level_gen())
    {
        g_coop_lps_here.clear(); // (the old level's particle objects went with it)
        g_coop_lps_here_level = coop_level_gen();
    }
    const u8 sub = P.r_u8();
    const u32 id = P.r_u32();
    auto it = g_coop_lps_here.find(id);
    auto read_m = [&P](Fmatrix& m) {
        m.identity();
        P.r_vec3(m.c);
        P.r_vec3(m.k);
        P.r_vec3(m.j);
        m.k.normalize_safe();
        m.j.normalize_safe();
        m.i.crossproduct(m.j, m.k);
        m.i.normalize_safe();
    };
    auto stop = [](CParticlesObject* ps) {
        ps->Stop(TRUE);
        ps->SetAutoRemove(true);
    };
    if (sub == 0)
    {
        shared_str name;
        P.r_stringZ(name);
        Fmatrix m;
        read_m(m);
        if (it != g_coop_lps_here.end())
        {
            stop(it->second);
            g_coop_lps_here.erase(it);
        }
        if (!name.size())
            return;
        CParticlesObject* ps = CParticlesObject::Create(name.c_str(), FALSE);
        ps->UpdateParent(m, {});
        ps->play_at_pos(m.c);
        g_coop_lps_here[id] = ps;
        if (strstr(Core.Params, "-coop_trace"))
            Msg("* COOP: looped particle [%s] #%u plays here at %.0f %.0f %.0f", name.c_str(), id, m.c.x, m.c.y, m.c.z);
    }
    else if (sub == 1)
    {
        Fmatrix m;
        read_m(m);
        if (it != g_coop_lps_here.end())
            it->second->UpdateParent(m, {});
    }
    else if (sub == 2 && it != g_coop_lps_here.end())
    {
        stop(it->second);
        g_coop_lps_here.erase(it);
        if (strstr(Core.Params, "-coop_trace"))
            Msg("* COOP: looped particle #%u stopped here", id);
    }
}

static void coop_npc_particle_receive(NET_Packet& P)
{
    const u16 id = P.r_u16();
    shared_str name;
    P.r_stringZ(name);
    Fmatrix m;
    m.identity();
    P.r_vec3(m.c);
    P.r_vec3(m.k);
    P.r_vec3(m.j);
    if (!name.size())
        return;
    m.k.normalize_safe();
    m.j.normalize_safe();
    m.i.crossproduct(m.j, m.k);
    m.i.normalize_safe();
    CParticlesObject* ps = CParticlesObject::Create(name.c_str(), FALSE);
    if (ps->IsLooped()) // only one-shots are sent; never leave a looping one behind
    {
        CParticlesObject::Destroy(ps);
        return;
    }
    ps->SetAutoRemove(true);
    ps->UpdateParent(m, {});
    ps->play_at_pos(m.c);
    CObject* O = id == 0xffff ? nullptr : Level().Objects.net_Find(id);
    if (strstr(Core.Params, "-coop_trace") || O)
        Msg("* COOP: npc particle [%s] on [%s]", name.c_str(), O ? O->cName().c_str() : "-");
}

void coop_npc_sound_guest_update_voices();
// scripted 3D sounds (host): each started one gets an id; guests within its range follow start/move/volume/stop
static void coop_ws_send(NET_Packet& P, const Fvector& at, float range)
{
    Level().Server->coop_for_each_guest([&](CSE_Abstract* E, LPCSTR) {
        if (range < 0.f || E->o_Position.distance_to(at) <= range)
            Level().Server->coop_send_to_actor(E->ID, P);
    });
}
static bool coop_ws_host() { return g_pGameLevel && Level().Server && !Level().CoopRemote() && g_coop_guest_live; }

void coop_ws_start(CScriptSound* s, LPCSTR file, const Fvector& pos, u32 flags, float delay, float vol, float freq, float min_d, float max_d)
{
    if (!s || !file || !coop_ws_host())
        return;
    static u32 next_id = 0;
    s->m_coop_id = ++next_id;
    s->m_coop_pos = pos;
    s->m_coop_moved = Device.dwTimeGlobal;
    NET_Packet P;
    P.w_begin(M_COOP_TRADE);
    P.w_u8(ctWorldSound);
    P.w_u8(0);
    P.w_u32(s->m_coop_id);
    P.w_stringZ(file);
    P.w_vec3(pos);
    P.w_u32(flags);
    P.w_float(delay);
    P.w_float(vol);
    P.w_float(freq);
    P.w_float(min_d);
    P.w_float(max_d);
    // looped sounds go to every guest (one may walk up to a running generator); one-shots only within earshot
    coop_ws_send(P, pos, (flags & sm_Looped) ? -1.f : (max_d > 0.f ? max_d + 20.f : 150.f));
}

void coop_ws_move(CScriptSound* s, const Fvector& pos)
{
    if (!s || !s->m_coop_id || !coop_ws_host())
        return;
    if (s->m_coop_pos.distance_to(pos) < 0.3f || Device.dwTimeGlobal < s->m_coop_moved + 100)
        return;
    s->m_coop_pos = pos;
    s->m_coop_moved = Device.dwTimeGlobal;
    NET_Packet P;
    P.w_begin(M_COOP_TRADE);
    P.w_u8(ctWorldSound);
    P.w_u8(1);
    P.w_u32(s->m_coop_id);
    P.w_vec3(pos);
    coop_ws_send(P, pos, -1.f);
}

// COOP host scripts: a sound in ONE guest's head (2D, placed relative to its own player: psy voices left/right).
// sub 0 start (file, offset, looped, volume), 2 volume, 3 stop. ids are the script's own (kept apart from world sounds).
static constexpr u32 coop_ws_head_bit = 0x80000000u;
void coop_guest_sound(u16 guest, u8 sub, u32 id, LPCSTR file, const Fvector& offset, bool looped, float vol)
{
    if (!coop_ws_host())
        return;
    NET_Packet P;
    P.w_begin(M_COOP_TRADE);
    P.w_u8(ctWorldSound);
    P.w_u8(sub);
    P.w_u32(id | coop_ws_head_bit);
    if (sub == 0)
    {
        P.w_stringZ(file ? file : "");
        P.w_vec3(offset);
        P.w_u32(coop_ws_head_bit | (looped ? u32(sm_Looped) : 0u));
        P.w_float(0.f);
        P.w_float(vol);
        P.w_float(-1.f);
        P.w_float(-1.f);
        P.w_float(-1.f);
    }
    else if (sub == 2)
    {
        P.w_float(vol);
        P.w_float(-1.f);
    }
    Level().Server->coop_send_to_actor(guest, P);
}

void coop_ws_set(CScriptSound* s, float vol, float freq)
{
    if (!s || !s->m_coop_id || !coop_ws_host())
        return;
    NET_Packet P;
    P.w_begin(M_COOP_TRADE);
    P.w_u8(ctWorldSound);
    P.w_u8(2);
    P.w_u32(s->m_coop_id);
    P.w_float(vol);
    P.w_float(freq);
    coop_ws_send(P, s->m_coop_pos, -1.f);
}

void coop_ws_stop(CScriptSound* s)
{
    if (!s || !s->m_coop_id)
        return;
    const u32 id = s->m_coop_id;
    s->m_coop_id = 0;
    if (!coop_ws_host())
        return;
    NET_Packet P;
    P.w_begin(M_COOP_TRADE);
    P.w_u8(ctWorldSound);
    P.w_u8(3);
    P.w_u32(id);
    coop_ws_send(P, s->m_coop_pos, -1.f);
}

// guest: the host's scripted sounds playing here
static xr_map<u32, ref_sound*> g_coop_ws;
static u32 g_coop_ws_level = 0;

static void coop_ws_clear()
{
    for (auto& [id, snd] : g_coop_ws)
    {
        snd->stop();
        xr_delete(snd);
    }
    g_coop_ws.clear();
}

static void coop_ws_receive(NET_Packet& P)
{
    if (g_coop_ws_level != coop_level_gen())
    {
        coop_ws_clear();
        g_coop_ws_level = coop_level_gen();
    }
    const u8 sub = P.r_u8();
    const u32 id = P.r_u32();
    auto it = g_coop_ws.find(id);
    switch (sub)
    {
    case 0: {
        shared_str file;
        P.r_stringZ(file);
        Fvector pos;
        P.r_vec3(pos);
        const u32 flags = P.r_u32();
        const float delay = P.r_float(), vol = P.r_float(), freq = P.r_float(), min_d = P.r_float(), max_d = P.r_float();
        if (it != g_coop_ws.end())
        {
            it->second->stop();
            xr_delete(it->second);
            g_coop_ws.erase(it);
        }
        if (g_coop_ws.size() > 128)
            return;
        ref_sound* snd = xr_new<ref_sound>();
        snd->create(file.c_str(), st_Effect, SOUND_TYPE_NO_SOUND);
        if (!snd->_handle())
        {
            xr_delete(snd);
            return;
        }
        if (flags & coop_ws_head_bit) // in our player's head: 2D, offset from it
        {
            if (!Actor())
            {
                xr_delete(snd);
                return;
            }
            snd->play_at_pos(Actor(), pos, (flags & ~coop_ws_head_bit) | sm_2D, delay);
        }
        else
            snd->play_at_pos(nullptr, pos, flags & ~u32(sm_2D), delay);
        if (min_d > 0.f && max_d > 0.f)
        {
            snd->set_range(min_d, max_d);
        }
        if (vol >= 0.f)
            snd->set_volume(vol);
        if (freq > 0.f)
            snd->set_frequency(freq);
        g_coop_ws[id] = snd;
        if (strstr(Core.Params, "-coop_trace"))
            Msg("* COOP: world sound [%s] %s at %.0f %.0f %.0f", file.c_str(), (flags & sm_Looped) ? "looped" : "once", pos.x, pos.y, pos.z);
    }
    break;
    case 1: {
        Fvector pos;
        P.r_vec3(pos);
        if (it != g_coop_ws.end())
            it->second->set_position(pos);
    }
    break;
    case 2: {
        const float vol = P.r_float(), freq = P.r_float();
        if (it != g_coop_ws.end())
        {
            if (vol >= 0.f)
                it->second->set_volume(vol);
            if (freq > 0.f)
                it->second->set_frequency(freq);
        }
    }
    break;
    case 3:
        if (it != g_coop_ws.end())
        {
            it->second->stop();
            xr_delete(it->second);
            g_coop_ws.erase(it);
        }
        break;
    }
}

// guest, every frame: drop finished one-shots
static void coop_ws_guest_update()
{
    if (g_coop_ws_level != coop_level_gen())
    {
        coop_ws_clear();
        g_coop_ws_level = coop_level_gen();
    }
    for (auto it = g_coop_ws.begin(); it != g_coop_ws.end();)
    {
        if (!it->second->_feedback())
        {
            xr_delete(it->second);
            it = g_coop_ws.erase(it);
        }
        else
            ++it;
    }
}

// -coop_test_ride (guest): get into the host's test car as its passenger, ride while the host pushes it, get out
static void coop_ride_guest_test()
{
    static const bool on = !!strstr(Core.Params, "-coop_test_ride");
    static int step = 0;
    static u32 t = 0;
    static u16 car_id = u16(-1);
    static Fvector car0, me0, cam0;
    static int lean_key = -1, ammo0 = -1;
    if (!on || step == 4 || !Actor() || Device.dwTimeGlobal < t)
        return;
    t = Device.dwTimeGlobal + 1000;
    CCar* car = car_id != u16(-1) ? smart_cast<CCar*>(Level().Objects.net_Find(car_id)) : nullptr;
    if (step == 0)
    {
        for (u32 i = 0; i < Level().Objects.o_count() && !car; ++i)
            if (CCar* C = smart_cast<CCar*>(Level().Objects.o_get_by_iterator(i)); C && C->Position().distance_to(Actor()->Position()) < 15.f)
                car = C;
        if (!car)
            return;
        car_id = car->ID();
        Actor()->coop_test_enter_car(car);
        step = 5; // (the get-in event comes back from the host)
    }
    else if (step == 5 && car)
    {
        Msg("* COOP: test ride: got into [%s]: %s", car->cName().c_str(), Actor()->Holder() ? "passenger" : "refused");
        car0 = car->Position();
        me0 = Actor()->Position();
        step = 1;
        t = Device.dwTimeGlobal + 8000; // the host pushes it meanwhile
    }
    else if (step == 1 && car)
    {
        const float moved = car->Position().distance_to(car0), we = Actor()->Position().distance_to(me0);
        Msg("* COOP: test ride: car moved %.2f m, we moved %.2f m, seat offset %.2f m", moved, we, Actor()->Position().distance_to(car->Position()));
        // lean out of the window: the first slot key with a gun in its slot
        lean_key = -1;
        for (int k = kWPN_3; k >= kWPN_2 && lean_key < 0; --k)
            if (smart_cast<CWeapon*>(Actor()->inventory().ItemFromSlot(u32(k - kWPN_1))))
                lean_key = k;
        if (lean_key < 0)
        {
            Msg("* COOP: test ride: lean: no gun to lean out with");
            Actor()->detach_Vehicle();
            step = 2;
            return;
        }
        cam0 = Device.vCameraPosition;
        Actor()->IR_OnKeyboardPress(lean_key);
        Actor()->IR_OnKeyboardRelease(lean_key);
        step = 6;
        t = Device.dwTimeGlobal + 2500; // the weapon comes out
    }
    else if (step == 6 && car)
    {
        CWeapon* W = smart_cast<CWeapon*>(Actor()->inventory().ActiveItem());
        Fvector side = car->XFORM().i;
        const float out = _abs(Fvector().sub(Device.vCameraPosition, car->Position()).dotproduct(side)) - _abs(Fvector().sub(cam0, car->Position()).dotproduct(side));
        Msg("* COOP: test ride: lean: leaning %d, weapon [%s], hud %d, view %.2f m further out", car->m_coop_lean ? 1 : 0, W ? W->cNameSect().c_str() : "none",
            Actor()->HUDview() ? 1 : 0, out);
        ammo0 = W ? int(W->GetAmmoElapsed()) : -1;
        Actor()->IR_OnKeyboardPress(kWPN_FIRE);
        step = 7;
        t = Device.dwTimeGlobal + 400;
    }
    else if (step == 7 && car)
    {
        Actor()->IR_OnKeyboardRelease(kWPN_FIRE);
        step = 8;
        t = Device.dwTimeGlobal + 1000;
    }
    else if (step == 8 && car)
    {
        CWeapon* W = smart_cast<CWeapon*>(Actor()->inventory().ActiveItem());
        Msg("* COOP: test ride: lean: fired: ammo %d -> %d", ammo0, W ? int(W->GetAmmoElapsed()) : -1);
        Actor()->IR_OnKeyboardPress(lean_key); // the same key again: the weapon goes away
        Actor()->IR_OnKeyboardRelease(lean_key);
        step = 9;
        t = Device.dwTimeGlobal + 2500;
    }
    else if (step == 9 && car)
    {
        Msg("* COOP: test ride: lean: weapon away - leaning %d, weapon [%s]", car->m_coop_lean ? 1 : 0,
            Actor()->inventory().ActiveItem() ? Actor()->inventory().ActiveItem()->object().cNameSect().c_str() : "none");
        Actor()->detach_Vehicle();
        step = 2;
    }
    else if (step == 2)
    {
        Msg("* COOP: test ride: out: %s, %.2f m from the car", Actor()->Holder() ? "still in" : "yes", car ? Actor()->Position().distance_to(car->Position()) : -1.f);
        step = 4;
    }
}

// -coop_test_drive (guest): get into the host's test car - nobody drives it, so we get the wheel - start the engine,
// drive forward 4 s, brake, get out. Keys go through the real input path (IR_OnKeyboardPress/Release).
static void coop_drive_guest_test()
{
    static const bool on = !!strstr(Core.Params, "-coop_test_drive");
    static int step = 0;
    static u32 t = 0;
    static u16 car_id = u16(-1);
    static Fvector car0;
    if (!on || step > 6 || !Actor() || Device.dwTimeGlobal < t)
        return;
    t = Device.dwTimeGlobal + 1000;
    CCar* car = car_id != u16(-1) ? smart_cast<CCar*>(Level().Objects.net_Find(car_id)) : nullptr;
    if (step == 0)
    {
        for (u32 i = 0; i < Level().Objects.o_count() && !car; ++i)
            if (CCar* C = smart_cast<CCar*>(Level().Objects.o_get_by_iterator(i)); C && C->Position().distance_to(Actor()->Position()) < 15.f)
                car = C;
        if (!car)
            return;
        car_id = car->ID();
        Actor()->coop_test_enter_car(car);
        step = 1;
    }
    else if (step == 1 && car)
    {
        if (!car->m_coop_guest_drives)
            return; // the host's answer: we drive
        Msg("* COOP: test drive: got into [%s]: %s", car->cName().c_str(), Actor()->Holder() == car ? "in" : "refused");
        Msg("* COOP: test drive: we have the wheel");
        const float yaw0 = car->Camera()->yaw;
        Actor()->IR_OnMouseMove(300, 0); // the view must turn (the car is the host's - Remote - here)
        Msg("* COOP: test drive: view turned %.2f", _abs(car->Camera()->yaw - yaw0));
        car0 = car->Position();
        Actor()->IR_OnKeyboardPress(kENGINE);
        Actor()->IR_OnKeyboardRelease(kENGINE);
        step = 2;
        t = Device.dwTimeGlobal + 1500;
    }
    else if (step == 2 && car)
    {
        Actor()->IR_OnKeyboardPress(kFWD);
        step = 3;
        t = Device.dwTimeGlobal + 4000;
    }
    else if (step == 3 && car)
    {
        Actor()->IR_OnKeyboardRelease(kFWD);
        Actor()->IR_OnKeyboardPress(kJUMP);
        step = 4;
        t = Device.dwTimeGlobal + 2000;
    }
    else if (step == 4 && car)
    {
        Actor()->IR_OnKeyboardRelease(kJUMP);
        Msg("* COOP: test drive: car moved %.2f m, seat offset %.2f m", car->Position().distance_to(car0), Actor()->Position().distance_to(car->Position()));
        Actor()->detach_Vehicle();
        step = 5;
    }
    else if (step == 5)
    {
        Msg("* COOP: test drive: out: %s", Actor()->Holder() ? "still in" : "yes");
        step = 9;
    }
}

// -coop_test_hostfirst (guest): the host's player sits in a car (it got in first); we press Use beside it: we must get
// in as the passenger, the car must be ours here (not taken by the host's character), and the host's character must
// sit on the other side (the driver's) - user, 2026-12-03: the guest could not get in and saw the host as passenger
static void coop_hostfirst_guest_test()
{
    static const bool on = !!strstr(Core.Params, "-coop_test_hostfirst");
    static int step = 0;
    static u32 t = 0;
    static u16 car_id = u16(-1), host_id = u16(-1);
    if (!on || step > 40 || !Actor() || Device.dwTimeGlobal < t)
        return;
    t = Device.dwTimeGlobal + 1000;
    CCar* car = car_id != u16(-1) ? smart_cast<CCar*>(Level().Objects.net_Find(car_id)) : nullptr;
    CActor* host = host_id != u16(-1) ? smart_cast<CActor*>(Level().Objects.net_Find(host_id)) : nullptr;
    if (step == 0)
    {
        for (u32 i = 0; i < Level().Objects.o_count() && !car; ++i)
            if (CActor* A = smart_cast<CActor*>(Level().Objects.o_get_by_iterator(i)); A && A != Actor() && A->m_coop_ride_car != u16(-1))
            {
                car = smart_cast<CCar*>(Level().Objects.net_Find(A->m_coop_ride_car));
                host_id = A->ID();
            }
        if (!car)
            return;
        car_id = car->ID();
        Msg("* COOP: test hostfirst: the host sits in [%s] as the %s; owner here: %s", car->cName().c_str(),
            Level().Objects.net_Find(host_id) && smart_cast<CActor*>(Level().Objects.net_Find(host_id))->m_coop_ride_driver ? "driver" : "passenger",
            !car->Owner() ? "none" : car->Owner() == Actor() ? "us" : "the host's character");
        Actor()->coop_test_enter_car(car);
        step = 1;
        t = Device.dwTimeGlobal + 2000;
    }
    else if (step >= 1 && step <= (strstr(Core.Params, "-coop_test_hostdrive") ? 34 : 4) && car)
    {
        Fmatrix inv;
        inv.invert(car->XFORM());
        Fvector me, him{};
        inv.transform_tiny(me, Actor()->Position());
        if (host)
            inv.transform_tiny(him, host->Position());
        Msg("* COOP: test hostfirst: in: %s; owner here: %s; seats: us x %.2f host x %.2f (host in: %d)", Actor()->Holder() == car ? "yes" : "no",
            !car->Owner() ? "none" : car->Owner() == Actor() ? "us" : "the host's character", me.x, him.x, host && host->m_coop_ride_car == car_id);
        ++step;
    }
    else if (step == 5 || step == 35)
    {
        Actor()->detach_Vehicle();
        step = 36;
    }
    else if (step == 36)
    {
        Msg("* COOP: test hostfirst: out: %s", Actor()->Holder() ? "still in" : "yes");
        step = 99;
    }
}

// guest: a trader here with no animation from the host yet (spawned after the host sent them all) asks for it once
static void coop_trader_guest_ask()
{
    static u32 level = 0;
    static xr_set<u16> asked;
    static u32 next = 0;
    if (level != coop_level_gen())
    {
        asked.clear();
        level = coop_level_gen();
    }
    if (Device.dwTimeGlobal < next)
        return;
    next = Device.dwTimeGlobal + 500;
    for (u32 i = 0; i < Level().Objects.o_count(); ++i)
    {
        CAI_Trader* T = smart_cast<CAI_Trader*>(Level().Objects.o_get_by_iterator(i));
        if (!T || T->getDestroy() || T->animation().m_coop_anim.size() || asked.count(T->ID()))
            continue;
        asked.insert(T->ID());
        NET_Packet P;
        coop_begin(P, ctTraderAsk);
        P.w_u16(T->ID());
        coop_send_to_host(P);
        if (strstr(Core.Params, "-coop_trace"))
            Msg("* COOP: trader [%s] has no animation here yet - asking the host", T->cName().c_str());
    }
}

// guest, -coop_trace: every 5 s, how many NPCs show a weapon in hand and how many hold one that is not drawn
static void coop_npc_held_guest_trace()
{
    static const bool trace = !!strstr(Core.Params, "-coop_trace");
    static u32 next = 0;
    if (!trace || Device.dwTimeGlobal < next)
        return;
    next = Device.dwTimeGlobal + 5000;
    u32 shown = 0, hidden = 0, back = 0, back_wrong = 0;
    for (u32 i = 0; i < Level().Objects.o_count(); ++i)
    {
        CAI_Stalker* S = smart_cast<CAI_Stalker*>(Level().Objects.o_get_by_iterator(i));
        if (!S || !S->g_Alive())
            continue;
        PIItem I = S->inventory().ActiveItem();
        if (!I)
            continue;
        CHudItem* H = I->cast_hud_item();
        if (I->object().getVisible() && (!H || !H->IsHidden()))
            ++shown;
        else
            ++hidden;
        if (CWeapon* W = smart_cast<CWeapon*>(I))
        {
            back += W->strapped_mode() ? 1 : 0;
            back_wrong += W->strapped_mode() != coop_npc_strapped(S->ID(), W->strapped_mode()) ? 1 : 0;
        }
    }
    Msg("* COOP: npc weapons here: %u drawn, %u held but not drawn; %u on the back, %u not as on the host", shown, hidden, back, back_wrong);
}

void coop_npc_sound_guest_update()
{
    coop_npc_held_guest_trace();
    coop_trader_guest_ask();
    coop_drive_guest_test();
    coop_ride_guest_test();
    coop_hostfirst_guest_test();
    coop_ws_guest_update();
    coop_npc_sound_guest_update_voices();
}

void coop_npc_sound_guest_update_voices()
{
    for (u32 i = 0; i < g_coop_voices.size();)
    {
        SCoopVoice& v = *g_coop_voices[i];
        CObject* O = nullptr;
        Fvector pos;
        const bool here = coop_voice_pos(v, O, pos);
        bool done = !here;
        if (here && !v.started && Device.dwTimeGlobal >= v.start)
        {
            v.snd.play_at_pos(O, pos);
            v.started = true;
        }
        else if (here && v.started)
        {
            if (v.snd._feedback())
                v.snd.set_position(pos);
            else
                done = true;
        }
        if (done)
        {
            v.snd.stop();
            xr_delete(g_coop_voices[i]);
            g_coop_voices.erase(g_coop_voices.begin() + i);
            continue;
        }
        ++i;
    }
}

void coop_guest_condition(u16 guest, float health, float power, float radiation, float psy)
{
    if (!g_pGameLevel || !Level().Server)
        return;
    NET_Packet P;
    P.w_begin(M_COOP_TRADE);
    P.w_u8(ctCondDelta);
    P.w_float(health);
    P.w_float(power);
    P.w_float(radiation);
    P.w_float(psy);
    Level().Server->coop_send_to_actor(guest, P);
    if (strstr(Core.Params, "-coop_trace"))
        Msg("* COOP: condition change for guest [%u]: health %+.2f power %+.2f rad %+.2f psy %+.2f", guest, health, power, radiation, psy);
}

static void coop_cond_delta_receive(NET_Packet& P)
{
    const float h = P.r_float(), pw = P.r_float(), r = P.r_float(), psy = P.r_float();
    if (!Actor() || !Actor()->g_Alive())
        return;
    CActorCondition& c = Actor()->conditions();
    c.ChangeHealth(h);
    c.ChangePower(pw);
    c.ChangeRadiation(r);
    c.ChangePsyHealth(psy);
    Msg("* COOP: the host changes our condition: health %+.2f power %+.2f rad %+.2f psy %+.2f -> health %.2f", h, pw, r, psy, c.GetHealth());
}

static bool g_coop_solo_tp = false;
void coop_solo_teleport(bool solo) { g_coop_solo_tp = solo; }

void coop_teleport_guest(u16 guest, const Fvector& pos, float yaw)
{
    if (!g_pGameLevel || !Level().Server)
        return;
    NET_Packet P;
    P.w_begin(M_COOP_TRADE);
    P.w_u8(ctTeleport);
    P.w_vec3(pos);
    P.w_float(yaw);
    Level().Server->coop_send_to_actor(guest, P);
    Msg("* COOP: teleport guest [%u] to %.1f %.1f %.1f", guest, pos.x, pos.y, pos.z);
}

void coop_host_teleported(const Fvector& from, const Fvector& to)
{
    if (g_coop_solo_tp || !g_pGameLevel || !Level().Server || !g_coop_guest_live)
        return;
    Level().Server->coop_for_each_guest([&](CSE_Abstract* E, LPCSTR) {
        CObject* G = Level().Objects.net_Find(E->ID);
        if (!G || G->Position().distance_to(from) > 25.f)
            return;
        // keep the guest beside the host (same side, at most 1.5 m away), so they don't land inside each other
        Fvector off;
        off.sub(G->Position(), from);
        off.y = 0.f;
        float len = off.magnitude();
        if (len < 0.3f)
            off.set(1.f, 0.f, 0.f), len = 1.f;
        off.mul(_min(len, 1.5f) / len);
        coop_teleport_guest(E->ID, Fvector().add(to, off), -1000.f);
    });
}

static void coop_teleport_receive(NET_Packet& P)
{
    Fvector pos;
    P.r_vec3(pos);
    const float yaw = P.r_float();
    if (!Actor())
        return;
    Fmatrix F = Actor()->XFORM();
    F.c = pos;
    Actor()->ForceTransform(F);
    if (yaw > -999.f && Actor()->cam_Active())
        Actor()->cam_Active()->Set(yaw, 0, 0);
    Msg("* COOP: the host teleports us to %.1f %.1f %.1f", pos.x, pos.y, pos.z);
}

// ---- story scenes ------------------------------------------------------------------------------------------------
bool coop_story_caller()
{
    lua_State* L = ai().script_engine().lua();
    if (!L)
        return false;
    static const char* story[] = {"sr_cutscene", "xr_effects", "tasks_functor", "jekan_work", "jekan_update", "ogse_quests", "ogsm_quests", "dialogs_aes", "dialogs"};
    static const char* personal[] = {"ogsr_actor_death", "ogse_sleep_mgr", "_g", "ogse_critical_hit", "ogsr_body_states", "ogsr_actor_animation", "ogse_hud_control",
                                     "bind_statpkm", "jekan_devices2", "xr_meet", "rx_facer", "rx_knife", "ogsr_items_anims", "ogse_psycho_fov"};
    static const char* personal_fn[] = {"actor_punch"};
    bool is_story = false;
    lua_Debug ar;
    for (int level = 0; level < 32 && lua_getstack(L, level, &ar); ++level)
    {
        if (!lua_getinfo(L, "Sn", &ar) || !ar.source || ar.source[0] != '@')
            continue;
        const char* base = ar.source + 1;
        for (const char* p = base; *p; ++p)
            if (*p == '\\' || *p == '/')
                base = p + 1;
        string128 name;
        strncpy_s(name, base, _TRUNCATE);
        if (char* dot = strrchr(name, '.'))
            *dot = 0;
        for (const char* p : personal)
            if (!_stricmp(name, p))
                return false;
        if (ar.name)
            for (const char* f : personal_fn)
                if (!strcmp(ar.name, f))
                    return false;
        for (const char* p : story)
            if (!_stricmp(name, p))
                is_story = true;
    }
    return is_story;
}

static bool g_scene_locked = false, g_scene_hidden = false, g_scene_tut = false, g_scene_weapon = false;

static void coop_scene_send(u16 to, u8 op, LPCSTR name = "")
{
    NET_Packet P;
    P.w_begin(M_COOP_TRADE);
    P.w_u8(ctScene);
    P.w_u8(op);
    P.w_stringZ(name);
    if (to != 0xffff)
        Level().Server->coop_send_to_actor(to, P);
    else
        Level().Server->coop_for_each_guest([&](CSE_Abstract* E, LPCSTR) { Level().Server->coop_send_to_actor(E->ID, P); });
    Msg("* COOP: scene op %u [%s] -> %s", op, name, to == 0xffff ? "all guests" : "the talking guest");
}

// on: lock/hide/start; returns true when only the talking guest gets it (the host skips it)
static bool coop_scene_op(bool on, bool& state, u8 op_on, u8 op_off, LPCSTR name = "")
{
    if (!g_pGameLevel || !Level().Server || !g_coop_guest_live)
        return false;
    if (on)
    {
        if (const u16 g = coop_talk_acting_guest(); g != 0xffff)
        {
            state = true;
            coop_scene_send(g, op_on, name);
            return true;
        }
        if (!coop_story_caller())
            return false;
        state = true;
        coop_scene_send(0xffff, op_on, name);
        return false;
    }
    if (state)
    {
        state = false;
        coop_scene_send(0xffff, op_off);
    }
    return false;
}

bool coop_scene_input(bool lock) { return coop_scene_op(lock, g_scene_locked, 0, 1); }
bool coop_scene_hud(bool hide) { return coop_scene_op(hide, g_scene_hidden, 2, 3); }
bool coop_scene_tutorial(LPCSTR name) { return coop_scene_op(name != nullptr, g_scene_tut, 4, 5, name ? name : ""); }
bool coop_scene_weapon(bool hide) { return coop_scene_op(hide, g_scene_weapon, 6, 7); }

// a guest joined during a scene: lock it too
static void coop_scene_resend()
{
    if (g_scene_locked)
        coop_scene_send(0xffff, 0);
    if (g_scene_hidden)
        coop_scene_send(0xffff, 2);
    if (g_scene_weapon)
        coop_scene_send(0xffff, 6);
}

void hide_indicators(); // level_script.cpp
void show_indicators();
void start_tutorial(LPCSTR name); // game_sv_base_script.cpp
void stop_tutorial();
extern bool g_bDisableAllInput;

static void coop_scene_receive(NET_Packet& P)
{
    const u8 op = P.r_u8();
    shared_str name;
    P.r_stringZ(name);
    Msg("* COOP: the host's scene: op %u [%s]", op, name.c_str());
    switch (op)
    {
    case 0:
        g_bDisableAllInput = true;
        if (Actor())
            Actor()->PickupModeOff();
        break;
    case 1: g_bDisableAllInput = false; break;
    case 2:
        if (HUD().GetUI())
            hide_indicators();
        break;
    case 3:
        if (HUD().GetUI())
            show_indicators();
        break;
    case 6:
    case 7:
        if (Actor())
            Actor()->SetWeaponHideState(INV_STATE_BLOCK_ALL, op == 6);
        break;
    case 4: start_tutorial(name.c_str()); break;
    case 5: stop_tutorial(); break;
    }
}

// ---- HUD messages: what the host's scripts put on screen (quest timers, story thoughts, warnings) -> guests ----------
// Statics about the host's own player (its air, boosters, sleep need, quick slots, debug) stay on the host.
static bool coop_hud_personal(const char* id)
{
    static const char* prefixes[] = {"oxygen_hud", "item_used", "has_trouble", "biomap", "static_radiation", "static_psy", "quick_slot",
                                     "static_anim", "can_not_sleep_static", "need_sleep_static", "shelter_static", "indicator_booster",
                                     "quicklaunch_hint", "btr_hud", "ogse_debug", "hud_time_text", "detector_upgrade_hud", "cs_psy_danger",
                                     "ogse_weather", "monster_claws", "controller_fx", "game_saved", "not_enough_money"};
    for (const char* p : prefixes)
        if (!strncmp(id, p, xr_strlen(p)))
            return true;
    const size_t n = xr_strlen(id);
    return n >= 6 && !strcmp(id + n - 6, "_debug");
}

static xr_map<shared_str, xr_string> g_coop_hud_sent; // id -> text the guests were sent
static u32 g_coop_hud_next = 0;
static int g_coop_hud_guests = -1;

static void coop_hud_send(u8 sub, const shared_str& id, LPCSTR text, float left)
{
    NET_Packet P;
    P.w_begin(M_COOP_TRADE);
    P.w_u8(ctHudStatic);
    P.w_u8(sub);
    P.w_stringZ(id.c_str());
    if (sub == 0)
    {
        P.w_stringZ(text);
        P.w_float(left);
    }
    Level().Server->coop_for_each_guest([&](CSE_Abstract* E, LPCSTR) { Level().Server->coop_send_to_actor(E->ID, P); });
    if (strstr(Core.Params, "-coop_trace"))
        Msg("* COOP: hud static %s [%s] '%s'", sub == 0 ? "show" : "hide", id.c_str(), sub == 0 ? text : "");
}

static void coop_hud_host_update()
{
    if (Device.dwTimeGlobal < g_coop_hud_next || !HUD().GetUI() || !HUD().GetUI()->UIGame())
        return;
    g_coop_hud_next = Device.dwTimeGlobal + 200;
    int guests = 0;
    Level().Server->coop_for_each_guest([&](CSE_Abstract*, LPCSTR) { ++guests; });
    if (guests != g_coop_hud_guests) // someone joined or left: send all again
    {
        g_coop_hud_guests = guests;
        g_coop_hud_sent.clear();
        coop_scene_resend();
    }
    if (!guests)
        return;
    xr_set<shared_str> now;
    for (SDrawStaticStruct& s : HUD().GetUI()->UIGame()->m_custom_statics)
    {
        if (!s.m_coop_script || !s.wnd() || !s.IsActual() || coop_hud_personal(s.m_name.c_str()) || now.count(s.m_name))
            continue;
        now.insert(s.m_name);
        LPCSTR text = s.wnd()->GetText();
        if (!text)
            text = "";
        auto it = g_coop_hud_sent.find(s.m_name);
        if (it != g_coop_hud_sent.end() && it->second == text)
            continue;
        g_coop_hud_sent[s.m_name] = text;
        coop_hud_send(0, s.m_name, text, s.m_endTime < 0 ? -1.f : s.m_endTime - Device.fTimeGlobal);
    }
    for (auto it = g_coop_hud_sent.begin(); it != g_coop_hud_sent.end();)
        if (!now.count(it->first))
        {
            coop_hud_send(1, it->first, "", 0.f);
            it = g_coop_hud_sent.erase(it);
        }
        else
            ++it;
}

static void coop_hud_receive(NET_Packet& P)
{
    const u8 sub = P.r_u8();
    shared_str id;
    P.r_stringZ(id);
    xr_string text;
    float left = -1.f;
    if (sub == 0)
    {
        P.r_stringZ(text);
        left = P.r_float();
    }
    if (!HUD().GetUI() || !HUD().GetUI()->UIGame())
        return;
    CUIGameCustom* ui = HUD().GetUI()->UIGame();
    if (sub == 1)
    {
        ui->RemoveCustomStatic(id.c_str());
        return;
    }
    SDrawStaticStruct* s = ui->AddCustomStatic(id.c_str(), true);
    if (!s)
        return;
    if (!text.empty() && s->wnd())
        s->wnd()->SetText(text.c_str());
    s->m_endTime = left < 0.f ? -1.f : Device.fTimeGlobal + left;
    Msg("* COOP: the host shows [%s] '%s'", id.c_str(), text.c_str());
}

xr_vector<Fvector> g_coop_viewers; // host: where each guest's player is (CCustomMonster::shedule_Scale)

void coop_trade_host_update()
{
    g_coop_viewers.clear();
    if (Level().Server)
        Level().Server->coop_for_each_guest([&](CSE_Abstract* E, LPCSTR) {
            if (CObject* G = Level().Objects.net_Find(E->ID))
                g_coop_viewers.push_back(G->Position());
        });
    // -coop_trace: frames per second here, and how many frames a walking NPC near a guest really moved (the guest
    // sees its moves only as often as it moves here), every 5 s
    static const bool trace = !!strstr(Core.Params, "-coop_trace");
    if (trace && !g_coop_viewers.empty())
    {
        static xr_map<u16, Fvector> last;
        static u32 frames = 0, npc_frames = 0, npc_moved = 0, next = 0, t0 = 0;
        ++frames;
        for (u32 i = 0; i < Level().Objects.o_count(); ++i)
        {
            CAI_Stalker* S = smart_cast<CAI_Stalker*>(Level().Objects.o_get_by_iterator(i));
            if (!S || !S->g_Alive() || S->getDestroy())
                continue;
            bool near_guest = false;
            for (const Fvector& p : g_coop_viewers)
                near_guest = near_guest || p.distance_to(S->Position()) < 40.f;
            auto it = last.find(S->ID());
            if (near_guest && it != last.end() && S->movement().speed() > 0.5f)
            {
                ++npc_frames;
                if (!it->second.similar(S->Position(), 0.001f))
                    ++npc_moved;
            }
            last[S->ID()] = S->Position();
        }
        if (Device.dwTimeGlobal >= next)
        {
            if (next)
                Msg("* COOP: host frames %.0f per s; walking npcs near a guest moved in %u of %u frames", frames * 1000.f / float(Device.dwTimeGlobal - t0), npc_moved,
                    npc_frames);
            frames = npc_frames = npc_moved = 0;
            t0 = Device.dwTimeGlobal;
            next = Device.dwTimeGlobal + 5000;
        }
    }
    if (Level().Server)
    {
        coop_trader_anim_host_update();
        coop_lamps_host_update();
        coop_lps_host_update();
        coop_npc_held_host_update();
        coop_riders_host_update();
        coop_spawn_watch_update();
        coop_heli_host_update();
        coop_npc_anim_host_update();
        coop_monster_anim_host_update();
        coop_hud_host_update();
        // -coop_test_artbelt (host): give each guest enough of one artefact to go past an immunity limit (the guest
        // wears them: the host's artefact script must then burn the guest)
        static const bool art_test = !!strstr(Core.Params, "-coop_test_artbelt");
        static bool art_given = false;
        if (art_test && !art_given && g_coop_guest_live)
        {
            art_given = true;
            LPCSTR kinds[] = {"burn_immunity", "strike_immunity", "shock_immunity", "wound_immunity", "radiation_immunity", "telepatic_immunity",
                              "chemical_burn_immunity", "explosion_immunity", "fire_wound_immunity"};
            shared_str best;
            float best_v = 1.f;
            for (const auto& [name, sect] : pSettings->sections())
            {
                if (strncmp(name.c_str(), "af_", 3) || !pSettings->line_exist(name, "hit_absorbation_sect"))
                    continue;
                LPCSTR abs = pSettings->r_string(name, "hit_absorbation_sect");
                if (!pSettings->section_exist(abs) || !pSettings->line_exist(name, "visual"))
                    continue;
                for (LPCSTR k : kinds)
                    if (pSettings->line_exist(abs, k))
                    {
                        const float v = pSettings->r_float(abs, k);
                        if (v < best_v && v > 0.f)
                            best_v = v, best = name;
                    }
            }
            if (best.size())
            {
                const int n = _min(6, int(ceilf(95.f / ((1.f - best_v) * 100.f))));
                Level().Server->coop_for_each_guest([&](CSE_Abstract* E, LPCSTR) {
                    if (CActor* G = smart_cast<CActor*>(Level().Objects.net_Find(E->ID)))
                        for (int i = 0; i < n; ++i)
                            Level().spawn_item(best.c_str(), G->Position(), G->ai_location().level_vertex_id(), G->ID());
                });
                Msg("* COOP: test gives each guest %d x [%s] (immunity %.2f each)", n, best.c_str(), best_v);
                // and a suit with room for them on the belt (no suit = one belt slot)
                shared_str suit;
                for (const auto& [name, sect] : pSettings->sections())
                    if (pSettings->line_exist(name, "artefact_count") && pSettings->line_exist(name, "visual") && pSettings->line_exist(name, "class") &&
                        pSettings->r_u32(name, "artefact_count") >= u32(n) && strstr(pSettings->r_string(name, "class"), "E_STLK"))
                    {
                        suit = name;
                        break;
                    }
                if (suit.size())
                {
                    Level().Server->coop_for_each_guest([&](CSE_Abstract* E, LPCSTR) {
                        if (CActor* G = smart_cast<CActor*>(Level().Objects.net_Find(E->ID)))
                            Level().spawn_item(suit.c_str(), G->Position(), G->ai_location().level_vertex_id(), G->ID());
                    });
                    Msg("* COOP: test gives each guest the suit [%s] (%u artefact slots)", suit.c_str(), pSettings->r_u32(suit, "artefact_count"));
                }
            }
        }
        // -coop_test_teleport: 8 s after a guest is in, a script moves the host 20 m (the guest must come along)
        static const bool tp_test = !!strstr(Core.Params, "-coop_test_teleport");
        static u32 tp_at = 0;
        if (tp_test && g_coop_guest_live && tp_at != u32(-1))
        {
            if (!tp_at)
                tp_at = Device.dwTimeGlobal + 8000;
            else if (Device.dwTimeGlobal >= tp_at)
            {
                tp_at = u32(-1);
                luabind::functor<void> f;
                if (ai().script_engine().functor<void>("coop_zones.test_teleport", f))
                    f();
            }
        }
        // -coop_test_zonehit: the zone helper script hurts each guest every 5 s (checks the Lua side end to end)
        static const bool zone_test = !!strstr(Core.Params, "-coop_test_zonehit");
        static u32 zone_next = 0;
        if (zone_test && g_coop_guest_live && Device.dwTimeGlobal >= zone_next)
        {
            zone_next = Device.dwTimeGlobal + 5000;
            luabind::functor<void> f;
            if (ai().script_engine().functor<void>("coop_zones.test", f))
                f();
            else
                Msg("! COOP: coop_zones.test not found");
        }
        // -coop_test_hud: a script shows a shared message and a personal one, then hides them (once a second)
        static const bool hud_test = !!strstr(Core.Params, "-coop_test_hud");
        static u32 hud_next = 0;
        if (hud_test && g_coop_guest_live && Device.dwTimeGlobal >= hud_next)
        {
            hud_next = Device.dwTimeGlobal + 1000;
            luabind::functor<void> f;
            if (ai().script_engine().functor<void>("coop_zones.test_hud", f))
                f();
        }
        // -coop_test_suicide: once a stalker is near the guest, it runs the game's own suicide effect (sound, headshot
        // particle, killing hit) - the guest must see all three (checked once a second until it ran)
        static const bool suicide_test = !!strstr(Core.Params, "-coop_test_suicide");
        static bool suicide_done = false;
        static u32 suicide_next = 0;
        if (suicide_test && !suicide_done && g_coop_guest_live && Device.dwTimeGlobal >= suicide_next)
        {
            suicide_next = Device.dwTimeGlobal + 1000;
            luabind::functor<bool> f;
            if (ai().script_engine().functor<bool>("coop_zones.test_suicide", f))
                suicide_done = f();
        }
        // -coop_test_hostfirst (host): our player gets into the test car first (Use, the real event) and stays in
        // until the guest has been in and out (or 40 s)
        static const bool hf_test = !!strstr(Core.Params, "-coop_test_hostfirst");
        static int hf_stage = 0;
        static u32 hf_next = 0, hf_end = 0;
        static u16 hf_car = u16(-1);
        static bool hf_guest_was_in = false;
        if (hf_test && hf_stage < 9 && Actor() && Device.dwTimeGlobal >= hf_next)
        {
            hf_next = Device.dwTimeGlobal + 1000;
            CCar* C = hf_car != u16(-1) ? smart_cast<CCar*>(Level().Objects.net_Find(hf_car)) : nullptr;
            if (hf_stage == 0)
            {
                for (u32 i = 0; i < Level().Objects.o_count() && !C; ++i)
                    if (CCar* K = smart_cast<CCar*>(Level().Objects.o_get_by_iterator(i)); K && !K->Owner() && K->Position().distance_to(Actor()->Position()) < 30.f &&
                        strstr(K->cNameSect().c_str(), "niva"))
                        C = K;
                if (C)
                {
                    hf_car = C->ID();
                    Actor()->coop_test_enter_car(C);
                    hf_stage = 1;
                    hf_end = Device.dwTimeGlobal + 40000;
                }
            }
            else if (hf_stage == 1 && C)
            {
                static bool hf_logged = false;
                if (!hf_logged)
                {
                    hf_logged = true;
                    Msg("* COOP: test hostfirst: host in: %s, driver %d", Actor()->Holder() == C ? "yes" : "no", !C->coop_host_passenger());
                }
                bool guest_in = false;
                for (u32 i = 0; i < Level().Objects.o_count(); ++i)
                    if (CActor* A = smart_cast<CActor*>(Level().Objects.o_get_by_iterator(i)); A && A != Actor() && A->m_coop_ride_car == hf_car)
                        guest_in = true;
                hf_guest_was_in |= guest_in;
                // -coop_test_hostdrive: with the guest in, we drive ~25 s (engine, forward, a turn now and then), then brake
                static const bool hd = !!strstr(Core.Params, "-coop_test_hostdrive");
                static u32 hd_start = 0;
                static int hd_turn = 0;
                if (hd && guest_in && Actor()->Holder() == C)
                {
                    if (!hd_start)
                    {
                        hd_start = Device.dwTimeGlobal;
                        hf_end = Device.dwTimeGlobal + 40000;
                        Actor()->IR_OnKeyboardPress(kENGINE);
                        Actor()->IR_OnKeyboardRelease(kENGINE);
                        Msg("* COOP: test hostdrive: engine on");
                    }
                    const u32 el = Device.dwTimeGlobal - hd_start;
                    if (el >= 1500 && el < 26500)
                    {
                        // forward 4 s, back 4 s, ... (stays where the drive test's car moves fine; turning ran it into things)
                        const int want = ((el - 1500) / 4000) % 2 == 0 ? 1 : -1;
                        if (want != hd_turn)
                        {
                            if (hd_turn == 1) Actor()->IR_OnKeyboardRelease(kFWD);
                            if (hd_turn == -1) Actor()->IR_OnKeyboardRelease(kBACK);
                            Actor()->IR_OnKeyboardPress(want == 1 ? kFWD : kBACK);
                            hd_turn = want;
                        }
                    }
                    else if (el >= 26500 && el < 29500)
                    {
                        Actor()->IR_OnKeyboardRelease(kFWD);
                        Actor()->IR_OnKeyboardRelease(kBACK);
                        hd_turn = 0;
                        Actor()->IR_OnKeyboardPress(kJUMP);
                    }
                    else if (el >= 29500 && el < 31000)
                    {
                        Actor()->IR_OnKeyboardRelease(kJUMP);
                        Msg("* COOP: test hostdrive: stopped, car %.1f m/s", [&] { Fvector v; C->PPhysicsShell()->get_LinearVel(v); return v.magnitude(); }());
                        hd_start = Device.dwTimeGlobal - 40000; // (once)
                    }
                }
                if ((hf_guest_was_in && !guest_in) || Device.dwTimeGlobal > hf_end)
                    hf_stage = 2;
            }
            else if (hf_stage >= 2 && hf_stage <= 6)
            {
                // get out as the Use key does (the get-out event), up to 5 tries a second apart
                if (Actor()->Holder())
                {
                    NET_Packet P;
                    Actor()->u_EventGen(P, GEG_PLAYER_DETACH_HOLDER, Actor()->ID());
                    P.w_u32(smart_cast<CGameObject*>(Actor()->Holder())->ID());
                    Actor()->u_EventSend(P);
                    ++hf_stage;
                }
                else
                    hf_stage = 7;
            }
            else if (hf_stage == 7)
            {
                Msg("* COOP: test hostfirst: host out: %s (the guest was in: %d)", Actor()->Holder() ? "still in" : "yes", hf_guest_was_in);
                hf_stage = 9;
            }
        }
        // -coop_test_hostride (host): once a guest drives a car, our player gets in (as the passenger); each second
        // logs where both sit (car-local x: the two sides); after the guest gets out we must have the wheel; then out
        static const bool hr_test = !!strstr(Core.Params, "-coop_test_hostride");
        static int hr_stage = 0;
        static u32 hr_next = 0;
        static u16 hr_car = u16(-1);
        if (hr_test && hr_stage < 9 && Actor() && Device.dwTimeGlobal >= hr_next)
        {
            hr_next = Device.dwTimeGlobal + 1000;
            CCar* C = hr_car != u16(-1) ? smart_cast<CCar*>(Level().Objects.net_Find(hr_car)) : nullptr;
            if (hr_stage == 0)
            {
                for (u32 i = 0; i < Level().Objects.o_count() && !C; ++i)
                    if (CCar* K = smart_cast<CCar*>(Level().Objects.o_get_by_iterator(i)); K && K->m_coop_driver != u16(-1))
                        C = K;
                if (C)
                {
                    hr_car = C->ID();
                    Actor()->coop_test_enter_car(C);
                    hr_stage = 1;
                }
            }
            else if (hr_stage == 1 && C)
            {
                static bool hr_logged = false;
                if (!hr_logged)
                {
                    hr_logged = true;
                    Msg("* COOP: test hostride: in: %s, passenger %d", Actor()->Holder() == C ? "yes" : "no", C->coop_host_passenger());
                }
                Fmatrix inv;
                inv.invert(C->XFORM());
                Fvector me, him{};
                inv.transform_tiny(me, Actor()->Position());
                CObject* G = C->m_coop_driver != u16(-1) ? Level().Objects.net_Find(C->m_coop_driver) : nullptr;
                if (G)
                    inv.transform_tiny(him, G->Position());
                Msg("* COOP: test hostride: seats: host x %.2f guest x %.2f (guest drives: %d)", me.x, him.x, !!G);
                if (!G && Actor()->Holder() == C) // the guest got out
                {
                    Msg("* COOP: test hostride: host has the wheel: %d", !C->coop_host_passenger());
                    hr_stage = 2;
                }
            }
            else if (hr_stage >= 2 && hr_stage <= 6)
            {
                // get out as the Use key does (the get-out event), up to 5 tries a second apart
                if (Actor()->Holder())
                {
                    NET_Packet P;
                    Actor()->u_EventGen(P, GEG_PLAYER_DETACH_HOLDER, Actor()->ID());
                    P.w_u32(smart_cast<CGameObject*>(Actor()->Holder())->ID());
                    Actor()->u_EventSend(P);
                    ++hr_stage;
                }
                else
                    hr_stage = 7;
            }
            else if (hr_stage == 7)
            {
                Msg("* COOP: test hostride: out: %s", Actor()->Holder() ? "still in" : "yes");
                hr_stage = 9;
            }
        }
        // -coop_test_lua <name> (host): calls coop_zones.test_<name>() once a second while a guest is in, until it
        // returns true - new script-side test parts need no engine change
        // (several may be given: each "-coop_test_lua <name>" runs on its own)
        static xr_vector<std::pair<shared_str, bool>> lua_tests;
        static bool lua_test_read = false;
        static u32 lua_next = 0;
        if (!lua_test_read)
        {
            lua_test_read = true;
            for (LPCSTR a = strstr(Core.Params, "-coop_test_lua "); a; a = strstr(a + 1, "-coop_test_lua "))
            {
                string64 name{};
                if (sscanf(a + 15, "%63s", name) == 1)
                    lua_tests.emplace_back(name, false);
            }
        }
        if (!lua_tests.empty() && g_coop_guest_live && Device.dwTimeGlobal >= lua_next)
        {
            lua_next = Device.dwTimeGlobal + 1000;
            for (auto& [name, done] : lua_tests)
            {
                if (done)
                    continue;
                string128 fn;
                xr_sprintf(fn, "coop_zones.test_%s", name.c_str());
                luabind::functor<bool> f;
                if (ai().script_engine().functor<bool>(fn, f))
                    done = f();
            }
        }
        // -coop_test_relations: a quest makes the stalker nearest the guest hostile to the host's player - the guest
        // must count as its enemy too (party-shared relations), then it is put back
        static const bool rel_test = !!strstr(Core.Params, "-coop_test_relations");
        static bool rel_done = false;
        static u32 rel_next = 0;
        if (rel_test && !rel_done && g_coop_guest_live && Device.dwTimeGlobal >= rel_next)
        {
            rel_next = Device.dwTimeGlobal + 1000;
            luabind::functor<bool> f;
            if (ai().script_engine().functor<bool>("coop_zones.test_relations", f))
                rel_done = f();
        }
        // -coop_test_lamps: a script switches a lamp off, then on again (once a second, until it is done)
        static const bool lamp_test = !!strstr(Core.Params, "-coop_test_lamps");
        static bool lamp_done = false;
        static u32 lamp_next = 0;
        if (lamp_test && !lamp_done && g_coop_guest_live && Device.dwTimeGlobal >= lamp_next)
        {
            lamp_next = Device.dwTimeGlobal + 1000;
            luabind::functor<bool> f;
            if (ai().script_engine().functor<bool>("coop_zones.test_lamps", f))
                lamp_done = f();
        }
        // -coop_test_car: a car appears in front of the host and is shoved - the guest must see it move the same way
        static const bool car_test = !!strstr(Core.Params, "-coop_test_car");
        static bool car_done = false;
        static u32 car_next = 0;
        if (car_test && !car_done && g_coop_guest_live && Device.dwTimeGlobal >= car_next)
        {
            car_next = Device.dwTimeGlobal + 1000;
            luabind::functor<bool> f;
            if (ai().script_engine().functor<bool>("coop_zones.test_car", f))
                car_done = f();
        }
        // -coop_test_ride: a car appears next to the guest; once the guest sits in it as the passenger it is pushed
        static const bool ride_test = !!strstr(Core.Params, "-coop_test_ride");
        static bool ride_done = false;
        static u32 ride_next = 0;
        if (ride_test && !ride_done && g_coop_guest_live && Device.dwTimeGlobal >= ride_next)
        {
            ride_next = Device.dwTimeGlobal + 1000;
            luabind::functor<bool> f;
            if (ai().script_engine().functor<bool>("coop_zones.test_ride", f))
                ride_done = f();
        }
        // -coop_test_scene: a story script locks the controls, hides the HUD and plays a screen effect, then ends it
        static const bool scene_test = !!strstr(Core.Params, "-coop_test_scene");
        static u32 scene_next = 0;
        if (scene_test && g_coop_guest_live && Device.dwTimeGlobal >= scene_next)
        {
            scene_next = Device.dwTimeGlobal + 1000;
            luabind::functor<void> f;
            if (ai().script_engine().functor<void>("coop_zones.test_scene", f))
                f();
        }
        // -coop_test_monsterfx: a controller, a pseudogiant and a bloodsucker appear 40 m from the guest; then each of
        // their special attacks is aimed at the guest (its machine must play them), the tube ends 3 s later
        static const bool mfx_test = !!strstr(Core.Params, "-coop_test_monsterfx");
        static u32 mfx_t0 = 0;
        static int mfx_stage = 0;
        if (mfx_test && g_coop_guest_live && mfx_stage < 3)
        {
            if (!mfx_t0)
                mfx_t0 = Device.dwTimeGlobal;
            CObject* G = nullptr;
            Level().Server->coop_for_each_guest([&](CSE_Abstract* E, LPCSTR) {
                if (!G)
                    G = Level().Objects.net_Find(E->ID);
            });
            const u32 t = Device.dwTimeGlobal - mfx_t0;
            if (G && mfx_stage == 0 && t > 3000)
            {
                mfx_stage = 1;
                // one section of each kind, by its class
                shared_str pick[5];
                LPCSTR classes[5] = {"SM_CONTR", "SM_GIANT", "SM_BLOOD", "SM_BURER", "SM_POLTR"};
                for (const auto& [name, sect] : pSettings->sections())
                    for (int k = 0; k < 5; ++k)
                        if (!pick[k].size() && pSettings->line_exist(name, "class") && pSettings->line_exist(name, "visual") &&
                            !xr_strcmp(pSettings->r_string(name, "class"), classes[k]))
                            pick[k] = name;
                luabind::functor<void> f;
                if (ai().script_engine().functor<void>("coop_zones.test_monsters", f))
                {
                    auto nm = [&](int k) { return pick[k].c_str() ? pick[k].c_str() : ""; };
                    f(nm(0), nm(1), nm(2), nm(3), nm(4));
                }
            }
            else if (G && mfx_stage == 1 && t > 12000)
            {
                mfx_stage = 2;
                for (u32 i = 0; i < Level().Objects.o_count(); ++i)
                {
                    CBaseMonster* M = smart_cast<CBaseMonster*>(Level().Objects.o_get_by_iterator(i));
                    if (!M || !M->g_Alive())
                        continue;
                    const xr_string sect = M->cNameSect().c_str();
                    if (sect.find("controller") != xr_string::npos)
                    {
                        coop_monster_fx(M, G, mfxControlHit);
                        coop_monster_fx(M, G, mfxTubePrepare);
                        coop_monster_fx(M, G, mfxTubeStart, 2.f, 1.f);
                        coop_monster_fx(M, G, mfxStamina, 0.2f);
                    }
                    else if (sect.find("gigant") != xr_string::npos)
                        coop_monster_fx(M, G, mfxKick, 0.5f);
                    else if (sect.find("burer") != xr_string::npos)
                        coop_monster_fx_all(M, mfxBurerGraviPrepare, float(G->ID()), 1.f);
                    else if (sect.find("bloodsucker") == 0)
                    {
                        coop_monster_fx(M, G, mfxVampireGrab);
                        coop_monster_fx(M, G, mfxVampireEffector);
                        coop_monster_fx(M, G, mfxVampireDrain, -0.01f);
                    }
                }
            }
            else if (G && mfx_stage == 2 && t > 15000)
            {
                mfx_stage = 3;
                for (u32 i = 0; i < Level().Objects.o_count(); ++i)
                {
                    CBaseMonster* M = smart_cast<CBaseMonster*>(Level().Objects.o_get_by_iterator(i));
                    if (!M || !M->g_Alive())
                        continue;
                    const xr_string sect = M->cNameSect().c_str();
                    if (sect.find("controller") != xr_string::npos)
                        coop_monster_fx(M, G, mfxTubeEnd, 1.f);
                    else if (sect.find("burer") != xr_string::npos)
                    {
                        coop_monster_fx_all(M, mfxBurerGraviPrepare, float(G->ID()), 0.f);
                        coop_monster_fx_all(M, mfxBurerGravi, float(G->ID()));
                    }
                    else if (sect.find("bloodsucker") == 0)
                    {
                        coop_monster_fx(M, G, mfxVampireDrain, 0.01f);
                        coop_monster_fx(M, G, mfxVampireRelease, 0.1f);
                    }
                }
                Msg("* COOP: monster fx test done");
            }
        }
        // -coop_test_shot (host): a screenshot of our own render 4 s after a guest is in (the "joined" notice is on screen)
        static const bool shot_test = !!strstr(Core.Params, "-coop_test_shot");
        static u32 shot_t0 = 0;
        if (shot_test && g_coop_guest_live && shot_t0 != u32(-1))
        {
            if (!shot_t0)
                shot_t0 = Device.dwTimeGlobal;
            else if (Device.dwTimeGlobal - shot_t0 > 4000)
            {
                shot_t0 = u32(-1);
                ::Render->Screenshot(IRender_interface::SM_NORMAL, "");
                Msg("* COOP: test screenshot taken");
            }
        }
        // -coop_test_integrity (host): 5 s after a guest is in, send it a truncated message (a screen-effect message
        // with only its op): the guest must log it as malformed and carry on
        static const bool integ_test = !!strstr(Core.Params, "-coop_test_integrity");
        static u32 integ_t0 = 0;
        if (integ_test && g_coop_guest_live && integ_t0 != u32(-1))
        {
            if (!integ_t0)
                integ_t0 = Device.dwTimeGlobal;
            else if (Device.dwTimeGlobal - integ_t0 > 5000)
            {
                integ_t0 = u32(-1);
                NET_Packet T;
                T.w_begin(M_COOP_FX);
                T.w_u8(eCoopFxSound2D);
                Level().Server->coop_send_to_guests(T);
                Msg("* COOP: test integrity: sent the guests a truncated message");
            }
        }
        // -coop_test_armed (host): give each guest a pistol (to talk with it drawn)
        static const bool armed_test = !!strstr(Core.Params, "-coop_test_armed");
        static bool armed_given = false;
        if (armed_test && !armed_given && g_coop_guest_live)
        {
            armed_given = true;
            Level().Server->coop_for_each_guest([&](CSE_Abstract* E, LPCSTR) {
                if (CActor* G = smart_cast<CActor*>(Level().Objects.net_Find(E->ID)))
                    Level().spawn_item("wpn_pm", G->Position(), G->ai_location().level_vertex_id(), G->ID());
            });
            Msg("* COOP: test gives the guests a pistol");
        }
        // -coop_test_autodoc (host): give each guest an autodoctor and a full cartridge, 10 s later drop its health
        static const bool ad_test = !!strstr(Core.Params, "-coop_test_autodoc");
        static u32 ad_t0 = 0;
        static int ad_stage = 0;
        if (ad_test && g_coop_guest_live && ad_stage < 2)
        {
            if (!ad_t0)
                ad_t0 = Device.dwTimeGlobal;
            if (ad_stage == 0 && Device.dwTimeGlobal - ad_t0 > 3000)
            {
                ad_stage = 1;
                Level().Server->coop_for_each_guest([&](CSE_Abstract* E, LPCSTR) {
                    if (CActor* G = smart_cast<CActor*>(Level().Objects.net_Find(E->ID)))
                        for (LPCSTR s : {"autodoctor", "cartridge_a"})
                            if (pSettings->section_exist(s))
                                Level().spawn_item(s, G->Position(), G->ai_location().level_vertex_id(), G->ID());
                });
                Msg("* COOP: test autodoc: the guests get an autodoctor + cartridge_a");
            }
            else if (ad_stage == 1 && Device.dwTimeGlobal - ad_t0 > 13000)
            {
                ad_stage = 2;
                // a bullet wound (health down + bleeding), power down, radiation above the low mark but below the
                // anti-rad threshold (the long-exposure rule must give it after ad_max_rad_seconds)
                Level().Server->coop_for_each_guest([&](CSE_Abstract* E, LPCSTR) {
                    if (CActor* G = smart_cast<CActor*>(Level().Objects.net_Find(E->ID)))
                    {
                        luabind::functor<void> f;
                        if (ai().script_engine().functor<void>("coop_zones.hit_guest", f))
                            f(G->lua_game_object(), 1.6f, int(ALife::eHitTypeFireWound));
                    }
                    coop_guest_condition(E->ID, 0.f, -0.9f, 0.4f, 0.f);
                });
                Msg("* COOP: test autodoc: the guests are shot (bleeding), tired, radiated (0.4)");
            }
        }
        // -coop_test_devices: the device helpers (water, sleep) run on each guest every second
        static const bool dev_test = !!strstr(Core.Params, "-coop_test_devices");
        static u32 dev_next = 0;
        if (dev_test && g_coop_guest_live && Device.dwTimeGlobal >= dev_next)
        {
            dev_next = Device.dwTimeGlobal + 1000;
            luabind::functor<void> f;
            if (ai().script_engine().functor<void>("coop_zones.test_devices", f))
                f();
            else
                Msg("! COOP: coop_zones.test_devices not found");
        }
    }
    // what the host's player holds -> every guest (the item, not the slot: the guest's copy of our inventory can
    // have items in other slots)
    if (Actor() && Level().Server)
    {
        static u16 last_sent = 0xfffe;
        static u32 next_report = 0;
        PIItem I = Actor()->inventory().ActiveItem();
        const u16 held = I ? I->object().ID() : u16(0xffff);
        if (held != last_sent || Device.dwTimeGlobal >= next_report)
        {
            last_sent = held;
            next_report = Device.dwTimeGlobal + 1000;
            Level().Server->coop_for_each_guest([&](CSE_Abstract* E, LPCSTR) {
                NET_Packet M;
                M.w_begin(M_COOP_TRADE);
                M.w_u8(ctHeld);
                M.w_u16(Actor()->ID());
                M.w_u16(held);
                Level().Server->coop_send_to_actor(E->ID, M);
            });
        }
    }
    if (Level().Server && !Level().CoopRemote())
        coop_held_apply(); // the guests' hands on our copies of them
    if (g_trades.empty() && g_requests.empty())
        return;
    if (!coop_session_active() || Level().CoopRemote())
    {
        g_trades.clear();
        g_requests.clear();
        return;
    }
    for (auto it = g_requests.begin(); it != g_requests.end();)
        it = Device.dwTimeGlobal >= it->second.until ? g_requests.erase(it) : std::next(it);

    for (size_t i = 0; i < g_trades.size();)
    {
        CActor* a = coop_actor(g_trades[i].side[0].actor);
        CActor* b = coop_actor(g_trades[i].side[1].actor);
        if (!a || !b || !a->g_Alive() || !b->g_Alive() || a->Position().distance_to(b->Position()) > COOP_TRADE_KEEP_RANGE)
        {
            coop_close_trade(&g_trades[i], ctcTooFar);
            continue;
        }
        ++i;
    }
}

// ---------------------------------------------------------------------------------------------------------------
// every player: messages from the host

// ---------------------------------------------------------------------------------------------------------------
// gear: weapon attachments + laser + weapon flashlight (one flags byte per weapon) and the head torch. The machine whose
// player carries the item drives it; it reports changes (plus a 2 s state report for players who just joined), the
// host applies them to its copy and passes them on to the other guests.

static void coop_gear_apply(u16 id, u8 kind, u8 value)
{
    CObject* O = Level().Objects.net_Find(id);
    if (!O || O->getDestroy() || (kind != cgWeaponFlagsOwn && O->H_Parent() && O->H_Parent() == Actor()))
        return; // gone, or ours (we drive our own gear - unless the host changed it for us)
    if (kind == cgWeaponFlags || kind == cgWeaponFlagsOwn)
    {
        CWeapon* W = smart_cast<CWeapon*>(O);
        if (!W || W->GetAddonsState() == value)
            return;
        Msg("* COOP: gear: [%s] id[%u] flags %02x -> %02x", O->cNameSect().c_str(), id, W->GetAddonsState(), value);
        W->SetAddonsState(value);
        W->UpdateAddonsVisibility();
        W->InitAddons();
    }
    else if (kind == cgZoom)
    {
        if (CWeapon* W = smart_cast<CWeapon*>(O); W && W->m_coop_remote_zoom != !!value)
        {
            Msg("* COOP: gear: [%s] id[%u] %s (holder [%u] holds [%u])", O->cNameSect().c_str(), id, value ? "aimed" : "lowered", O->H_Parent() ? O->H_Parent()->ID() : 0xffff,
                O->H_Parent() && smart_cast<CActor*>(O->H_Parent()) && smart_cast<CActor*>(O->H_Parent())->inventory().ActiveItem() ?
                    smart_cast<CActor*>(O->H_Parent())->inventory().ActiveItem()->object().ID() :
                    0xffff);
            W->m_coop_remote_zoom = !!value;
        }
    }
    else if (kind == cgTorch)
    {
        CTorch* T = smart_cast<CTorch*>(O);
        if (!T || T->torch_active() == !!value)
            return;
        Msg("* COOP: gear: torch [%s] id[%u] %s", O->cNameSect().c_str(), id, value ? "on" : "off");
        T->Switch(!!value);
    }
}

static void coop_gear_read_apply(NET_Packet& P, xr_vector<u8>* copy_out, u16 from_guest)
{
    const u8 n = P.r_u8();
    for (u8 i = 0; i < n && !P.r_eof(); ++i)
    {
        const u16 id = P.r_u16();
        const u8 kind = P.r_u8();
        u8 value = P.r_u8();
        if (P.r_overflow)
            break;
        if (from_guest != u16(-1))
        {
            // host, from a guest (security review 2026-12-09): a guest reports only its own gear, and its weapon flags
            // can only lose addons here - an addon goes on through ctAddon, with the real item. Raising the flags let
            // a guest put a scope on any weapon and then detach it: a free scope each time.
            CObject* O = Level().Objects.net_Find(id);
            CWeapon* W = O ? smart_cast<CWeapon*>(O) : nullptr;
            const bool own = O && O->H_Parent() && O->H_Parent()->ID() == from_guest;
            if (!own || kind == cgWeaponFlagsOwn || (kind == cgWeaponFlags && (!W || (value & ~W->GetAddonsState()))))
            {
                static xr_set<u32> told;
                if (told.insert(u32(from_guest) << 8 | kind).second)
                    Msg("! COOP: gear report from [%u] for [%u] kind %u value %02x: %s%s", from_guest, id, kind, value,
                        !own ? "not its item" : "adds addons it never attached", coop_net_survey() ? " - would be refused (survey: applied)" : " - refused");
                if (!coop_net_survey())
                {
                    if (!own || kind != cgWeaponFlags || !W)
                        continue;
                    value &= W->GetAddonsState(); // removals still count
                }
            }
        }
        coop_gear_apply(id, kind, value);
        if (copy_out)
        {
            copy_out->push_back(u8(id & 0xff));
            copy_out->push_back(u8(id >> 8));
            copy_out->push_back(kind);
            copy_out->push_back(value);
        }
    }
}

void coop_gear_update()
{
    if (!coop_session_active())
        return;
    static xr_map<u32, u8> last; // (id << 8 | kind) -> value sent
    static u32 next_report = 0;
    const bool report = Device.dwTimeGlobal >= next_report;
    if (report)
        next_report = Device.dwTimeGlobal + 2000;
    struct SEntry
    {
        u16 id;
        u8 kind, value;
    };
    xr_vector<SEntry> out;
    for (PIItem I : Actor()->inventory().m_all)
    {
        if (!I)
            continue;
        u8 kind, value;
        if (CWeapon* W = smart_cast<CWeapon*>(I))
        {
            kind = cgWeaponFlags, value = W->GetAddonsState();
            // aimed down the sights: its own entry (key kind cgZoom)
            const u8 z = W->IsZoomed() ? 1 : 0;
            const u32 zkey = (u32(I->object().ID()) << 8) | cgZoom;
            auto zit = last.find(zkey);
            if (report || zit == last.end() || zit->second != z)
            {
                last[zkey] = z;
                out.push_back({I->object().ID(), u8(cgZoom), z});
            }
        }
        else if (CTorch* T = smart_cast<CTorch*>(I))
            kind = cgTorch, value = T->torch_active() ? 1 : 0;
        else
            continue;
        const u16 id = I->object().ID();
        const u32 key = (u32(id) << 8) | kind;
        auto it = last.find(key);
        if (report || it == last.end() || it->second != value)
        {
            last[key] = value;
            out.push_back({id, kind, value});
        }
    }
    if (out.empty())
        return;
    NET_Packet P;
    P.w_begin(M_COOP_TRADE);
    P.w_u8(Level().CoopRemote() ? ctGear : ctGearFwd);
    const u8 n = u8(_min(out.size(), size_t(200)));
    P.w_u8(n);
    for (u8 i = 0; i < n; ++i)
    {
        P.w_u16(out[i].id);
        P.w_u8(out[i].kind);
        P.w_u8(out[i].value);
    }
    if (Level().CoopRemote())
        Level().Send(P, net_flags(TRUE, TRUE));
    else
        Level().Server->coop_for_each_guest([&](CSE_Abstract* E, LPCSTR) { Level().Server->coop_send_to_actor(E->ID, P); });
}

// our player playing an instrument (guitar / harmonica): GA's script takes the item while the music plays and gives
// it back at the end (or when the player walks off / draws a weapon) - then the other players' loop stops
static shared_str s_coop_playing;
static bool s_coop_playing_gone = false; // the item left the inventory (being played); its return = the music is over
void coop_use_anim_send(LPCSTR section);
void coop_use_anim_local_update()
{
    if (!s_coop_playing.size() || !g_pGameLevel || !Actor())
        return;
    const bool have = !!Actor()->inventory().GetItemFromInventory(s_coop_playing.c_str());
    if (!s_coop_playing_gone)
        s_coop_playing_gone = !have;
    else if (have)
    {
        s_coop_playing = nullptr;
        coop_use_anim_send("!stop");
    }
}

// our player used an item (CInventory::Eat): the other players see its body animation. "!stop" ends a loop (the PDA
// closed, the music over)
void coop_use_anim_send(LPCSTR section)
{
    if (!g_pGameLevel || !Actor() || !section || !*section)
        return;
    if (strstr(section, "guitar") || strstr(section, "harmonica"))
        s_coop_playing = section, s_coop_playing_gone = false;
    NET_Packet P;
    P.w_begin(M_COOP_TRADE);
    if (Level().CoopRemote())
    {
        P.w_u8(ctUseAnim);
        P.w_stringZ(section);
        Level().Send(P, net_flags(TRUE, TRUE));
    }
    else if (Level().Server)
    {
        P.w_u8(ctUseAnimFwd);
        P.w_u16(Actor()->ID());
        P.w_stringZ(section);
        Level().Server->coop_for_each_guest([&](CSE_Abstract* E, LPCSTR) { Level().Server->coop_send_to_actor(E->ID, P); });
    }
}

bool coop_guest_addon_request(CInventoryItem* weapon, CInventoryItem* addon, LPCSTR detach_section)
{
    if (!g_pGameLevel || !Level().CoopRemote() || !weapon)
        return false;
    NET_Packet P;
    coop_begin(P, ctAddon);
    P.w_u16(weapon->object().ID());
    P.w_u8(addon ? 1 : 0);
    if (addon)
        P.w_u16(addon->object().ID());
    else
        P.w_stringZ(detach_section ? detach_section : "");
    coop_send_to_host(P);
    Msg("* COOP: asks the host to %s [%s] %s [%s]", addon ? "attach" : "detach", addon ? addon->object().cNameSect().c_str() : detach_section,
        addon ? "to" : "from", weapon->object().cNameSect().c_str());
    return true;
}

// host: do a guest's attach / detach on our copy of its weapon (respawns and spawned addons replicate as usual)
static void coop_host_do_addon(NET_Packet& P, u16 from_actor)
{
    const u16 wid = P.r_u16();
    const bool attach = P.r_u8() != 0;
    u16 aid = 0xffff;
    shared_str sect;
    if (attach)
        aid = P.r_u16();
    else
        P.r_stringZ(sect);
    CObject* WO = Level().Objects.net_Find(wid);
    CInventoryItem* W = WO ? smart_cast<CInventoryItem*>(WO) : nullptr;
    if (!W || !WO->H_Parent() || WO->H_Parent()->ID() != from_actor)
    {
        Msg("! COOP: addon request for [%u] refused: not carried by the asking player", wid);
        return;
    }
    bool ok = false;
    if (attach)
    {
        CObject* AO = Level().Objects.net_Find(aid);
        CInventoryItem* A = AO ? smart_cast<CInventoryItem*>(AO) : nullptr;
        if (A && AO->H_Parent() == WO->H_Parent() && W->CanAttach(A))
            ok = W->Attach(A, true);
        Msg("* COOP: host attaches [%s] to the guest's [%s] id[%u]: %s", AO ? AO->cNameSect().c_str() : "?", WO->cNameSect().c_str(), wid, ok ? "ok" : "refused");
    }
    else
    {
        if (W->CanDetach(sect.c_str()))
            ok = W->Detach(sect.c_str(), true);
        Msg("* COOP: host detaches [%s] from the guest's [%s] id[%u]: %s", sect.c_str(), WO->cNameSect().c_str(), wid, ok ? "ok" : "refused");
    }
    // a weapon that stayed the same item: tell its owner its new flags (a respawned one arrives as a new item)
    if (CWeapon* Wp = smart_cast<CWeapon*>(WO); Wp && !WO->getDestroy())
    {
        NET_Packet F;
        F.w_begin(M_COOP_TRADE);
        F.w_u8(ctGearFwd);
        F.w_u8(1);
        F.w_u16(wid);
        F.w_u8(cgWeaponFlagsOwn);
        F.w_u8(Wp->GetAddonsState());
        Level().Server->coop_send_to_actor(from_actor, F);
    }
}

// guest: what each other player holds (from the host), applied until our copy matches (the item may still be arriving)
// the other players' hands: g_held = actor -> the item it holds on its own machine (guest: the host's player, from
// ctHeld; host: each guest's player, from ctHeldMine). Our copy of that player gets the item into a slot and in hand.
static void coop_held_apply()
{
    for (const auto& [actor_id, item_id] : g_held)
    {
        CActor* A = smart_cast<CActor*>(Level().Objects.net_Find(actor_id));
        if (!A || A == Actor() || A->getDestroy())
            continue;
        CInventory& inv = A->inventory();
        if (item_id == 0xffff)
        {
            if (inv.GetActiveSlot() != NO_ACTIVE_SLOT && inv.GetNextActiveSlot() != NO_ACTIVE_SLOT)
                inv.Activate(NO_ACTIVE_SLOT, eGeneral, true, true);
            continue;
        }
        CObject* O = Level().Objects.net_Find(item_id);
        CInventoryItem* I = O ? smart_cast<CInventoryItem*>(O) : nullptr;
        if (I && inv.ActiveItem() == I)
        {
            // the other machine drives this weapon's states; ours was drawn after its "showing" event went by
            if (CHudItem* H = I->cast_hud_item(); H && H->IsHidden())
            {
                H->Show(true);
                Msg("* COOP: other player's [%s] id[%u] shown", O->cNameSect().c_str(), item_id);
            }
            continue;
        }
        u32 slot = I ? I->GetSlot() : NO_ACTIVE_SLOT;
        if (I && slot == NO_ACTIVE_SLOT)
            slot = I->BaseSlot();
        static u16 told = 0xffff; // say once per item why it can't be shown yet (the item may still be arriving)
        if (!I || O->H_Parent() != A || slot == NO_ACTIVE_SLOT || slot >= inv.m_slots.size())
        {
            if (told != item_id)
            {
                told = item_id;
                Msg("~ COOP: can't show item [%u] in the other player's hands yet (here %d, parent %d, slot %u)", item_id, !!I,
                    O && O->H_Parent() ? int(O->H_Parent()->ID()) : -1, slot);
            }
            continue;
        }
        if (inv.ItemFromSlot(slot) != I)
        {
            // our copy had it in the backpack or another slot, and maybe something else in its slot
            if (PIItem other = inv.ItemFromSlot(slot); other && other != I)
            {
                if (inv.GetActiveSlot() == slot)
                    inv.Activate(NO_ACTIVE_SLOT, eGeneral, true, true);
                inv.Ruck(other);
            }
            inv.Slot(I, true);
        }
        if (inv.ItemFromSlot(slot) != I || inv.GetNextActiveSlot() == slot)
        {
            if (told != item_id)
            {
                told = item_id;
                Msg("~ COOP: other player's item [%u] waits: in slot %d, next slot %u, active slot %u", item_id, inv.ItemFromSlot(slot) == I, inv.GetNextActiveSlot(),
                    inv.GetActiveSlot());
            }
            continue;
        }
        if (inv.GetActiveSlot() == slot)
            continue; // the slot is already the active one: it now holds this item (shown next frame)
        if (inv.Activate(slot, eGeneral, true, true))
            Msg("* COOP: other player [%s] takes [%s] id[%u] in hand", A->cName().c_str(), O->cNameSect().c_str(), item_id);
        else if (told != item_id)
        {
            told = item_id;
            Msg("~ COOP: other player's item [%u]: activate refused (slot %u)", item_id, slot);
        }
    }
}

void coop_trade_client_receive(NET_Packet& P)
{
    if (!g_pGameLevel || !Actor())
        return;
    CUICoopTradeWnd* wnd = coop_trade_wnd();
    const u8 op = P.r_u8();
    switch (op)
    {
    case ctOpen: {
        CActor* partner = coop_actor(P.r_u16());
        if (partner && wnd)
            wnd->OpenWith(partner);
    }
    break;
    case ctPartnerOffer: {
        const u32 money = P.r_u32();
        xr_vector<u16> ids;
        coop_read_ids(P, ids);
        if (wnd)
            wnd->OnPartnerOffer(money, ids);
    }
    break;
    case ctAcceptState: {
        const bool mine = P.r_u8() != 0;
        const bool partner = P.r_u8() != 0;
        if (wnd)
            wnd->OnAcceptState(mine, partner);
    }
    break;
    case ctClosed: {
        const u8 reason = P.r_u8();
        if (wnd)
            wnd->CloseFromHost();
        switch (reason)
        {
        case ctcCancelled: coop_notice(coop_msg("coop_trade_cancelled").c_str()); break;
        case ctcDone: coop_notice(coop_msg("coop_trade_done").c_str()); break;
        case ctcFailed: coop_notice(coop_msg("coop_trade_failed").c_str()); break;
        case ctcTooFar: coop_notice(coop_msg("coop_trade_too_far").c_str()); break;
        }
        Msg("* COOP trade: window closed by host, reason %u", reason);
    }
    break;
    case ctNotice: {
        string1024 text;
        P.r_stringZ(text);
        coop_notice(text);
    }
    break;
    case ctMoney: {
        CActor* A = coop_actor(P.r_u16());
        const u32 money = P.r_u32();
        if (A)
            A->set_money(money, false);
        if (wnd && wnd->IsShown())
            wnd->OnMoneyChanged();
    }
    break;
    case ctEquip: coop_kit_apply_equip(P); break;
    case ctCondition: coop_kit_apply_condition(P); break;
    case ctGearFwd: coop_gear_read_apply(P, nullptr); break;
    case ctUseAnimFwd: {
        const u16 who = P.r_u16();
        shared_str sect;
        P.r_stringZ(sect);
        if (CActor* A = smart_cast<CActor*>(Level().Objects.net_Find(who)); A && A != Actor() && sect.size())
            A->coop_use_anim_start(sect.c_str());
    }
    break;
    case ctTask: coop_tasks_client_receive_task(P); break;
    case ctTaskList: coop_tasks_client_receive_list(P); break;
    case ctTalk: coop_talk_guest_receive(P); break;
    case ctReward: coop_reward_guest_offer(P); break;
    case ctMarks: coop_marks_guest_list(P); break;
    case ctNpcTradePrices: coop_npctrade_guest_prices(P); break;
    case ctItemCond: coop_kit_apply_item_cond(P); break;
    case ctLauncherShot: coop_launcher_apply(P, u16(-1)); break;
    case ctMissileThrow: coop_missile_apply(P, u16(-1)); break;
    case ctRocketLaunch: {
        const u16 id = P.r_u16();
        Fmatrix X;
        X.identity();
        P.r_vec3(X.i);
        P.r_vec3(X.j);
        P.r_vec3(X.k);
        P.r_vec3(X.c);
        Fvector vel;
        P.r_vec3(vel);
        CCustomRocket* R = smart_cast<CCustomRocket*>(Level().Objects.net_Find(id));
        if (!R)
            Msg("! COOP: rocket [%u] launched by the host's helicopter: not here", id);
        if (R)
        {
            Msg("* COOP: rocket [%u] launched by the host's helicopter%s", id, R->H_Parent() ? "" : " (already loose)");
            R->SetLaunchParams(X, vel, Fvector().set(0, 0, 0));
        }
    }
    break;
    case ctNpcAnim: {
        const u16 n = P.r_u16();
        for (u16 i = 0; i < n; ++i)
        {
            const u16 id = P.r_u16();
            shared_str names[5];
            for (auto& s : names)
                P.r_stringZ(s);
            CAI_Stalker* S = smart_cast<CAI_Stalker*>(Level().Objects.net_Find(id));
            IKinematicsAnimated* K = S ? smart_cast<IKinematicsAnimated*>(S->Visual()) : nullptr;
            if (!K || !S->g_Alive())
                continue;
            CStalkerAnimationManager& A = S->animation();
            if (!A.m_coop_remote && strstr(Core.Params, "-coop_trace"))
                Msg("* COOP: npc [%s] animates as on the host", S->cName().c_str());
            for (int l = 0; l < 5; ++l)
                A.m_coop_ids[l] = names[l].size() ? K->LL_MotionID(names[l].c_str()) : MotionID();
            A.m_coop_remote = true;
        }
    }
    break;
    case ctMonsterAnim: {
        const u16 n = P.r_u16();
        for (u16 i = 0; i < n; ++i)
        {
            const u16 id = P.r_u16();
            const u8 seq = P.r_u8();
            shared_str names[3];
            for (auto& s : names)
                P.r_stringZ(s);
            const float speed = P.r_float();
            CBaseMonster* M = smart_cast<CBaseMonster*>(Level().Objects.net_Find(id));
            IKinematicsAnimated* K = M ? smart_cast<IKinematicsAnimated*>(M->Visual()) : nullptr;
            if (!K || !M->g_Alive())
                continue;
            CControlAnimation& A = M->control().animation();
            if (!A.m_coop_remote && strstr(Core.Params, "-coop_trace"))
                Msg("* COOP: monster [%s] animates as on the host", M->cName().c_str());
            for (int l = 0; l < 3; ++l)
                A.m_coop_ids[l] = names[l].size() ? K->LL_MotionID(names[l].c_str()) : MotionID();
            A.m_coop_speed = speed;
            A.m_coop_seq = seq;
            A.m_coop_remote = true;
        }
    }
    break;
    case ctMonsterHitFx: {
        const u16 id = P.r_u16();
        Fvector hit_dir, dir;
        P.r_vec3(hit_dir);
        P.r_vec3(dir);
        const float damage = P.r_float();
        if (CBaseMonster* M = smart_cast<CBaseMonster*>(Level().Objects.net_Find(id)))
            M->coop_player_hit_fx(hit_dir, dir, damage);
    }
    break;
    case ctNpcSound: coop_npc_sound_receive(P); break;
    case ctNpcParticle: coop_npc_particle_receive(P); break;
    case ctLoopParticle: coop_loop_particle_receive(P); break;
    case ctNpcHeld: coop_npc_held_receive(P); break;
    case ctNames: coop_names_receive(P); break;
    case ctRideFwd: {
        const u16 rider = P.r_u16(), car = P.r_u16();
        Fvector pos;
        P.r_vec3(pos);
        const bool driver = !!P.r_u8();
        if (CActor* A = smart_cast<CActor*>(Level().Objects.net_Find(rider)); A && A != Actor())
            A->coop_set_ride(car, pos, driver);
    }
    break;
    case ctRideRole: {
        const u16 car = P.r_u16();
        const bool driver = !!P.r_u8();
        if (Actor() && Actor()->Holder() && smart_cast<CCar*>(Actor()->Holder()) && smart_cast<CCar*>(Actor()->Holder())->ID() == car)
            smart_cast<CCar*>(Actor()->Holder())->coop_guest_set_driver(driver);
    }
    break;
    case ctMonsterFx: {
        const u16 id = P.r_u16();
        const u8 kind = P.r_u8();
        const float v = P.r_float(), v2 = P.r_float();
        if (CBaseMonster* M = smart_cast<CBaseMonster*>(Level().Objects.net_Find(id)))
        {
            Msg("* COOP: monster [%s] ability %u hits us (%.2f %.2f)", M->cName().c_str(), kind, v, v2);
            if (Actor() && Actor()->g_Alive())
                M->coop_play_fx(kind, v, v2);
        }
    }
    break;
    case ctTeleport: coop_teleport_receive(P); break;
    case ctCondDelta: coop_cond_delta_receive(P); break;
    case ctHudStatic: coop_hud_receive(P); break;
    case ctScene: coop_scene_receive(P); break;
    case ctWorldSound: coop_ws_receive(P); break;
    case ctHeliPos: {
        const u16 id = P.r_u16();
        Fvector pos, hpb, target;
        P.r_vec3(pos);
        P.r_vec3(hpb);
        const u8 flags = P.r_u8();
        P.r_vec3(target);
        if (CHelicopter* H = smart_cast<CHelicopter*>(Level().Objects.net_Find(id)); H && H->state() != CHelicopter::eDead)
        {
            if (!H->m_coop_remote)
                Msg("* COOP: helicopter [%s] follows the host's (at %.0f %.0f %.0f)", H->cName().c_str(), pos.x, pos.y, pos.z);
            if ((flags & 1) != H->m_coop_firing)
                Msg("* COOP: helicopter [%s] %s", H->cName().c_str(), (flags & 1) ? "opens fire" : "stops firing");
            if (flags & 2)
                Msg("* COOP: helicopter [%s] shot down (host)", H->cName().c_str());
            H->coop_set_remote(pos, hpb, !!(flags & 1), target, !!(flags & 2));
        }
    }
    break;
    case ctLuaAnswer: {
        shared_str op, args;
        P.r_stringZ(op);
        P.r_stringZ(args);
        luabind::functor<void> f;
        if (op.size() && ai().script_engine().functor<void>("coop_guest_player.host_answer", f))
            f(op.c_str(), args.c_str());
    }
    break;
    case ctZones: {
        const u16 n = P.r_u16();
        u32 switched = 0;
        for (u16 i = 0; i < n; ++i)
        {
            const u16 id = P.r_u16();
            const bool on = P.r_u8() != 0;
            if (CCustomZone* Z = smart_cast<CCustomZone*>(Level().Objects.net_Find(id)); Z && Z->IsEnabled() != on)
            {
                on ? Z->ZoneEnable() : Z->ZoneDisable();
                ++switched;
            }
        }
        if (switched && strstr(Core.Params, "-coop_trace"))
            Msg("* COOP: zones from the host: %u of %u switched", switched, n);
    }
    break;
    case ctLamps: {
        const u16 n = P.r_u16();
        u32 switched = 0;
        for (u16 i = 0; i < n; ++i)
        {
            const u16 id = P.r_u16();
            const bool on = P.r_u8() != 0;
            CHangingLamp* L = smart_cast<CHangingLamp*>(Level().Objects.net_Find(id));
            if (L && L->coop_is_on() != on)
            {
                on ? L->TurnOn() : L->TurnOff();
                ++switched;
            }
            if (n <= 4 && strstr(Core.Params, "-coop_trace")) // (a few lamps = switches, not the full list for a new guest)
                Msg("* COOP: lamp [%u] from the host (%s): %s", id, on ? "on" : "off", !L ? "not here" : L->coop_is_on() == on ? "now so here" : "not switched here");
        }
        if (switched && strstr(Core.Params, "-coop_trace"))
            Msg("* COOP: lamps from the host: %u of %u switched", switched, n);
    }
    break;
    case ctTraderAnim: {
        const u16 id = P.r_u16();
        shared_str anim;
        P.r_stringZ(anim);
        if (CAI_Trader* T = smart_cast<CAI_Trader*>(Level().Objects.net_Find(id)))
        {
            if (T->animation().m_coop_anim != anim)
                Msg("* COOP: trader [%s] plays [%s] (from the host)", T->cName().c_str(), anim.c_str());
            T->animation().coop_set_remote_anim(anim.c_str());
        }
    }
    break;
    case ctVisualFwd: {
        const u16 actor = P.r_u16();
        shared_str vis;
        P.r_stringZ(vis);
        coop_visual_apply(actor, vis);
    }
    break;
    case ctHeld: {
        const u16 actor = P.r_u16();
        const u16 item = P.r_u16();
        if (g_held.find(actor) == g_held.end() || g_held[actor] != item)
            Msg("* COOP: host's player [%u] holds item [%u]", actor, item);
        g_held[actor] = item;
    }
    break;
    default: Msg("! COOP trade: unknown op %u from host", op); break;
    }
}

void coop_held_guest_update()
{
    if (!g_pGameLevel || !Level().CoopRemote() || !Actor())
        return;
    // what we hold -> the host (by item: its copy of our inventory can have it in another place)
    static u16 last_sent = 0xfffe;
    static u32 next_report = 0;
    PIItem I = Actor()->inventory().ActiveItem();
    const u16 held = I ? I->object().ID() : u16(0xffff);
    if (held != last_sent || Device.dwTimeGlobal >= next_report)
    {
        last_sent = held;
        next_report = Device.dwTimeGlobal + 1000;
        NET_Packet M;
        coop_begin(M, ctHeldMine);
        M.w_u16(held);
        coop_send_to_host(M);
    }
    coop_held_apply();
}

// ---------------------------------------------------------------------------------------------------------------

// host: the guest that last carried an item (it may still destroy it right after dropping it - an emptied ammo box
// is first dropped, then destroyed by the guest)
static xr_map<u16, u16> g_last_guest_carrier;
bool coop_guest_may_destroy(u16 item, u16 guest_actor)
{
    auto it = g_last_guest_carrier.find(item);
    return it != g_last_guest_carrier.end() && it->second == guest_actor;
}
// server: a guest's actor dropped this item (whatever spawned it - a kit item never passed through a Take)
void coop_note_guest_carrier(u16 item, u16 guest_actor) { g_last_guest_carrier[item] = guest_actor; }

void coop_item_parent_changed(CObject* O)
{
    if (!O || !g_pGameLevel || !coop_session_active())
        return;
    CObject* parent = O->H_Parent();
    if (Level().CoopRemote())
    {
        // guest: it drives only what its own player carries
        O->setLocal(parent && parent == Actor());
        return;
    }
    // host: an item a guest carries is the guest's to drive (weapon states etc.), everything else is ours
    CActor* A = parent ? smart_cast<CActor*>(parent) : nullptr;
    const bool guest = A && A != Actor();
    O->setLocal(!guest);
    if (guest)
    {
        g_coop_guest_owned.insert(O->ID());
        g_last_guest_carrier[O->ID()] = A->ID();
        if (smart_cast<CInventoryItem*>(O))
            coop_kit_cond_needed(O->ID(), A->ID()); // its real durability (the guest's copy may not have it)
    }
    else
    {
        g_coop_guest_owned.erase(O->ID());
        if (parent) // in someone else's hands now
            g_last_guest_carrier.erase(O->ID());
    }
    // and on the server: the client that owns the entity is the one allowed to destroy it (an emptied ammo box,
    // an eaten medkit) - the guest's client for what it carries, the host's for everything else
    if (Level().Server)
        if (CSE_Abstract* E = Level().Server->ID_to_entity(O->ID()))
        {
            xrClientData* cl = guest ? Level().Server->coop_client_of_actor(A->ID()) : (xrClientData*)Level().Server->GetServerClient();
            if (cl)
                E->owner = cl;
        }
}

// ---------------------------------------------------------------------------------------------------------------
// for coop_talk.cpp (host): hand dialog rewards that landed on the host's player to the guest who talked
void coop_host_give_item(CObject* item, CActor* from, CActor* to) { coop_transfer(item, from, to); }
void coop_host_move_money(CActor* from, CActor* to, u32 amount)
{
    if (from->get_money() < amount)
        return;
    coop_set_money(from, from->get_money() - amount);
    coop_set_money(to, to->get_money() + amount);
}
void coop_host_notice_to(u16 actor, LPCSTR text) { coop_notice_to(actor, text); }
void coop_host_add_money(CActor* to, u32 amount) { coop_set_money(to, to->get_money() + amount); }
void coop_host_set_money(CActor* A, u32 money) { coop_set_money(A, money); }

// ---------------------------------------------------------------------------------------------------------------
// Player models: wearing an outfit gives a player the outfit's own model (CCustomOutfit::OnMoveToSlot). Only the
// wearer's machine has the outfit in a slot, so each machine sends its player's model (on change + every 2 s, for a late
// joiner), and the others put it on that player.

// the others' player: put this model on it (false = not a model, or no such player here)
// co-op (2026-12-09 security review): the model a player wears comes from the network -- on the host from a guest,
// and the host forwards it to every guest. A path longer than a path stopped the game (strconcat), and a model
// without a skeleton crashed ChangeVisual. Only models a player can wear are taken: an outfit's actor_visual, or the
// actor's own visual. (-coop_net_survey: log a refused one but still apply it -- tests only.)
extern bool coop_net_survey();
static bool coop_visual_wearable(const shared_str& vis)
{
    static xr_set<shared_str> wearable;
    if (wearable.empty())
    {
        auto add = [](LPCSTR v) {
            if (!v || !*v)
                return;
            xr_string s = v;
            if (s.size() > 4 && !_stricmp(s.c_str() + s.size() - 4, ".ogf"))
                s.resize(s.size() - 4);
            wearable.insert(shared_str(s.c_str()));
        };
        for (const auto& [name, sect] : pSettings->sections())
        {
            LPCSTR v = nullptr;
            if (sect && sect->line_exist("actor_visual", &v))
                add(v);
        }
        if (pSettings->line_exist("actor", "visual"))
            add(pSettings->r_string("actor", "visual"));
        wearable.insert(shared_str("__dummy__"));
    }
    if (vis.size() >= 200)
        return false;
    xr_string s = vis.c_str();
    if (s.size() > 4 && !_stricmp(s.c_str() + s.size() - 4, ".ogf"))
        s.resize(s.size() - 4);
    if (wearable.count(shared_str(s.c_str())))
        return true;
    // the model a player wears with no outfit (the actor profile's <visual>, e.g. stalker_sviter)
    if (Actor() && Actor()->GetDefaultVisualOutfit().size())
    {
        xr_string d = Actor()->GetDefaultVisualOutfit().c_str();
        if (d.size() > 4 && !_stricmp(d.c_str() + d.size() - 4, ".ogf"))
            d.resize(d.size() - 4);
        return !_stricmp(d.c_str(), s.c_str());
    }
    return false;
}

static bool coop_visual_apply(u16 actor, const shared_str& vis)
{
    CActor* A = smart_cast<CActor*>(Level().Objects.net_Find(actor));
    if (!A || A == Actor() || !vis.size())
        return false;
    if (!coop_visual_wearable(vis))
    {
        static xr_set<shared_str> told;
        if (told.insert(vis).second)
            Msg("! COOP visual: player [%u] sent model [%.200s] that no outfit uses%s", actor, vis.c_str(),
                coop_net_survey() ? " - would be refused (survey: applied)" : " - refused");
        if (!coop_net_survey() || vis.size() >= 200)
            return false;
    }
    string_path f;
    const size_t l = vis.size();
    const bool has_ext = l > 4 && !_stricmp(vis.c_str() + l - 4, ".ogf"); // outfits' actor_visual may carry it
    strconcat(sizeof(f), f, vis.c_str(), has_ext ? "" : ".ogf");
    if (!FS.exist("$game_meshes$", f))
    {
        Msg("! COOP visual: no model [%s] for player [%u]", vis.c_str(), actor);
        return false;
    }
    static xr_map<u16, shared_str> last_heard;
    if (A->cNameVisual() != vis)
    {
        A->ChangeVisual(vis);
        Msg("* COOP visual: player [%u] now wears [%s]", actor, vis.c_str());
    }
    else if (last_heard[actor] != vis)
        Msg("* COOP visual: player [%u] wears [%s] (already here)", actor, vis.c_str());
    last_heard[actor] = vis;
    return true;
}

static void coop_visual_test_update();

// ---- the players' own names on their characters (instead of the random stalker name their profile has) ----------
LPCSTR coop_saved_name(); // coop_names.cpp
static xr_set<u16> g_names_asked; // guest: the unnamed characters we asked the host about (once each)

static void coop_names_send(u16 to)
{
    NET_Packet P;
    P.w_begin(M_COOP_TRADE);
    P.w_u8(ctNames);
    xr_vector<std::pair<u16, xr_string>> list;
    if (Actor() && coop_saved_name() && coop_saved_name()[0])
        list.emplace_back(Actor()->ID(), coop_saved_name());
    Level().Server->coop_for_each_guest([&](CSE_Abstract* E, LPCSTR name) { list.emplace_back(E->ID, name ? name : ""); });
    P.w_u8(u8(list.size()));
    for (auto& [id, name] : list)
    {
        P.w_u16(id);
        P.w_stringZ(name.c_str());
    }
    Level().Server->coop_send_to_actor(to, P);
}

void coop_names_update()
{
    if (!coop_session_active() || !Actor())
        return;
    if (Level().Server)
    {
        // host: the guests' characters here carry their names
        Level().Server->coop_for_each_guest([](CSE_Abstract* E, LPCSTR name) {
            if (CActor* A = smart_cast<CActor*>(Level().Objects.net_Find(E->ID)); A && A != Actor() && name && name[0] && A->m_coop_player_name != name)
            {
                A->m_coop_player_name = name;
                Msg("* COOP: player [%u] is called [%s]", E->ID, name);
            }
        });
        return;
    }
    // guest: a player's character here without its name -> ask the host (once per character)
    bool ask = false;
    for (u32 i = 0; i < Level().Objects.o_count(); ++i)
        if (CActor* A = smart_cast<CActor*>(Level().Objects.o_get_by_iterator(i)); A && A != Actor() && !A->m_coop_player_name.size() &&
            g_names_asked.insert(A->ID()).second)
            ask = true;
    if (ask)
    {
        NET_Packet P;
        P.w_begin(M_COOP_TRADE);
        P.w_u8(ctNames);
        Level().Send(P, net_flags(TRUE, TRUE));
    }
}

static void coop_names_receive(NET_Packet& P)
{
    const u8 n = P.r_u8();
    for (u8 i = 0; i < n; ++i)
    {
        const u16 id = P.r_u16();
        shared_str name;
        P.r_stringZ(name);
        if (CActor* A = smart_cast<CActor*>(Level().Objects.net_Find(id)); A && A != Actor() && name.size() && A->m_coop_player_name != name)
        {
            A->m_coop_player_name = name;
            Msg("* COOP: player [%u] is called [%s]", id, name.c_str());
        }
    }
}

void coop_visual_update()
{
    if (!coop_session_active() || !Actor())
        return;
    coop_visual_test_update();
    static shared_str last;
    static u32 next_report = 0;
    const shared_str& vis = Actor()->cNameVisual();
    if (vis == last && Device.dwTimeGlobal < next_report)
        return;
    if (vis != last)
        Msg("* COOP visual: our player wears [%s]", vis.c_str());
    last = vis;
    next_report = Device.dwTimeGlobal + 2000;
    NET_Packet P;
    P.w_begin(M_COOP_TRADE);
    if (Level().CoopRemote())
    {
        P.w_u8(ctVisual);
        P.w_stringZ(vis.c_str());
        Level().Send(P, net_flags(TRUE, TRUE));
    }
    else
    {
        P.w_u8(ctVisualFwd);
        P.w_u16(Actor()->ID());
        P.w_stringZ(vis.c_str());
        Level().Server->coop_for_each_guest([&](CSE_Abstract* E, LPCSTR) { Level().Server->coop_send_to_actor(E->ID, P); });
    }
}

// -coop_test_outfit: the host gives the guest an exoskeleton; the guest puts it on once it has it (the host's log then
// shows the guest's player in the exoskeleton's model)
static void coop_visual_test_update()
{
    static int on = -1;
    if (on == -1)
        on = strstr(Core.Params, "-coop_test_outfit") ? 1 : 0;
    if (on != 1)
        return;
    if (!Level().CoopRemote())
    {
        extern bool g_coop_guest_live;
        if (!g_coop_guest_live)
            return;
        for (u32 i = 0; i < Level().Objects.o_count(); ++i)
            if (CActor* A = smart_cast<CActor*>(Level().Objects.o_get_by_iterator(i)); A && A != Actor())
            {
                Level().spawn_item("exo_outfit", A->Position(), A->ai_location().level_vertex_id(), A->ID());
                Msg("* COOP: test outfit: gave the guest an exoskeleton");
                on = 2;
                return;
            }
        return;
    }
    for (PIItem I : Actor()->inventory().m_all)
        if (I && I->object().cNameSect() == "exo_outfit")
        {
            Actor()->inventory().Slot(I);
            Msg("* COOP: test outfit: guest puts on [%s]", I->object().cNameSect().c_str());
            on = 2;
            return;
        }
}

// ---------------------------------------------------------------------------------------------------------------
// PDA messages about the session: hosting, players joining / leaving (each machine looks at who is in its game)
void coop_news_update()
{
    if (!g_pGameLevel || !Actor() || !(xrnet_listen_requested() || Level().CoopRemote()))
        return;
    static bool greeted = false;
    static xr_map<u16, xr_string> present; // the other players in our game: actor id -> name
    if (!greeted)
    {
        greeted = true;
        if (Level().CoopRemote())
        {
            const CSE_Abstract* me = Level().coop_cse(Actor()->ID()); // our name, as the host knows us
            coop_notice(coop_msg("coop_news_joined", {me && me->name_replace()[0] ? me->name_replace() : "player"}).c_str());
        }
        else if (xrsteam_appid())
        {
            string64 code;
            xr_sprintf(code, "steam:%u:%llu", xrsteam_appid(), xrsteam_my_id());
            coop_notice(coop_msg("coop_news_hosted_steam", {std::to_string(xrnet_port()).c_str(), code}).c_str());
        }
        else
            coop_notice(coop_msg("coop_news_hosted", {std::to_string(xrnet_port()).c_str()}).c_str());
    }
    xr_map<u16, xr_string> now;
    if (!Level().CoopRemote())
    {
        if (Level().Server)
            Level().Server->coop_for_each_guest([&](CSE_Abstract* E, LPCSTR name) { now[E->ID] = name && *name ? name : "@coop_a_player"; });
    }
    else
        for (u32 i = 0; i < Level().Objects.o_count(); ++i)
            if (CActor* A = smart_cast<CActor*>(Level().Objects.o_get_by_iterator(i)); A && A != Actor())
            {
                const CSE_Abstract* E = Level().coop_cse(A->ID());
                LPCSTR n = E ? E->name_replace() : "";
                // the host's player is the save's actor, always object 0; guests carry their player names
                now[A->ID()] = A->ID() == 0 ? xr_string("@coop_the_host") : xr_string(n && *n ? n : "@coop_a_player");
            }
    static u32 level = 0;
    if (level != coop_level_gen()) // a new level (shared level change): everyone is re-created, nobody came or went
    {
        level = coop_level_gen();
        if (!present.empty())
        {
            present.swap(now);
            return;
        }
    }
    for (auto& [id, name] : now)
        if (!present.count(id))
        {
            coop_notice(coop_msg(name == "@coop_the_host" ? "coop_news_host_here" : "coop_news_player_joined", {name}).c_str());
        }
    for (auto& [id, name] : present)
        if (!now.count(id))
        {
            coop_notice(coop_msg("coop_news_player_left", {name}).c_str());
        }
    present.swap(now);
}

// COOP guest: a sleeping bag. Sleep moves the shared clock, so only the host sleeps (for everyone - the guests wake
// rested with it, coop_zones.sleep_guests); the guest's use asks the host instead and keeps the bag.
bool coop_guest_sleep_ask()
{
    if (!g_pGameLevel || !Level().CoopRemote())
        return false;
    NET_Packet P;
    coop_begin(P, ctSleepAsk);
    coop_send_to_host(P);
    coop_notice(coop_msg("coop_sleep_asked").c_str());
    Msg("* COOP: guest asks the host to sleep");
    return true;
}

bool coop_guest_use(u16 object)
{
    if (!g_pGameLevel || !Level().CoopRemote())
        return false;
    NET_Packet P;
    coop_begin(P, ctUse);
    P.w_u16(object);
    coop_send_to_host(P);
    Msg("* COOP: guest uses [%u] (the host does it)", object);
    return true;
}

// test hook (-coop_test_bolt, host or guest): our own player throws its bolt twice (the other side's -coop_trace logs the
// bolt's states and the thrower's torso animations as it sees them)
#include "Bolt.h"
void coop_bolt_test_update()
{
    static const bool on = !!strstr(Core.Params, "-coop_test_bolt");
    static int stage = 0, thrown = 0;
    static u32 at = 0;
    if (!on || stage >= 9 || !g_pGameLevel)
        return;
    CActor* A = smart_cast<CActor*>(Level().CurrentEntity());
    if (!A || !A->g_Alive())
        return;
    const u32 now = Device.dwTimeGlobal;
    if (!at)
    {
        // start once the other player stands near us (the invuse test part puts it 2.5 m in front)
        bool other_close = false;
        for (u32 i = 0; i < Level().Objects.o_count(); ++i)
            if (CActor* O = smart_cast<CActor*>(Level().Objects.o_get_by_iterator(i)); O && O != A && O->Position().distance_to(A->Position()) < 4.f)
                other_close = true;
        if (!other_close)
            return;
        at = now + 1500;
    }
    if (now < at)
        return;
    CInventory& inv = A->inventory();
    PIItem act = inv.ActiveItem();
    CBolt* B = nullptr;
    for (PIItem I : inv.m_all)
        if (CBolt* b = smart_cast<CBolt*>(I))
            B = b;
    switch (stage)
    {
    case 0:
        if (!B)
        {
            Msg("* COOP: test bolt: FAIL no bolt");
            stage = 9;
            return;
        }
        if (act == B && B->GetState() == CHudItem::eIdle)
        {
            Msg("* COOP: test bolt: bolt id[%u] in hand", B->ID());
            stage = 1;
            at = now + 1000;
            return;
        }
        if (act != B)
        {
            if (inv.ItemFromSlot(B->GetSlot()) != B)
                inv.Slot(B, true);
            inv.Activate(B->GetSlot());
        }
        at = now + 700;
        return;
    case 1:
        if (act)
            act->Action(kWPN_FIRE, CMD_START);
        stage = 2;
        at = now + 300;
        return;
    case 2:
        if (act)
            act->Action(kWPN_FIRE, CMD_STOP);
        Msg("* COOP: test bolt: throw %d", ++thrown);
        stage = thrown < 3 ? 0 : 3;
        at = now + 4000;
        return;
    case 3:
        Msg("* COOP: test bolt: done, bolt state %u", B ? B->GetState() : 99u);
        stage = 9;
        return;
    }
}

// test hook (-coop_test_throw, host or guest): our own player throws a hand grenade, then fires an under-barrel grenade
// launcher - with whatever grenade / launcher-fitted rifle and VOGs it has (the grenade test part gives them).
// Each side's -coop_trace logs where every explosion goes off and whether it deals damage there.
#include "Grenade.h"
#include "WeaponMagazinedWGrenade.h"
void coop_throw_test_update()
{
    static const bool on = !!strstr(Core.Params, "-coop_test_throw");
    static int stage = 0;
    static u32 at = 0;
    if (!on || stage >= 9 || !g_pGameLevel)
        return;
    CActor* A = smart_cast<CActor*>(Level().CurrentEntity());
    if (!A || !A->g_Alive())
        return;
    const u32 now = Device.dwTimeGlobal;
    if (!at)
        at = now + 8000;
    if (now < at)
        return;
    CInventory& inv = A->inventory();
    PIItem act = inv.ActiveItem();
    switch (stage)
    {
    case 0: { // a grenade into its slot, in hand
        CGrenade* G = nullptr;
        for (PIItem I : inv.m_all)
            if (CGrenade* g = smart_cast<CGrenade*>(I))
                G = g;
        static int tries = 0;
        if (!G)
        {
            if (++tries > 180)
            {
                Msg("* COOP: test throw: FAIL no grenade");
                stage = 9;
            }
            at = now + 500;
            return;
        }
        if (act == G)
        {
            Msg("* COOP: test throw: grenade [%s] id[%u] in hand at %.1f,%.1f,%.1f", G->cNameSect().c_str(), G->ID(), VPUSH(A->Position()));
            stage = 1;
            at = now + 1500;
            return;
        }
        const u32 slot = G->GetSlot();
        if (inv.ItemFromSlot(slot) != G)
            inv.Slot(G, true);
        inv.Activate(slot);
        at = now + 700;
        return;
    }
    case 1:
        if (act)
            act->Action(kWPN_FIRE, CMD_START);
        Msg("* COOP: test throw: fire pressed");
        stage = 2;
        at = now + 400;
        return;
    case 2:
        if (act)
            act->Action(kWPN_FIRE, CMD_STOP);
        Msg("* COOP: test throw: fire released (throw)");
        stage = 3;
        at = now + 7000;
        return;
    case 3: { // the launcher rifle in hand
        CWeaponMagazinedWGrenade* W = nullptr;
        for (PIItem I : inv.m_all)
            if (CWeaponMagazinedWGrenade* w = smart_cast<CWeaponMagazinedWGrenade*>(I); w && w->IsGrenadeLauncherAttached())
                W = w;
        static int tries = 0;
        if (!W)
        {
            if (++tries > 20)
            {
                Msg("* COOP: test throw: no rifle with a grenade launcher - done");
                stage = 9;
            }
            at = now + 500;
            return;
        }
        if (act == W && W->GetState() == CWeapon::eIdle)
        {
            if (!W->IsGrenadeMode())
            {
                W->Action(kWPN_FUNC, CMD_START);
                Msg("* COOP: test throw: launcher mode on [%s] id[%u]", W->cNameSect().c_str(), W->ID());
                at = now + 2000;
                return;
            }
            if (!W->GetAmmoElapsed())
            {
                W->Action(kWPN_RELOAD, CMD_START);
                Msg("* COOP: test throw: launcher reload");
                at = now + 4000;
                return;
            }
            W->Action(kWPN_FIRE, CMD_START);
            Msg("* COOP: test throw: launcher fired (%d loaded before) facing %.2f,%.2f,%.2f", W->GetAmmoElapsed(), VPUSH(A->Direction()));
            stage = 4;
            at = now + 200;
            return;
        }
        Msg("* COOP: test throw: waiting for the launcher rifle [%s] id[%u] state %u; in hand [%s] state %d", W->cNameSect().c_str(), W->ID(), W->GetState(),
            act ? act->object().cNameSect().c_str() : "none", act && smart_cast<CHudItem*>(act) ? int(smart_cast<CHudItem*>(act)->GetState()) : -1);
        if (act != W)
        {
            const u32 slot = W->GetSlot();
            if (inv.ItemFromSlot(slot) != W)
            {
                // another rifle in that slot (e.g. a second AK picked up earlier): to the backpack first
                if (PIItem other = inv.ItemFromSlot(slot))
                    inv.Ruck(other);
                inv.Slot(W, true);
            }
            inv.Activate(slot);
        }
        at = now + 700;
        return;
    }
    case 4:
        if (act)
            act->Action(kWPN_FIRE, CMD_STOP);
        Msg("* COOP: test throw: done");
        stage = 9;
        return;
    }
}
