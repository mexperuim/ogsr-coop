#include "stdafx.h"
u32 coop_level_gen(); // COOP: Level.cpp - a number per level instance (an address can repeat after a rejoin)
#include "xrserver.h"
#include "xrmessages.h"
#include "hudmanager.h"
#include "xrserver_objects.h"
#include "xrServer_Objects_ALife_Monsters.h"
#include "xrServer_Objects_ALife_Items.h"
#include "Level.h"
#include "coop_kit.h"
#include "Actor.h"
#include "inventory_item.h"
#include "ai_space.h"
#include "level_graph.h"
#include "Actor.h"
#include "CharacterPhysicsSupport.h"
#include "PHMovementControl.h"
#include "../xr_3da/XR_IOConsole.h"
#include "../xr_3da/CameraBase.h"
#include "alife_simulator.h"
#include "alife_object_registry.h"

// COOP: pick a walkable AI-graph vertex 1.5-4 m from the host (prefer in front of him), so the guest never spawns inside
// geometry. Returns false if no graph / nothing suitable (caller keeps the host position).
// COOP: marked guest spawn spots for a new game (gamedata\config\coop_spawns.ltx, [spawns] level = x, y, z, yaw). The
// host stands on a safe spot and types coop_spawn_here; in a new game a guest with no spot of its own appears there.
static void coop_spawns_path(string_path& out) { FS.update_path(out, "$game_config$", "coop_spawns.ltx"); }

static bool coop_marked_spawn(Fvector& pos, float& yaw)
{
    extern bool g_coop_new_game;
    if (!g_coop_new_game)
        return false; // new games only: loaded games keep each guest's own saved spot
    string_path p;
    coop_spawns_path(p);
    if (!FS.exist(p))
        return false;
    CInifile ini(p, TRUE, TRUE, FALSE);
    if (!ini.line_exist("spawns", Level().name().c_str()))
        return false;
    if (sscanf(ini.r_string("spawns", Level().name().c_str()), "%f,%f,%f,%f", &pos.x, &pos.y, &pos.z, &yaw) != 4)
        return false;
    // the start of the game: the host is still around the spot (a guest joining far into it appears near the host)
    return Actor() && Actor()->Position().distance_to(pos) < 100.f;
}

void coop_spawn_mark_here()
{
    if (!g_pGameLevel || !Actor())
    {
        Msg("! coop_spawn_here: be in a game first");
        return;
    }
    string_path p;
    coop_spawns_path(p);
    CInifile ini(p, FALSE, TRUE, TRUE);
    const Fvector& pos = Actor()->Position();
    const float yaw = -Actor()->cam_Active()->yaw; // the way the player looks (an actor's torso yaw is minus the camera's)
    string128 v;
    xr_sprintf(v, "%.2f, %.2f, %.2f, %.3f", pos.x, pos.y, pos.z, yaw);
    ini.w_string("spawns", Level().name().c_str(), v);
    Msg("* COOP: new-game guest spawn for [%s] set to [%s]", Level().name().c_str(), v);
}

// COOP: where the host's player has stood (on the ground, newest last). AI nodes also cover spaces only NPCs reach (behind
// a trader's counter); a spot the host walked over is one a player can get to - a joining guest spawns on the newest one
// a little away from the host.
static xr_vector<Fvector> g_host_trail;
static u32 g_host_trail_level = 0;

void coop_host_trail_update()
{
    if (!g_pGameLevel || !Level().Server || Level().CoopRemote() || !Actor() || !Actor()->g_Alive())
        return;
    // -coop_mark_spawn: load a save made on the safe spot, mark it (coop_spawn_here) and quit
    static bool marked = false;
    if (!marked && strstr(Core.Params, "-coop_mark_spawn"))
    {
        marked = true;
        coop_spawn_mark_here();
        Console->Execute("quit");
        return;
    }
    if (g_host_trail_level != coop_level_gen())
    {
        g_host_trail_level = coop_level_gen();
        g_host_trail.clear();
    }
    auto* mv = Actor()->character_physics_support() ? Actor()->character_physics_support()->movement() : nullptr;
    if (!mv || mv->Environment() != CPHMovementControl::peOnGround)
        return;
    const Fvector& p = Actor()->Position();
    if (!g_host_trail.empty() && g_host_trail.back().distance_to(p) < 0.75f)
        return;
    g_host_trail.push_back(p);
    if (g_host_trail.size() > 64)
        g_host_trail.erase(g_host_trail.begin());
}

