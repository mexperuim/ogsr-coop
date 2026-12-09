#include "stdafx.h"
#include "coop_party.h"
#include "coop_trade.h"
#include "coop_talk.h"
#include "Level.h"
#include "xrServer.h"
#include "Actor.h"
#include "Inventory.h"
#include "inventory_item.h"
#include "script_game_object.h"
#include "string_table.h"
#include "HUDManager.h"
#include "UIGameSP.h"
#include "ui/UICoopRewardWnd.h"
#include "ai_object_location.h"
#include "game_cl_base.h"
#include "script_engine.h"
#include "ai_space.h"
#include "coop_names.h"

void coop_host_add_money(CActor* to, u32 amount);
void coop_host_notice_to(u16 actor, LPCSTR text);

static LPCSTR sz(const shared_str& s) { return s.size() ? s.c_str() : ""; }

static void guests(xr_vector<CActor*>& out)
{
    out.clear();
    if (!g_pGameLevel || !Level().Server || Level().CoopRemote() || !Actor())
        return;
    for (u32 i = 0; i < Level().Objects.o_count(); ++i)
    {
        CActor* A = smart_cast<CActor*>(Level().Objects.o_get_by_iterator(i));
        if (A && A != Actor() && !A->getDestroy() && A->g_Alive())
            out.push_back(A);
    }
}

static LPCSTR item_name(LPCSTR section)
{
    static string256 buf;
    LPCSTR n = pSettings->section_exist(section) ? READ_IF_EXISTS(pSettings, r_string, section, "inv_name", section) : section;
    xr_strcpy(buf, CStringTable().translate(n).c_str());
    return buf;
}

static bool quest_item(LPCSTR section) { return pSettings->section_exist(section) && READ_IF_EXISTS(pSettings, r_bool, section, "quest_item", FALSE); }

bool coop_party_dialog_running()
{
    if (!g_pGameLevel || !Level().Server || Level().CoopRemote() || !Actor())
        return false;
    if (!Actor()->IsTalking() && !coop_talk_busy())
        return false;
    xr_vector<CActor*> g;
    guests(g);
    return !g.empty();
}

static int g_items_scope = 0;
void coop_party_items(bool on) { g_items_scope += on ? 1 : -1; if (g_items_scope < 0) g_items_scope = 0; }

CScriptGameObject* coop_party_find_item(LPCSTR section)
{
    const bool dialog = coop_party_dialog_running();
    if (!dialog && !g_items_scope)
        return nullptr;
    xr_vector<CActor*> g;
    guests(g);
    for (CActor* A : g)
        if (CInventoryItem* I = A->inventory().GetItemFromInventory(section))
        {
            static shared_str last; // quest checks poll: log each item once in a row
            if (dialog || last != section)
                Msg("* COOP party: [%s] found on guest [%u] for %s", section, A->ID(), dialog ? "the dialog" : "a quest check");
            last = section;
            return I->object().lua_game_object();
        }
    return nullptr;
}

void coop_party_scope_items(xr_vector<CScriptGameObject*>& out)
{
    out.clear();
    if (!g_items_scope)
        return;
    xr_vector<CActor*> g;
    guests(g);
    for (CActor* A : g)
        for (const auto* it : A->inventory().m_all)
            if (!it->object().getDestroy())
                out.push_back(it->object().lua_game_object());
}

void coop_party_guest_took(CActor* guest, CInventoryItem* item)
{
    if (!guest || !item || !g_pGameLevel || !Level().Server || Level().CoopRemote() || !Actor() || guest == Actor() || !*coop_mode())
        return;
    luabind::functor<void> f;
    if (ai().script_engine().functor<void>("coop_quests.guest_took", f))
        f(item->object().lua_game_object(), guest->lua_game_object());
}

static int g_private = 0;
void coop_reward_private(bool on) { g_private += on ? 1 : -1; if (g_private < 0) g_private = 0; }

