#include "stdafx.h"
u32 coop_level_gen(); // COOP: Level.cpp - a number per level instance (an address can repeat after a rejoin)
#include "Level.h"
#include "coop_names.h"
#include "coop_trade.h"
#include "string_table.h"
#include "Level_Bullet_Manager.h"
#include "xrserver.h"
#include "xrmessages.h"
#include "game_cl_base.h"
#include "PHCommander.h"
#include "net_queue.h"
#include "MainMenu.h"
#include "space_restriction_manager.h"
#include "ai_space.h"
#include "script_engine.h"
#include "stalker_animation_data_storage.h"
#include "client_spawn_manager.h"
#include "seniority_hierarchy_holder.h"
#include "script_vars_storage.h"
#include "LevelDebugScript.h"
#include "xrServer_Objects_ALife_Monsters.h"
#include "Actor.h"
#include "ActorEffector.h"
#include "CustomMonster.h"
#include "Inventory.h"
#include "Weapon.h"
#include "WeaponMagazined.h"
#include "xr_level_controller.h"
#include "inventory_space.h"
#include "../xr_3da/CameraBase.h"
#include "Car.h"
#include "PHSynchronize.h"
#include "GamePersistent.h" // COOP: host wind gusts on the guest

constexpr int max_objects_size = 2 * 1024;
constexpr int max_objects_size_in_save = 6 * 1024;

void Remove_all_statics();

// COOP guest: the client-side equivalent of xrServer::SLS_Clear - for every object tree, reject each child from its
// parent and destroy it, then destroy the root, as M_EVENTs through the normal client event queue
static void coop_clear_world_local(CLevel& L)
{
    const u32 time = Device.dwTimeGlobal - 2 * NET_Latency;
    auto send_event = [&](u16 type, u16 id, u16 child) {
        NET_Packet P;
        P.w_begin(M_EVENT);
        P.w_u32(time);
        P.w_u16(type);
        P.w_u16(id);
        if (type == GE_OWNERSHIP_REJECT)
        {
            P.w_u16(child);
            P.w_u8(1);
        }
        L.OnMessage(P.B.data, P.B.count);
    };

    xr_vector<CObject*> all;
    for (u32 i = 0; i < L.Objects.o_count(); ++i)
        all.push_back(L.Objects.o_get_by_iterator(i));

    xr_set<u16> done;
    std::function<void(CObject*)> destroy_tree = [&](CObject* O) {
        for (CObject* C : all)
            if (C->H_Parent() == O && !done.count(C->ID()))
            {
                send_event(GE_OWNERSHIP_REJECT, O->ID(), C->ID());
                destroy_tree(C);
            }
        if (done.insert(O->ID()).second)
            send_event(GE_DESTROY, O->ID(), 0);
    };
    for (CObject* O : all)
        if (!O->H_Parent())
            destroy_tree(O);
    Msg("* COOP: guest unloading [%u] objects", u32(done.size()));
}

void CLevel::remove_objects()
{
    m_is_removing_objects = true;

    u32 m_base, c_base, m_lmaps, c_lmaps;
    Device.m_pRender->ResourcesGetMemoryUsage(m_base, c_base, m_lmaps, c_lmaps);

    Msg("~ ObjectResources unload...");
    Msg("~ ObjectResources - base: %d, %d K", c_base, m_base / 1024);
    Msg("~ ObjectResources - lmap: %d, %d K", c_lmaps, m_lmaps / 1024);

    Game().reset_ui();

    if (Server)
        Server->SLS_Clear(); // generate GE_DESTROY for all game objects
    else
        coop_clear_world_local(*this); // COOP guest: no server of its own - generate the same events locally

    snd_Events.clear();

    // process destroy queue 
    for (int i = 0; i < 6; ++i)
    {
        // ugly hack for checks that update is twice on frame
        // we need it since we do updates for checking network messages
        ++(Device.dwFrame);

        ClientReceive();
        ProcessGameEvents();

        Objects.Update(true);
        //Sleep(100);
    }


    BulletManager().Clear();
    ph_commander().clear();
    ph_commander_scripts().clear();

    space_restriction_manager().clear();

    ai().script_engine().collect_all_garbage();

    Remove_all_statics();

    stalker_animation_data_storage().clear();

    VERIFY(Render);

    if (!g_prefetch)
        Render->models_Clear(TRUE);
    else
        Render->models_Clear(FALSE);

    Render->clear_static_wallmarks();

#ifdef DEBUG
    if (!client_spawn_manager().registry().empty())
        client_spawn_manager().dump();
#endif // DEBUG
    VERIFY(client_spawn_manager().registry().empty());
    client_spawn_manager().clear();

    for (int i = 0; i < 6; i++)
    {
        ++(Device.dwFrame);
        Objects.Update(true);
    }

    g_pGamePersistent->destroy_particles(false);
    ::Sound->stop_emitters();

    g_ScriptVars.clear();

    shader_exports.set_dof_params(0.f, 0.f, 0.f, 0.f);

    //u32 m_base, c_base, m_lmaps, c_lmaps;
    Device.m_pRender->ResourcesGetMemoryUsage(m_base, c_base, m_lmaps, c_lmaps);

    Msg("~ ObjectResources unload completed!");
    Msg("~ ObjectResources - base: %d, %d K", c_base, m_base / 1024);
    Msg("~ ObjectResources - lmap: %d, %d K", c_lmaps, m_lmaps / 1024);

    ai().script_engine().collect_all_garbage();

    for (auto& i : m_debug_render_queue)
    {
        xr_delete(i.second);
    }

    m_debug_render_queue.clear();

    // clean up scheduler queues
    Engine.Sheduler.Destroy();

    m_is_removing_objects = false;

    void Cleanup_R_occlusion();
    Cleanup_R_occlusion();
}

#ifdef DEBUG
extern void show_animation_stats();
#endif // DEBUG

void CLevel::net_Stop()
{
    Msg("- Disconnect");
    if (Server)
        Server->coop_stop_listening(); // COOP: a guest must reconnect to the NEXT level's server, not this one
    bReady = false;
    m_bGameConfigStarted = FALSE;
    game_configured = FALSE;

    remove_objects();

    IGame_Level::net_Stop();
    IPureClient::Disconnect();
    m_coop_client.Stop();
    coop_clear_cse();
    m_bCoopRemote = false;

    if (Server)
    {
        Server->Disconnect();
        xr_delete(Server);
    }

    ai().script_engine().collect_all_garbage();

    Remove_all_statics();

    Memory.mem_compact();

#ifdef DEBUG
    show_animation_stats();
#endif // DEBUG
}

void CLevel::ClientSend()
{
    if (m_bCoopRemote)
    {
        // Гость шлёт хосту только состояние своего актора: экспорт в теневую CSE,
        // затем её UPDATE_Write в M_UPDATE (формат, который ждёт Process_update)
        if (!m_coop_own_cse)
            return;
        CObject* O = Objects.net_Find(m_coop_own_cse->ID);
        if (!O || O->getDestroy())
            return;

        // once the starting loadout is in the inventory, draw the first weapon (no level-start script does it on the guest)
        // once per own actor: a level change gives the guest a new actor (and a new loadout)
        static u16 drawn_for_actor = u16(-1);
        bool coop_weapon_drawn = (drawn_for_actor == O->ID());
        if (!coop_weapon_drawn)
        {
            if (CActor* A = smart_cast<CActor*>(O); A && A->inventory().GetActiveSlot() == NO_ACTIVE_SLOT)
            {
                for (u32 slot : {u32(SECOND_WEAPON_SLOT), u32(FIRST_WEAPON_SLOT)})
                {
                    if (A->inventory().ItemFromSlot(slot))
                    {
                        A->inventory().Activate(slot);
                        coop_weapon_drawn = true;
                        Msg("* COOP: guest draws weapon from slot [%u]", slot);
                        break;
                    }
                }
            }
            else
                coop_weapon_drawn = true;
            if (coop_weapon_drawn)
                drawn_for_actor = O->ID();
        }
        // test hook (-coop_test_draw, guest): keep a gun in hand - any firearm that arrives (the aimguest part gives
        // one) goes into its slot (whichever it is: in this addon a pistol can sit in the knife slot) and is taken out
        static const bool test_draw = !!strstr(Core.Params, "-coop_test_draw");
        if (test_draw)
            if (CActor* A = smart_cast<CActor*>(O); A && !smart_cast<CWeaponMagazined*>(A->inventory().ActiveItem()))
            {
                CWeaponMagazined* W = nullptr;
                for (PIItem I : A->inventory().m_all)
                    if (CWeaponMagazined* M = smart_cast<CWeaponMagazined*>(I); M && (!W || A->inventory().ItemFromSlot(M->GetSlot()) == M))
                        W = M;
                static u32 said = 0;
                if (W && Device.dwTimeGlobal >= said)
                {
                    said = Device.dwTimeGlobal + 2000;
                    const u32 slot = W->GetSlot();
                    const bool in = A->inventory().ItemFromSlot(slot) == W || A->inventory().Slot(W, true);
                    if (in && A->inventory().GetNextActiveSlot() != slot)
                        A->inventory().Activate(slot);
                    Msg("* COOP: test draw: [%s] slot %u, in it: %s; active slot %u", W->cNameSect().c_str(), slot, in ? "yes" : "no", A->inventory().GetActiveSlot());
                }
            }

        // test hook (-coop_test_shot, guest): a screenshot of our own render 3 s after the weapon is drawn (the "you
        // joined" notice is on screen)
        static const bool test_shot = !!strstr(Core.Params, "-coop_test_shot");
        static u32 shot_at = 0;
        if (test_shot && coop_weapon_drawn && shot_at != u32(-1))
        {
            if (!shot_at)
                shot_at = Device.dwTimeGlobal + 3000;
            else if (Device.dwTimeGlobal >= shot_at)
            {
                shot_at = u32(-1);
                ::Render->Screenshot(IRender_interface::SM_NORMAL, "");
                Msg("* COOP: test screenshot taken");
            }
        }

        // test hook (-coop_test_integrity, guest): 6 s after the guest is in, a truncated message (the host must log it
        // as malformed and carry on); 3 s later the last reliable message is sent again as captured (a replay: the host
        // must drop the connection, and this guest reconnects on its own). Once per process.
        static const bool test_integrity = !!strstr(Core.Params, "-coop_test_integrity");
        static u32 integ_at = 0;
        static int integ_stage = 0;
        if (test_integrity && integ_stage < 2) // (the guest is in: its actor exists - it may carry no gun)
        {
            if (!integ_at)
                integ_at = Device.dwTimeGlobal + 6000;
            else if (Device.dwTimeGlobal >= integ_at && integ_stage == 0)
            {
                integ_stage = 1;
                integ_at = Device.dwTimeGlobal + 3000;
                NET_Packet T;
                T.w_begin(M_COOP_TRADE);
                T.w_u8(1); // ctGive, without its target and item list
                m_coop_client.SendPacket(T.B.data, T.B.count, true);
                Msg("* COOP: test integrity: sent a truncated message");
            }
            else if (Device.dwTimeGlobal >= integ_at && integ_stage == 1)
            {
                integ_stage = 2;
                m_coop_client.TestReplayLast();
                Msg("* COOP: test integrity: replayed the last reliable message");
            }
        }

        // test hook (-coop_test_sleepask, guest): 8 s after the guest is in, run what using a sleeping bag runs
        // (the host must log "asks to sleep")
        static const bool test_sleep = !!strstr(Core.Params, "-coop_test_sleepask");
        static u32 sleep_at = 0;
        if (test_sleep && sleep_at != u32(-1)) // (no gun needed)
        {
            if (!sleep_at)
                sleep_at = Device.dwTimeGlobal + 8000;
            else if (Device.dwTimeGlobal >= sleep_at)
            {
                sleep_at = u32(-1);
                extern bool coop_guest_sleep_ask();
                Msg("* COOP: test uses a sleeping bag (sent: %d)", int(coop_guest_sleep_ask()));
            }
        }

        // test hook (-coop_test_fire): a 1.5 s burst every 10 s, so the auto-test can check the host sees guest shots
        static const bool test_fire = !!strstr(Core.Params, "-coop_test_fire");
        static u32 fire_at = 0, stop_at = 0, unzoom_at = 0;
        // -coop_test_fire_aimed: each burst aimed down the sights (the host must show the aimed pose)
        static const bool test_aimed = !!strstr(Core.Params, "-coop_test_fire_aimed");
        if (test_fire && coop_weapon_drawn)
        {
            CActor* A = smart_cast<CActor*>(O);
            CWeapon* W = A ? smart_cast<CWeapon*>(A->inventory().ActiveItem()) : nullptr;
            if (W && !fire_at)
                fire_at = Device.dwTimeGlobal + 5000;
            if (W && fire_at && Device.dwTimeGlobal >= fire_at)
            {
                if (W->GetAmmoElapsed() == 0)
                {
                    W->Action(kWPN_RELOAD, CMD_START);
                    fire_at = Device.dwTimeGlobal + 6000;
                    Msg("* COOP: test reload [%s]", W->cName().c_str());
                    return;
                }
                // aim at the nearest living NPC within 40 m (combat test: hits, deaths, corpses on both sides)
                CEntityAlive* target = nullptr;
                float best = 40.f;
                for (u32 i = 0; i < Objects.o_count(); ++i)
                {
                    CEntityAlive* EA = smart_cast<CEntityAlive*>(Objects.o_get_by_iterator(i));
                    if (!EA || smart_cast<CActor*>(EA) || !EA->g_Alive())
                        continue;
                    const float d = EA->Position().distance_to(A->Position());
                    if (d >= best)
                        continue;
                    // only targets in clear line of sight (no shooting the truck the bandit hides behind)
                    Fvector from = A->cam_Active()->vPosition, to = Fvector().add(EA->Position(), Fvector().set(0.f, 1.2f, 0.f)), ray;
                    ray.sub(to, from);
                    const float ray_len = ray.magnitude();
                    ray.normalize_safe();
                    collide::rq_result RQ;
                    if (ObjectSpace.RayPick(from, ray, ray_len, collide::rqtBoth, RQ, A) && RQ.O != EA && RQ.range < ray_len - 0.7f)
                        continue;
                    {
                        best = d;
                        target = EA;
                    }
                }
                if (target)
                {
                    Fvector dir;
                    dir.sub(Fvector().add(target->Position(), Fvector().set(0.f, 1.2f, 0.f)), A->cam_Active()->vPosition);
                    dir.normalize_safe();
                    A->cam_Active()->yaw = -dir.getH();
                    A->cam_Active()->pitch = -dir.getP();
                    Msg("* COOP: test aim at [%s] id[%u] %.1f m", target->cName().c_str(), target->ID(), best);
                }
                W->Action(kWPN_FIRE, CMD_START);
                stop_at = Device.dwTimeGlobal + 1500;
                fire_at = Device.dwTimeGlobal + 10000;
                Msg("* COOP: test fire [%s] (ammo %d)", W->cName().c_str(), W->GetAmmoElapsed());
            }
            if (test_aimed && W && fire_at && !stop_at && Device.dwTimeGlobal + 1000 >= fire_at && !W->IsZoomed())
            {
                W->Action(kWPN_ZOOM, CMD_START);
                Msg("* COOP: test aims down the sights (zoomed %d)", W->IsZoomed() ? 1 : 0);
            }
            if (W && stop_at && Device.dwTimeGlobal >= stop_at)
            {
                W->Action(kWPN_FIRE, CMD_STOP);
                stop_at = 0;
                if (test_aimed)
                    unzoom_at = Device.dwTimeGlobal + 1500;
            }
            if (W && unzoom_at && Device.dwTimeGlobal >= unzoom_at)
            {
                if (W->IsZoomed())
                    W->Action(kWPN_ZOOM, CMD_STOP);
                if (W->IsZoomed()) // toggle-aim setting: a second press lowers it
                    W->Action(kWPN_ZOOM, CMD_START);
                unzoom_at = 0;
            }
        }

        O->net_Export(m_coop_own_cse);

        NET_Packet P;
        P.w_begin(M_UPDATE);
        P.w_u16(m_coop_own_cse->ID);
        u32 position;
        P.w_chunk_open8(position);
        m_coop_own_cse->UPDATE_Write(P);
        P.w_chunk_close8(position);
        Send(P, net_flags(FALSE, TRUE));
        return;
    }

    for (u32 i = 0; i < Objects.o_count(); i++)
    {
        CObject* O = Objects.o_get_by_iterator(i);
        if (O->net_Relevant() && !O->getDestroy())
        {
            CSE_Abstract* E = Server->ID_to_entity(O->ID());
            if (E)
            {
                O->net_Export(E);
                E->net_Ready = TRUE; // свежие данные — можно рассылать кооп-гостям
            }
        }
    }
}

