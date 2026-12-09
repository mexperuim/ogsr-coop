#include "stdafx.h"
#include "coop_tasks.h"
#include "coop_trade.h"
#include "Level.h"
#include "xrServer.h"
#include "xrServer_Objects.h"
#include "Actor.h"
#include "GameTaskManager.h"
#include "GameTask.h"
#include "map_manager.h"
#include "map_location.h"
#include "HUDManager.h"
#include "UIGameSP.h"
#include "ui/UIPDAWnd.h"

extern shared_str g_active_task_id;
extern u16 g_active_task_objective_id;
extern bool g_coop_guest_live;

static LPCSTR sz(const shared_str& s) { return s.size() ? s.c_str() : ""; }

static const char* state_str(CGameTask* t)
{
    static string256 buf;
    buf[0] = 0;
    for (u32 i = 0; i < t->m_Objectives.size() && xr_strlen(buf) < 240; ++i)
    {
        string16 s;
        xr_sprintf(s, "%s%d", i ? "," : "", int(t->m_Objectives[i].TaskState()));
        xr_strcat(buf, s);
    }
    return buf;
}

// a task's key: its id, plus "#n" for the n-th later task with the same id (a repeatable task can be held twice)
static shared_str task_key(const shared_str& id, u32 n)
{
    if (!n)
        return id;
    string512 b;
    xr_sprintf(b, "%s#%u", sz(id), n);
    return b;
}
static shared_str key_id(const shared_str& key)
{
    LPCSTR h = strchr(sz(key), '#');
    return h ? shared_str(xr_string(sz(key), h - sz(key)).c_str()) : key;
}
// keys of all tasks, in list order
static xr_vector<shared_str> task_keys(GameTasks& tasks)
{
    xr_vector<shared_str> out;
    xr_map<shared_str, u32> seen;
    for (auto& k : tasks)
        out.push_back(task_key(k.task_id, seen[k.task_id]++));
    return out;
}
static CGameTask* find_keyed(GameTasks& tasks, const shared_str& key)
{
    xr_vector<shared_str> keys = task_keys(tasks);
    for (u32 i = 0; i < keys.size(); ++i)
        if (keys[i] == key)
            return tasks[i].game_task;
    return nullptr;
}

// one task as the guest needs it (no script/info conditions - the host checks those)
static void write_task(NET_Packet& P, CGameTask* t, const shared_str& key)
{
    P.w_stringZ(sz(key));
    P.w_stringZ(sz(t->m_Title));
    P.w_u64(t->m_ReceiveTime);
    P.w_u64(t->m_FinishTime);
    P.w_u64(t->m_TimeToComplete);
    P.w_u32(t->m_priority);
    P.w_u8(t->m_show_all_objectives ? 1 : 0);
    P.w_u8(u8(t->m_Objectives.size()));
    for (auto& o : t->m_Objectives)
    {
        P.w_u8(u8(o.TaskState()));
        P.w_stringZ(sz(o.description));
        P.w_stringZ(sz(o.article_id));
        P.w_stringZ(sz(o.map_hint));
        P.w_stringZ(sz(o.map_location));
        P.w_u16(o.object_id);
        P.w_u8(o.def_location_enabled ? 1 : 0);
        P.w_u8(o.LinkedMapLocation() ? 1 : 0); // the host shows its marker now
        P.w_stringZ(sz(o.icon_texture_name));
        P.w_float(o.icon_rect.x1);
        P.w_float(o.icon_rect.y1);
        P.w_float(o.icon_rect.x2);
        P.w_float(o.icon_rect.y2);
    }
}

static void pda_changed()
{
    if (!HUD().GetUI())
        return;
    if (CUIGameSP* sp = smart_cast<CUIGameSP*>(HUD().GetUI()->UIGame()))
        sp->PdaMenu->PdaContentsChanged(pda_section::quests);
}

// ---------------------------------------------------------------------------------------------------------------
// host

static xr_map<shared_str, u32> g_host_crc; // what the last list said
static shared_str g_host_active;
static u16 g_host_active_obj = u16(-1);
static xr_map<shared_str, u32> g_sent_crc; // the version of each task last sent to a guest that asked for it