// does a standing player fit at p (feet): head room, nothing within a body's reach around it at knee/chest height, and
// the host (at host_pos) can see it - AI nodes also lie under tables, against shelves and past thin walls
// head room and nothing within a player's radius around p (feet)
static bool coop_spawn_room(const Fvector& p, const CObject* host_obj)
{
    collide::rq_target tgt = collide::rqtBoth;
    Fvector up{0.f, 1.f, 0.f};
    Fvector from;
    from.set(p.x, p.y + 0.3f, p.z);
    if (Level().ObjectSpace.RayTest(from, up, 1.7f, tgt, nullptr, host_obj))
        return false;
    for (float h : {0.5f, 1.4f})
        for (int k = 0; k < 8; ++k)
        {
            Fvector d;
            d.setHP(PI_MUL_2 * k / 8.f, 0.f);
            from.set(p.x, p.y + h, p.z);
            if (Level().ObjectSpace.RayTest(from, d, 0.35f, tgt, nullptr, host_obj)) // about a player's radius
                return false;
        }
    return true;
}

static bool coop_spawn_fits(const Fvector& p, const Fvector& host_pos, const CObject* host_obj)
{
    if (!coop_spawn_room(p, host_obj))
        return false;
    collide::rq_target tgt = collide::rqtBoth;
    // a straight walk from the host: nothing at knee, waist or head height (counters, bars, walls, NPCs)
    for (float h : {0.4f, 0.9f, 1.5f})
    {
        Fvector a, b, d;
        a.set(host_pos.x, host_pos.y + h, host_pos.z);
        b.set(p.x, p.y + h, p.z);
        d.sub(b, a);
        const float len = d.magnitude();
        d.normalize_safe();
        if (Level().ObjectSpace.RayTest(a, d, len, tgt, nullptr, host_obj))
            return false;
    }
    return true;
}

// a free spot for the guest near the host when the host has not walked yet: an AI node 1.5-4 m away, preferably behind
// the host at ~2 m, where a player fits (coop_spawn_fits)
static bool coop_pick_spawn_vertex(u32 host_vertex, const Fvector& host_pos, const Fvector& fwd, const CObject* host_obj, u32& out_vertex,
                                   Fvector& out_pos)
{
    if (!ai().get_level_graph())
        return false;
    const CLevelGraph& G = ai().level_graph();
    if (!G.valid_vertex_id(host_vertex))
        return false;

    struct SCand
    {
        float score;
        u32 v;
        Fvector p;
    };
    xr_vector<SCand> cands;
    xr_vector<u32> frontier{host_vertex}, next;
    xr_set<u32> seen{host_vertex};
    for (int depth = 0; depth < 8 && !frontier.empty(); ++depth)
    {
        next.clear();
        for (u32 v : frontier)
        {
            CLevelGraph::const_iterator I, E;
            G.begin(v, I, E);
            for (; I != E; ++I)
            {
                u32 n = G.value(v, I);
                if (!G.valid_vertex_id(n) || !seen.insert(n).second)
                    continue;
                next.push_back(n);
                Fvector p = G.vertex_position(n);
                Fvector d;
                d.sub(p, host_pos);
                const float dist = d.magnitude();
                if (dist < 1.5f || dist > 4.f || _abs(d.y) > 1.f)
                    continue;
                d.y = 0.f;
                d.normalize_safe();
                cands.push_back({-d.dotproduct(fwd) - _abs(dist - 2.f) * 0.25f, n, p}); // behind (the way it came), ~2 m away
            }
        }
        frontier.swap(next);
    }
    std::sort(cands.begin(), cands.end(), [](const SCand& a, const SCand& b) { return a.score > b.score; });
    for (const SCand& c : cands)
        if (coop_spawn_fits(c.p, host_pos, host_obj))
        {
            out_vertex = c.v;
            out_pos = c.p;
            return true;
        }
    Msg("! COOP: none of %u spots near the host fits a player", u32(cands.size()));
    return false;
}