void coop_party_on_actor_money(int money)
{
    if (money <= 0 || g_private || !coop_party_dialog_running())
        return;
    xr_vector<CActor*> g;
    guests(g);
    const xr_string msg = coop_msg("coop_got_money", {std::to_string(money).c_str()});
    for (CActor* A : g)
    {
        coop_host_add_money(A, u32(money));
        coop_host_notice_to(A->ID(), msg.c_str());
        Msg("* COOP party: reward %d RU -> guest [%u] too", money, A->ID());
    }
}

void coop_party_on_actor_item(LPCSTR section, u16 parent)
{
    if (!Actor() || parent != Actor()->ID() || g_private || quest_item(section) || !coop_party_dialog_running())
        return;
    xr_vector<CActor*> g;
    guests(g);
    const xr_string msg = coop_msg("coop_got_item", {xr_string("#") + section});
    for (CActor* A : g)
    {
        Level().spawn_item(section, A->Position(), A->ai_location().level_vertex_id(), A->ID());
        coop_host_notice_to(A->ID(), msg.c_str());
        Msg("* COOP party: reward [%s] -> guest [%u] too", section, A->ID());
    }
}

// ---------------------------------------------------------------------------------------------------------------
// reward picker offers

struct SCoopOffer
{
    shared_str task;
    u32 money = 0;
    xr_vector<SCoopRewardItem> items;
};
static SCoopOffer g_building;
static xr_map<u16, SCoopOffer> g_offers; // per guest: what it may pick from

void coop_reward_offer_begin(LPCSTR task, u32 money)
{
    g_building = SCoopOffer();
    g_building.task = task;
    g_building.money = money;
}

void coop_reward_offer_item(LPCSTR section, u32 count, u32 price) { g_building.items.push_back({section, count, price}); }

void coop_reward_offer_send()
{
    xr_vector<CActor*> g;
    guests(g);
    for (CActor* A : g)
    {
        g_offers[A->ID()] = g_building;
        NET_Packet P;
        P.w_begin(M_COOP_TRADE);
        P.w_u8(ctReward);
        P.w_stringZ(sz(g_building.task));
        P.w_u32(g_building.money);
        const u8 n = u8(std::min<size_t>(g_building.items.size(), 60));
        P.w_u8(n);
        for (u8 i = 0; i < n; ++i)
        {
            P.w_stringZ(sz(g_building.items[i].section));
            P.w_u32(g_building.items[i].count);
            P.w_u32(g_building.items[i].price);
        }
        Level().Server->coop_send_to_actor(A->ID(), P);
        Msg("* COOP party: reward offer [%s] %u RU, %u items -> guest [%u]", sz(g_building.task), g_building.money, u32(n), A->ID());
    }
}

void coop_reward_host_pick(NET_Packet& P, u16 from_actor)
{
    const bool money = !!P.r_u8();
    const u8 n = P.r_u8();
    xr_vector<std::pair<shared_str, u32>> picks;
    for (u8 i = 0; i < n; ++i)
    {
        shared_str s;
        P.r_stringZ(s);
        picks.emplace_back(s, P.r_u32());
    }
    auto it = g_offers.find(from_actor);
    CActor* G = smart_cast<CActor*>(Level().Objects.net_Find(from_actor));
    if (it == g_offers.end() || !G)
        return;
    SCoopOffer offer = it->second;
    g_offers.erase(it);

    // the picker's rules: within the money, at most 3 kinds, no more of a kind than offered
    u32 cost = 0;
    bool ok = !money && !picks.empty() && picks.size() <= 3 && !P.r_overflow;
    xr_set<shared_str> kinds; // (security review 2026-12-09: one kind listed three times got three times as many)
    for (auto& p : picks)
    {
        if (!kinds.insert(p.first).second)
            ok = false;
        auto o = std::find_if(offer.items.begin(), offer.items.end(), [&](const SCoopRewardItem& i) { return i.section == p.first; });
        if (o == offer.items.end() || !p.second || p.second > o->count)
            ok = false;
        else
            cost += o->price * p.second;
    }
    if (cost > offer.money)
        ok = false;
    if (!ok) // money (also: nothing picked, or a pick that breaks the rules)
    {
        if (!money && !picks.empty())
            Msg("! COOP party: guest [%u] pick for [%s] breaks the rules - gets the money", from_actor, sz(offer.task));
        coop_host_add_money(G, offer.money);
        coop_host_notice_to(from_actor, coop_msg("coop_got_money", {std::to_string(offer.money).c_str()}).c_str());
        Msg("* COOP party: guest [%u] takes %u RU for [%s]", from_actor, offer.money, sz(offer.task));
        return;
    }
    for (auto& p : picks)
    {
        for (u32 i = 0; i < p.second; ++i)
            Level().spawn_item(p.first.c_str(), G->Position(), G->ai_location().level_vertex_id(), G->ID());
        coop_host_notice_to(from_actor, coop_msg("coop_got_item_n", {xr_string("#") + p.first.c_str(), std::to_string(p.second).c_str()}).c_str());
        Msg("* COOP party: guest [%u] takes [%s] x%u for [%s]", from_actor, sz(p.first), p.second, sz(offer.task));
    }
}