#include "xrServer_Objects.h"
#include "HUDManager.h"

void CLevel::ClientSave()
{
    for (u32 i = 0; i < Objects.o_count(); i++)
    {
        CObject* O = Objects.o_get_by_iterator(i);
        CGameObject* P = smart_cast<CGameObject*>(O);
        // Msg( "save:iterating:%d:%s", P->ID(), *P->cName() );
        if (P && !P->getDestroy() && P->net_SaveRelevant())
        {
            NET_Packet Packet;

            P->net_Save(Packet); // вызов save(NET_Packet& output_packet)

            CSE_Abstract* E = Server->ID_to_entity(O->ID());

            if (E)
            {
                E->net_Ready = TRUE;
                E->load(Packet);
            }
        }
    }
}

extern float phTimefactor;

void CLevel::Send(NET_Packet& P, u32 dwFlags, u32 dwTimeout)
{
    if (m_bCoopRemote)
    {
        m_coop_client.SendPacket(P.B.data, P.B.count, (dwFlags & DPNSEND_GUARANTEED) != 0);
        return;
    }
    // optimize the case when server located in our memory
    ClientID _clid;
    _clid.set(1);
    Server->OnMessage(P, _clid);
}

void CLevel::net_OnServerPacket(const void* data, u32 size)
{
    OnMessage(const_cast<void*>(data), size);
}

static volatile bool g_coop_conn_lost = false; // set from the network thread

void CLevel::net_OnServerDisconnect()
{
    g_coop_conn_lost = true;
    Msg("! COOP: connection to host lost");
}

// COOP guest: the guest always follows the host. The host's "change level" message can be lost when its network
// shuts down right after sending it, and a host can also just restart or load a save. Whatever the reason, a guest
// that loses the host while in a level reconnects the same way a level change does; the connect step retries while
// the host is still loading, and the host puts the guest on whatever level it is on now.
void CLevel::coop_guest_check_connection()
{
    if (!m_bCoopRemote || !g_coop_conn_lost)
        return;
    g_coop_conn_lost = false; // once per loss (the next connection starts clean anyway)
    if (const u32 why = xrnet_kick_reason()) // the host sent us away on purpose (its game ended): don't follow it
    {
        Msg("* COOP: the host ended the session: %s", coop_kick_text(why));
        Engine.Event.Defer("KERNEL:disconnect");
        coop_guest_back_to_panel(coop_kick_text(why));
        return;
    }
    Msg("* COOP: lost the host - reconnecting to follow it");
    if (HUD().GetUI() && HUD().GetUI()->MainInputReceiver())
        HUD().GetUI()->StartStopMenu(HUD().GetUI()->MainInputReceiver(), true);
    Engine.Event.Defer("KERNEL:disconnect");
    Engine.Event.Defer("KERNEL:start", size_t(xr_strdup(*m_caServerOptions)), size_t(xr_strdup(*m_caClientOptions)));
}

//------------------------------------------------------------------------------
// Кооп-гость: теневые CSE и применение серверных обновлений
//------------------------------------------------------------------------------

bool CLevel::coop_keep_cse(CSE_Abstract* E)
{
    if (!m_bCoopRemote || !E)
        return false;

    auto it = m_coop_cse_map.find(E->ID);
    if (it != m_coop_cse_map.end() && it->second != E)
    {
        if (m_coop_own_cse == it->second)
            m_coop_own_cse = nullptr;
        F_entity_Destroy(it->second);
    }
    m_coop_cse_map[E->ID] = E;

    if (E->s_flags.is(M_SPAWN_OBJECT_ASPLAYER))
    {
        m_coop_own_cse = E;
        Msg("* COOP: own actor entity id[%u] [%s]", E->ID, E->name_replace());
    }
    return true;
}

void CLevel::coop_clear_cse()
{
    for (auto& it : m_coop_cse_map)
        F_entity_Destroy(it.second);
    m_coop_cse_map.clear();
    m_coop_own_cse = nullptr;
}

// COOP guest: samples are timed by the host's clock (when it took them), moved onto ours: offset = our time minus the
// host's for the quickest packet lately. Timing them by arrival made things speed up and slow down with every late
// packet or slow frame on either side. The offset creeps up 0.1 ms a packet, so a clock change is followed within
// seconds. One per stream (world updates, physics): their host times interleave.
struct SCoopHostClock
{
    double offset = 0.0;
    u32 last_host = 0;
    bool have = false;
    u32 map(u32 host_time, u32 now)
    {
        const double now_off = double(now) - double(host_time);
        if (!have || host_time < last_host || now_off < offset || now_off > offset + 1000.0)
            offset = now_off;
        else
            offset += 0.1;
        have = true;
        last_host = host_time;
        return u32(double(host_time) + offset);
    }
};

void CLevel::coop_import_entities(NET_Packet& P, u32 host_time)
{
    static SCoopHostClock clock;
    const u32 stamp = clock.map(host_time, timeServer()) + 60; // + one send interval: render time (now - NET_Latency) stays between two samples

    // хвост M_UPDATE после игровых данных: цепочка {u16 id, u8 size, UPDATE_Write}
    while (!P.r_eof())
    {
        u16 ID;
        u8 size;
        P.r_u16(ID);
        P.r_u8(size);
        u32 _pos = P.r_tell();

        auto it = m_coop_cse_map.find(ID);
        if (it == m_coop_cse_map.end() || it->second == m_coop_own_cse)
        {
            P.r_advance(size);
            continue;
        }

        CSE_Abstract* E = it->second;
        E->UPDATE_Read(P);
        if ((P.r_tell() - _pos) != size)
        {
            Msg("! COOP: update size mismatch for [%s] id[%u]: [%u] != [%u]", E->name(), ID, P.r_tell() - _pos, size);
            P.r_seek(_pos + size);
            continue;
        }

        if (CSE_ALifeCreatureActor* remote_actor = smart_cast<CSE_ALifeCreatureActor*>(E))
        {
            if (CActor* A = smart_cast<CActor*>(Objects.net_Find(ID)))
                A->coop_net_ImportCSE(remote_actor);
        }
        else if (CSE_ALifeCreatureAbstract* creature = smart_cast<CSE_ALifeCreatureAbstract*>(E))
        {
            // NPCs / monsters: feed the remote-object interpolation queue (their AI does not run on the guest).
            // Stamped by the host's clock (see the top of this function).
            CCustomMonster* M = smart_cast<CCustomMonster*>(Objects.net_Find(ID));
            if (M && !M->Local() && M->g_Alive())
            {
                // -coop_trace: how far NPCs within 40 m of us move between two host updates (a jump = choppy)
                static const bool trace = !!strstr(Core.Params, "-coop_trace");
                if (trace && Actor())
                {
                    static xr_map<u16, Fvector> last;
                    static xr_map<u16, float> last_step;
                    static xr_map<u16, u32> last_host;
                    static u32 moving = 0, jumps = 0, stalls = 0, next = 0, stall_dt = 0, move_dt = 0;
                    static float worst = 0.f;
                    auto it = last.find(ID);
                    if (it != last.end() && Actor()->Position().distance_to(creature->o_Position) < 40.f)
                    {
                        const float step = it->second.distance_to(creature->o_Position);
                        float& prev = last_step[ID];
                        const u32 dt = host_time - last_host[ID];
                        if (step <= 0.01f && prev > 0.05f && prev < 10.f) // walking, then a sample where it did not move
                        {
                            ++stalls;
                            stall_dt += dt;
                        }
                        else if (step > 0.01f && step < 10.f)
                            move_dt += dt;
                        prev = step;
                        if (step > 0.01f && step < 10.f)
                        {
                            ++moving;
                            worst = _max(worst, step);
                            if (step > 0.5f)
                                ++jumps;
                        }
                    }
                    last[ID] = creature->o_Position;
                    last_host[ID] = host_time;
                    if (Device.dwTimeGlobal >= next)
                    {
                        if (next)
                            Msg("* COOP: npc steps near us: %u moving updates, %u jumps over 0.5 m, worst %.2f m, %u stops mid-walk (host ms before a stop %u, before a move %u)",
                            moving, jumps, worst, stalls, stalls ? stall_dt / stalls : 0, moving ? move_dt / moving : 0);
                        moving = jumps = stalls = stall_dt = move_dt = 0;
                        worst = 0.f;
                        next = Device.dwTimeGlobal + 5000;
                    }
                }
                M->coop_net_push(creature->o_Position, creature->o_model, creature->o_torso, creature->fHealth, stamp);
            }
            // Bodies are NOT moved to the host's position: each machine ragdolls on its own (bodies can rest ~1-3 m
            // apart). Snapping a settled ragdoll was tried (2026-11-23) and dropped bodies through the ground.
        }
    }
}