static bool task_packet(CGameTask* t, const shared_str& key, NET_Packet& M, u32& crc)
{
    NET_Packet tmp;
    tmp.write_start();
    write_task(tmp, t, key);
    if (tmp.B.count > NET_PacketSizeLimit - 64)
    {
        Msg("! COOP: quest: task [%s] too big to send (%u bytes)", sz(t->m_ID), tmp.B.count);
        return false;
    }
    crc = crc32(tmp.B.data, tmp.B.count);
    M.w_begin(M_COOP_TRADE);
    M.w_u8(ctTask);
    M.w(tmp.B.data, tmp.B.count);
    return true;
}

static void send_list(const xr_vector<std::pair<shared_str, u32>>& list)
{
    const u16 total = u16(list.size());
    u16 start = 0;
    do
    {
        NET_Packet M;
        M.w_begin(M_COOP_TRADE);
        M.w_u8(ctTaskList);
        M.w_u16(total);
        M.w_u16(start);
        const u32 n_pos = M.w_tell();
        M.w_u16(0);
        u16 n = 0;
        while (start + n < total && M.w_tell() < 6500)
        {
            M.w_stringZ(sz(list[start + n].first));
            M.w_u32(list[start + n].second);
            ++n;
        }
        M.w_seek(n_pos, &n, sizeof(n));
        M.w_stringZ(sz(g_active_task_id));
        M.w_u16(g_active_task_objective_id);
        Level().Server->coop_for_each_guest([&](CSE_Abstract* E, LPCSTR) { Level().Server->coop_send_to_actor(E->ID, M); });
        start += n;
    } while (start < total);
}

static void coop_tasks_test_hook();

void coop_tasks_host_update()
{
    if (!Level().Server || !Actor() || Level().CoopRemote())
        return;
    static u32 next_check = 0, next_list = 0;
    if (Device.dwTimeGlobal < next_check)
        return;
    next_check = Device.dwTimeGlobal + 500;

    coop_tasks_test_hook();

    static bool first = true;
    xr_vector<std::pair<shared_str, u32>> list;
    bool changed = g_host_active != g_active_task_id || g_host_active_obj != g_active_task_objective_id;
    auto& tasks = Actor()->GameTaskManager().GameTasks();
    changed |= tasks.size() != g_host_crc.size();
    xr_vector<std::pair<CGameTask*, shared_str>> push;
    xr_vector<shared_str> keys = task_keys(tasks);
    for (u32 ti = 0; ti < tasks.size(); ++ti)
    {
        auto& k = tasks[ti];
        NET_Packet M;
        u32 crc = 0;
        if (!k.game_task || !task_packet(k.game_task, keys[ti], M, crc))
            continue;
        list.emplace_back(keys[ti], crc);
        auto it = g_host_crc.find(keys[ti]);
        if (it == g_host_crc.end() || it->second != crc)
        {
            changed = true;
            if (!first)
            {
                Msg("* COOP: quest: host [%s] states %s", sz(keys[ti]), state_str(k.game_task));
                push.push_back({k.game_task, keys[ti]}); // an update the guests already know of: send it now, not on request
            }
        }
    }
    if (!changed && Device.dwTimeGlobal < next_list)
        return;
    if (changed && (g_host_active != g_active_task_id || g_host_active_obj != g_active_task_objective_id))
        Msg("* COOP: quest: host active [%s] %u", sz(g_active_task_id), g_active_task_objective_id);
    if (first)
        Msg("* COOP: quest: host has %u tasks", u32(list.size()));
    first = false;
    next_list = Device.dwTimeGlobal + 2000;
    g_host_crc.clear();
    for (auto& e : list)
        g_host_crc[e.first] = e.second;
    g_host_active = g_active_task_id;
    g_host_active_obj = g_active_task_objective_id;

    for (auto& p : push)
    {
        NET_Packet M;
        u32 crc;
        if (task_packet(p.first, p.second, M, crc))
            Level().Server->coop_for_each_guest([&](CSE_Abstract* E, LPCSTR) { Level().Server->coop_send_to_actor(E->ID, M); });
    }
    send_list(list);
}

void coop_tasks_host_receive_need(NET_Packet& P, u16 from_actor)
{
    if (!Actor())
        return;
    // (security review 2026-12-09: one request naming the same task thousands of times made the host send the task
    // that often - each task is sent once per request, and a request ends where its data does)
    const u16 n = P.r_u16();
    xr_set<shared_str> done;
    for (u16 i = 0; i < n && !P.r_eof(); ++i)
    {
        shared_str id;
        P.r_stringZ(id);
        if (P.r_overflow || !done.insert(id).second)
            continue;
        CGameTask* t = find_keyed(Actor()->GameTaskManager().GameTasks(), id);
        if (!t)
            continue;
        NET_Packet M;
        u32 crc;
        if (task_packet(t, id, M, crc) && Level().Server->coop_send_to_actor(from_actor, M))
            g_sent_crc[id] = crc;
    }
}