// ---------------------------------------------------------------------------------------------------------------
// guest

static CUICoopRewardWnd* g_wnd = nullptr;

void coop_reward_guest_offer(NET_Packet& P)
{
    shared_str task;
    P.r_stringZ(task);
    const u32 money = P.r_u32();
    const u8 n = P.r_u8();
    xr_vector<SCoopRewardItem> items;
    for (u8 i = 0; i < n; ++i)
    {
        SCoopRewardItem it;
        P.r_stringZ(it.section);
        it.count = P.r_u32();
        it.price = P.r_u32();
        if (pSettings->section_exist(it.section)) // a section this install lacks can't be shown
            items.push_back(it);
    }
    Msg("* COOP party: reward offer [%s] %u RU, %u items", sz(task), money, u32(items.size()));
    CUIGameSP* sp = HUD().GetUI() ? smart_cast<CUIGameSP*>(HUD().GetUI()->UIGame()) : nullptr;
    if (!sp)
    {
        coop_reward_guest_send_pick(true, {});
        return;
    }
    if (!g_wnd)
        g_wnd = xr_new<CUICoopRewardWnd>(); // lives for the session (like the other menus)
    if (g_wnd->IsShown()) // an older offer still open: it takes the money
        g_wnd->TakeMoney();
    g_wnd->Open(task, money, items);
    Game().StartStopMenu(g_wnd, true);
    if (strstr(Core.Params, "-coop_test_reward") && !strstr(Core.Params, "-coop_test_reward_view")) // test: take the first affordable item
        g_wnd->TestPickFirst();
}

void coop_reward_guest_send_pick(bool money, const xr_vector<std::pair<shared_str, u32>>& picks)
{
    NET_Packet P;
    P.w_begin(M_COOP_TRADE);
    P.w_u8(ctRewardPick);
    P.w_u8(money ? 1 : 0);
    P.w_u8(u8(picks.size()));
    for (auto& p : picks)
    {
        P.w_stringZ(sz(p.first));
        P.w_u32(p.second);
    }
    Level().Send(P, net_flags(TRUE, TRUE));
    Msg("* COOP party: guest picks %s (%u kinds)", money ? "the money" : "items", u32(picks.size()));
}

// ---------------------------------------------------------------------------------------------------------------
// -coop_test_reward (host; use the cooptalk save - the host stands at Sidorovich): the host opens its own dialog with
// the trader, then runs what turn-in dialogs do: give money, create an item in the host's player, take an artifact only
// the guest carries, and open the reward picker for one of the trader's random tasks. Guest (-coop_test_reward): takes
// the first item it can afford from the offer.
#include "ai/trader/ai_trader.h"
#include "script_engine.h"
#include "ai_space.h"

static bool run_lua(LPCSTR code)
{
    lua_State* L = ai().script_engine().lua();
    if (luaL_loadbuffer(L, code, xr_strlen(code), "coop_test_reward") || lua_pcall(L, 0, 0, 0))
    {
        Msg("! COOP: test reward: lua error: %s", lua_tostring(L, -1));
        lua_pop(L, 1);
        return false;
    }
    return true;
}