void CLevel::net_Update()
{
    if (game_configured)
    {
        ClientSend();
    }

    if (Server)
    {
        Server->Update();
    }
}

struct _NetworkProcessor : public pureFrame
{
    virtual void OnFrame()
    {
        // в коопе сеть качается и на паузе — гость не должен зависеть от пауз хоста
        static const bool coop_session = xrnet_listen_requested() || xrnet_connect_address();
        if (g_pGameLevel && (coop_session || !Device.Paused()))
            g_pGameLevel->net_Update();
    }
} NET_processor;

pureFrame* g_pNetProcessor = &NET_processor;

const int ConnectionTimeOut = 60000; // 1 min

BOOL CLevel::Connect2Server(LPCSTR options)
{
    NET_Packet P;
    m_bConnectResultReceived = false;
    m_bConnectResult = true;
    if (!Connect(options))
        return FALSE;
    //---------------------------------------------------------------------------
    if (const char* coop_addr = xrnet_connect_address())
    {
        // Кооп: подключаемся к хосту по ENet и ждём M_CLIENT_CONNECT_RESULT в цикле ниже
        // our name: -coop_name <name> (quote it if it has spaces), else the one set in the co-op panel (coop_identity.ltx).
        // Never /name= - that is the Windows user name.
        string64 pname = "";
        if (const char* n = strstr(Core.Params, "-coop_name "))
            sscanf(n + xr_strlen("-coop_name "), *(n + xr_strlen("-coop_name ")) == '"' ? "\"%63[^\"]" : "%63s", pname);
        xr_string coop_name, coop_key;
        coop_identity(coop_name, coop_key, pname);
        Msg("* COOP: joining as [%s]", coop_name.c_str());
        coop_use_saved_password();

        m_bCoopRemote = true;
        // The host may still be saving/loading (shared level change, or host restarting): keep retrying until it
        // listens again, and start over if the link drops before the host accepted us (we reached a server that
        // was going away). Up to 30 attempts, then give up and report.
        int attempt = 0;
        for (;;)
        {
            bool connected = false;
            while (!connected && ++attempt <= 30)
            {
                connected = m_coop_client.ConnectTo(coop_addr, xrnet_port(), coop_name.c_str(), coop_key.c_str(), 5000, this);
                if (!connected && xrnet_kick_reason())
                    break; // the host answered and sent us away: retrying won't help
                if (!connected)
                    Msg("* COOP: host [%s] not reachable yet - retry %d/30", coop_addr, attempt);
            }
            if (!connected && xrnet_kick_reason())
            {
                Msg("! COOP: the host refused us: %s", coop_kick_text(xrnet_kick_reason()));
                m_bCoopRemote = false;
                coop_guest_back_to_panel(coop_kick_text(xrnet_kick_reason()));
                return FALSE;
            }
            if (!connected)
            {
                Msg("! COOP: could not reach host [%s] - giving up", coop_addr);
                m_bCoopRemote = false;
                coop_guest_back_to_panel(CStringTable().translate("coop_cant_reach_host").c_str());
                return FALSE;
            }
            // net_Connected по умолчанию EnmConnectionFails — цикл ожидания ниже
            // мгновенно отвергнет соединение, если не отметить успех явно
            net_Connected = EnmConnectionCompleted;

            g_coop_conn_lost = false;
            const u32 wait_end = GetTickCount() + ConnectionTimeOut;
            while (!m_bConnectResultReceived && !g_coop_conn_lost && GetTickCount() < wait_end)
            {
                ClientReceive();
                Sleep(5);
            }
            if (m_bConnectResultReceived)
                break;
            if (const u32 why = xrnet_kick_reason()) // the host sent us away for a reason: retrying won't help
            {
                Msg("! COOP: the host refused us: %s", coop_kick_text(why));
                m_coop_client.Stop();
                coop_guest_back_to_panel(coop_kick_text(why));
                m_bCoopRemote = false;
                return FALSE;
            }
            Msg("* COOP: link to host dropped before it accepted us - reconnecting");
            m_coop_client.Stop();
        }
    }
    else
        m_bConnectResultReceived = true; // loopback — результат мгновенный

    u32 EndTime = GetTickCount() + ConnectionTimeOut;
    while (!m_bConnectResultReceived)
    {
        ClientReceive();
        Sleep(5);
        if (Server)
            Server->Update();
        //-----------------------------------------
        u32 CurTime = GetTickCount();
        if (CurTime > EndTime)
        {
            NET_Packet P;
            P.B.count = 0;
            P.r_pos = 0;

            P.w_u8(0);
            P.w_u8(0);
            P.w_stringZ("Data verification failed. Cheater? [1]");

            OnConnectResult(&P);
        }
        if (net_isFails_Connect())
        {
            OnConnectRejected();
            Disconnect();
            return FALSE;
        }
        //-----------------------------------------
    }
    Msg("%c client : connection %s - <%s>", m_bConnectResult ? '*' : '!', m_bConnectResult ? "accepted" : "rejected", m_sConnectResult.c_str());
    if (!m_bConnectResult)
    {
        OnConnectRejected();
        Disconnect();
        return FALSE;
    };

    net_Syncronised = TRUE;

    //---------------------------------------------------------------------------
    P.w_begin(M_CLIENT_REQUEST_CONNECTION_DATA);
    Send(P, net_flags(TRUE, TRUE, TRUE, TRUE));
    //---------------------------------------------------------------------------
    return TRUE;
};

void CLevel::OnBuildVersionChallenge()
{
    NET_Packet P;
    P.w_begin(M_CL_AUTH);
    u64 auth = 0;
    P.w_u64(auth);
    Send(P, net_flags(TRUE, TRUE, TRUE, TRUE));
};

void CLevel::OnConnectResult(NET_Packet* P)
{
    // multiple results can be sent during connection they should be "AND-ed"
    m_bConnectResultReceived = true;
    u8 result = P->r_u8();
    /*u8  res1					=*/P->r_u8(); //Оставлено для совместимости сейвов
    string128 ResultStr;
    P->r_stringZ(ResultStr);
    if (!result)
        m_bConnectResult = false;

    m_sConnectResult = ResultStr;

    // хвост пакета от сервера: флаг sv_client, опции сервера, имя текущего уровня хоста
    if (m_bCoopRemote && result && !P->r_eof())
    {
        P->r_u8();
        string1024 srv_opts;
        P->r_stringZ(srv_opts);
        if (!P->r_eof())
        {
            string256 level_name;
            P->r_stringZ(level_name);
            m_coop_level_name = level_name;
            Msg("* COOP: host level is [%s]", level_name);
        }
    }
};

void CLevel::OnConnectRejected() { IPureClient::OnConnectRejected(); };

void CLevel::net_OnChangeSelfName(NET_Packet* P)
{
    if (!P)
        return;
    string64 NewName;
    P->r_stringZ(NewName);
    if (!strstr(*m_caClientOptions, "/name="))
    {
        string1024 tmpstr;
        strcpy_s(tmpstr, *m_caClientOptions);
        strcat_s(tmpstr, "/name=");
        strcat_s(tmpstr, NewName);
        m_caClientOptions = tmpstr;
    }
    else
    {
        string1024 tmpstr;
        strcpy_s(tmpstr, *m_caClientOptions);
        *(strstr(tmpstr, "name=") + 5) = 0;
        strcat_s(tmpstr, NewName);
        const char* ptmp = strchr(strstr(*m_caClientOptions, "name="), '/');
        if (ptmp)
            strcat_s(tmpstr, ptmp);
        m_caClientOptions = tmpstr;
    }
}

// COOP guest: apply the host's weather (see xrServer::coop_send_env). Only differences are applied, so the
// once-a-second repeats cost nothing. A weather effect is started once per host change (joining mid-effect starts
// it at the host's progress); if it runs out here first it is not restarted.
void CLevel::coop_apply_env(NET_Packet& P)
{
    shared_str cycle, fx;
    float fx_elapsed = 0.f;
    P.r_stringZ(cycle);
    const bool wfx = P.r_u8() != 0;
    if (wfx)
    {
        P.r_stringZ(fx);
        P.r_float(fx_elapsed);
    }
    shared_str first, next;
    P.r_stringZ(first);
    P.r_stringZ(next);
    float frame_vals[2][3] = {};
    const bool frames = P.r_u8() != 0;
    if (frames)
        for (auto& f : frame_vals)
            for (float& v : f)
                P.r_float(v);

    CEnvironment& env = g_pGamePersistent->Environment();
    if (!cycle.empty() && env.GetCycleName() != cycle)
    {
        // SoC weathers must be switched forced (see level_script set_weather); CoP weathers blend, except on the
        // first sync after loading, where the guest should match at once
        const bool forced = !m_coop_env_synced || !env.USED_COP_WEATHER;
        Msg("* COOP: env <- host: weather [%s] (was [%s])%s", cycle.c_str(), env.GetCycleName().c_str(), forced ? " forced" : "");
        env.SetWeather(cycle, forced);
    }
    // ... and the two sky frames the blend runs between, from the same weathers as the host's (its weather script sets
    // them apart from the current weather; without them the fog etc. differed - user, 2026-12-03)
    extern shared_str coop_env_cycle_of(CEnvironment & env, const CEnvDescriptor* d);
    if (!wfx && first.size() && next.size() && !env.IsWeatherFXPlaying())
    {
        // (also when the cycles match: the guest may have stepped to its next frame on its own - the host's may differ)
        const shared_str f0 = coop_env_cycle_of(env, env.Current[0]), f1 = coop_env_cycle_of(env, env.Current[1]);
        if (env.coop_set_frames(first, next))
            Msg("* COOP: env <- host: sky frames from [%s] -> [%s] (were [%s] -> [%s])", first.c_str(), next.c_str(), f0.c_str(), f1.c_str());
    }
    // the host's per-frame wind and sun rays (its weather script rolls them at random for each frame)
    if (frames && !env.IsWeatherFXPlaying())
        for (int k = 0; k < 2; ++k)
            if (CEnvDescriptor* d = env.Current[k])
            {
                if (!fsimilar(d->wind_velocity, frame_vals[k][0]) || !fsimilar(d->wind_direction, frame_vals[k][1]))
                    Msg("* COOP: env <- host: frame %d wind %.0f dir %.2f, sun rays %.3f", k, frame_vals[k][0], frame_vals[k][1], frame_vals[k][2]);
                d->wind_velocity = frame_vals[k][0];
                d->wind_direction = frame_vals[k][1];
                d->m_fSunShaftsIntensity = frame_vals[k][2];
            }

    if (fx != m_coop_env_fx)
    {
        if (env.IsWeatherFXPlaying())
            env.StopWeatherFX();
        if (!fx.empty())
        {
            // right after loading, the sky clock may still be far from the game time the host sent; catch it up
            // first, or that jump is counted as effect time and ends the effect at once
            env.SetGameTime(GetEnvironmentGameDayTimeSec(), game->GetEnvironmentGameTimeFactor());
            Msg("* COOP: env <- host: weather effect [%s] at %.1f", fx.c_str(), fx_elapsed);
            if (fx_elapsed > 1.f)
                env.SetWeatherFXFromTime(fx, fx_elapsed);
            else
                env.SetWeatherFX(fx);
        }
        else
            Msg("* COOP: env <- host: weather effect stopped");
        m_coop_env_fx = fx;
    }
    m_coop_env_synced = true;
}