xr_vector<u16> g_perform_spawn_ids;
xr_set<u16> g_coop_guest_owned; // COOP: entity IDs controlled by a remote guest (its actor + items)

void xrServer::Perform_connect_spawn(CSE_Abstract* E, xrClientData* CL, NET_Packet& P)
{
    xr_vector<u16>::iterator it = std::find(g_perform_spawn_ids.begin(), g_perform_spawn_ids.end(), E->ID);
    if (it != g_perform_spawn_ids.end())
        return;

    g_perform_spawn_ids.push_back(E->ID);

    if (E->net_Processed)
        return;
    if (E->s_flags.is(M_SPAWN_OBJECT_PHANTOM))
        return;

    // Connectivity order
    CSE_Abstract* Parent = ID_to_entity(E->ID_Parent);
    if (Parent)
        Perform_connect_spawn(Parent, CL, P);

    // COOP: an item's durability lives on the host's object (scripts change it there); give the joining guest the
    // current value, not the one from when it spawned
    if (CSE_ALifeInventoryItem* II = smart_cast<CSE_ALifeInventoryItem*>(E))
        if (CInventoryItem* I = smart_cast<CInventoryItem*>(Level().Objects.net_Find(E->ID)))
            II->m_fCondition = I->GetCondition();

    // Process
    Flags16 save = E->s_flags;
    //-------------------------------------------------
    E->s_flags.set(M_SPAWN_UPDATE, TRUE);
    if (0 == E->owner)
    {
        // PROCESS NAME; Name this entity
        if (E->s_flags.is(M_SPAWN_OBJECT_ASPLAYER))
        {
            CL->owner = E;
            E->set_name_replace(*CL->name);
        }

        // Associate
        E->owner = CL;
        E->Spawn_Write(P, TRUE);
        E->UPDATE_Write(P);
    }
    else
    {
        // Just inform â€” Ñ‡ÑƒÐ¶Ð°Ñ ÑÑƒÑ‰Ð½Ð¾ÑÑ‚ÑŒ: ÑÐ½Ð¸Ð¼Ð°ÐµÐ¼ ASPLAYER, Ñ‡Ñ‚Ð¾Ð±Ñ‹ ÑÑ‚Ð¾Ñ‚ ÐºÐ»Ð¸ÐµÐ½Ñ‚
        // Ð½Ðµ Ð¿Ñ€Ð¸Ð½ÑÐ» Ñ‡ÑƒÐ¶Ð¾Ð³Ð¾ Ð°ÐºÑ‚Ð¾Ñ€Ð° Ð·Ð° ÑÐ²Ð¾ÐµÐ³Ð¾ (Ð°ÐºÑ‚ÑƒÐ°Ð»ÑŒÐ½Ð¾ Ð´Ð»Ñ ÐºÐ¾Ð¾Ð¿-Ð³Ð¾ÑÑ‚Ñ)
        E->s_flags.set(M_SPAWN_OBJECT_ASPLAYER, FALSE);
        E->Spawn_Write(P, FALSE);
        E->UPDATE_Write(P);
    }
    //-----------------------------------------------------
    E->s_flags = save;
    SendTo(CL->ID, P, net_flags(TRUE, TRUE));
    E->net_Processed = TRUE;
}

void xrServer::SendConnectionData(IClient* _CL)
{
    g_perform_spawn_ids.clear();
    xrClientData* CL = (xrClientData*)_CL;
    NET_Packet P;
    u32 mode = net_flags(TRUE, TRUE);
    // Replicate current entities on to this client
    xrS_entities::iterator I = entities.begin(), E = entities.end();
    for (; I != E; ++I)
        I->second->net_Processed = FALSE;
    for (I = entities.begin(); I != E; ++I)
        Perform_connect_spawn(I->second, CL, P);

    // Send "finished" signal
    P.w_begin(M_SV_CONFIG_FINISHED);
    SendTo(CL->ID, P, mode);
};