// -coop_test_quest (host): give a 2-step quest, finish step 1, then the whole quest - each step once the guest has
// asked for (= holds) the current version of it
static int stage = -1;
bool coop_tasks_test_busy() { return strstr(Core.Params, "-coop_test_quest") && stage < 99; }
static void coop_tasks_test_hook()
{
    if (stage == -1)
        stage = strstr(Core.Params, "-coop_test_quest") ? 0 : 99;
    if (stage >= 99 || !g_coop_guest_live)
        return;
    static const shared_str id = "coop_test_quest";
    CGameTaskManager& M = Actor()->GameTaskManager();
    CGameTask* t = M.HasGameTask(id);
    auto guest_has_it = [&]() {
        if (!t)
            return false;
        NET_Packet tmp;
        u32 crc;
        if (!task_packet(t, id, tmp, crc))
            return false;
        // the push of an update counts too: the guest asks only for what it lacks, so check the list it was sent
        auto s = g_sent_crc.find(id);
        auto l = g_host_crc.find(id);
        return (s != g_sent_crc.end() && s->second == crc) || (l != g_host_crc.end() && l->second == crc);
    };
    switch (stage)
    {
    case 0: {
        if (t)
        {
            Msg("! COOP: test quest: already in the save");
            stage = 99;
            return;
        }
        t = xr_new<CGameTask>();
        t->m_ID = id;
        t->m_Title = "Co-op test quest";
        t->m_priority = 0;
        LPCSTR descr[] = {"Co-op test quest", "Co-op test: step one", "Co-op test: step two"};
        for (int i = 0; i < 3; ++i)
        {
            SGameTaskObjective o(t, i);
            o.description = descr[i];
            t->m_Objectives.push_back(o);
        }
        M.GiveGameTaskToActor(t, 0, true);
        M.SetActiveTask(id, 1);
        Msg("* COOP: test quest: gave [%s], active %u", sz(id), g_active_task_objective_id);
        stage = 1;
    }
    break;
    case 1:
        if (!guest_has_it())
            return;
        M.SetTaskState(t, 1, eTaskStateCompleted);
        Msg("* COOP: test quest: step one done, active [%s] %u", sz(g_active_task_id), g_active_task_objective_id);
        stage = 2;
        break;
    case 2:
        // the step-one update is pushed with the next list (state change), wait until that list went out
        if (g_host_crc.find(id) == g_host_crc.end() || !guest_has_it())
            return;
        M.SetTaskState(t, 0, eTaskStateCompleted);
        Msg("* COOP: test quest: quest done, active [%s] %u", sz(g_active_task_id), g_active_task_objective_id);
        stage = 3;
        break;
    case 3:
        if (!guest_has_it())
            return;
        Msg("* COOP: test quest: host final [%s] states %s, active [%s] %u", sz(id), state_str(t), sz(g_active_task_id), g_active_task_objective_id);
        stage = 4;
        break;
    case 4: {
        // take it away again: a save holding it would not load (a task not in game_tasks.xml), and the guest must drop it
        auto& tasks = M.GameTasks();
        for (u32 i = 0; i < tasks.size(); ++i)
            if (tasks[i].task_id == id)
            {
                if (g_active_task_id == id)
                    M.SetActiveTask("", 1);
                tasks[i].destroy();
                tasks.erase(tasks.begin() + i);
                break;
            }
        Msg("* COOP: test quest: host removed it");
        stage = 99;
    }
    break;
    }
}

// ---------------------------------------------------------------------------------------------------------------
// guest

static CActor* g_for_actor = nullptr; // the statics below belong to this actor / level
static bool g_mirror = false;
static bool g_initial_done = false;
static xr_map<shared_str, u32> g_have_crc; // the version of each task we hold
static xr_map<shared_str, xr_vector<u8>> g_host_loc; // per objective: the host shows its marker
static xr_set<std::pair<shared_str, u16>> g_our_locs; // markers we added for tasks
static xr_vector<std::pair<shared_str, u32>> g_list; // the list being received (chunks)
static shared_str g_want_active;
static u16 g_want_active_obj = u16(-1);