bool coop_host_live()
{
    extern bool g_coop_guest_live;
    return g_coop_guest_live && !xrnet_is_guest() && g_pGameLevel && Level().Server && Actor();
}

bool coop_host_blowout_active()
{
    if (!coop_host_live())
        return false;
    static const shared_str info_pre_blowout = "pre_blowout";
    return Actor()->HasInfo(info_pre_blowout);
}

void coop_relay_fx(ECoopFxOp op, LPCSTR name, int id, bool cyclic)
{
    // a wind gust the host's weather ambient rolled: every guest plays the same one (guests roll none)
    if (op == eCoopFxAmbient)
    {
        if (!coop_host_live())
            return;
        NET_Packet P;
        P.w_begin(M_COOP_FX);
        P.w_u8(op);
        P.w_stringZ(name ? name : "");
        P.w_s32(id);
        P.w_u8(0);
        if (Level().Server->coop_send_to_guests(P))
            Msg("* COOP: gust -> guest: [%s] #%d", name ? name : "", id);
        return;
    }
    // PDA beeps go with the news messages, which the guest gets too (coop_relay_news)
    const bool pda_sound = op == eCoopFxSound2D && name && !_strnicmp(name, "device\\pda\\pda_", 15) && _stricmp(name, "device\\pda\\pda_dead");
    // COOP: a guest's dialog step: its screen effects are that guest's
    if (const u16 g = coop_talk_acting_guest(); g != 0xffff && op != eCoopFxSound2D)
    {
        NET_Packet P;
        P.w_begin(M_COOP_FX);
        P.w_u8(op);
        P.w_stringZ(name ? name : "");
        P.w_s32(id);
        P.w_u8(cyclic ? 1 : 0);
        Level().Server->coop_send_to_actor(g, P);
        Msg("* COOP talk: fx -> talking guest [%u]: op %u [%s] id %d", g, u32(op), name ? name : "", id);
        return;
    }
    if (pda_sound ? !coop_host_live() : !(coop_host_blowout_active() || (coop_host_live() && coop_story_caller())))
        return;
    // the host's own detector clicks, body sounds (pain, breath) and PDA beeps belong to the host only
    if (op == eCoopFxSound2D && name && !pda_sound)
    {
        static const char* personal[] = {"detectors\\", "actor\\", "device\\"};
        for (const char* prefix : personal)
            if (!_strnicmp(name, prefix, xr_strlen(prefix)))
                return;
    }
    NET_Packet P;
    P.w_begin(M_COOP_FX);
    P.w_u8(op);
    P.w_stringZ(name ? name : "");
    P.w_s32(id);
    P.w_u8(cyclic ? 1 : 0);
    if (Level().Server->coop_send_to_guests(P))
        Msg("* COOP: fx -> guest: op %u [%s] id %d", u32(op), name ? name : "", id);
}

// level_script.cpp
float add_cam_effector(LPCSTR fn, int id, bool cyclic, LPCSTR cb_func);
float add_cam_effector2(LPCSTR fn, int id, bool cyclic, LPCSTR cb_func);
void remove_cam_effector(int id);
void add_pp_effector(LPCSTR fn, int id, bool cyclic);
void remove_pp_effector(int id);

// COOP guest: replay one host blowout effect on the guest's own actor/camera
void coop_fx_to(u16 actor, u8 op, LPCSTR name, int id, bool cyclic)
{
    if (!coop_host_live())
        return;
    NET_Packet P;
    P.w_begin(M_COOP_FX);
    P.w_u8(op);
    P.w_stringZ(name ? name : "");
    P.w_s32(id);
    P.w_u8(cyclic ? 1 : 0);
    Level().Server->coop_send_to_actor(actor, P);
    Msg("* COOP: fx -> guest [%u]: op %u [%s] id %d", actor, u32(op), name ? name : "", id);
}

void CLevel::coop_apply_fx(NET_Packet& P)
{
    const u8 op = P.r_u8();
    shared_str name;
    P.r_stringZ(name);
    const int id = P.r_s32();
    const bool cyclic = P.r_u8() != 0;
    if (!Actor())
        return;
    Msg("* COOP: fx <- host: op %u [%s] id %d", u32(op), name.c_str(), id);
    switch (op)
    {
    case eCoopFxCamAdd: add_cam_effector(name.c_str(), id, cyclic, ""); break;
    case eCoopFxCamAddAbs: add_cam_effector2(name.c_str(), id, cyclic, ""); break;
    case eCoopFxCamRemove: remove_cam_effector(id); break;
    case eCoopFxPPAdd: add_pp_effector(name.c_str(), id, cyclic); break;
    case eCoopFxPPRemove: remove_pp_effector(id); break;
    case eCoopFxPPFactor: {
        extern void set_pp_effector_factor2(int id, float f);
        set_pp_effector_factor2(id, float(atof(name.c_str())));
    }
    break;
    case eCoopFxAmbient: GamePersistent().coop_start_ambient_effect(name, u32(id)); break;
    case eCoopFxSndVolume: {
        extern bool g_coop_snd_muted;
        psSoundVFactor = name.size() ? float(atof(name.c_str())) : 1.f;
        clamp(psSoundVFactor, 0.f, 1.f);
        g_coop_snd_muted = name.size() != 0;
    }
    break;
    case eCoopFxSound2D: {
        string_path fn;
        if (!FS.exist(fn, "$game_sounds$", name.c_str(), ".ogg"))
            break;
        ref_sound snd;
        snd.create(name.c_str(), st_Effect, sg_SourceType);
        Fvector zero{};
        snd.play_no_feedback(Actor(), sm_2D, 0.f, &zero);
    }
    break;
    default: break;
    }
}

#include "PhysicsShellHolder.h"
#include "PhysicsShell.h"
#include "PHWorld.h"
#include "PhysicObject.h"
#include "ai_object_location.h"
#include "inventory_item.h"
#include "../COMMON_AI/PHSynchronize.h"

// COOP physics sync. OGSR removed the old networked item physics, so loose items and physics objects (crates,
// barrels, doors...) only moved on the machine that pushed them. Host-authoritative: 20 times a second the host
// sends every awake physics shell lying free in the world (each element: position, rotation, velocities), and once
// more reliably when it falls asleep, so the guest ends with the host's resting pose. Bodies are excluded on purpose
// (each machine ragdolls its own, see coop_import_entities), as are actors and the guest's own items.
static bool coop_phys_candidate(CObject* O)
{
    extern xr_set<u16> g_coop_guest_owned;
    if (O->H_Parent() || O->getDestroy() || smart_cast<CEntityAlive*>(O) || g_coop_guest_owned.count(O->ID()))
        return false;
    CPhysicsShellHolder* PH = smart_cast<CPhysicsShellHolder*>(O);
    return PH && PH->PPhysicsShell() && PH->PPhysicsShell()->isActive() && PH->PHGetSyncItemsNumber() > 0 && PH->PHGetSyncItemsNumber() < 64;
}

// a loose item or physics object whose shell may simply not be created yet (idle objects have none)
static bool coop_phys_wakeable(CObject* O)
{
    extern xr_set<u16> g_coop_guest_owned;
    if (O->H_Parent() || O->getDestroy() || smart_cast<CEntityAlive*>(O) || g_coop_guest_owned.count(O->ID()))
        return false;
    if (!smart_cast<CInventoryItem*>(O) && !smart_cast<CPhysicObject*>(O))
        return false;
    CPhysicsShellHolder* PH = smart_cast<CPhysicsShellHolder*>(O);
    return PH && (!PH->PPhysicsShell() || PH->PHGetSyncItemsNumber() < 64);
}

// wake a loose object's physics where it lies. activate_physic_shell is the drop-from-hands path: an inventory item
// without a parent asserts there (CPhysicItem::activate_physic_shell), so build or re-activate the shell in place.
static void coop_phys_wake(CPhysicsShellHolder* PH)
{
    if (!PH->PPhysicsShell())
        PH->setup_physic_shell();
    else if (!PH->PPhysicsShell()->isActive())
        PH->PPhysicsShell()->Activate(PH->XFORM(), 0, PH->XFORM());
}

static void coop_phys_write(NET_Packet& P, CPhysicsShellHolder* PH, bool enabled)
{
    const u16 n = PH->PHGetSyncItemsNumber();
    P.w_u16(PH->ID());
    P.w_u8(enabled ? 1 : 0);
    P.w_u8(u8(n));
    for (u16 i = 0; i < n; ++i)
    {
        SPHNetState st;
        PH->PHGetSyncItem(i)->get_State(st);
        P.w_vec3(st.position);
        P.w_float(st.quaternion.x);
        P.w_float(st.quaternion.y);
        P.w_float(st.quaternion.z);
        P.w_float(st.quaternion.w);
        P.w_vec3(st.linear_vel);
        P.w_vec3(st.angular_vel);
    }
}