void xrServer::OnCL_Connected(IClient* _CL)
{
    xrClientData* CL = (xrClientData*)_CL;
    CL->net_Accepted = TRUE;

    csPlayers.Enter();

    // ÐšÐ¾Ð¾Ð¿-Ð³Ð¾ÑÑ‚ÑŽ Ð½ÑƒÐ¶ÐµÐ½ ÑÐ¾Ð±ÑÑ‚Ð²ÐµÐ½Ð½Ñ‹Ð¹ Ð°ÐºÑ‚Ð¾Ñ€ â€” ÑÐ¾Ð·Ð´Ð°Ñ‘Ð¼ Ð´Ð¾ Ñ€ÐµÐ¿Ð»Ð¸ÐºÐ°Ñ†Ð¸Ð¸ Ð¼Ð¸Ñ€Ð°,
    // Ñ‡Ñ‚Ð¾Ð±Ñ‹ SendConnectionData Ð¾Ñ‚Ð´Ð°Ð»Ð° ÐµÐ³Ð¾ Ð³Ð¾ÑÑ‚ÑŽ Ñ ASPLAYER-Ð°ÑÑÐ¾Ñ†Ð¸Ð°Ñ†Ð¸ÐµÐ¹
    if (!CL->flags.bLocal && !CL->owner)
        spawn_coop_actor(CL);

    Export_game_type(CL);
    Perform_game_export();
    SendConnectionData(CL);

    //
    NET_Packet P;
    P.B.count = 0;
    P.w_clientID(CL->ID);
    P.r_pos = 0;
    ClientID clientID;
    clientID.set(0);
    game->AddDelayedEvent(P, GAME_EVENT_PLAYER_CONNECTED, 0, clientID);
    csPlayers.Leave();
    game->ProcessDelayedEvent();
}

void xrServer::SendConnectResult(IClient* CL, u8 res, u8 res1, const char* ResultStr)
{
    NET_Packet P;
    P.w_begin(M_CLIENT_CONNECT_RESULT);
    P.w_u8(res);
    P.w_u8(res1);
    P.w_stringZ(ResultStr);

    if (SV_Client && SV_Client == CL)
        P.w_u8(1);
    else
        P.w_u8(0);
    P.w_stringZ(Level().m_caServerOptions);
    // ÐºÐ¾Ð¾Ð¿-Ð³Ð¾ÑÑ‚ÑŒ ÑƒÐ·Ð½Ð°Ñ‘Ñ‚ Ñ‚ÐµÐºÑƒÑ‰Ð¸Ð¹ ÑƒÑ€Ð¾Ð²ÐµÐ½ÑŒ Ñ…Ð¾ÑÑ‚Ð° Ð¾Ñ‚ÑÑŽÐ´Ð°
    P.w_stringZ(Level().name().c_str() ? Level().name().c_str() : "");

    SendTo(CL->ID, P);
};

void xrServer::OnBuildVersionRespond(IClient* CL, NET_Packet& P)
{
    u16 Type;
    P.r_begin(Type);
    u64 _our = 0;
    u64 _him = P.r_u64();

#ifdef DEBUG
    Msg("_our = %d", _our);
    Msg("_him = %d", _him);
#endif // DEBUG

    if (_our != _him)
    {
        SendConnectResult(CL, 0, 0, "Data verification failed. Cheater? [3]");
    }
    else
    {
        Check_BuildVersion_Success(CL);
    }
};

void xrServer::Check_BuildVersion_Success(IClient* CL)
{
    CL->flags.bVerified = TRUE;
    SendConnectResult(CL, 1, 0, "All Ok");
};