void coop_party_test_update()
{
    static int stage = -1;
    if (stage == -1)
        stage = strstr(Core.Params, "-coop_test_reward") && !Level().CoopRemote() ? 0 : 99;
    extern bool g_coop_guest_live;
    if (stage >= 99 || !Actor() || !g_coop_guest_live)
        return;
    xr_vector<CActor*> g;
    guests(g);
    if (g.empty())
        return;
    CActor* G = g.front();
    static u16 trader = 0xffff;
    static shared_str art;
    switch (stage)
    {
    case 0: {
        float best = 30.f;
        for (u32 i = 0; i < Level().Objects.o_count(); ++i)
        {
            CObject* O = Level().Objects.o_get_by_iterator(i);
            if (smart_cast<CAI_Trader*>(O) && O->Position().distance_to(Actor()->Position()) < best)
                best = O->Position().distance_to(Actor()->Position()), trader = O->ID();
        }
        if (trader == 0xffff)
        {
            Msg("! COOP: test reward: no trader near the host");
            stage = 99;
            return;
        }
        for (LPCSTR a : {"af_medusa", "af_vyvert", "af_gravi", "af_blood", "af_mincer_meat"})
            if (pSettings->section_exist(a) && !Actor()->inventory().GetItemFromInventory(a))
            {
                art = a;
                break;
            }
        Level().spawn_item(art.c_str(), G->Position(), G->ai_location().level_vertex_id(), G->ID());
        Msg("* COOP: test reward: gave the guest [%s]; host talks to the trader [%u]", art.c_str(), trader);
        Actor()->RunTalkDialog(smart_cast<CInventoryOwner*>(Level().Objects.net_Find(trader)));
        stage = 1;
    }
    break;
    case 1: {
        if (!Actor()->IsTalking() || !G->inventory().GetItemFromInventory(art.c_str()))
            return;
        string1024 code;
        xr_sprintf(code,
                   "local npc = level.object_by_id(%u)\n"
                   "db.actor:give_money(123)\n"
                   "alife():create('medkit', db.actor:position(), db.actor:level_vertex_id(), db.actor:game_vertex_id(), db.actor:id())\n"
                   "local a = db.actor:object('%s')\n"
                   "if a then db.actor:transfer_item(a, npc) end\n"
                   "log1('* COOP: test reward: turn-in item found: ' .. tostring(a ~= nil))\n",
                   trader, art.c_str());
        run_lua(code);
        stage = 2;
    }
    break;
    case 2: {
        // the artifact left the guest -> the picker of one of this trader's random tasks
        if (G->inventory().GetItemFromInventory(art.c_str()))
            return;
        CObject* T = Level().Objects.net_Find(trader);
        shared_str task;
        if (T && pSettings->section_exist("rndm_tsk_rwrd_difficult_list"))
        {
            CInifile::Sect& S = pSettings->r_section("rndm_tsk_rwrd_difficult_list");
            for (auto& it : S.Data)
                if (pSettings->section_exist(it.first) && pSettings->line_exist(it.first, "parent") &&
                    !xr_strcmp(pSettings->r_string(it.first, "parent"), T->cName().c_str()))
                {
                    task = it.first;
                    break;
                }
            // else any task of a trader with random rewards (the picker only needs a valid task)
            for (auto& it : S.Data)
            {
                if (task.size())
                    break;
                if (pSettings->section_exist(it.first) && pSettings->line_exist(it.first, "parent") &&
                    pSettings->line_exist("rndm_tsk_rwrd_trader_list", pSettings->r_string(it.first, "parent")))
                    task = it.first;
            }
            Msg("* COOP: test reward: trader [%s], %u tasks with random rewards", T->cName().c_str(), u32(S.Data.size()));
        }
        Msg("* COOP: test reward: artifact left the guest; picker for task [%s]", task.c_str() ? task.c_str() : "-");
        if (task.size())
        {
            string512 code;
            xr_sprintf(code, "ui_ogse_random_reward_choose_item.random_reward_get_hud(level.object_by_id(%u), '%s')", trader, task.c_str());
            run_lua(code);
        }
        stage = 99;
    }
    break;
    }
}