void CLevel::coop_send_physics()
{
    if (!coop_host_live())
    {
        m_coop_phys_moving.clear();
        return;
    }

    // test hook (-coop_test_phys): every 15 s shove the nearest loose physics object within 20 m of the host
    {
        static const bool test_phys = !!strstr(Core.Params, "-coop_test_phys");
        static u32 next_shove = 0;
        if (test_phys && Device.dwTimeGlobal >= next_shove)
        {
            next_shove = Device.dwTimeGlobal + 15000;
            CPhysicsShellHolder* best = nullptr;
            float best_d = 60.f;
            for (u32 i = 0; i < Objects.o_count(); ++i)
            {
                CObject* O = Objects.o_get_by_iterator(i);
                if (!coop_phys_wakeable(O))
                    continue;
                const float d = O->Position().distance_to(Actor()->Position());
                if (d < best_d)
                {
                    best_d = d;
                    best = smart_cast<CPhysicsShellHolder*>(O);
                }
            }
            if (!best)
            {
                u32 n_ph = 0, n_shell = 0, n_active = 0;
                for (u32 i = 0; i < Objects.o_count(); ++i)
                {
                    CObject* O = Objects.o_get_by_iterator(i);
                    CPhysicsShellHolder* PH = smart_cast<CPhysicsShellHolder*>(O);
                    if (!PH || O->H_Parent() || smart_cast<CEntityAlive*>(O) || O->Position().distance_to(Actor()->Position()) > 40.f)
                        continue;
                    ++n_ph;
                    if (PH->PPhysicsShell())
                    {
                        ++n_shell;
                        if (PH->PPhysicsShell()->isActive())
                            ++n_active;
                    }
                }
                Msg("* COOP: test shove: nothing within 60 m (40 m: %u physics holders, %u with shell, %u active)", n_ph, n_shell, n_active);
                // nothing loose nearby: drop a test item next to the host (also tests items spawned mid-session)
                Fvector at = Actor()->Position();
                at.mad(Actor()->Direction(), 1.5f).y += 1.5f;
                spawn_item("vodka", at, Actor()->ai_location().level_vertex_id(), 0xffff);
                Msg("* COOP: test shove: spawned [vodka] near the host");
                next_shove = Device.dwTimeGlobal + 3000;
            }
            if (best)
            {
                coop_phys_wake(best);
                Fvector dir;
                dir.set(::Random.randF(-1.f, 1.f), 1.f, ::Random.randF(-1.f, 1.f)).normalize();
                best->PPhysicsShell()->Enable();
                best->PPhysicsShell()->applyImpulse(dir, 30.f * best->PPhysicsShell()->getMass());
                Msg("* COOP: test shove [%s] id[%u] at %.1f m", best->cName().c_str(), best->ID(), best_d);
            }
        }
    }


    // the host's clock at the last physics step - the states are from that step, up to a step (20 ms) before this
    // frame; stamped with the frame's time a fast car looked to speed up and slow down on the guest (stutter)
    // the physics step count times the step: exact - the time read off the frame clock was ~1 ms off either way,
    // which over the 50 ms between two states made the car's speed on the guest wobble a few % (the user: "shaky")
    extern dReal fixed_step;
    static const bool frame_stamp = !!strstr(Core.Params, "-coop_frame_stamp");
    const u32 step_time = strstr(Core.Params, "-coop_no_step_stamp") || !ph_world ? Device.dwTimeGlobal
        : frame_stamp ? Device.dwTimeGlobal - u32(ph_world->m_frame_time * 1000.f)
                      : u32(double(ph_world->m_steps_num) * double(fixed_step) * 1000.0 + 0.5);

    // moving cars: at every physics step (50 a second), not only with the rest (20): a car's body rocks over bumps
    // faster than 20 samples a second can show - on the guest, riding in it, the view shook (the user, at speed)
    static u32 next_send = 0;
    static u64 car_step = 0;
    static const bool car_fast = !strstr(Core.Params, "-coop_car_20hz");
    if (Device.dwTimeGlobal < next_send)
    {
        if (car_fast && ph_world && ph_world->m_steps_num != car_step)
        {
            car_step = ph_world->m_steps_num;
            NET_Packet C;
            C.w_begin(M_COOP_PHYS);
            C.w_u32(step_time);
            const u32 c_header = C.B.count;
            for (u32 i = 0; i < Objects.o_count(); ++i)
            {
                CObject* O = Objects.o_get_by_iterator(i);
                if (!smart_cast<CCar*>(O) || !coop_phys_candidate(O))
                    continue;
                CPhysicsShellHolder* PH = smart_cast<CPhysicsShellHolder*>(O);
                if (PH->PPhysicsShell()->isEnabled())
                    coop_phys_write(C, PH, true);
            }
            if (C.B.count > c_header)
                Server->coop_send_to_guests(C);
        }
        return;
    }
    next_send = Device.dwTimeGlobal + 50;
    if (ph_world)
        car_step = ph_world->m_steps_num;

    xr_set<u16> moving;
    NET_Packet P;
    P.w_begin(M_COOP_PHYS);
    P.w_u32(step_time); // the host's clock (the guest times car moves by it)
    const u32 header = P.B.count;
    auto flush = [&](bool force) {
        if (P.B.count > header && (force || P.B.count > 1100))
        {
            Server->coop_send_to_guests(P);
            P.w_begin(M_COOP_PHYS);
            P.w_u32(step_time);
        }
    };

    for (u32 i = 0; i < Objects.o_count(); ++i)
    {
        CObject* O = Objects.o_get_by_iterator(i);
        if (!coop_phys_candidate(O))
            continue;
        CPhysicsShellHolder* PH = smart_cast<CPhysicsShellHolder*>(O);
        if (PH->PPhysicsShell()->isEnabled())
        {
            moving.insert(O->ID());
            coop_phys_write(P, PH, true);
            flush(false);
        }
    }
    flush(true); // moving objects: unreliable is fine, the next tick repeats them

    // objects that just fell asleep: one reliable final pose
    NET_Packet R;
    R.w_begin(M_COOP_PHYS);
    R.w_u32(step_time);
    for (u16 id : m_coop_phys_moving)
    {
        if (moving.count(id))
            continue;
        CObject* O = Objects.net_Find(id);
        if (!O || !coop_phys_candidate(O))
            continue;
        // some objects (hinged hatches...) flicker awake/asleep in place every tick: re-send a rest pose only
        // when it actually differs from the last one sent
        static xr_map<u16, Fvector> last_rest;
        auto lr = last_rest.find(id);
        if (lr != last_rest.end() && lr->second.distance_to(O->Position()) < 0.01f)
            continue;
        last_rest[id] = O->Position();
        coop_phys_write(R, smart_cast<CPhysicsShellHolder*>(O), false);
        static const bool trace = !!strstr(Core.Params, "-coop_trace");
        if (trace)
            Msg("* COOP_REST host id=%u [%s] pos=%.2f,%.2f,%.2f", id, O->cName().c_str(), O->Position().x, O->Position().y, O->Position().z);
        if (R.B.count > 1100)
        {
            Server->coop_send_to_guests(R);
            R.w_begin(M_COOP_PHYS);
            R.w_u32(step_time);
        }
    }
    if (R.B.count > header)
        Server->coop_send_to_guests(R);
    m_coop_phys_moving.swap(moving);
}

// COOP guest: a moving car is not simulated here between the host's states (its own physics, with nobody at the
// pedals, braked and was snapped forward 20 times a second - riding in it, the view jumped). Its states are kept,
// timed by the host's clock, and each frame it is put where the host had it a moment ago (blended between two
// states; coop_phys_guest_frame).
struct SCoopCarSample
{
    u32 stamp;
    xr_vector<SPHNetState> st;
};
static xr_map<u16, xr_deque<SCoopCarSample>> s_coop_cars;
// trace: the last time a car's state was put in place at once (not smoothed), and why
static const char* s_coop_car_direct_why = "";
static u32 s_coop_ride_place_t = 0; // trace: the host time (on our clock) the car we sit in was last placed for
static u32 s_coop_car_direct_time = 0;
static u32 s_coop_cars_level = 0;

// COOP guest: the host's clock -> ours, for cars. Samples keep the host's own (exact, physics-step) time; the offset
// to our clock is applied when drawing and only moves smoothly. Mapping each sample as it arrived (SCoopHostClock)
// put a few ms of arrival noise into every sample's time - with samples 20-50 ms apart the car's speed wobbled 6-15%
// on the guest (the user: shaky at speed).
struct SCoopSmoothClock
{
    double target = 0.0, used = 0.0; // our time - host time: the best (lowest = least delayed) seen / the one in use
    u32 last_frame = 0;
    bool have = false, have_drawn = false;
    void sample(u32 host_time, u32 now)
    {
        const double off = double(now) - double(host_time);
        if (!have || _abs(off - target) > 1000.0)
            target = used = off, have = true; // first, or the host's clock jumped (a new level)
        else if (off < target)
            target = off; // arrived sooner than any so far: less delay
        else
            target += (off - target) * 0.02; // up again: the host's physics fell behind (a hitch there), a slower link
    }
    double host_now(u32 now) // the host time our "now" stands for, the offset slewed at most 2 ms a second
    {
        if (!have)
            return 0.0;
        const float dt = last_frame ? float(now - last_frame) / 1000.f : 0.f;
        last_frame = now;
        // catch up by playing up to 8% faster or slower (half the gap a second, at least 2 ms a second): a host hitch
        // drops physics steps and its clock falls behind for good - snapping to it was a 1 m teleport at full speed
        // (the user); creeping 2 ms a second left the drawing time older than every kept sample. Snap only when it is
        // far off (a new level, a late first sample).
        const double gap = target - used;
        if (_abs(gap) > 1000.0 || (last_frame && !have_drawn))
            used = target;
        else
        {
            const double rate = clampr(_abs(gap) * 0.5, 2.0, 80.0); // ms per second
            const double step = rate * _min(dt, 0.1f);
            used += clampr(gap, -step, step);
        }
        have_drawn = true;
        return double(now) - used;
    }
};
static SCoopSmoothClock s_coop_car_clock;

void CLevel::coop_apply_physics(NET_Packet& P)
{
    static const bool trace = !!strstr(Core.Params, "-coop_trace");
    static SCoopHostClock clock;
    // the frame's time, not timeServer() (a clock read live: inside a frame that hitched it ran ahead, the next frame
    // moved the car only a little and the one after caught up - the user's "almost teleport"); -coop_car_async_clock = old
    static const bool async_clock = !!strstr(Core.Params, "-coop_car_async_clock");
    static const bool old_clock = !!strstr(Core.Params, "-coop_car_old_clock");
    const u32 host_time = P.r_u32();
    s_coop_car_clock.sample(host_time, Device.dwTimeGlobal);
    // car samples keep the host's time (old: mapped on arrival, + one send interval)
    const u32 stamp = old_clock ? clock.map(host_time, async_clock ? timeServer() : Device.dwTimeGlobal) + 60 : host_time;
    if (s_coop_cars_level != coop_level_gen())
    {
        s_coop_cars.clear();
        s_coop_cars_level = coop_level_gen();
    }
    while (!P.r_eof())
    {
        const u16 id = P.r_u16();
        const bool enabled = P.r_u8() != 0;
        const u8 n = P.r_u8();
        CObject* O = Objects.net_Find(id);
        CPhysicsShellHolder* PH = O ? smart_cast<CPhysicsShellHolder*>(O) : nullptr;
        if (PH && enabled && coop_phys_wakeable(O) && (!PH->PPhysicsShell() || !PH->PPhysicsShell()->isActive()))
            coop_phys_wake(PH);
        const bool apply = PH && !O->H_Parent() && PH->PPhysicsShell() && PH->PPhysicsShell()->isActive() && PH->PHGetSyncItemsNumber() == n;
        // a moving car: keep the state, coop_phys_guest_frame puts it in place each frame
        const bool car = apply && enabled && smart_cast<CCar*>(O) && !strstr(Core.Params, "-coop_no_car_smooth");
        SCoopCarSample* sample = nullptr;
        if (car)
        {
            auto& q = s_coop_cars[id];
            if (!q.empty() && q.back().stamp >= stamp)
                q.pop_back(); // (two states from one host tick: keep the newer)
            q.push_back({stamp, {}});
            while (q.size() > 48) // ~1 s at 50 samples a second
                q.pop_front();
            sample = &q.back();
            sample->st.reserve(n);
        }
        else if (apply)
        {
            if (trace && smart_cast<CCar*>(O))
            {
                s_coop_car_direct_why = !enabled ? "the host says it is at rest: its final state put in place at once" : "put in place at once (not smoothed)";
                s_coop_car_direct_time = Device.dwTimeGlobal;
            }
            s_coop_cars.erase(id); // at rest (or not a car): applied at once, as before
        }
        if (apply && enabled)
            PH->PPhysicsShell()->Enable();
        Fvector first_pos{};
        for (u8 i = 0; i < n; ++i)
        {
            SPHNetState in;
            P.r_vec3(in.position);
            P.r_float(in.quaternion.x);
            P.r_float(in.quaternion.y);
            P.r_float(in.quaternion.z);
            P.r_float(in.quaternion.w);
            P.r_vec3(in.linear_vel);
            P.r_vec3(in.angular_vel);
            if (i == 0)
                first_pos = in.position;
            if (sample)
            {
                sample->st.push_back(in);
                continue;
            }
            if (!apply)
                continue;
            CPHSynchronize* sync = PH->PHGetSyncItem(i);
            SPHNetState st;
            sync->get_State(st);
            st.position = in.position;
            st.previous_position = in.position;
            st.quaternion = in.quaternion;
            st.previous_quaternion = in.quaternion;
            if (enabled)
            {
                st.linear_vel = in.linear_vel;
                st.angular_vel = in.angular_vel;
            }
            else
            {
                st.linear_vel.set(0, 0, 0);
                st.angular_vel.set(0, 0, 0);
            }
            st.force.set(0, 0, 0);
            st.torque.set(0, 0, 0);
            st.enabled = enabled;
            sync->set_State(st);
        }
        if (trace && sample && sample->st.size())
        {
            // stamp check: the time between two states by the stamps vs by the distance / the car's speed
            static xr_map<u16, std::pair<Fvector, u32>> last;
            const SPHNetState& s0 = sample->st[0];
            const float v = s0.linear_vel.magnitude();
            if (auto l = last.find(id); l != last.end() && v > 2.f && stamp > l->second.second && stamp - l->second.second < 200)
            {
                const float by_speed = s0.position.distance_to(l->second.first) / v * 1000.f;
                const float err = _abs(float(stamp - l->second.second) - by_speed);
                m_coop_car_stamp_err_sum += err;
                m_coop_car_stamp_err_max = _max(m_coop_car_stamp_err_max, err);
                ++m_coop_car_stamp_n;
            }
            last[id] = {s0.position, stamp};
        }
        if (apply && !enabled)
        {
            PH->PPhysicsShell()->Disable();
            if (trace)
                m_coop_phys_rest_checks.push_back({id, {first_pos, Device.dwTimeGlobal + 1000}});
        }
    }
}