static void guest_reset_if_new_actor()
{
    if (g_for_actor == Actor())
        return;
    g_for_actor = Actor();
    g_mirror = false;
    g_initial_done = false;
    g_have_crc.clear();
    g_host_loc.clear();
    g_our_locs.clear();
    g_list.clear();
}

bool coop_tasks_mirrored() { return g_pGameLevel && Level().CoopRemote(); }

static void guest_sync_markers_and_active()
{
    CGameTaskManager& M = Actor()->GameTaskManager();
    xr_set<std::pair<shared_str, u16>> want;
    xr_vector<shared_str> keys = task_keys(M.GameTasks());
    for (u32 ti = 0; ti < keys.size(); ++ti)
    {
        auto& k = M.GameTasks()[ti];
        auto hl = g_host_loc.find(keys[ti]);
        if (!k.game_task || hl == g_host_loc.end())
            continue;
        for (u32 i = 0; i < k.game_task->m_Objectives.size() && i < hl->second.size(); ++i)
        {
            SGameTaskObjective& o = k.game_task->m_Objectives[i];
            // only for objects this machine has (no A-Life here to place an object it doesn't have)
            if (hl->second[i] && o.TaskState() == eTaskStateInProgress && o.map_location.size() && o.object_id != u16(-1) &&
                Level().Objects.net_Find(o.object_id))
                want.insert({o.map_location, o.object_id});
        }
    }
    bool markers_changed = false;
    for (auto& w : want)
    {
        if (g_our_locs.count(w) || Level().MapManager().GetMapLocation(w.first, w.second))
            continue;
        CMapLocation* ml = Level().MapManager().AddMapLocation(w.first, w.second);
        ml->DisablePointer();
        g_our_locs.insert(w);
        markers_changed = true;
    }
    for (auto it = g_our_locs.begin(); it != g_our_locs.end();)
    {
        if (want.count(*it))
        {
            ++it;
            continue;
        }
        Level().MapManager().RemoveMapLocation(it->first, it->second);
        it = g_our_locs.erase(it);
        markers_changed = true;
    }
    // set marker hints from the objectives
    if (markers_changed)
        for (auto& k : M.GameTasks())
            for (auto& o : k.game_task->m_Objectives)
                if (o.map_hint.size() && g_our_locs.count({o.map_location, o.object_id}))
                    if (CMapLocation* ml = Level().MapManager().GetMapLocation(o.map_location, o.object_id))
                        ml->SetHint(o.map_hint);

    // the host's active task, once we hold its current version
    bool can = !g_want_active.size();
    if (!can)
    {
        CGameTask* t = M.HasGameTask(g_want_active);
        auto have = g_have_crc.find(g_want_active);
        auto inlist = std::find_if(g_list.begin(), g_list.end(), [](const auto& e) { return e.first == g_want_active; });
        can = t && g_want_active_obj < t->m_Objectives.size() && have != g_have_crc.end() && inlist != g_list.end() && inlist->second == have->second;
    }
    if (can && (g_active_task_id != g_want_active || g_active_task_objective_id != g_want_active_obj || markers_changed))
    {
        if (g_active_task_id != g_want_active || g_active_task_objective_id != g_want_active_obj)
            Msg("* COOP: quest: guest active [%s] %u", sz(g_want_active), g_want_active_obj);
        M.SetActiveTask(g_want_active, g_want_active_obj);
    }
}