// Ð¡Ð¾Ð·Ð´Ð°Ñ‘Ñ‚ ÑÐµÑ€Ð²ÐµÑ€Ð½ÑƒÑŽ ÑÑƒÑ‰Ð½Ð¾ÑÑ‚ÑŒ Ð°ÐºÑ‚Ð¾Ñ€Ð° Ð´Ð»Ñ ÐºÐ¾Ð¾Ð¿-Ð³Ð¾ÑÑ‚Ñ Ñ€ÑÐ´Ð¾Ð¼ Ñ Ð°ÐºÑ‚Ð¾Ñ€Ð¾Ð¼ Ñ…Ð¾ÑÑ‚Ð°.
// owner Ð¾ÑÑ‚Ð°Ð²Ð»ÑÐµÐ¼ Ð¿ÑƒÑÑ‚Ñ‹Ð¼: Ð°ÑÑÐ¾Ñ†Ð¸Ð°Ñ†Ð¸ÑŽ Ñ ÐºÐ»Ð¸ÐµÐ½Ñ‚Ð¾Ð¼ ÑÐ´ÐµÐ»Ð°ÐµÑ‚ Perform_connect_spawn
// (owner==0 + ASPLAYER), ÐºÐ¾Ð³Ð´Ð° SendConnectionData Ñ€ÐµÐ¿Ð»Ð¸Ñ†Ð¸Ñ€ÑƒÐµÑ‚ Ð¼Ð¸Ñ€ Ð³Ð¾ÑÑ‚ÑŽ.
void xrServer::spawn_coop_actor(IClient* _CL)
{
    xrClientData* CL = (xrClientData*)_CL;

    // Ñ€ÐµÑ„ÐµÑ€ÐµÐ½Ñ â€” Ð°ÐºÑ‚Ð¾Ñ€ Ñ…Ð¾ÑÑ‚Ð° (Ð¿ÐµÑ€Ð²Ñ‹Ð¹ Ð°ÐºÑ‚Ð¾Ñ€ Ð² Ð¼Ð¸Ñ€Ðµ)
    CSE_ALifeCreatureActor* host_actor = nullptr;
    for (auto& it : entities)
    {
        host_actor = smart_cast<CSE_ALifeCreatureActor*>(it.second);
        if (host_actor)
            break;
    }

    CSE_Abstract* E = entity_Create("actor");
    if (E)
        E->m_wVersion = SPAWN_VERSION; // COOP: built here, never Spawn_Read - a 0 version makes the next save misread its client data
    R_ASSERT2(E, "coop: can't create guest actor entity");

    E->s_name = "actor";
    E->set_name_replace(CL->name.size() ? CL->name.c_str() : "guest");
    E->s_gameid = host_actor ? host_actor->s_gameid : u8(GAME_SINGLE);
    E->s_RP = 0xFE; // Ð¸ÑÐ¿Ð¾Ð»ÑŒÐ·Ð¾Ð²Ð°Ñ‚ÑŒ Ð¿Ð¾Ð·Ð¸Ñ†Ð¸ÑŽ Ð¸Ð· ÑÑƒÑ‰Ð½Ð¾ÑÑ‚Ð¸
    E->ID = PerformIDgen(0xffff);
    E->ID_Parent = 0xffff;
    E->ID_Phantom = 0xffff;
    E->owner = nullptr;
    E->RespawnTime = 0;
    E->s_flags.assign(M_SPAWN_OBJECT_ASPLAYER);

    if (host_actor)
    {
        E->o_Position.set(host_actor->o_Position);
        E->o_Angle.set(host_actor->o_Angle);

        CSE_ALifeCreatureAbstract* c = smart_cast<CSE_ALifeCreatureAbstract*>(E);
        c->s_team = host_actor->s_team;
        c->s_squad = host_actor->s_squad;
        c->s_group = host_actor->s_group;
        c->fHealth = 1.f;

        CSE_ALifeObject* ao = smart_cast<CSE_ALifeObject*>(E);
        CSE_ALifeObject* hao = smart_cast<CSE_ALifeObject*>((CSE_Abstract*)host_actor);
        if (ao && hao)
        {
            ao->m_tNodeID = hao->m_tNodeID;
            ao->m_tGraphID = hao->m_tGraphID;

            // stand on walkable ground near the host (live position if the host actor object exists)
            Fvector host_pos = host_actor->o_Position;
            if (CObject* ho = Level().Objects.net_Find(host_actor->ID))
                host_pos = ho->Position();
            Fvector fwd;
            fwd.setHP(host_actor->o_Angle.y, 0.f);
            u32 v;
            Fvector p;
            u32 host_vertex = ai().get_level_graph() ? ai().level_graph().vertex_id(hao->m_tNodeID, host_pos) : u32(-1);
            const CObject* host_obj = Level().Objects.net_Find(host_actor->ID);
            const Fvector* trail_pos = nullptr;
            for (auto it = g_host_trail.rbegin(); it != g_host_trail.rend() && !trail_pos; ++it)
                if (it->distance_to(host_pos) >= 1.5f && it->distance_to(host_pos) <= 12.f && coop_spawn_room(*it, host_obj))
                    trail_pos = &*it;
            Fvector back_pos;
            float back_yaw;
            if (coop_kit_position(CL->name.c_str(), back_pos, back_yaw) && ai().get_level_graph() &&
                ai().level_graph().valid_vertex_position(back_pos))
            {
                E->o_Position = back_pos;
                ao->m_tNodeID = ai().level_graph().vertex_id(back_pos);
                if (CSE_ALifeCreatureAbstract* cr = smart_cast<CSE_ALifeCreatureAbstract*>(E))
                    cr->o_torso.yaw = cr->o_model = back_yaw;
                Msg("* COOP: guest [%s] back where it was: [%.1f %.1f %.1f]", CL->name.c_str(), back_pos.x, back_pos.y, back_pos.z);
            }
            else if (Fvector mark; coop_marked_spawn(mark, back_yaw) && ai().level_graph().valid_vertex_position(mark))
            {
                E->o_Position = mark;
                ao->m_tNodeID = ai().level_graph().vertex_id(mark);
                if (CSE_ALifeCreatureAbstract* cr = smart_cast<CSE_ALifeCreatureAbstract*>(E))
                    cr->o_torso.yaw = cr->o_model = back_yaw;
                Msg("* COOP: guest [%s] at the new-game spawn spot [%.1f %.1f %.1f]", CL->name.c_str(), mark.x, mark.y, mark.z);
            }
            else
            if (trail_pos && ai().level_graph().valid_vertex_position(*trail_pos))
            {
                E->o_Position = *trail_pos;
                ao->m_tNodeID = ai().level_graph().vertex_id(*trail_pos);
                Msg("* COOP: guest spawn where the host walked: [%.1f %.1f %.1f], %.1f m from host", trail_pos->x, trail_pos->y, trail_pos->z,
                    trail_pos->distance_to(host_pos));
            }
            else
            if (coop_pick_spawn_vertex(host_vertex, host_pos, fwd, Level().Objects.net_Find(host_actor->ID), v, p))
            {
                E->o_Position = p;
                ao->m_tNodeID = v;
                Msg("* COOP: guest spawn on ai vertex [%u] at [%.1f %.1f %.1f], %.1f m from host", v, p.x, p.y, p.z, p.distance_to(host_pos));
            }
            else
                Msg("! COOP: no free ai vertex near host, guest spawns on host position");
        }
    }

    // COOP: the guest looks like the host's own player (the game's hero model, as it is with no outfit on) instead of the
    // actor section's generic stalker; an outfit it wears then gives it that outfit's model, like the host's player
    if (CActor* HA = Actor(); HA && HA->GetDefaultVisualOutfit().size())
        if (CSE_Visual* V = E->visual())
        {
            // its stalker profile (community, rank) is picked once, and that pick also sets the profile's model: pick it
            // now, so the model set below stays
            if (CSE_ALifeTraderAbstract* T = smart_cast<CSE_ALifeTraderAbstract*>(E))
                T->specific_character();
            V->set_visual(HA->GetDefaultVisualOutfit().c_str());
            Msg("* COOP: guest [%s] gets the host player's own model [%s]", E->name_replace(), HA->GetDefaultVisualOutfit().c_str());
        }

    // COOP: the guest's actor and its items are session-only. Keep them out of A-Life, or every host save
    // would contain a second actor (loading it runs the actor script twice -> ogse_unist abort).
    E->m_bALifeControl = false;
    g_coop_guest_owned.insert(E->ID);
    entities.insert(std::make_pair(E->ID, E));
    game->OnCreate(E->ID);
    if (ai().get_alife() && ai().alife().objects().object(E->ID, true))
        Msg("! COOP: guest actor [%u] got registered in A-Life - saves will be broken", E->ID);

    // Ð¡ÑƒÑ‰ÐµÑÑ‚Ð²ÑƒÑŽÑ‰Ð¸Ð¼ ÐºÐ»Ð¸ÐµÐ½Ñ‚Ð°Ð¼ (Ñ…Ð¾ÑÑ‚Ñƒ) â€” ÑÐ¿Ð°Ð²Ð½ Ð±ÐµÐ· ASPLAYER, Ñ‡Ñ‚Ð¾Ð±Ñ‹ Ð¸Ñ… g_actor Ð½Ðµ Ð¿Ð¾ÑÑ‚Ñ€Ð°Ð´Ð°Ð»
    {
        NET_Packet P;
        Flags16 save = E->s_flags;
        E->s_flags.set(M_SPAWN_OBJECT_ASPLAYER, FALSE);
        E->Spawn_Write(P, FALSE);
        E->s_flags = save;
        SendBroadcast(CL->ID, P, net_flags(TRUE, TRUE));
    }

    Msg("* COOP: spawned guest actor id[%u] for client [%s]", E->ID, CL->name.c_str());

    // ---- starting loadout: a copy of each weapon the host carries (max 3) + full mag + 2 boxes of its ammo.
    // Items are children of the guest actor; with owner==null the world replication hands them to the guest
    // (Perform_connect_spawn), so they arrive in the guest's own inventory.
    auto spawn_child = [&](LPCSTR section, const std::function<void(CSE_Abstract*)>& setup = {}) -> CSE_Abstract* {
        if (!pSettings->section_exist(section))
            return nullptr;
        CSE_Abstract* I = entity_Create(section);
        if (!I)
            return nullptr;
        I->s_name = section;
        I->m_wVersion = SPAWN_VERSION; // see the guest actor above
        I->set_name_replace(section);
        I->s_gameid = E->s_gameid;
        I->s_RP = 0xFE;
        I->ID = PerformIDgen(0xffff);
        I->ID_Parent = E->ID;
        I->ID_Phantom = 0xffff;
        I->owner = nullptr;
        I->RespawnTime = 0;
        I->s_flags.assign(M_SPAWN_OBJECT_LOCAL);
        I->o_Position = E->o_Position;
        I->m_bALifeControl = false; // session-only, never saved (see above)
        if (CSE_ALifeItemWeapon* w = smart_cast<CSE_ALifeItemWeapon*>(I))
        {
            // full magazine BEFORE the spawn is written, so the host's copy can play the guest's shots too
            w->ammo_type = 0;
            w->a_elapsed = w->get_ammo_magsize();
        }
        if (setup)
            setup(I); // a restored kit item: its own condition / ammo / addons
        E->children.push_back(I->ID);
        g_coop_guest_owned.insert(I->ID);
        entities.insert(std::make_pair(I->ID, I));
        game->OnCreate(I->ID);

        NET_Packet P;
        I->Spawn_Write(P, FALSE);
        SendBroadcast(CL->ID, P, net_flags(TRUE, TRUE)); // existing clients (host) see the guest carry it
        return I;
    };

    // a guest that played here before gets back exactly what it carried when it left (coop_kit.cpp)
    if (coop_kit_restore(CL->name.c_str(), E, [&](LPCSTR sect, const std::function<void(CSE_Abstract*)>& setup) { return spawn_child(sect, setup); }))
        ;
    else if (host_actor)
    {
        // (a knife is not one of the 3: it filled a slot, so a new guest often had no knife - user report)
        auto is_knife = [](const shared_str& sect) {
            return pSettings->line_exist(sect, "class") && !xr_strcmp(pSettings->r_string(sect, "class"), "WP_KNIFE");
        };
        xr_vector<shared_str> weapons;
        shared_str knife;
        for (auto& it : entities)
        {
            CSE_ALifeItemWeapon* w = smart_cast<CSE_ALifeItemWeapon*>(it.second);
            if (!w || it.second->ID_Parent != host_actor->ID)
                continue;
            if (is_knife(it.second->s_name))
            {
                if (!knife.size())
                    knife = it.second->s_name;
            }
            else if (weapons.size() < 3)
                weapons.push_back(it.second->s_name);
        }
        if (!knife.size()) // (the host has none: the game's own)
            knife = "wpn_knife";
        if (spawn_child(knife.c_str()))
            Msg("* COOP: guest loadout + knife [%s]", knife.c_str());
        for (const shared_str& wsect : weapons)
        {
            CSE_ALifeItemWeapon* w = smart_cast<CSE_ALifeItemWeapon*>(spawn_child(wsect.c_str()));
            if (!w)
                continue;

            if (pSettings->line_exist(wsect, "ammo_class"))
            {
                string256 ammo;
                _GetItem(pSettings->r_string(wsect, "ammo_class"), 0, ammo);
                for (int b = 0; b < 2; ++b)
                    spawn_child(ammo);
            }
            Msg("* COOP: guest loadout + [%s] (mag %u)", wsect.c_str(), w->a_elapsed);
        }
        if (weapons.empty())
            Msg("! COOP: host carries no weapons - guest gets no loadout");
    }

    // a PDA of its own (a restored kit from before had none): without one the game shows the flat 2D PDA screen
    // instead of the 3D PDA in hand
    bool has_pda = false;
    for (u16 cid : E->children)
        if (CSE_Abstract* C = ID_to_entity(cid); C && smart_cast<CSE_ALifeItemPDA*>(C))
            has_pda = true;
    if (!has_pda)
        if (CSE_ALifeItemPDA* pda = smart_cast<CSE_ALifeItemPDA*>(spawn_child("device_pda", [&](CSE_Abstract* I) {
                if (CSE_ALifeItemPDA* p = smart_cast<CSE_ALifeItemPDA*>(I))
                    p->m_original_owner = E->ID;
            })))
            Msg("* COOP: guest gets a PDA id[%u]", pda->ID);

    // a headlamp like the host's (a new guest had none - user report); a returning guest without one gets one too
    bool has_torch = false;
    for (u16 cid : E->children)
        if (CSE_Abstract* C = ID_to_entity(cid); C && smart_cast<CSE_ALifeItemTorch*>(C))
            has_torch = true;
    if (!has_torch)
    {
        shared_str torch;
        if (host_actor)
            for (auto& it : entities)
                if (it.second->ID_Parent == host_actor->ID && smart_cast<CSE_ALifeItemTorch*>(it.second))
                {
                    torch = it.second->s_name;
                    break;
                }
        if (!torch.size())
            torch = "device_torch";
        if (spawn_child(torch.c_str()))
            Msg("* COOP: guest gets a headlamp [%s]", torch.c_str());
    }

    // a detector like the host's (its device slot): without one the guest had no radiation bar and no geiger clicks
    // (ui_rad shows them only with an item in that slot, as in single-player) though radiation still hurt it
    bool has_detector = false;
    for (u16 cid : E->children)
        if (CSE_Abstract* C = ID_to_entity(cid); C && smart_cast<CSE_ALifeItemDetector*>(C))
            has_detector = true;
    if (!has_detector && host_actor)
    {
        shared_str det;
        for (auto& it : entities)
            if (it.second->ID_Parent == host_actor->ID && smart_cast<CSE_ALifeItemDetector*>(it.second))
            {
                det = it.second->s_name;
                break;
            }
        if (det.size() && spawn_child(det.c_str()))
            Msg("* COOP: guest gets a detector [%s] (as the host's)", det.c_str());
    }
}