// COOP guest, each frame: every moving car where the host had it NET_Latency ago - blended between the two host states
// around that moment; past the newest one, carried on along its speed (at most 0.2 s)
void coop_phys_guest_frame(CLevel& L)
{
    if (s_coop_cars.empty() || s_coop_cars_level != coop_level_gen())
        return;
    static const bool async_clock = !!strstr(Core.Params, "-coop_car_async_clock");
    static const bool old_clock = !!strstr(Core.Params, "-coop_car_old_clock");
    // host time to draw: now on the host's clock (smoothed offset), less a margin that keeps it between two samples
    const double host_now = s_coop_car_clock.host_now(Device.dwTimeGlobal);
    const u32 t = old_clock ? (async_clock ? L.timeServer() : Device.dwTimeGlobal) - NET_Latency : u32(_max(0.0, host_now - double(NET_Latency + 60)));
    static const bool trace = !!strstr(Core.Params, "-coop_trace");
    static u32 frames = 0, ahead = 0, behind = 0, next = 0, drift_n = 0;
    static float drift_sum = 0.f, drift_max = 0.f;
    static xr_map<u16, Fvector> placed; // trace: where we put each car's body last frame
    for (auto it = s_coop_cars.begin(); it != s_coop_cars.end();)
    {
        CPhysicsShellHolder* PH = smart_cast<CPhysicsShellHolder*>(L.Objects.net_Find(it->first));
        auto& q = it->second;
        if (!PH || PH->H_Parent() || !PH->PPhysicsShell() || !PH->PPhysicsShell()->isActive() || q.empty())
        {
            it = s_coop_cars.erase(it);
            continue;
        }
        while (q.size() > 2 && q[1].stamp <= t)
            q.pop_front();
        // no new state for 0.3 s: the host stopped sending it (asleep - its final pose is not always re-sent) - leave
        // it exactly at the newest state, still, to its own physics
        if (t > q.back().stamp + 300)
        {
            const SCoopCarSample& last = q.back();
            for (u16 i = 0; i < u16(_min(size_t(PH->PHGetSyncItemsNumber()), last.st.size())); ++i)
            {
                SPHNetState st;
                CPHSynchronize* sync = PH->PHGetSyncItem(i);
                sync->get_State(st);
                st.position = st.previous_position = last.st[i].position;
                st.quaternion = st.previous_quaternion = last.st[i].quaternion;
                st.linear_vel.set(0, 0, 0);
                st.angular_vel.set(0, 0, 0);
                st.force.set(0, 0, 0);
                st.torque.set(0, 0, 0);
                sync->set_State(st);
            }
            it = s_coop_cars.erase(it);
            continue;
        }
        const SCoopCarSample& A = q.front();
        const SCoopCarSample* B = q.size() > 1 ? &q[1] : nullptr;
        const u16 n = u16(_min(size_t(PH->PHGetSyncItemsNumber()), A.st.size()));
        float f = 0.f, extra = 0.f; // blend A->B, or seconds past A along its speed
        if (B && t >= A.stamp && B->stamp > A.stamp)
            f = _min(1.f, float(t - A.stamp) / float(B->stamp - A.stamp));
        if (B && t >= B->stamp)
            f = 1.f, extra = _min(0.2f, float(t - B->stamp) / 1000.f);
        else if (!B && t > A.stamp)
            extra = _min(0.2f, float(t - A.stamp) / 1000.f);
        ++frames;
        if (extra > 0.f)
            ++ahead;
        if (t < A.stamp)
            ++behind; // older than every sample we still have: the car stands on the oldest one
        if (trace && n)
        {
            // how far our own physics moved the body since we placed it last frame (it should stay put)
            SPHNetState now;
            PH->PHGetSyncItem(0)->get_State(now);
            if (auto pl = placed.find(it->first); pl != placed.end())
            {
                const float d = now.position.distance_to(pl->second);
                drift_sum += d;
                drift_max = _max(drift_max, d);
                ++drift_n;
            }
        }
        PH->PPhysicsShell()->Enable();
        for (u16 i = 0; i < n; ++i)
        {
            const SPHNetState& a = A.st[i];
            const SPHNetState& b = (B && i < B->st.size()) ? B->st[i] : a;
            SPHNetState st;
            CPHSynchronize* sync = PH->PHGetSyncItem(i);
            sync->get_State(st);
            // between two host states: a curve through both along the speeds the host sent (Hermite), not a straight
            // line - the speed no longer steps at each state (20 times a second; the user's "micro teleports" at speed)
            static const bool linear = !!strstr(Core.Params, "-coop_car_linear");
            const float span = B ? float(B->stamp - A.stamp) / 1000.f : 0.f;
            if (!linear && B && f > 0.f && f < 1.f && span > 0.f && span < 0.25f)
            {
                const float f2 = f * f, f3 = f2 * f;
                const float h00 = 2 * f3 - 3 * f2 + 1, h10 = f3 - 2 * f2 + f, h01 = -2 * f3 + 3 * f2, h11 = f3 - f2;
                st.position.set(0, 0, 0);
                st.position.mad(a.position, h00).mad(a.linear_vel, h10 * span).mad(b.position, h01).mad(b.linear_vel, h11 * span);
            }
            else
                st.position.lerp(a.position, b.position, f);
            st.quaternion.slerp(a.quaternion, b.quaternion, f);
            st.linear_vel.lerp(a.linear_vel, b.linear_vel, f);
            st.angular_vel.lerp(a.angular_vel, b.angular_vel, f);
            if (extra > 0.f)
                st.position.mad(st.linear_vel, extra);
            // no speed of its own here: the physics step between two frames would carry it on by up to one step
            // (0.3 m at 60 km/h) and it was drawn there on some frames and here on others - choppy
            st.linear_vel.set(0, 0, 0);
            st.angular_vel.set(0, 0, 0);
            st.previous_position = st.position;
            st.previous_quaternion = st.quaternion;
            st.force.set(0, 0, 0);
            st.torque.set(0, 0, 0);
            st.enabled = true;
            sync->set_State(st);
            if (trace && i == 0)
                placed[it->first] = st.position;
        }
        // the car we sit in: draw it (and the seats, and our camera) where we just put it, now. Otherwise that waits for
        // our player's scheduled update, which some frames ran before this or not at all - the car (and the view) stood
        // still for a frame and jumped the next (the user's "almost teleport"; trace "car jump here")
        static const bool no_now = !!strstr(Core.Params, "-coop_no_car_frame_update");
        if (Actor() && Actor()->Holder() == smart_cast<CHolderCustom*>(PH))
        {
            s_coop_ride_place_t = t;
            if (!no_now)
                Actor()->Holder()->UpdateEx(Actor()->coop_fov());
        }
        ++it;
    }
    if (trace && Device.dwTimeGlobal >= next)
    {
        if (next && frames)
            Msg("* COOP: car frames here: %u, past the host's newest state in %u, before the oldest kept in %u; state times off by %.1f ms on average, %.1f at most (%u states)", frames, ahead, behind,
                L.m_coop_car_stamp_n ? L.m_coop_car_stamp_err_sum / L.m_coop_car_stamp_n : 0.f, L.m_coop_car_stamp_err_max, L.m_coop_car_stamp_n);
        if (drift_n)
            Msg("* COOP: car moved by our own physics between frames: %.1f mm on average, %.1f at most (%u frames)", drift_sum / drift_n * 1000.f, drift_max * 1000.f, drift_n);
        drift_sum = drift_max = 0.f;
        drift_n = 0;
        L.m_coop_car_stamp_err_sum = L.m_coop_car_stamp_err_max = 0.f;
        L.m_coop_car_stamp_n = 0;
        frames = ahead = behind = 0;
        next = Device.dwTimeGlobal + 5000;
    }
}

float g_coop_frame_net_ms = 0.f, g_coop_frame_upd_ms = 0.f;
int g_coop_cam_updates = 0; // COOP -coop_trace (Actor::shedule_Update -> cam_Update) // (CLevel::OnFrame measures them)