void coop_tasks_client_receive_task(NET_Packet& P)
{
    if (!Actor())
        return;
    guest_reset_if_new_actor();
    const u32 from = P.r_tell();
    shared_str id, title;
    P.r_stringZ(id); // the key
    P.r_stringZ(title);
    CGameTaskManager& M = Actor()->GameTaskManager();
    CGameTask* t = find_keyed(M.GameTasks(), id);
    const bool is_new = !t;
    if (!t)
    {
        t = xr_new<CGameTask>();
        t->m_ID = key_id(id);
        M.GameTasks().emplace_back(t->m_ID).game_task = t;
    }
    t->m_Title = title;
    t->m_ReceiveTime = P.r_u64();
    t->m_FinishTime = P.r_u64();
    t->m_TimeToComplete = P.r_u64();
    t->m_priority = P.r_u32();
    t->m_show_all_objectives = !!P.r_u8();
    const u8 n = P.r_u8();
    while (t->m_Objectives.size() > n)
        t->m_Objectives.pop_back();
    while (t->m_Objectives.size() < n)
        t->m_Objectives.push_back(SGameTaskObjective(t, int(t->m_Objectives.size())));
    xr_vector<u8>& hl = g_host_loc[id];
    hl.assign(n, 0);
    for (u8 i = 0; i < n; ++i)
    {
        SGameTaskObjective& o = t->m_Objectives[i];
        o.task_state = ETaskState(P.r_u8());
        P.r_stringZ(o.description);
        P.r_stringZ(o.article_id);
        P.r_stringZ(o.map_hint);
        P.r_stringZ(o.map_location);
        o.object_id = P.r_u16();
        o.def_location_enabled = !!P.r_u8();
        hl[i] = P.r_u8();
        P.r_stringZ(o.icon_texture_name);
        o.icon_rect.x1 = P.r_float();
        o.icon_rect.y1 = P.r_float();
        o.icon_rect.x2 = P.r_float();
        o.icon_rect.y2 = P.r_float();
    }
    g_have_crc[id] = crc32(P.B.data + from, P.r_tell() - from);
    if (g_initial_done || !is_new)
        Msg("* COOP: quest: guest [%s] states %s", sz(id), state_str(t));
    pda_changed();
    guest_sync_markers_and_active();
}

void coop_tasks_client_receive_list(NET_Packet& P)
{
    if (!Actor())
        return;
    guest_reset_if_new_actor();
    static xr_vector<std::pair<shared_str, u32>> acc;
    const u16 total = P.r_u16();
    const u16 start = P.r_u16();
    const u16 n = P.r_u16();
    if (start == 0)
        acc.clear();
    for (u16 i = 0; i < n; ++i)
    {
        shared_str id;
        P.r_stringZ(id);
        acc.emplace_back(id, P.r_u32());
    }
    P.r_stringZ(g_want_active);
    g_want_active_obj = P.r_u16();
    if (start + n < total || acc.size() != total)
        return;
    g_list = acc;
    g_mirror = true;

    // drop what the host no longer has
    CGameTaskManager& M = Actor()->GameTaskManager();
    auto& tasks = M.GameTasks();
    bool removed = false;
    xr_vector<shared_str> keys = task_keys(tasks);
    for (int ti = int(keys.size()) - 1; ti >= 0; --ti) // backwards: erasing keeps the keys of earlier tasks
    {
        const shared_str id = keys[ti];
        if (std::find_if(g_list.begin(), g_list.end(), [&](const auto& e) { return e.first == id; }) != g_list.end())
            continue;
        if (g_active_task_id == tasks[ti].task_id)
            M.SetActiveTask("", 1);
        tasks[ti].destroy();
        tasks.erase(tasks.begin() + ti);
        g_have_crc.erase(id);
        g_host_loc.erase(id);
        removed = true;
        Msg("* COOP: quest: guest dropped [%s]", sz(id));
    }
    if (removed)
        pda_changed();

    // ask for what we lack or hold an older copy of
    NET_Packet R;
    u16 asked = 0, asked_total = 0;
    u32 n_pos = 0;
    auto flush = [&]() {
        if (!asked)
            return;
        R.w_seek(n_pos, &asked, sizeof(asked));
        Level().Send(R, net_flags(TRUE, TRUE));
        asked = 0;
    };
    for (auto& e : g_list)
    {
        auto h = g_have_crc.find(e.first);
        if (h != g_have_crc.end() && h->second == e.second)
            continue;
        if (!asked)
        {
            R.w_begin(M_COOP_TRADE);
            R.w_u8(ctTaskNeed);
            n_pos = R.w_tell();
            R.w_u16(0);
        }
        R.w_stringZ(sz(e.first));
        ++asked;
        ++asked_total;
        if (R.w_tell() > 6500)
            flush();
    }
    const bool all_here = !asked_total;
    flush();
    if (all_here && !g_initial_done)
    {
        g_initial_done = true;
        Msg("* COOP: quest: guest holds the host's %u tasks", u32(g_list.size()));
        if (strstr(Core.Params, "-coop_trace") && Actor()) // the first full list: each task's states (later ones log on change)
            for (auto& e : g_list)
                if (CGameTask* t = find_keyed(Actor()->GameTaskManager().GameTasks(), e.first))
                    Msg("* COOP: quest: guest [%s] states %s", sz(e.first), state_str(t));
    }
    guest_sync_markers_and_active();
}