// COOP trace (guest, -coop_trace): while our player is in a car, how evenly our view moves frame to frame -
// a frame whose move is far off the moves around it is logged (what the user sees as a short jump)
void coop_trace_ride_frames(CLevel& L)
{
    // -coop_test_hitch: a 40 ms stall twice a second while in a car (the user's game had many long frames; the tests none)
    static const bool hitch = !!strstr(Core.Params, "-coop_test_hitch");
    static u32 hitch_next = 0;
    if (hitch && Actor() && Actor()->Holder() && Device.dwTimeGlobal >= hitch_next)
    {
        hitch_next = Device.dwTimeGlobal + 500;
        Sleep(40);
    }
    static const bool trace = !!strstr(Core.Params, "-coop_trace");
    if (!trace || !Actor())
        return;
    // (0) frame pacing (user: "slightly turning causes microstutters" on the guest): an uneven frame is one well over
    // the running average. Logged every 5 s with what the frame before it spent on the network and co-op updates,
    // and how many frames the view was turning - host and guest both, to compare
    {
        static float ema = 0.f, worst = 0.f, net_sum = 0.f, upd_sum = 0.f, net_bad = 0.f, upd_bad = 0.f, net_max = 0.f, prev_yaw = 0.f;
        static float prev_net = 0.f, prev_upd = 0.f;
        static u32 n = 0, bad = 0, turning = 0, bad_turning = 0, next = 0;
        // the gun's own update skipped this frame (it would lag the view), and turn steps that stall or burst
        // (input arriving unevenly though the frames are even): a held step = no turn between two turning frames
        static u32 gun_skip = 0, gun_frames = 0, yaw_held = 0, yaw_burst = 0;
        static float prev_dyaw = 0.f, prev_dyaw2 = 0.f;
        // the real mouse: counts this frame against the view's turn the frame after (the turn lags input by one frame)
        // - no input but turned (the view moved on its own), off the running ratio, backwards; and the input itself:
        // frames with no counts between two that had some (gaps), counts over 3x the running average (bursts)
        extern int g_coop_mouse_dx, g_coop_mouse_events, g_coop_hud_updates, g_coop_inertion_updates, g_coop_inertion_on;
        extern float g_coop_inertion_lag, g_coop_hud_script_factor;
        extern int g_coop_hud_script_anim, g_coop_hands_n;
        extern u32 g_coop_hud_before_cam, g_coop_hud_after_cam;
        extern float g_coop_hud_gap_sum, g_coop_hud_gap_max;
        extern int g_coop_hud_gap_n;
        static u32 c_hist[3]{};
        extern float g_coop_hands_x_min, g_coop_hands_x_max, g_coop_hands_step_max, g_coop_hands_step_sum;
        static u32 first_eye = 0;
        static u32 h_frames = 0, h_odd = 0, i_frames = 0, i_odd = 0, h_hist[4]{}, i_hist[4]{};
        static int m_prev_dx = 0, m_prev2_dx = 0;
        static float m_ratio = 0.f, m_avg = 0.f, m_prev_yaw_signed = 0.f;
        static u32 m_n = 0, m_no_input = 0, m_off = 0, m_back = 0, m_gap = 0, m_burst = 0, m_frames = 0, m_events = 0;
        const float dt = Device.fTimeDelta * 1000.f;
        float yaw, pitch;
        Device.vCameraDirection.getHP(yaw, pitch);
        float dyaw = _abs(angle_difference(yaw, prev_yaw));
        prev_yaw = yaw;
        const bool turn = dyaw > 0.0005f && dyaw < 0.5f;
        if (prev_dyaw2 > 0.0005f && prev_dyaw <= 0.0001f && turn)
            ++yaw_held;
        if (turn && prev_dyaw > 0.0005f && (dyaw > prev_dyaw * 2.5f || prev_dyaw > dyaw * 2.5f))
            ++yaw_burst;
        prev_dyaw2 = prev_dyaw;
        prev_dyaw = dyaw;
        {
            {
                // the HUD's update and the gun's sway step: once a frame each (a second step in one frame = the gun jumps
                // ahead when the view turns). player_hud::update runs itself twice per call, so 2 = one call.
                extern int g_coop_cam_updates;
                ++c_hist[std::min(g_coop_cam_updates, 2)];
                g_coop_cam_updates = 0;
                ++h_hist[std::min(g_coop_hud_updates, 3)];
                ++i_hist[std::min(g_coop_inertion_updates, 3)];
                g_coop_hud_updates = g_coop_inertion_updates = 0;
                first_eye += Actor() && Actor()->cam_Active() == Actor()->cam_FirstEye();
            }
            const int mdx = g_coop_mouse_dx;
            m_events += u32(g_coop_mouse_events);
            g_coop_mouse_dx = g_coop_mouse_events = 0;
            const float step = angle_difference_signed(yaw, m_prev_yaw_signed);
            m_prev_yaw_signed = yaw;
            if (mdx)
                ++m_frames;
            if (m_prev_dx)
            {
                const float r = step / float(m_prev_dx);
                if (m_n > 30 && _abs(m_ratio) > 1e-7f)
                {
                    if (r * m_ratio < 0.f)
                        ++m_back;
                    else if (_abs(r - m_ratio) > 0.5f * _abs(m_ratio))
                        ++m_off;
                }
                if (r * m_ratio >= 0.f || m_n < 5)
                {
                    m_ratio += (r - m_ratio) * (m_n < 5 ? 0.5f : 0.02f);
                    ++m_n;
                }
            }
            else if (_abs(step) > 0.002f && _abs(step) < 0.5f)
                ++m_no_input;
            if (m_prev2_dx && !m_prev_dx && mdx)
                ++m_gap;
            if (mdx && m_avg > 1.f && _abs(mdx) > 3.f * m_avg)
                ++m_burst;
            if (mdx)
                m_avg += (_abs(float(mdx)) - m_avg) * 0.05f;
            m_prev2_dx = m_prev_dx;
            m_prev_dx = mdx;
        }
        if (PIItem gun = Actor() ? Actor()->inventory().ActiveItem() : nullptr)
        {
            ++gun_frames;
            if (gun->object().dwFrame_UpdateCL + 1 < Device.dwFrame) // (this check runs before or after the gun's own update)
                ++gun_skip;
        }
        if (ema <= 0.f)
            ema = dt;
        const bool uneven = n > 10 && dt > ema * 1.5f && dt - ema > 3.f;
        if (uneven)
        {
            ++bad;
            bad_turning += turn;
            worst = _max(worst, dt);
            net_bad += prev_net;
            upd_bad += prev_upd;
        }
        ema += (dt - ema) * 0.05f;
        ++n;
        turning += turn;
        net_sum += prev_net;
        upd_sum += prev_upd;
        net_max = _max(net_max, prev_net);
        extern float g_coop_frame_net_ms, g_coop_frame_upd_ms;
        prev_net = g_coop_frame_net_ms;
        prev_upd = g_coop_frame_upd_ms;
        if (Device.dwTimeGlobal >= next)
        {
            if (next && n)
                Msg("* COOP: frame pacing: %u frames avg %.1f ms, uneven %u (%u while turning, %u turning frames), worst %.1f ms; "
                    "net %.2f ms avg / %.2f on uneven / %.2f max, co-op updates %.2f avg / %.2f on uneven; "
                    "gun not updated %u of %u frames; turn steps held %u, bursts %u; "
                    "mouse: %u frames with input (%u events), view turned with no input %u, off the mouse %u, backwards %u, input gaps %u, input bursts %u; "
                    "hud updates per frame 0/1/2/3+: %u/%u/%u/%u, gun sway steps 0/1/2/3+: %u/%u/%u/%u; sway on %d, avg lag %.4f, first-eye camera %u frames; script hand-anim blend %d frames (factor %.3f); hands across the view %.3f..%.3f m, step avg %.4f max %.4f; player camera updates per frame 0/1/2+: %u/%u/%u; gun placed before the camera turned %u frames, after %u; gun placed-vs-drawn view gap avg %.4f max %.4f rad (%d draws)",
                    n, ema, bad, bad_turning, turning, worst, net_sum / n, bad ? net_bad / bad : 0.f, net_max, upd_sum / n, bad ? upd_bad / bad : 0.f,
                    gun_skip, gun_frames, yaw_held, yaw_burst, m_frames, m_events, m_no_input, m_off, m_back, m_gap, m_burst,
                    h_hist[0], h_hist[1], h_hist[2], h_hist[3], i_hist[0], i_hist[1], i_hist[2], i_hist[3], g_coop_inertion_on,
                    g_coop_inertion_on ? g_coop_inertion_lag / g_coop_inertion_on : 0.f, first_eye, g_coop_hud_script_anim, g_coop_hud_script_factor,
                    g_coop_hands_x_min, g_coop_hands_x_max, g_coop_hands_n > 1 ? g_coop_hands_step_sum / (g_coop_hands_n - 1) : 0.f, g_coop_hands_step_max, c_hist[0], c_hist[1], c_hist[2], g_coop_hud_before_cam, g_coop_hud_after_cam,
                    g_coop_hud_gap_n ? g_coop_hud_gap_sum / g_coop_hud_gap_n : 0.f, g_coop_hud_gap_max, g_coop_hud_gap_n);
            g_coop_hud_gap_sum = g_coop_hud_gap_max = 0.f;
            g_coop_hud_gap_n = 0;
            g_coop_hud_before_cam = g_coop_hud_after_cam = 0;
            if (Actor())
            {
                string512 eff{};
                for (CEffectorCam* e : Actor()->Cameras().coop_cam_effectors())
                    if (e)
                    {
                        string32 one;
                        xr_sprintf(one, " %d%s", int(e->GetType()), e->GetHudAffect() ? "" : "(not on gun)");
                        xr_strcat(eff, one);
                    }
                Msg("* COOP: camera effects on the player:%s", eff[0] ? eff : " none");
                Msg("* COOP: our player is the current entity %d, the view entity %d, the control entity %d", Level().CurrentEntity() == Actor(),
                    Level().CurrentViewEntity() == Actor(), Level().CurrentControlEntity() == Actor());
                extern float g_coop_stage_gap_sum, g_coop_stage_gap_max;
                extern u32 g_coop_stage_n, g_coop_stage_stale;
                Msg("* COOP: gun camera vs device camera when placing: avg %.4f max %.4f rad; placed before the camera ran %u of %u", 
                    g_coop_stage_n ? g_coop_stage_gap_sum / g_coop_stage_n : 0.f, g_coop_stage_gap_max, g_coop_stage_stale, g_coop_stage_n);
                g_coop_stage_gap_sum = g_coop_stage_gap_max = 0.f;
                g_coop_stage_n = g_coop_stage_stale = 0;
                extern ENGINE_API u32 g_coop_cam_built_actor_n, g_coop_cam_built_device_n;
                extern u32 g_coop_hud_mat_stale;
                Msg("* COOP: camera matrices built by the player %u / by the device %u frames; HUD matrix off the camera at draw %u draws",
                    g_coop_cam_built_actor_n, g_coop_cam_built_device_n, g_coop_hud_mat_stale);
                g_coop_cam_built_actor_n = g_coop_cam_built_device_n = g_coop_hud_mat_stale = 0;
                extern ENGINE_API u32 g_coop_apply_after_build, g_coop_apply_after_build_level;
                extern ENGINE_API void* g_coop_apply_after_build_ret;
                {
                    HMODULE mod = nullptr;
                    GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCSTR)g_coop_apply_after_build_ret, &mod);
                    string_path mname{};
                    if (mod)
                        GetModuleFileNameA(mod, mname, sizeof(mname));
                    Msg("* COOP: camera moved after this frame's matrices were built: %u (level camera %u), last from %s+0x%llx",
                        g_coop_apply_after_build, g_coop_apply_after_build_level, mname[0] ? strrchr(mname, 0x5C) + 1 : "?",
                        (unsigned long long)((char*)g_coop_apply_after_build_ret - (char*)mod));
                }
                {
                    extern ENGINE_API void* g_coop_apply_after_build_stack[8];
                    string1024 st{};
                    for (void* a : g_coop_apply_after_build_stack)
                    {
                        HMODULE m = nullptr;
                        if (!a || !GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCSTR)a, &m))
                            continue;
                        string_path mn{};
                        GetModuleFileNameA(m, mn, sizeof(mn));
                        string128 one;
                        xr_sprintf(one, " %s+0x%llx", strrchr(mn, 0x5C) + 1, (unsigned long long)((char*)a - (char*)m));
                        xr_strcat(st, one);
                    }
                    Msg("* COOP: late camera move stack:%s", st);
                }
                g_coop_apply_after_build = g_coop_apply_after_build_level = 0;
                extern ENGINE_API bool g_coop_cam_built_by_actor;
                Msg("* COOP: this frame's camera matrices built by %s", g_coop_cam_built_by_actor ? "the player's camera" : "the device (fallback)");
                extern u32 g_coop_draw_n;
                extern float g_coop_draw_dx_sum, g_coop_draw_dx_max, g_coop_draw_dyaw_max, g_coop_draw_x_min, g_coop_draw_x_max, g_coop_draw_fov_min,
                    g_coop_draw_fov_max;
                Msg("* COOP: gun drawn: across the view %.3f..%.3f m, step avg %.4f max %.4f m, turn step max %.4f rad, hud fov %.3f..%.3f (%u frames)",
                    g_coop_draw_x_min, g_coop_draw_x_max, g_coop_draw_n ? g_coop_draw_dx_sum / g_coop_draw_n : 0.f, g_coop_draw_dx_max,
                    g_coop_draw_dyaw_max, g_coop_draw_fov_min, g_coop_draw_fov_max, g_coop_draw_n);
                g_coop_draw_n = 0;
                g_coop_draw_dx_sum = g_coop_draw_dx_max = g_coop_draw_dyaw_max = 0.f;
                g_coop_draw_x_min = g_coop_draw_fov_min = 1e9f;
                g_coop_draw_x_max = g_coop_draw_fov_max = -1e9f;
                if (PIItem it = Actor()->inventory().ActiveItem())
                    if (CHudItem* hi = smart_cast<CHudItem*>(it))
                        Msg("* COOP: gun animation now [%s], actor move state 0x%x", hi->coop_current_motion().c_str(), Actor()->MovingState());
                Msg("* COOP: time: device time factor %.3f, frame dt %.4f s, real dt %.4f s", Device.time_factor(), Device.fTimeDelta, Device.fTimeDeltaReal);
            }
            c_hist[0] = c_hist[1] = c_hist[2] = 0;
            g_coop_hands_x_min = 1e9f;
            g_coop_hands_x_max = -1e9f;
            g_coop_hands_step_max = g_coop_hands_step_sum = 0.f;
            g_coop_hands_n = 0;
            g_coop_hud_script_anim = 0;
            g_coop_hud_script_factor = 0.f;
            g_coop_inertion_on = 0;
            g_coop_inertion_lag = 0.f;
            first_eye = 0;
            for (u32& x : h_hist)
                x = 0;
            for (u32& x : i_hist)
                x = 0;
            n = bad = turning = bad_turning = 0;
            gun_skip = gun_frames = yaw_held = yaw_burst = 0;
            m_frames = m_events = m_no_input = m_off = m_back = m_gap = m_burst = 0;
            worst = net_sum = upd_sum = net_bad = upd_bad = net_max = 0.f;
            next = Device.dwTimeGlobal + 5000;
        }
    }
    // (1) long frames here - in a moving car the whole view stops and then jumps on (always counted, in a car or not)
    static u32 frame_prev = 0, long_n = 0, long_car = 0, frames_all = 0, long_next = 0;
    static float long_worst = 0.f;
    const u32 now = Device.dwTimeGlobal;
    const bool in_car = !!Actor()->Holder();
    if (frame_prev && now - frame_prev > 25)
    {
        ++long_n;
        long_car += in_car;
        long_worst = _max(long_worst, float(now - frame_prev));
    }
    ++frames_all;
    frame_prev = now;
    if (now >= long_next)
    {
        if (long_next && long_n)
            Msg("* COOP: frames over 25 ms here: %u of %u (%u in a car), worst %.0f ms", long_n, frames_all, long_car, long_worst);
        long_n = long_car = frames_all = 0;
        long_worst = 0.f;
        long_next = now + 5000;
    }
    // (2) the car we ride: does each drawn view match the time it was placed for? (a view not where its placement
    // put it = drawn stale; a long frame alone is not a jump here)
    if (!L.CoopRemote())
        return; // (the car check is the guest's: it places the cars)
    static u16 car_id = u16(-1);
    static Fvector prev{};
    static float speed = 0.f; // m/s, smoothed
    static u32 prev_place = 0, frames = 0, jerks = 0, logged = 0, next = 0, wob_n = 0;
    static float wob_sum = 0.f, wob_max = 0.f, rock_sum = 0.f, rock_max = 0.f, rot_rate = 0.f;
    static u32 rock_n = 0;
    static Fmatrix prev_rot = Fidentity;
    static float worst = 0.f;
    CCar* car = smart_cast<CCar*>(Actor()->Holder());
    if (!car || car->ID() != car_id)
    {
        car_id = car ? car->ID() : u16(-1);
        prev = Device.vCameraPosition;
        if (car)
            prev_rot.set(car->XFORM());
        prev_place = s_coop_ride_place_t;
        speed = 0.f;
        return;
    }
    const Fvector p = Device.vCameraPosition; // the view the last frame was drawn from (what the player saw)
    const u32 place = s_coop_ride_place_t;  // ... placed for this time (this frame's placement comes after this)
    const float dt = float(place - prev_place) / 1000.f;
    if (place != prev_place && dt > 0.f && dt < 0.25f)
    {
        const float d = p.distance_to(prev), expect = speed * dt, off = _abs(d - expect);
        ++frames;
        if (speed > 1.f && off > 0.05f + 0.3f * expect)
        {
            ++jerks;
            worst = _max(worst, off);
            if (logged < 40)
            {
                ++logged;
                Msg("* COOP: car jump here: view moved %.3f m for %.0f ms of placement time, %.3f m expected at %.1f m/s; smoothed: %d; %s",
                    d, dt * 1000.f, expect, speed, s_coop_cars.count(car_id) != 0,
                    now - s_coop_car_direct_time < 150 ? s_coop_car_direct_why : "nothing put in place at once just now");
            }
        }
        // rock: how fast the car body turns (pitch / roll / yaw, deg/s) vs its smoothed rate - its shake as seen inside
        {
            Fmatrix rel, inv;
            inv.invert(prev_rot);
            rel.mul_43(inv, car->XFORM());
            Fquaternion q;
            q.set(rel);
            float ang;
            Fvector axis;
            q.get_axis_angle(axis, ang);
            if (ang > PI)
                ang = PI_MUL_2 - ang;
            const float w = rad2deg(_abs(ang)) / dt;
            const float dw = _abs(w - rot_rate);
            rock_sum += dw;
            rock_max = _max(rock_max, dw);
            ++rock_n;
            rot_rate = rot_rate * 0.8f + w * 0.2f;
        }
        // speed wobble: how far this frame's speed is from the smoothed speed (steps 20 times a second = micro jumps)
        if (speed > 3.f)
        {
            const float wob = _abs(d / dt - speed) / speed;
            wob_sum += wob;
            wob_max = _max(wob_max, wob);
            ++wob_n;
        }
        speed = speed * 0.8f + (d / dt) * 0.2f;
    }
    if (place != prev_place)
    {
        prev_rot.set(car->XFORM());
        prev = p;
        prev_place = place;
    }
    if (now >= next)
    {
        if (next && frames)
            Msg("* COOP: car we ride: %u frames, %u jumps, worst %.3f m off; speed wobble %.1f%% on average, %.1f%% at most (%u frames over 3 m/s); "
                "body turn rate off its smoothed rate by %.1f deg/s on average, %.1f at most",
                frames, jerks, worst, wob_n ? wob_sum / wob_n * 100.f : 0.f, wob_max * 100.f, wob_n, rock_n ? rock_sum / rock_n : 0.f, rock_max);
        rock_sum = rock_max = 0.f;
        rock_n = 0;
        frames = jerks = wob_n = 0;
        wob_sum = wob_max = 0.f;
        worst = 0.f;
        next = now + 5000;
    }
}

// COOP trace (guest): a second after the host said an object came to rest, where is it here?
void coop_trace_phys_rest_checks(CLevel& L, xr_vector<std::pair<u16, std::pair<Fvector, u32>>>& checks)
{
    for (auto it = checks.begin(); it != checks.end();)
    {
        if (Device.dwTimeGlobal < it->second.second)
        {
            ++it;
            continue;
        }
        if (CPhysicsShellHolder* PH = smart_cast<CPhysicsShellHolder*>(L.Objects.net_Find(it->first)))
        {
            SPHNetState st;
            if (PH->PHGetSyncItemsNumber())
            {
                PH->PHGetSyncItem(0)->get_State(st);
                Msg("* COOP_REST guest id=%u [%s] gap=%.2f", it->first, PH->cName().c_str(), st.position.distance_to(it->second.first));
            }
        }
        it = checks.erase(it);
    }
}

#include "game_news.h"

// COOP host: a news/tip message shown to the host's actor goes to the guest too (tips, NPC/PDA messages, task notes),
// text sent as it is
void coop_relay_news(const GAME_NEWS_DATA& news)
{
    extern bool g_coop_news_local_only; // coop_notice: a message for the host's player only
    if (!coop_host_live() || g_coop_news_local_only)
        return;
    NET_Packet P;
    P.w_begin(M_COOP_NEWS);
    P.w_u8(u8(news.m_type));
    P.w_stringZ(news.news_text.c_str() ? news.news_text.c_str() : "");
    P.w_s32(news.show_time);
    P.w_stringZ(news.texture_name.c_str() ? news.texture_name.c_str() : "");
    P.w_float(news.tex_rect.x1);
    P.w_float(news.tex_rect.y1);
    P.w_float(news.tex_rect.x2);
    P.w_float(news.tex_rect.y2);
    if (Level().Server->coop_send_to_guests(P))
        Msg("* COOP: news -> guest: [%s]", news.news_text.c_str() ? news.news_text.c_str() : "");
}

void CLevel::coop_apply_news(NET_Packet& P)
{
    GAME_NEWS_DATA news;
    news.m_type = (GAME_NEWS_DATA::eNewsType)P.r_u8();
    P.r_stringZ(news.news_text);
    news.show_time = P.r_s32();
    P.r_stringZ(news.texture_name);
    P.r_float(news.tex_rect.x1);
    P.r_float(news.tex_rect.y1);
    P.r_float(news.tex_rect.x2);
    P.r_float(news.tex_rect.y2);
    if (!Actor())
        return;
    Msg("* COOP: news <- host: [%s]", news.news_text.c_str() ? news.news_text.c_str() : "");
    Actor()->AddGameNews(news);
}

// COOP: a dead guest's "load last save": only the host brings players back (it loads a save and every guest rejoins
// from it). The guest waits; it is told so. Returns true when the command was handled here.
bool coop_guest_rejoin_if_dead()
{
    if (!xrnet_is_guest() || !g_pGameLevel || !Actor() || Actor()->g_Alive())
        return false;
    Msg("* COOP: our player is dead - waiting for the host to load a save");
    GAME_NEWS_DATA news;
    news.news_text = "%c[255,255,255,0]Co-op\\n%c[default]You died. Waiting for the host to load a save.";
    news.texture_name = "ui\\ui_iconsTotal";
    news.tex_rect.set(498.f, 235.f, 83.f, 47.f);
    news.show_time = 8000;
    Actor()->AddGameNews(news);
    return true;
}

// COOP host, every frame: a guest that dies -> tell the host's player that loading a save brings everyone back
void coop_host_watch_guest_deaths()
{
    if (!g_pGameLevel || !Level().Server || xrnet_is_guest() || !Actor())
        return;
    static xr_set<u16> dead;
    static u32 level_gen;
    extern u32 coop_level_gen();
    if (level_gen != coop_level_gen())
    {
        level_gen = coop_level_gen();
        dead.clear();
    }
    Level().Server->coop_for_each_guest([](CSE_Abstract* E, LPCSTR name) {
        CActor* A = smart_cast<CActor*>(Level().Objects.net_Find(E->ID));
        if (!A || A->getDestroy())
            return;
        if (A->g_Alive())
        {
            dead.erase(E->ID);
            return;
        }
        if (!dead.insert(E->ID).second)
            return;
        Msg("* COOP: guest [%s] (%u) died - the host can load a save to bring everyone back", name ? name : "?", E->ID);
        string512 txt;
        xr_sprintf(txt, "%%c[255,255,255,0]Co-op\\n%%c[default]%s died. Load a save to bring everyone back.", name && name[0] ? name : "Your partner");
        GAME_NEWS_DATA news;
        news.news_text = txt;
        news.texture_name = "ui\\ui_iconsTotal";
        news.tex_rect.set(498.f, 235.f, 83.f, 47.f);
        news.show_time = 10000;
        Actor()->AddGameNews(news);
    });
}

// COOP: only the host saves and loads (the guest has no A-Life; its save would be empty or crash). Tells the guest why.
bool coop_guest_blocked(LPCSTR what)
{
    if (!xrnet_is_guest())
        return false;
    Msg("* COOP: guest tried to %s - only the host can save or load", what);
    if (g_pGameLevel && Actor())
    {
        GAME_NEWS_DATA news;
        news.news_text = "%c[255,255,255,0]Co-op\\n%c[default]Only the host can save or load the game.";
        news.texture_name = "ui\\ui_iconsTotal";
        news.tex_rect.set(498.f, 235.f, 83.f, 47.f); // same rect values the PDA scripts pass
        news.show_time = 5000;
        Actor()->AddGameNews(news);
    }
    return true;
}
