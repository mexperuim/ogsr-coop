#include "stdafx.h"
#include "ActorEffector.h"
#include "../xr_3da/fdemorecord.h"
#include "../xr_3da/fdemoplay.h"
#include "../xr_3da/environment.h"
#include "../xr_3da/IGame_Persistent.h"
#include "ParticlesObject.h"
#include "Torch.h"
#include "Scope.h"
#include "Level.h"
#include "xrServer.h"
#include "net_queue.h"
#include "game_cl_base.h"
#include "inventory_item.h"
#include "ai_object_location.h"
#include "coop_trade.h"
#include "coop_kit.h"
#include "coop_tasks.h"
#include "coop_talk.h"
#include "coop_party.h"
#include "coop_marks.h"
#include "Weapon.h"
#include "WeaponKnife.h"
#include "Inventory.h"
#include "xr_level_controller.h"
#include "entity_alive.h"
#include "hudmanager.h"
#include "ai_space.h"
#include "game_graph.h"
#include "xrmessages.h"
#include "ai_debug.h"
#include "PHdynamicdata.h"
#include "Physics.h"
#include "ShootingObject.h"
#include "Level_Bullet_Manager.h"
#include "script_engine.h"
#include "infoportion.h"
#include "patrol_path_storage.h"
#include "date_time.h"
#include "space_restriction_manager.h"
#include "seniority_hierarchy_holder.h"
#include "space_restrictor.h"
#include "client_spawn_manager.h"
#include "ClimableObject.h"
#include "level_graph.h"
#include "mt_config.h"
#include "phcommander.h"
#include "map_manager.h"
#include "../xr_3da/cameramanager.h"
#include "level_sounds.h"
#include "car.h"
#include "trade_parameters.h"
#include "clsid_game.h"
#include "MainMenu.h"
#include "../xr_3da/XR_IOConsole.h"
#include "Debug_Renderer.h"
#include "Actor_Flags.h"
#include "level_changer.h"
#include "player_hud.h"
#include "Actor.h"
#include "ActorCondition.h"
#include "PDA.h"

#ifdef DEBUG
#include "level_debug.h"
#include "ai/stalker/ai_stalker.h"
#include "physicobject.h"
#endif

#include "LevelDebugScript.h"
#include "physicobject.h"
#include "UIGameSP.h"
#include "ui/UICoopTradeWnd.h"
#include "ui/UIPDAWnd.h"
#include "ui/UIBtnHint.h"

#include "embedded_editor/embedded_editor_main.h"
#include "..\xr_3da\xr_ioc_cmd.h"

CPHWorld* ph_world = 0;

//////////////////////////////////////////////////////////////////////
// Construction/Destruction
//////////////////////////////////////////////////////////////////////

static u32 g_coop_level_gen = 0;
u32 coop_level_gen() { return g_coop_level_gen; }

CLevel::CLevel()
    : IPureClient(Device.GetTimerGlobal())
#ifdef PROFILE_CRITICAL_SECTIONS
      ,
      DemoCS(MUTEX_PROFILE_ID(DemoCS))
#endif // PROFILE_CRITICAL_SECTIONS
{
    ++g_coop_level_gen; // COOP: coop_level_gen()
    lua_gc(ai().script_engine().lua(), LUA_GCSTOP, 0);
    lua_gc(ai().script_engine().lua(), LUA_GCSETSTEPMUL, 5);

    g_bDebugEvents = strstr(Core.Params, "-debug_ge") ? TRUE : FALSE;

    Server = NULL;

    game = NULL;
    //	game						= xr_new<game_cl_GameState>();
    game_events = xr_new<NET_Queue_Event>();

    game_configured = FALSE;
    m_bGameConfigStarted = FALSE;

    eChangeRP = Engine.Event.Handler_Attach("LEVEL:ChangeRP", this);
    eDemoPlay = Engine.Event.Handler_Attach("LEVEL:PlayDEMO", this);
    eChangeTrack = Engine.Event.Handler_Attach("LEVEL:PlayMusic", this);
    eEnvironment = Engine.Event.Handler_Attach("LEVEL:Environment", this);

    eEntitySpawn = Engine.Event.Handler_Attach("LEVEL:spawn", this);

    m_pBulletManager = xr_new<CBulletManager>();

    m_map_manager = xr_new<CMapManager>();

    physics_step_time_callback = (PhysicsStepTimeCallback*)&PhisStepsCallback;
    m_seniority_hierarchy_holder = xr_new<CSeniorityHierarchyHolder>();

    m_level_sound_manager = xr_new<CLevelSoundManager>();
    m_space_restriction_manager = xr_new<CSpaceRestrictionManager>();
    m_client_spawn_manager = xr_new<CClientSpawnManager>();

    m_debug_renderer = xr_new<CDebugRenderer>();
#ifdef DEBUG
    m_level_debug = xr_new<CLevelDebug>();
#endif

    m_ph_commander = xr_new<CPHCommander>();
    m_ph_commander_scripts = xr_new<CPHCommander>();

#ifdef DEBUG
    m_bSynchronization = false;
#endif

    pCurrentControlEntity = NULL;

    //---------------------------------------------------------
    m_dwCL_PingLastSendTime = 0;
    m_dwCL_PingDeltaSend = 1000;
    m_dwRealPing = 0;

    m_is_removing_objects = false;

    g_player_hud = xr_new<player_hud>();
    g_player_hud->load_default();
}

bool g_coop_snd_muted = false; // COOP guest: a host psy zone turned this machine's game volume down (eCoopFxSndVolume)

CLevel::~CLevel()
{
    if (g_coop_snd_muted) // leaving mid-zone: the volume must not stay down in the menu or the next level
    {
        psSoundVFactor = 1.f;
        g_coop_snd_muted = false;
    }
    xr_delete(g_player_hud);
    //	g_pGameLevel		= NULL;
    Msg("- Destroying level");

    Engine.Event.Handler_Detach(eEntitySpawn, this);

    Engine.Event.Handler_Detach(eEnvironment, this);
    Engine.Event.Handler_Detach(eChangeTrack, this);
    Engine.Event.Handler_Detach(eDemoPlay, this);
    Engine.Event.Handler_Detach(eChangeRP, this);

    if (ph_world)
    {
        ph_world->Destroy();
        xr_delete(ph_world);
    }

    // destroy PSs
    for (POIt p_it = m_StaticParticles.begin(); m_StaticParticles.end() != p_it; ++p_it)
        CParticlesObject::Destroy(*p_it);
    m_StaticParticles.clear();

	// Unload sounds
	// unload prefetched sounds
    sound_registry.clear();
	sound_registry_defer.clear();

    // unload static sounds
    for (u32 i = 0; i < static_Sounds.size(); ++i)
    {
        static_Sounds[i]->destroy();
        xr_delete(static_Sounds[i]);
    }
    static_Sounds.clear();

    xr_delete(m_level_sound_manager);

    xr_delete(m_space_restriction_manager);

    xr_delete(m_seniority_hierarchy_holder);

    xr_delete(m_client_spawn_manager);

    xr_delete(m_debug_renderer);

    xr_delete(game);
    xr_delete(game_events);

    // by Dandy
    // destroy fog of war
    //	xr_delete					(m_pFogOfWar);
    // destroy bullet manager
    xr_delete(m_pBulletManager);

    //-----------------------------------------------------------
    xr_delete(m_ph_commander);
    xr_delete(m_ph_commander_scripts);
    //-----------------------------------------------------------

    ai().unload();
    //-----------------------------------------------------------
#ifdef DEBUG
    xr_delete(m_level_debug);
#endif
    //-----------------------------------------------------------
    xr_delete(m_map_manager);
    //	xr_delete					(m_pFogOfWarMngr);
    //-----------------------------------------------------------

    // here we clean default trade params
    // because they should be new for each saved/loaded game
    // and I didn't find better place to put this code in
    CTradeParameters::clean();

    for (auto& i : m_debug_render_queue)
    {
        xr_delete(i.second);
    }

    m_debug_render_queue.clear();
}

shared_str CLevel::name() const { return (m_name); }

bool CLevel::PrefetchSound(LPCSTR name)
{
    // preprocess sound name
    string_path tmp;
    strcpy_s(tmp, name);
    xr_strlwr(tmp);
    if (strext(tmp))
        *strext(tmp) = 0;
    shared_str snd_name = tmp;
    // find in registry
    SoundRegistryMapIt it = sound_registry.find(snd_name);
    // if find failed - preload sound
    if (it == sound_registry.end())
    {
        sound_registry[snd_name].create(snd_name.c_str(), st_Effect, sg_SourceType);
        return true;
    }
    return false;
}

bool CLevel::PrefetchManySounds(LPCSTR prefix)
{
    bool created = false;
    string_path fn;
    if (FS.exist(fn, "$game_sounds$", prefix, ".ogg"))
        created = PrefetchSound(prefix) || created;
    u32 i = 0;
    while (true)
    {
        string256 name;
        sprintf_s(name, "%s%d", prefix, i);
        if (FS.exist(fn, "$game_sounds$", name, ".ogg"))
            created = PrefetchSound(name) || created;
        else if (i > 0)
            break;
        i++;
    }
    return created;
}

bool CLevel::PrefetchManySoundsLater(LPCSTR prefix)
{
    std::string s(prefix);
    for (const auto& it : sound_registry_defer)
    {
        if (it == s)
            return false;
    }
    sound_registry_defer.push_back(s);
    return true;
}

void CLevel::PrefetchDeferredSounds()
{
    while (!sound_registry_defer.empty())
    {
        std::string s = sound_registry_defer.front();
        sound_registry_defer.pop_front();
        if (PrefetchManySounds(s.c_str()))
            break;
    }
}

void CLevel::CancelPrefetchManySounds(LPCSTR prefix)
{
    std::string s(prefix);
    sound_registry_defer.erase(std::remove(sound_registry_defer.begin(), sound_registry_defer.end(), s), sound_registry_defer.end());
}

// Game interface ////////////////////////////////////////////////////
int CLevel::get_RPID(LPCSTR /**name/**/)
{
    /*
    // Gain access to string
    LPCSTR	params = pLevel->r_string("respawn_point",name);
    if (0==params)	return -1;

    // Read data
    Fvector4	pos;
    int			team;
    sscanf		(params,"%f,%f,%f,%d,%f",&pos.x,&pos.y,&pos.z,&team,&pos.w); pos.y += 0.1f;

    // Search respawn point
    svector<Fvector4,maxRP>	&rp = Level().get_team(team).RespawnPoints;
    for (int i=0; i<(int)(rp.size()); ++i)
        if (pos.similar(rp[i],EPS_L))	return i;
    */
    return -1;
}

BOOL g_bDebugEvents = FALSE;

void CLevel::cl_Process_Event(u16 dest, u16 type, NET_Packet& P)
{
    //			Msg				("--- event[%d] for [%d]",type,dest);
    CObject* O = Objects.net_Find(dest);
    if (0 == O)
    {
#ifdef DEBUG
        Msg("* WARNING: c_EVENT[%d] to [%d]: unknown dest", type, dest);
#endif // DEBUG
        ProcessGameSpawnsDestroy(dest, type, P);
        return;
    }
    CGameObject* GO = smart_cast<CGameObject*>(O);
    if (!GO)
    {
        Msg("! ERROR: c_EVENT[%d] : non-game-object", dest);
        return;
    }

    if (type == GE_DESTROY)
        Game().OnDestroy(GO);

    GO->OnEvent(P, type);
}

void CLevel::ProcessGameEvents()
{
    // Game events
    {
        NET_Packet P;
        u32 svT = timeServer() - NET_Latency;

        /*
        if (!game_events->queue.empty())
            Msg("- d[%d],ts[%d] -- E[svT=%d],[evT=%d]",Device.dwTimeGlobal,timeServer(),svT,game_events->queue.begin()->timestamp);
        */

        m_just_destroyed.clear();

        while (game_events->available(svT))
        {
            u16 ID, dest, type;
            game_events->get(ID, dest, type, P);

            switch (ID)
            {
            case M_SPAWN: {
                u16 dummy16;
                P.r_begin(dummy16);
                cl_Process_Spawn(P);
            }
            break;
            case M_EVENT: {
                cl_Process_Event(dest, type, P);
            }
            break;
            default: {
                VERIFY(0);
            }
            break;
            }
        }
    }

    if (!is_removing_objects())
        Device.add_to_seq_parallel(fastdelegate::MakeDelegate(this, &CLevel::ProcessGameSpawns));
}

void CLevel::OnFrame()
{
    m_feel_deny.update();

    // commit events from bullet manager from prev-frame
    Device.Statistic->BulletManager.Begin();
    BulletManager().CommitEvents();
    Device.Statistic->BulletManager.End();

    if (Server)
        Server->ProceedCoopNetEvents(); // COOP host: guests' packets, on the main thread (see xrServer::Update)

    extern float g_coop_frame_net_ms, g_coop_frame_upd_ms; // COOP trace: what this frame spent on the network / co-op updates
    CTimer coop_frame_t;
    coop_frame_t.Start();
    ClientReceive();
    g_coop_frame_net_ms = coop_frame_t.GetElapsed_sec() * 1000.f;
    coop_frame_t.Start();

    if (m_bCoopRemote)
    {
        coop_kit_guest_update(); // the guest reports its exact kit state to the host every 2 s
        coop_guest_check_connection();
        coop_held_guest_update(); // the host's player holds what it holds on the host
        coop_npc_sound_guest_update(); // NPC / monster voices the host's AI started
    }

    coop_gear_update(); // weapon attachments / laser / weapon flashlight / head torch of our player -> the others
    coop_names_update(); // the players' own names on their characters
    coop_visual_update(); // the model our player wears (outfit) -> the others
    coop_news_update(); // PDA messages: hosted / joined, players coming and going
    { extern void coop_host_trail_update(); coop_host_trail_update(); } // where the host walked: guest spawn spots
    g_coop_frame_upd_ms = coop_frame_t.GetElapsed_sec() * 1000.f;

    {
        extern void coop_trace_ride_frames(CLevel & L);
        coop_trace_ride_frames(*this); // (first: the view the last frame was drawn from; long frames: host and guest)
    }
    { extern void coop_throw_test_update(); coop_throw_test_update(); } // -coop_test_throw
    { extern void coop_bolt_test_update(); coop_bolt_test_update(); } // -coop_test_bolt
    { extern void coop_use_anim_local_update(); coop_use_anim_local_update(); } // our instrument's music over -> stop the others' loop
    if (m_bCoopRemote)
    {
        extern void coop_phys_guest_frame(CLevel & L);
        coop_phys_guest_frame(*this); // moving cars where the host had them (smooth between its states)
    }
    if (m_bCoopRemote && !m_coop_phys_rest_checks.empty())
    {
        extern void coop_trace_phys_rest_checks(CLevel & L, xr_vector<std::pair<u16, std::pair<Fvector, u32>>> & checks);
        coop_trace_phys_rest_checks(*this, m_coop_phys_rest_checks);
    }

    if (Server)
    {
        Server->ProceedPendingConnects();
        Server->coop_send_env();
        coop_send_physics();
        coop_trade_host_update();
        coop_tasks_host_update(); // quest list -> guests
        coop_talk_host_update(); // a guest's dialog, run here
        coop_party_test_update();
        coop_marks_host_update(); // shared map markers -> guests
        coop_marks_test_update();
        coop_kit_host_update();
        extern void coop_host_watch_guest_deaths();
        coop_host_watch_guest_deaths(); // a guest died -> the host is told to load a save
    }

    // COOP test hook (-coop_test_save): once the guest is live, the host saves "coop_autotest" so the
    // auto-test can check that saves made during a co-op session still load in single-player.
    {
        extern bool g_coop_guest_live;
        static bool test_saved = false;
        extern bool coop_tasks_test_busy();
        // (after the quest test took its made-up task away again: a save with it would not load)
        if (!test_saved && Server && g_coop_guest_live && strstr(Core.Params, "-coop_test_save") && !coop_tasks_test_busy())
        {
            test_saved = true;
            Msg("* COOP: test save 'coop_autotest' (guest live)");
            Console->Execute("save coop_autotest");
        }
    }

    // COOP test hooks: shared level change, led by the host (-coop_test_jump <level>) or by the guest
    // (-coop_test_jump_guest <level>), once, 15 s after both players are in
    {
        extern bool g_coop_guest_live;
        static bool jumped = false;
        static u32 ready_at = 0;
        auto param = [](LPCSTR key, string64& out) -> bool {
            LPCSTR p = strstr(Core.Params, key);
            return p && sscanf(p + xr_strlen(key), "%63s", out) == 1;
        };
        string64 lvl = "";
        const bool host_led = Server && param("-coop_test_jump ", lvl);
        const bool guest_led = !host_led && m_bCoopRemote && param("-coop_test_jump_guest ", lvl);
        const bool both_in = host_led ? g_coop_guest_live : (guest_led && m_coop_own_cse && Actor());
        if (!jumped && both_in)
        {
            if (!ready_at)
                ready_at = Device.dwTimeGlobal + 15000;
            else if (Device.dwTimeGlobal >= ready_at)
            {
                jumped = true;
                Msg("* COOP: test jump to [%s] led by %s", lvl, host_led ? "host" : "guest");
                if (host_led)
                    Console->Execute(xr_string("jump_to_level ").append(lvl).c_str());
                else
                {
                    // same packet as CALifeUpdateManager::jump_to_level, built from the guest's copy of the game graph
                    const CGameGraph::SLevel& level = ai().game_graph().header().level(lvl);
                    GameGraph::_GRAPH_ID dest = GameGraph::_GRAPH_ID(-1);
                    for (GameGraph::_GRAPH_ID i = 0, n = ai().game_graph().header().vertex_count(); i < n; ++i)
                        if (ai().game_graph().vertex(i)->level_id() == level.id())
                        {
                            dest = i;
                            break;
                        }
                    if (ai().game_graph().valid_vertex_id(dest))
                    {
                        NET_Packet P;
                        P.w_begin(M_CHANGE_LEVEL);
                        P.w(&dest, sizeof(dest));
                        u32 vertex_id = ai().game_graph().vertex(dest)->level_vertex_id();
                        P.w(&vertex_id, sizeof(vertex_id));
                        Fvector level_point = ai().game_graph().vertex(dest)->level_point();
                        P.w(&level_point, sizeof(level_point));
                        P.w_vec3(Fvector().set(0.f, 0.f, 0.f));
                        Send(P, net_flags(TRUE));
                    }
                    else
                        Msg("! COOP: test jump - no game vertex on [%s]", lvl);
                }
            }
        }
    }

    // COOP test hook (-coop_test_knifeslot, host): once the player carries a wpn_pm outside the knife slot and that slot
    // is empty, put the PM there the way the inventory screen does (select the slot, then move it) - once
    {
        static const bool test_ks = !!strstr(Core.Params, "-coop_test_knifeslot");
        static bool done = false;
        if (test_ks && !done && Server && Actor() && !Actor()->inventory().m_slots[KNIFE_SLOT].m_pIItem)
            for (PIItem it : Actor()->inventory().m_all)
                if (it && it->object().cNameSect() == "wpn_pm")
                {
                    done = true;
                    it->SetSlot(KNIFE_SLOT);
                    const bool ok = it->GetSlot() == KNIFE_SLOT && Actor()->inventory().Slot(it);
                    Msg("* COOP: test knifeslot: PM into the knife slot: %s", ok ? "ok" : "refused");
                    break;
                }
    }

    // COOP test hook (-coop_test_regroup, guest): once the host's player is over 50 m away, type coop_regroup (once)
    {
        static const bool test_regroup = !!strstr(Core.Params, "-coop_test_regroup");
        static bool asked = false;
        if (test_regroup && !asked && m_bCoopRemote && Actor())
            for (u32 i = 0; i < Objects.o_count(); ++i)
                if (CActor* other = smart_cast<CActor*>(Objects.o_get_by_iterator(i)); other && other != Actor())
                    if (other->Position().distance_to(Actor()->Position()) > 50.f)
                    {
                        asked = true;
                        Msg("* COOP: test regroup - the host is %.0f m away: coop_regroup", other->Position().distance_to(Actor()->Position()));
                        Console->Execute("coop_regroup");
                        break;
                    }
    }

    // COOP test hook (-coop_test_rules): 10 s into the session the guest tries to save and the host tries to pause;
    // both must be refused ("COOP: guest tried to save", "COOP: pause [...] skipped")
    {
        static const bool test_rules = !!strstr(Core.Params, "-coop_test_rules");
        static u32 at = 0;
        if (test_rules && at != u32(-1) && Actor())
        {
            extern bool g_coop_guest_live;
            if ((m_bCoopRemote || g_coop_guest_live) && !at)
                at = Device.dwTimeGlobal + 10000;
            else if (at && Device.dwTimeGlobal >= at)
            {
                at = u32(-1);
                if (m_bCoopRemote)
                    Console->Execute("save coop_guest_must_not_save");
                else
                    Device.Pause(TRUE, TRUE, TRUE, "coop_test_rules");
            }
        }
    }

    // COOP test hook (-coop_test_deadload, guest): once our player is dead, press "load last save" (the game-over menu)
    {
        static const bool want = !!strstr(Core.Params, "-coop_test_deadload");
        static bool done = false;
        if (want && !done && m_bCoopRemote && Actor() && !Actor()->g_Alive())
        {
            done = true;
            Msg("* COOP: test deadload: our player died - load last save");
            Console->Execute("load_last_save");
        }
    }

    // COOP test hook (-coop_test_takesect <section>, guest): pick up the first item of that section lying within 6 m
    {
        static const char* want = strstr(Core.Params, "-coop_test_takesect ");
        static bool done = false;
        if (want && !done && m_bCoopRemote && Actor())
        {
            string128 sect{};
            sscanf(want + xr_strlen("-coop_test_takesect "), "%127s", sect);
            for (u32 i = 0; i < Objects.o_count(); ++i)
            {
                CObject* O = Objects.o_get_by_iterator(i);
                if (!O->getDestroy() && !O->H_Parent() && !xr_strcmp(O->cNameSect(), sect) && O->Position().distance_to(Actor()->Position()) < 6.f)
                {
                    Game().SendPickUpEvent(Actor()->ID(), O->ID());
                    Msg("* COOP: test pickup: guest picks up [%s] id[%u]", sect, O->ID());
                    done = true;
                    break;
                }
            }
        }
    }

    // COOP test hook (-coop_test_pickup): host drops a vodka at the guest's feet; the guest picks it up, then drops
    // it again. The host saves while the guest holds it (that save must still load in single-player).
    {
        static const bool test_pickup = !!strstr(Core.Params, "-coop_test_pickup");
        extern bool g_coop_guest_live;
        if (test_pickup && Actor() && (m_bCoopRemote || g_coop_guest_live))
        {
            static u32 stage = 0, at = 0;
            static u16 vodka_id = 0xffff; // guest: the one it picked up
            auto find_vodka = [&](float radius, CObject*& out) {
                out = nullptr;
                for (u32 i = 0; i < Objects.o_count(); ++i)
                {
                    CObject* O = Objects.o_get_by_iterator(i);
                    if (O->getDestroy() || xr_strcmp(O->cNameSect(), "vodka"))
                        continue;
                    if (radius > 0.f && (O->H_Parent() || O->Position().distance_to(Actor()->Position()) > radius))
                        continue;
                    out = O;
                    return;
                }
            };
            CObject* V = nullptr;
            if (!m_bCoopRemote) // host
            {
                CActor* guest = nullptr;
                for (u32 i = 0; i < Objects.o_count() && !guest; ++i)
                    if (CActor* A = smart_cast<CActor*>(Objects.o_get_by_iterator(i)); A && A != Actor())
                        guest = A;
                if (stage == 0 && guest)
                {
                    stage = 1;
                    at = Device.dwTimeGlobal + 3000;
                }
                else if (stage == 1 && Device.dwTimeGlobal >= at && guest)
                {
                    Fvector p = guest->Position(); // a metre in front, just above the ground (not onto its head)
                    p.mad(guest->Direction(), 1.f).y += 0.2f;
                    spawn_item("vodka", p, guest->ai_location().level_vertex_id(), 0xffff);
                    Msg("* COOP: test pickup: host dropped [vodka] at the guest");
                    stage = 2;
                }
                else if (stage == 2)
                {
                    for (u32 i = 0; i < Objects.o_count(); ++i)
                    {
                        CObject* O = Objects.o_get_by_iterator(i);
                        if (!xr_strcmp(O->cNameSect(), "vodka") && O->H_Parent() && O->H_Parent() != Actor() && smart_cast<CActor*>(O->H_Parent()))
                        {
                            Msg("* COOP: test pickup: host sees [vodka] id[%u] in the guest's inventory - saving", O->ID());
                            Console->Execute("save coop_autotest");
                            stage = 3;
                            break;
                        }
                    }
                }
            }
            else // guest
            {
                if (stage == 0)
                {
                    find_vodka(4.f, V);
                    if (V)
                    {
                        vodka_id = V->ID();
                        Game().SendPickUpEvent(Actor()->ID(), V->ID());
                        Msg("* COOP: test pickup: guest picks up [vodka] id[%u]", V->ID());
                        stage = 1;
                        at = Device.dwTimeGlobal + 5000;
                    }
                }
                else if (stage == 1)
                {
                    V = Objects.net_Find(vodka_id);
                    if (V && V->H_Parent() == Actor())
                    {
                        Msg("* COOP: test pickup: [vodka] id[%u] is in the guest's inventory", V->ID());
                        stage = 2;
                        at = Device.dwTimeGlobal + 4000;
                    }
                    else if (Device.dwTimeGlobal >= at)
                    {
                        Msg("! COOP: test pickup: [vodka] never reached the guest's inventory");
                        stage = 9;
                    }
                }
                else if (stage == 2 && Device.dwTimeGlobal >= at)
                {
                    V = Objects.net_Find(vodka_id);
                    if (CInventoryItem* I = V ? smart_cast<CInventoryItem*>(V) : nullptr)
                    {
                        I->SetDropManual(TRUE);
                        Msg("* COOP: test pickup: guest drops [vodka] id[%u]", V->ID());
                    }
                    stage = 3;
                    at = Device.dwTimeGlobal + 5000;
                }
                else if (stage == 3)
                {
                    V = Objects.net_Find(vodka_id);
                    if (V && !V->H_Parent())
                    {
                        Msg("* COOP: test pickup: [vodka] id[%u] dropped back into the world", V->ID());
                        stage = 4;
                    }
                    else if (Device.dwTimeGlobal >= at)
                    {
                        Msg("! COOP: test pickup: [vodka] drop did not happen");
                        stage = 9;
                    }
                }
            }
        }
    }

    // COOP test hook (-coop_test_mouseturn): real mouse input every frame (Level input path), 20-50 s in, turning
    // left / right every 2 s at a steady speed - the same on host and guest. Logs every 5 s how evenly the gun moves
    // against the view: the frame-to-frame change of (gun yaw - view yaw) - a smooth sway changes slowly, a stutter spikes
    {
        static const bool test_mt = !!strstr(Core.Params, "-coop_test_mouseturn");
        if (test_mt && Actor())
        {
            static u32 start = 0, next = 0, n = 0, spikes = 0, cam_jumps = 0, body_jumps = 0;
            static float acc = 0.f, prev_d = 0.f, sum = 0.f, worst = 0.f, cam_sum = 0.f, cam_worst = 0.f, body_worst = 0.f;
            static Fvector prev_cam{}, prev_body{};
            // the view must turn by what the mouse moved: yaw step / mouse counts of the frame before, against its
            // running ratio - a frame well off it = the view out of step with the hand (fast turns show it)
            static int prev_dx = 0;
            static float prev_yaw = 0.f, ratio = 0.f;
            static u32 off_steps = 0, back_steps = 0, ratio_n = 0;
            static const float speed = strstr(Core.Params, "-coop_test_mouseturn_fast") ? 9000.f : 600.f;
            static const u32 half = strstr(Core.Params, "-coop_test_mouseturn_fast") ? 450 : 2000;
            static bool have = false;
            if (!start)
                start = Device.dwTimeGlobal;
            const u32 t = Device.dwTimeGlobal - start;
            if (t > 20000 && t < 50000)
            {
                acc += ((t / half) % 2 ? -speed : speed) * Device.fTimeDelta; // mouse counts a second
                const int dx = iFloor(acc);
                acc -= float(dx);
                if (dx)
                    IR_OnMouseMove(dx, 0);
                // -coop_test_mouseturn_shots: 25 frames in a row saved mid-turn (what the screen shows, frame by frame)
                {
                    static const bool shots = !!strstr(Core.Params, "-coop_test_mouseturn_shots");
                    static u32 shot_n = 0;
                    if (shots && t > 31000 && shot_n < 25)
                    {
                        string64 nm;
                        xr_sprintf(nm, "coop_turn_%s_%02u", m_bCoopRemote ? "guest" : "host", shot_n);
                        Render->Screenshot(IRender_interface::SM_NORMAL, nm);
                        ++shot_n;
                    }
                }
                {
                    float y, p;
                    Device.vCameraDirection.getHP(y, p);
                    const float step = angle_difference_signed(y, prev_yaw);
                    if (have && prev_dx)
                    {
                        const float r = step / float(prev_dx);
                        if (ratio_n > 30 && _abs(ratio) > 1e-7f)
                        {
                            if (r * ratio < 0.f)
                                ++back_steps; // turned the other way than the hand
                            else if (_abs(r - ratio) > 0.5f * _abs(ratio))
                                ++off_steps;
                        }
                        if (r * ratio >= 0.f || ratio_n < 5)
                        {
                            ratio += (r - ratio) * (ratio_n < 5 ? 0.5f : 0.02f);
                            ++ratio_n;
                        }
                    }
                    prev_yaw = y;
                    prev_dx = dx;
                }
                // standing still and turning: the view and the body must not move (a jump = the "teleporting" the user saw)
                const Fvector cam = Device.vCameraPosition, body = Actor()->Position();
                if (have)
                {
                    const float cs = cam.distance_to(prev_cam), bs = body.distance_to(prev_body);
                    cam_sum += cs;
                    cam_worst = _max(cam_worst, cs);
                    body_worst = _max(body_worst, bs);
                    cam_jumps += cs > 0.01f;
                    body_jumps += bs > 0.01f;
                }
                prev_cam = cam;
                prev_body = body;
                CHudItem* H = Actor()->inventory().ActiveItem() ? smart_cast<CHudItem*>(Actor()->inventory().ActiveItem()) : nullptr;
                attachable_hud_item* hi = H ? H->HudItemData() : nullptr;
                if (hi)
                {
                    float gy, gp, cy, cp;
                    hi->m_item_transform.k.getHP(gy, gp);
                    Device.vCameraDirection.getHP(cy, cp);
                    const float d = angle_difference_signed(gy, cy);
                    if (have)
                    {
                        const float step = _abs(d - prev_d);
                        ++n;
                        sum += step;
                        worst = _max(worst, step);
                        if (n > 20 && step > 3.f * (sum / n) && step > 0.002f)
                            ++spikes;
                    }
                    prev_d = d;
                    have = true;
                }
                if (Device.dwTimeGlobal >= next)
                {
                    if (next && n)
                        Msg("* COOP: test mouseturn: %u frames, gun-vs-view step avg %.5f worst %.5f rad, spikes %u; view moved avg %.4f worst %.3f m, "
                            "%u jumps over 1 cm; body worst %.3f m, %u jumps; view steps off the mouse %u, backwards %u", n, sum / n, worst, spikes, cam_sum / n, cam_worst, cam_jumps,
                            body_worst, body_jumps, off_steps, back_steps);
                    n = spikes = cam_jumps = body_jumps = off_steps = back_steps = 0;
                    sum = worst = cam_sum = cam_worst = body_worst = 0.f;
                    next = Device.dwTimeGlobal + 5000;
                }
            }
        }
    }

    // COOP test hook (-coop_test_f8): press and release F8 through the real input path 20 s in (the debug menu opens
    // and must stay open), then again 5 s later (it must close)
    {
        static const bool test_f8 = !!strstr(Core.Params, "-coop_test_f8");
        if (test_f8 && Actor())
        {
            static u32 start = 0, step = 0;
            if (!start)
                start = Device.dwTimeGlobal;
            const u32 t = Device.dwTimeGlobal - start;
            if ((step == 0 && t > 20000) || (step == 2 && t > 25000))
            {
                Msg("* COOP: test f8: press");
                IR_OnKeyboardPress(0x42); // DIK_F8
                ++step;
            }
            else if ((step == 1 && t > 20300) || (step == 3 && t > 25300))
            {
                Msg("* COOP: test f8: release");
                IR_OnKeyboardRelease(0x42); // DIK_F8
                ++step;
            }
        }
    }

    // COOP test hook (-coop_test_questpickup): the host drops quest items and a vodka at the guest's feet; the guest
    // picks them all up; the quest items must land in the HOST's bag (the host drives the quests), the vodka in the guest's
    {
        static const bool test_qp = !!strstr(Core.Params, "-coop_test_questpickup");
        extern bool g_coop_guest_live;
        if (test_qp && Actor() && (m_bCoopRemote || g_coop_guest_live))
        {
            static const char* sects[] = {"chinook_wheel", "box_amm_1", "cherep_svd", "dynamite", "vodka"};
            static u32 stage = 0, at = 0;
            if (!m_bCoopRemote) // host
            {
                CActor* guest = nullptr;
                for (u32 i = 0; i < Objects.o_count() && !guest; ++i)
                    if (CActor* A = smart_cast<CActor*>(Objects.o_get_by_iterator(i)); A && A != Actor())
                        guest = A;
                if (stage == 0 && guest)
                {
                    stage = 1;
                    at = Device.dwTimeGlobal + 3000;
                }
                else if (stage == 1 && guest && Device.dwTimeGlobal >= at)
                {
                    Fvector p = guest->Position();
                    p.mad(guest->Direction(), 1.f).y += 0.2f;
                    for (LPCSTR sect : sects)
                        spawn_item(sect, p, guest->ai_location().level_vertex_id(), 0xffff);
                    Msg("* COOP: test questpickup: host dropped the items at the guest");
                    stage = 2;
                    at = Device.dwTimeGlobal + 12000;
                }
                else if (stage == 2 && Device.dwTimeGlobal >= at)
                {
                    for (LPCSTR sect : sects)
                    {
                        LPCSTR where = "nowhere";
                        for (u32 i = 0; i < Objects.o_count(); ++i)
                        {
                            CObject* O = Objects.o_get_by_iterator(i);
                            if (O->getDestroy() || xr_strcmp(O->cNameSect(), sect))
                                continue;
                            where = !O->H_Parent() ? "on the ground" : O->H_Parent() == Actor() ? "host" : smart_cast<CActor*>(O->H_Parent()) ? "guest" : "elsewhere";
                            if (O->H_Parent() == Actor() || where[0] == 'g')
                                break;
                        }
                        Msg("* COOP: test questpickup: [%s] -> %s", sect, where);
                    }
                    stage = 3;
                }
            }
            else if (stage < 3) // guest: pick up everything the host dropped, a few times (each arrives in its own spawn)
            {
                if (!at)
                    at = Device.dwTimeGlobal;
                for (u32 i = 0; i < Objects.o_count(); ++i)
                {
                    CObject* O = Objects.o_get_by_iterator(i);
                    if (O->getDestroy() || O->H_Parent() || O->Position().distance_to(Actor()->Position()) > 4.f)
                        continue;
                    for (LPCSTR sect : sects)
                        if (!xr_strcmp(O->cNameSect(), sect))
                        {
                            static xr_set<u16> asked;
                            if (asked.insert(O->ID()).second)
                            {
                                Game().SendPickUpEvent(Actor()->ID(), O->ID());
                                Msg("* COOP: test questpickup: guest picks up [%s] id[%u]", sect, O->ID());
                            }
                        }
                }
            }
        }
    }

    // COOP test hook (-coop_test_trade): host gives the guest a kolbasa + 500 RU, the guest gives an ammo box back,
    // then both open the trade window: the guest offers the kolbasa + 200 RU, the host a bread; both accept.
    {
        static const bool test_trade = !!strstr(Core.Params, "-coop_test_trade");
        extern bool g_coop_guest_live;
        if (test_trade && Actor() && (m_bCoopRemote || g_coop_guest_live))
        {
            static u32 stage = 0, at = 0, next_accept = 0;
            static u16 vodka = 0xffff, bread = 0xffff, ammo = 0xffff;
            static xr_set<u16> had; // what this player carried before the test handed anything over
            auto snapshot = [&]() {
                had.clear();
                for (u32 i = 0; i < Objects.o_count(); ++i)
                    if (Objects.o_get_by_iterator(i)->H_Parent() == Actor())
                        had.insert(Objects.o_get_by_iterator(i)->ID());
            };
            auto new_items = [&](xr_vector<CObject*>& out) {
                out.clear();
                for (u32 i = 0; i < Objects.o_count(); ++i)
                {
                    CObject* O = Objects.o_get_by_iterator(i);
                    if (O->H_Parent() == Actor() && !O->getDestroy() && !had.count(O->ID()))
                        out.push_back(O);
                }
            };
            CActor* other = nullptr;
            for (u32 i = 0; i < Objects.o_count() && !other; ++i)
                if (CActor* A = smart_cast<CActor*>(Objects.o_get_by_iterator(i)); A && A != Actor() && !A->getDestroy())
                    other = A;
            auto carried = [&](LPCSTR sect, CObject* by) -> CObject* {
                for (u32 i = 0; i < Objects.o_count(); ++i)
                {
                    CObject* O = Objects.o_get_by_iterator(i);
                    if (O->H_Parent() == by && !O->getDestroy() && strstr(O->cNameSect().c_str(), sect) == O->cNameSect().c_str())
                        return O;
                }
                return nullptr;
            };
            CUIGameSP* ui = HUD().GetUI() ? smart_cast<CUIGameSP*>(HUD().GetUI()->UIGame()) : nullptr;
            CUICoopTradeWnd* wnd = ui ? ui->CoopTradeMenu : nullptr;
            // both sides: once the trade window is up, offer and keep accepting until the host swaps
            if (wnd && wnd->IsShown())
            {
                if (stage < 100)
                {
                    xr_vector<u16> ids;
                    CObject* O = Objects.net_Find(m_bCoopRemote ? vodka : bread);
                    if (O && O->H_Parent() == Actor())
                        ids.push_back(O->ID());
                    wnd->TestOfferAndAccept(ids, m_bCoopRemote ? 200 : 0);
                    Msg("* COOP: test trade: window open, offering %u item(s)", u32(ids.size()));
                    stage = 100;
                    next_accept = Device.dwTimeGlobal + 1500;
                }
                else if (Device.dwTimeGlobal >= next_accept && !wnd->AcceptedMine())
                {
                    coop_trade_send_accept(true);
                    next_accept = Device.dwTimeGlobal + 1500;
                }
            }
            else if (stage == 100)
            {
                stage = 101;
                at = Device.dwTimeGlobal + 2000;
            }
            if (!m_bCoopRemote && other) // host
            {
                if (stage == 0)
                {
                    stage = 1;
                    at = Device.dwTimeGlobal + 3000;
                    // trading needs the players together (a save may have the guest come back somewhere else)
                    extern void coop_teleport_guest(u16 guest, const Fvector& pos, float yaw);
                    Fvector to_spot = Actor()->Position();
                    to_spot.x += 1.5f;
                    coop_teleport_guest(other->ID(), to_spot, -1000.f);
                }
                else if (stage == 1 && Device.dwTimeGlobal >= at)
                {
                    snapshot();
                    // one of each kind players share: meds (3 = a stack), repair kit, armour, a weapon
                    LPCSTR weapon = nullptr;
                    for (u32 i = 0; i < Objects.o_count() && !weapon; ++i)
                    {
                        CObject* O = Objects.o_get_by_iterator(i);
                        if (O->H_Parent() == Actor() && strstr(O->cNameSect().c_str(), "wpn_") == O->cNameSect().c_str() && !strstr(O->cNameSect().c_str(), "knife") &&
                            !strstr(O->cNameSect().c_str(), "binoc"))
                            weapon = O->cNameSect().c_str();
                    }
                    if (!weapon) // a save where the host carries no gun (cooptalk): the game's own pistol
                        weapon = "wpn_pm";
                    // (+ a box of pistol rounds: the guest gives an ammo box back, and some saves' guest kits have none)
                    for (LPCSTR sect : {"medkit", "medkit", "medkit", "repair_kit", "novice_outfit", weapon, "ammo_9x18_fmj"})
                    {
                        if (sect && pSettings->section_exist(sect))
                            spawn_item(sect, Actor()->Position(), Actor()->ai_location().level_vertex_id(), Actor()->ID());
                        else
                            Msg("! COOP: test trade: no item section [%s]", sect ? sect : "weapon");
                    }
                    spawn_item("kolbasa", Actor()->Position(), Actor()->ai_location().level_vertex_id(), Actor()->ID());
                    spawn_item("bread", Actor()->Position(), Actor()->ai_location().level_vertex_id(), Actor()->ID());
                    if (Actor()->get_money() < 1000)
                        Actor()->set_money(1000, true);
                    stage = 2;
                    at = Device.dwTimeGlobal + 1500;
                }
                else if (stage == 2 && Device.dwTimeGlobal >= at)
                {
                    CObject* V = carried("kolbasa", Actor());
                    CObject* B = carried("bread", Actor());
                    if (V && B)
                    {
                        bread = B->ID();
                        vodka = V->ID();
                        coop_give_items(other->ID(), {V->ID()});
                        coop_give_money(other->ID(), 500);
                        // the rest of the new items: medkits as "give one" then "give stack" (2), everything else one by one
                        xr_vector<CObject*> got;
                        new_items(got);
                        xr_vector<u16> meds;
                        for (CObject* O : got)
                        {
                            if (O == V || O == B)
                                continue;
                            if (!xr_strcmp(O->cNameSect(), "medkit"))
                                meds.push_back(O->ID());
                            else
                            {
                                coop_give_items(other->ID(), {O->ID()});
                                Msg("* COOP: test trade: host gives [%s] id[%u]", O->cNameSect().c_str(), O->ID());
                            }
                        }
                        if (!meds.empty())
                        {
                            coop_give_items(other->ID(), {meds[0]});
                            coop_give_items(other->ID(), xr_vector<u16>(meds.begin() + 1, meds.end()));
                            Msg("* COOP: test trade: host gives [medkit] x1 then a stack of %u", u32(meds.size() - 1));
                        }
                        Msg("* COOP: test trade: host gives [kolbasa] id[%u] + 500 RU (host money now %u)", V->ID(), Actor()->get_money());
                    }
                    else
                        Msg("! COOP: test trade: host spawn failed");
                    stage = 3;
                    at = Device.dwTimeGlobal + 6000;
                }
                else if (stage == 3 && Device.dwTimeGlobal >= at)
                {
                    xr_vector<CObject*> got;
                    new_items(got);
                    for (CObject* A : got)
                        if (strstr(A->cNameSect().c_str(), "ammo") == A->cNameSect().c_str())
                            Msg("* COOP: test trade: host has ammo box id[%u] local=%d", A->ID(), A->Local());
                    coop_trade_request(other);
                    Msg("* COOP: test trade: host asks to trade");
                    stage = 4;
                }
                else if (stage == 101 && Device.dwTimeGlobal >= at)
                {
                    CObject* V = Objects.net_Find(vodka);
                    CObject* B = Objects.net_Find(bread);
                    V = V && V->H_Parent() == Actor() ? V : nullptr;
                    Msg("* COOP: test trade: host result: kolbasa %s local=%d, bread %s, money %u", V ? "back" : "missing", V ? V->Local() : -1,
                        B && B->H_Parent() == Actor() ? "still here" : "gone", Actor()->get_money());
                    stage = 102;
                }
            }
            else if (m_bCoopRemote && other) // guest
            {
                static bool snapped = false;
                if (stage == 0 && !snapped)
                {
                    snapshot();
                    snapped = true;
                }
                if (stage == 0)
                {
                    if (CObject* V = carried("kolbasa", Actor()))
                    {
                        vodka = V->ID();
                        Msg("* COOP: test trade: guest got [kolbasa] id[%u] local=%d", V->ID(), V->Local());
                        stage = 1;
                        at = Device.dwTimeGlobal + 1500;
                    }
                }
                else if (stage == 1 && Device.dwTimeGlobal >= at)
                {
                    Msg("* COOP: test trade: guest money %u", Actor()->get_money());
                    xr_vector<CObject*> got;
                    new_items(got);
                    for (CObject* O : got)
                        Msg("* COOP: test trade: guest received [%s] id[%u] local=%d", O->cNameSect().c_str(), O->ID(), O->Local());
                    if (CObject* A = carried("ammo", Actor()))
                    {
                        ammo = A->ID();
                        coop_give_items(other->ID(), {A->ID()});
                        Msg("* COOP: test trade: guest gives [%s] id[%u]", A->cNameSect().c_str(), A->ID());
                    }
                    stage = 2;
                    at = Device.dwTimeGlobal + 2000;
                }
                else if (stage == 2 && Device.dwTimeGlobal >= at)
                {
                    CObject* A = Objects.net_Find(ammo);
                    Msg("* COOP: test trade: guest ammo box %s", A && A->H_Parent() == other ? "now with the host" : "NOT moved");
                    coop_trade_request(other);
                    Msg("* COOP: test trade: guest asks to trade");
                    stage = 3;
                }
                else if (stage == 101 && Device.dwTimeGlobal >= at)
                {
                    CObject* B = carried("bread", Actor());
                    CObject* V = Objects.net_Find(vodka);
                    Msg("* COOP: test trade: guest result: bread %s local=%d, kolbasa %s, money %u", B ? "got" : "missing", B ? B->Local() : -1,
                        V && V->H_Parent() == Actor() ? "still here" : "gone", Actor()->get_money());
                    stage = 102;
                }
            }
        }
    }

    // COOP test fixture (-coop_test_kit, host): a guest that joins with no gun (a save where the host carries none - the
    // guest's starting kit copies the host's weapons) gets a rifle, its ammo and some food once, so the tests that need
    // something to shoot, switch rounds on, take apart or put in a backpack have it on any save.
    {
        static const bool test_kit = !!strstr(Core.Params, "-coop_test_kit");
        extern bool g_coop_guest_live;
        static bool given = false;
        static u32 kit_at = 0;
        if (test_kit && !given && !m_bCoopRemote && Actor() && g_coop_guest_live)
        {
            if (!kit_at)
                kit_at = Device.dwTimeGlobal + 2000; // (its starting kit spawns with it)
            else if (Device.dwTimeGlobal >= kit_at)
                for (u32 i = 0; i < Objects.o_count() && !given; ++i)
                    if (CActor* other = smart_cast<CActor*>(Objects.o_get_by_iterator(i)); other && other != Actor() && !other->getDestroy())
                    {
                        given = true;
                        bool gun = false;
                        for (PIItem I : other->inventory().m_all)
                            if (CWeapon* W = smart_cast<CWeapon*>(I); W && !smart_cast<CWeaponKnife*>(W))
                                gun = true;
                        if (gun)
                            break;
                        // (an ak74: worth more than an outfit, for the "pay by taking a weapon apart" test)
                        for (LPCSTR sect : {"wpn_ak74", "ammo_5.45x39_fmj", "ammo_5.45x39_ap", "bread"})
                            if (pSettings->section_exist(sect))
                                spawn_item(sect, other->Position(), other->ai_location().level_vertex_id(), other->ID());
                        Msg("* COOP: test kit: the guest has no gun - the host hands it a [wpn_ak74], its ammo and bread");
                    }
        }
    }

    // COOP test hook (-coop_test_ammo): the host hands the guest a box of a second round type for one of its weapons;
    // the guest takes that weapon in hand and switches ammo (Y / kWPN_NEXT). The host must see the reload and end up
    // with the new round type in its copy of the weapon.
    {
        static const bool test_ammo = !!strstr(Core.Params, "-coop_test_ammo");
        extern bool g_coop_guest_live;
        if (test_ammo && Actor() && (m_bCoopRemote || g_coop_guest_live))
        {
            static u32 stage = 0, at = 0;
            static u16 wpn = 0xffff;
            static shared_str on_level; // start over on every new level (item IDs change)
            if (on_level != name())
            {
                if (!on_level.empty() && stage < 2) // not switched yet: start over with this level's item IDs
                {
                    stage = 0;
                    wpn = 0xffff;
                }
                on_level = name();
            }
            CActor* other = nullptr;
            for (u32 i = 0; i < Objects.o_count() && !other; ++i)
                if (CActor* A = smart_cast<CActor*>(Objects.o_get_by_iterator(i)); A && A != Actor() && !A->getDestroy())
                    other = A;
            if (!m_bCoopRemote && other) // host
            {
                if (stage == 0)
                {
                    stage = 1;
                    at = Device.dwTimeGlobal + 3000;
                }
                else if (stage == 1 && Device.dwTimeGlobal >= at)
                {
                    for (u32 i = 0; i < Objects.o_count() && wpn == 0xffff; ++i)
                    {
                        CWeapon* W = smart_cast<CWeapon*>(Objects.o_get_by_iterator(i));
                        if (W && W->H_Parent() == other && W->m_ammoTypes.size() > 1 && !smart_cast<CWeaponKnife*>(W))
                        {
                            wpn = W->ID();
                            const shared_str& sect = W->m_ammoTypes[(W->m_ammoType + 1) % W->m_ammoTypes.size()];
                            spawn_item(sect.c_str(), Actor()->Position(), Actor()->ai_location().level_vertex_id(), Actor()->ID());
                            Msg("* COOP: test ammo: host gives [%s] for the guest's [%s] id[%u] (loaded: %s)", sect.c_str(), W->cNameSect().c_str(), wpn,
                                W->m_ammoTypes[W->m_ammoType].c_str());
                        }
                    }
                    static bool gave_gun = false;
                    if (wpn == 0xffff && !gave_gun && pSettings->section_exist("wpn_pm"))
                    {
                        // (a save where the host carries no gun: the guest's starting copy has none either)
                        gave_gun = true;
                        spawn_item("wpn_pm", other->Position(), other->ai_location().level_vertex_id(), other->ID());
                        Msg("* COOP: test ammo: the guest has no gun - the host hands it a [wpn_pm]");
                        at = Device.dwTimeGlobal + 3000;
                    }
                    else
                    {
                        if (wpn == 0xffff)
                            Msg("! COOP: test ammo: the guest has no weapon with two round types");
                        stage = 2;
                        at = Device.dwTimeGlobal + 1500;
                    }
                }
                else if (stage == 2 && Device.dwTimeGlobal >= at)
                {
                    CWeapon* W = smart_cast<CWeapon*>(Objects.net_Find(wpn));
                    for (u32 i = 0; W && i < Objects.o_count(); ++i)
                    {
                        CObject* O = Objects.o_get_by_iterator(i);
                        if (O->H_Parent() == Actor() && O->cNameSect() == W->m_ammoTypes[(W->m_ammoType + 1) % W->m_ammoTypes.size()])
                        {
                            coop_give_items(other->ID(), {O->ID()});
                            break;
                        }
                    }
                    stage = 3;
                    at = Device.dwTimeGlobal + 10000;
                }
                else if (stage == 3 && Device.dwTimeGlobal >= at)
                {
                    if (CWeapon* W = smart_cast<CWeapon*>(Objects.net_Find(wpn)))
                        Msg("* COOP: test ammo: host's copy of [%s] id[%u] has [%s] loaded, %d rounds", W->cNameSect().c_str(), wpn, W->m_ammoTypes[W->m_ammoType].c_str(),
                            W->GetAmmoElapsed());
                    stage = 4;
                }
            }
            else if (m_bCoopRemote && other) // guest
            {
                if (stage == 0)
                {
                    // a weapon of ours with a second round type in our inventory
                    for (u32 i = 0; i < Objects.o_count() && stage == 0; ++i)
                    {
                        CWeapon* W = smart_cast<CWeapon*>(Objects.o_get_by_iterator(i));
                        if (!W || W->H_Parent() != Actor() || W->m_ammoTypes.size() < 2 || smart_cast<CWeaponKnife*>(W))
                            continue;
                        const shared_str& next = W->m_ammoTypes[(W->m_ammoType + 1) % W->m_ammoTypes.size()];
                        for (u32 j = 0; j < Objects.o_count(); ++j)
                            if (Objects.o_get_by_iterator(j)->H_Parent() == Actor() && Objects.o_get_by_iterator(j)->cNameSect() == next)
                            {
                                wpn = W->ID();
                                Actor()->inventory().Activate(W->GetSlot());
                                Msg("* COOP: test ammo: guest takes [%s] id[%u] in hand", W->cNameSect().c_str(), wpn);
                                stage = 1;
                                at = Device.dwTimeGlobal + 3000;
                                break;
                            }
                    }
                }
                else if (stage == 1 && Device.dwTimeGlobal >= at)
                {
                    CWeapon* W = smart_cast<CWeapon*>(Objects.net_Find(wpn));
                    if (W && Actor()->inventory().ActiveItem() == W && W->GetState() == CHUDState::eIdle)
                    {
                        Msg("* COOP: test ammo: guest switches [%s] from [%s] (Y)", W->cNameSect().c_str(), W->m_ammoTypes[W->m_ammoType].c_str());
                        W->Action(kWPN_NEXT, CMD_START);
                        stage = 2;
                        at = Device.dwTimeGlobal + 5000;
                    }
                    else if (Device.dwTimeGlobal >= at + 10000)
                    {
                        Msg("! COOP: test ammo: guest weapon never ready (active %d, state %u)", Actor()->inventory().ActiveItem() == W, W ? W->GetState() : 0);
                        stage = 9;
                    }
                }
                else if (stage == 2 && Device.dwTimeGlobal >= at)
                {
                    if (CWeapon* W = smart_cast<CWeapon*>(Objects.net_Find(wpn)))
                        Msg("* COOP: test ammo: guest's [%s] id[%u] has [%s] loaded, %d rounds", W->cNameSect().c_str(), wpn, W->m_ammoTypes[W->m_ammoType].c_str(),
                            W->GetAmmoElapsed());
                    // -coop_test_ammo_loop (watching it by eye): keep switching round types every few seconds
                    static const bool loop = !!strstr(Core.Params, "-coop_test_ammo_loop");
                    stage = loop ? 1 : 3;
                    at = Device.dwTimeGlobal + 4000;
                }
            }
        }
    }

    // COOP test hook (-coop_test_hostammo): the HOST switches round type (Y) on its own weapon; the guest must see the
    // reload and end up with the same round type in its copy. -coop_test_hostammo_loop keeps switching (watch by eye).
    {
        static const bool test_hammo = !!strstr(Core.Params, "-coop_test_hostammo");
        extern bool g_coop_guest_live;
        if (test_hammo && Actor() && (m_bCoopRemote || g_coop_guest_live))
        {
            static u32 stage = 0, at = 0;
            static u16 wpn = 0xffff;
            static shared_str on_level;
            if (on_level != name())
            {
                stage = 0;
                wpn = 0xffff;
                on_level = name();
            }
            if (!m_bCoopRemote) // host
            {
                if (stage == 0 && Device.dwTimeGlobal >= at)
                {
                    for (u32 i = 0; i < Objects.o_count() && wpn == 0xffff; ++i)
                    {
                        CWeapon* W = smart_cast<CWeapon*>(Objects.o_get_by_iterator(i));
                        if (W && W->H_Parent() == Actor() && W->m_ammoTypes.size() > 1 && W->GetSlot() != NO_ACTIVE_SLOT && !smart_cast<CWeaponKnife*>(W))
                        {
                            wpn = W->ID();
                            const shared_str& sect = W->m_ammoTypes[(W->m_ammoType + 1) % W->m_ammoTypes.size()];
                            spawn_item(sect.c_str(), Actor()->Position(), Actor()->ai_location().level_vertex_id(), Actor()->ID());
                            Actor()->inventory().Activate(W->GetSlot());
                            Msg("* COOP: test hostammo: host takes [%s] id[%u] in hand, adds [%s] (loaded: %s)", W->cNameSect().c_str(), wpn, sect.c_str(),
                                W->m_ammoTypes[W->m_ammoType].c_str());
                        }
                    }
                    static bool gave_gun = false;
                    if (wpn == 0xffff && !gave_gun && pSettings->section_exist("wpn_pm"))
                    {
                        gave_gun = true; // (a save where the host carries no gun)
                        spawn_item("wpn_pm", Actor()->Position(), Actor()->ai_location().level_vertex_id(), Actor()->ID());
                        Msg("* COOP: test hostammo: the host has no gun - it gets a [wpn_pm]");
                        at = Device.dwTimeGlobal + 2000;
                    }
                    else
                    {
                        if (wpn == 0xffff)
                            Msg("! COOP: test hostammo: the host has no weapon with two round types");
                        stage = wpn == 0xffff ? 9 : 1;
                        at = Device.dwTimeGlobal + 3000;
                    }
                }
                else if (stage == 1 && Device.dwTimeGlobal >= at)
                {
                    CWeapon* W = smart_cast<CWeapon*>(Objects.net_Find(wpn));
                    if (W && Actor()->inventory().ActiveItem() == W && W->GetState() == CHUDState::eIdle)
                    {
                        Msg("* COOP: test hostammo: host switches [%s] from [%s] (Y)", W->cNameSect().c_str(), W->m_ammoTypes[W->m_ammoType].c_str());
                        W->Action(kWPN_NEXT, CMD_START);
                        stage = 2;
                        at = Device.dwTimeGlobal + 5000;
                    }
                    else if (Device.dwTimeGlobal >= at + 10000)
                    {
                        Msg("! COOP: test hostammo: host weapon never ready (active %d, state %u)", Actor()->inventory().ActiveItem() == W, W ? W->GetState() : 0);
                        stage = 9;
                    }
                }
                else if (stage == 2 && Device.dwTimeGlobal >= at)
                {
                    if (CWeapon* W = smart_cast<CWeapon*>(Objects.net_Find(wpn)))
                        Msg("* COOP: test hostammo: host's [%s] id[%u] has [%s] loaded, %d rounds", W->cNameSect().c_str(), wpn, W->m_ammoTypes[W->m_ammoType].c_str(),
                            W->GetAmmoElapsed());
                    static const bool loop = !!strstr(Core.Params, "-coop_test_hostammo_loop");
                    stage = loop ? 1 : 3;
                    at = Device.dwTimeGlobal + 4000;
                }
            }
            else // guest: report the round type of the host's weapon in hand each time it changes (state, not time)
            {
                static u16 last_w = 0xffff;
                static u32 last_t = u32(-1);
                for (u32 i = 0; i < Objects.o_count(); ++i)
                {
                    CActor* A = smart_cast<CActor*>(Objects.o_get_by_iterator(i));
                    if (!A || A == Actor() || A->getDestroy())
                        continue;
                    if (CWeapon* W = smart_cast<CWeapon*>(A->inventory().ActiveItem()))
                        if (W->ID() != last_w || W->m_ammoType != last_t)
                        {
                            last_w = W->ID();
                            last_t = W->m_ammoType;
                            Msg("* COOP: test hostammo: guest's copy of the host's [%s] id[%u] has [%s] loaded, %d rounds", W->cNameSect().c_str(), W->ID(),
                                W->m_ammoTypes[W->m_ammoType].c_str(), W->GetAmmoElapsed());
                        }
                    break;
                }
            }
        }
    }

    // COOP test hook (-coop_test_gear): the HOST draws its MP5 (any "mp5" weapon it carries), takes its holo sight off and
    // puts it back (the MP5 is respawned as the other version each time), switches the weapon laser + flashlight on and
    // its head torch on; it hands the guest a head torch, which the guest switches on. Each side's "COOP: gear:" lines
    // must show the other's changes.
    {
        static const bool test_gear = !!strstr(Core.Params, "-coop_test_gear");
        extern bool g_coop_guest_live;
        if (test_gear && Actor() && (m_bCoopRemote || g_coop_guest_live))
        {
            static u32 stage = 0, at = 0;
            static shared_str on_level;
            if (on_level != name())
            {
                stage = 0;
                on_level = name();
            }
            auto find_mp5 = [&]() -> CWeapon* {
                // (an mp5 whose sight comes off; a built-in sight (wpn_mp5_eotech) can't be tested)
                for (PIItem I : Actor()->inventory().m_all)
                    if (CWeapon* W = smart_cast<CWeapon*>(I); W && strstr(W->cNameSect().c_str(), "mp5") && W->ScopeAttachable())
                        return W;
                return nullptr;
            };
            auto draw = [&](CWeapon* W) {
                if (Actor()->inventory().ItemFromSlot(W->GetSlot()) != W)
                    Actor()->inventory().Slot(W, true); // out of the backpack, into its slot
                Actor()->inventory().Activate(W->GetSlot());
            };
            if (m_bCoopRemote) // guest: switch on the head torch as soon as we have one (the host hands one over)
            {
                if (stage == 0)
                    for (PIItem I : Actor()->inventory().m_all)
                        if (CTorch* T = smart_cast<CTorch*>(I))
                        {
                            if (Actor()->inventory().ItemFromSlot(TORCH_SLOT) != I)
                                Actor()->inventory().Slot(I, true);
                            T->Switch(true);
                            Msg("* COOP: test gear: guest switches head torch [%s] id[%u] on", T->cNameSect().c_str(), T->ID());
                            stage = 1;
                            break;
                        }
                // then: the plain MP5 + holo sight the host handed over -> attach it (as the inventory screen does)
                static bool asked = false, reported = false;
                CWeapon* plain = nullptr;
                PIItem sight = nullptr;
                for (PIItem I : Actor()->inventory().m_all)
                {
                    if (CWeapon* W = smart_cast<CWeapon*>(I); W && W->cNameSect() == "wpn_mp5")
                        plain = W;
                    if (I->object().cNameSect() == "wpn_addon_scope_eotech")
                        sight = I;
                }
                if (!asked && plain && sight && plain->CanAttach(sight))
                {
                    asked = coop_guest_addon_request(plain, sight, nullptr);
                    Msg("* COOP: test gear: guest attaches the holo sight to [wpn_mp5] id[%u]", plain->ID());
                }
                if (asked && !reported)
                    for (PIItem I : Actor()->inventory().m_all)
                        if (CWeapon* W = smart_cast<CWeapon*>(I); W && W->cNameSect() == "wpn_mp5_eotech")
                        {
                            Msg("* COOP: test gear: guest now carries [wpn_mp5_eotech] id[%u] (flags %02x)", W->ID(), W->GetAddonsState());
                            reported = true;
                        }
            }
            else if (stage == 0)
            {
                if (!find_mp5())
                {
                    for (LPCSTR sect : {"wpn_mp5_tact_eotech", "wpn_mp5_eotech"})
                        if (pSettings->section_exist(sect))
                        {
                            spawn_item(sect, Actor()->Position(), Actor()->ai_location().level_vertex_id(), Actor()->ID());
                            break;
                        }
                    // (it comes without its sight: the sight goes in the backpack, so the test puts it on and takes it off)
                    if (pSettings->section_exist("wpn_addon_scope_eotech"))
                        spawn_item("wpn_addon_scope_eotech", Actor()->Position(), Actor()->ai_location().level_vertex_id(), Actor()->ID());
                    Msg("* COOP: test gear: the host carries no mp5 - it gets an mp5 with a holo sight");
                }
                stage = 1;
                at = Device.dwTimeGlobal + 2000;
            }
            else if (stage == 1 && Device.dwTimeGlobal >= at)
            {
                if (CTorch* T = smart_cast<CTorch*>(Actor()->inventory().ItemFromSlot(TORCH_SLOT)))
                {
                    T->Switch(true);
                    Msg("* COOP: test gear: host switches head torch [%s] id[%u] on", T->cNameSect().c_str(), T->ID());
                }
                for (u32 i = 0; i < Objects.o_count(); ++i)
                    if (CActor* other = smart_cast<CActor*>(Objects.o_get_by_iterator(i)); other && other != Actor() && !other->getDestroy())
                    {
                        for (LPCSTR sect : {"device_torch", "wpn_mp5", "wpn_addon_scope_eotech"})
                            spawn_item(sect, other->Position(), other->ai_location().level_vertex_id(), other->ID());
                        Msg("* COOP: test gear: host hands the guest a head torch, a plain mp5 and a holo sight");
                        break;
                    }
                if (CWeapon* W = find_mp5())
                {
                    draw(W);
                    Msg("* COOP: test gear: host draws [%s] id[%u] (flags %02x)", W->cNameSect().c_str(), W->ID(), W->GetAddonsState());
                    stage = 2;
                }
                else
                {
                    Msg("! COOP: test gear: the host carries no mp5");
                    stage = 9;
                }
                at = Device.dwTimeGlobal + 3000;
                // (the mp5 must be in hand - not still being drawn - before the sight comes off: stage 2 waits for idle)
            }
            else if ((stage == 2 || stage == 3) && Device.dwTimeGlobal >= at)
            {
                // 2: take the sight off; 3: put it back on (each respawns the MP5 as the other version: a new item)
                CWeapon* W = find_mp5();
                if (W && W->GetState() == CHUDState::eIdle)
                {
                    if (W->IsScopeAttached() && W->ScopeAttachable())
                    {
                        const shared_str sight = W->GetScopeName();
                        Msg("* COOP: test gear: host takes [%s] off [%s] id[%u]: %s", sight.c_str(), W->cNameSect().c_str(), W->ID(),
                            W->Detach(sight.c_str(), true) ? "ok" : "refused");
                    }
                    else
                    {
                        PIItem sight = nullptr;
                        for (PIItem I : Actor()->inventory().m_all)
                            if (smart_cast<CScope*>(I) && W->CanAttach(I))
                                sight = I;
                        if (sight)
                            Msg("* COOP: test gear: host puts [%s] on [%s] id[%u]: %s", sight->object().cNameSect().c_str(), W->cNameSect().c_str(), W->ID(),
                                W->Attach(sight, true) ? "ok" : "refused");
                        else
                            Msg("! COOP: test gear: no sight for [%s] in the host's inventory", W->cNameSect().c_str());
                    }
                    ++stage;
                    at = Device.dwTimeGlobal + 2000;
                }
                else if (Device.dwTimeGlobal >= at + 10000)
                {
                    Msg("! COOP: test gear: host's mp5 never ready (%d)", !!W);
                    stage = 9;
                }
            }
            else if (stage == 4 && Device.dwTimeGlobal >= at)
            {
                if (CWeapon* W = find_mp5())
                {
                    draw(W);
                    const bool laser = W->SwitchLaser(true), light = W->SwitchFlashlight(true);
                    Msg("* COOP: test gear: host's [%s] id[%u]: laser %s, flashlight %s", W->cNameSect().c_str(), W->ID(), laser ? "on" : "none", light ? "on" : "none");
                }
                stage = 5;
                at = Device.dwTimeGlobal + 2000;
            }
            else if (stage == 5 && Device.dwTimeGlobal >= at)
            {
                if (CWeapon* W = find_mp5())
                    Msg("* COOP: test gear: host's final [%s] id[%u] flags %02x", W->cNameSect().c_str(), W->ID(), W->GetAddonsState());
                stage = 9;
            }
        }
    }

    // COOP test hook (-coop_test_cond, guest): set our health / radiation to known values; after leave + rejoin the
    // guest must get them back ("COOP kit: condition restored")
    {
        static const bool test_cond = !!strstr(Core.Params, "-coop_test_cond");
        static u32 cond_at = 0;
        static bool cond_done = false;
        if (test_cond && m_bCoopRemote && Actor() && !cond_done)
        {
            if (!cond_at)
                cond_at = Device.dwTimeGlobal + 3000;
            else if (Device.dwTimeGlobal >= cond_at)
            {
                CActorCondition& c = Actor()->conditions();
                c.ChangeHealth(0.55f - c.GetHealth());
                c.ChangeRadiation(0.25f - c.GetRadiation());
                Msg("* COOP: test cond: guest sets health %.2f rad %.2f", c.GetHealth(), c.GetRadiation());
                cond_done = true;
            }
        }
    }

    // COOP test hook (-coop_test_talk, guest): talk to the nearest trader (coop_talk.cpp)
    if (m_bCoopRemote || (Server && strstr(Core.Params, "-coop_test_look_trader")))
        coop_talk_test_update();
    if (m_bCoopRemote)
        coop_marks_test_update();

    // COOP test hook (-coop_trace): every 5 s log living NPCs within 60 m of the local player, so the auto-test
    // can compare the host's and the guest's view of the same IDs
    {
        static const bool trace = !!strstr(Core.Params, "-coop_trace");
        static u32 next_trace = 0;
        if (trace && Actor() && Device.dwTimeGlobal >= next_trace)
        {
            next_trace = Device.dwTimeGlobal + 5000;
            {
                CEnvironment& env = g_pGamePersistent->Environment();
                const u32 day_s = u32(GetGameDayTimeSec());
                extern shared_str coop_env_cycle_of(CEnvironment & env, const CEnvDescriptor* d);
                const shared_str next = coop_env_cycle_of(env, env.Current[1]);
                Msg("* COOP_ENV t=%u time=%02u:%02u weather=%s wfx=%s hp=%.2f rad=%.2f next=%s fog=%.1f,%.4f", Device.dwTimeGlobal / 1000, day_s / 3600, (day_s / 60) % 60,
                    env.GetCycleName().c_str(), env.IsWeatherFXPlaying() ? env.GetWeather().c_str() : "-", Actor()->GetfHealth(), Actor()->conditions().GetRadiation(),
                    next.size() ? next.c_str() : "-", env.CurrentEnv ? env.CurrentEnv->fog_distance : 0.f, env.CurrentEnv ? env.CurrentEnv->fog_density : 0.f);
                Msg("* COOP_SKY c0=%s:%s@%.0f c1=%s@%.0f w=%.2f mod=%.2f", coop_env_cycle_of(env, env.Current[0]).c_str(), env.Current[0] ? env.Current[0]->m_identifier.c_str() : "-", env.Current[0] ? env.Current[0]->exec_time : 0.f,
                    env.Current[1] ? env.Current[1]->m_identifier.c_str() : "-", env.Current[1] ? env.Current[1]->exec_time : 0.f, env.coop_blend_weight(), env.coop_modifier_power());
                if (env.CurrentEnv) // wind: frame velocity/direction (synced) + this machine's gust state (rolled locally)
                    Msg("* COOP_WIND vel=%.1f dir=%.2f amb=%s gust=%.2f strength=%.2f blast=%.2f", env.CurrentEnv->wind_velocity, env.CurrentEnv->wind_direction,
                        env.CurrentEnv->env_ambient ? env.CurrentEnv->env_ambient->name().c_str() : "-", env.wind_gust_factor, env.wind_strength_factor, env.wind_blast_strength);
                const Fvector cam = Actor()->Cameras().Direction(), tor = Actor()->coop_look_dir_from_torso();
                Msg("* COOP_LOOK cam=%.2f,%.2f,%.2f torso=%.2f,%.2f,%.2f", cam.x, cam.y, cam.z, tor.x, tor.y, tor.z);
            }
            const Fvector me = Actor()->Position();
            u32 n = 0;
            for (u32 i = 0; i < Objects.o_count() && n < 12; ++i)
            {
                CEntityAlive* EA = smart_cast<CEntityAlive*>(Objects.o_get_by_iterator(i));
                if (!EA || smart_cast<CActor*>(EA) || EA->Position().distance_to(me) > 60.f)
                    continue;
                if (!EA->g_Alive())
                {
                    const Fvector& b = EA->Position();
                    float bgap = -1.f;
                    if (m_bCoopRemote)
                    {
                        auto it = m_coop_cse_map.find(EA->ID());
                        if (it != m_coop_cse_map.end())
                            bgap = b.distance_to(it->second->o_Position);
                    }
                    Msg("* COOP_BODY id=%u pos=%.2f,%.2f,%.2f visible=%d gap=%.2f", EA->ID(), b.x, b.y, b.z, EA->getVisible() ? 1 : 0, bgap);
                    continue;
                }
                const Fvector& p = EA->Position();
                // guest: distance between where this NPC is drawn and the host's latest reported position
                float gap = -1.f;
                if (m_bCoopRemote)
                {
                    auto it = m_coop_cse_map.find(EA->ID());
                    if (it != m_coop_cse_map.end())
                        gap = p.distance_to(it->second->o_Position);
                }
                // facing as drawn (model heading, degrees): host and guest must match
                float hh, hp, hb;
                EA->XFORM().getHPB(hh, hp, hb);
                Msg("* COOP_POS t=%u id=%u pos=%.2f,%.2f,%.2f local=%d gap=%.2f yaw=%.0f", Device.dwTimeGlobal / 1000, EA->ID(), p.x, p.y, p.z, EA->Local() ? 1 : 0, gap,
                    rad2deg(angle_normalize(hh)));
                ++n;
            }
        }
    }

    ProcessGameEvents();

    MapManager().Update();
    // Inherited update
    inherited::OnFrame();

    extern bool editor_override_time;

    if (!editor_override_time)
    {
        g_pGamePersistent->Environment().SetGameTime(GetEnvironmentGameDayTimeSec(), game->GetEnvironmentGameTimeFactor());
    }

    m_ph_commander->update();
    m_ph_commander_scripts->update();

    //просчитать полет пуль
    Device.Statistic->BulletManager.Begin();
    BulletManager().CommitRenderSet();
    Device.Statistic->BulletManager.End();

    // update static sounds
    if (g_mt_config.test(mtLevelSounds))
        Device.add_to_seq_parallel(fastdelegate::MakeDelegate(m_level_sound_manager, &CLevelSoundManager::Update));
    else
        m_level_sound_manager->Update();

    if (!sound_registry_defer.empty())
        Device.add_to_seq_parallel(fastdelegate::MakeDelegate(this, &CLevel::PrefetchDeferredSounds));

    if (ps_lua_gc_method != gc_timeout)
        Device.add_to_seq_parallel(fastdelegate::MakeDelegate(this, &CLevel::script_gc));

    CImGuiEditor& editor = CImGuiEditor::Get();
    editor.ShowEditor();
}

extern Flags32 dbg_net_Draw_Flags;

extern void draw_wnds_rects();

extern bool use_reshade;
extern void render_reshade_effects();

void CLevel::OnRender()
{
    inherited::OnRender();

    Render->Calculate();
    Render->Render();

    Game().OnRender();

    //отрисовать трассы пуль
    // Device.Statistic->TEST1.Begin();
    BulletManager().Render();
    // Device.Statistic->TEST1.End();

    if (use_reshade)
        render_reshade_effects();

    auto pGameSP = smart_cast<CUIGameSP*>(HUD().GetUI()->UIGame());
    auto pActor = smart_cast<CActor*>(Level().CurrentEntity());
    CPda* Pda = pActor ? pActor->GetPDA() : nullptr;
    const bool need_pda_render = Pda && Pda->Is3DPDA() && psActorFlags.test(AF_3D_PDA) && pGameSP->PdaMenu->IsShown();

    if (need_pda_render)
    {
        Render->AfterWorldRender();

        pGameSP->PdaMenu->Draw();

        const CUIDialogWnd* receiver = pGameSP->MainInputReceiver();
        const bool is_top = receiver == pGameSP->PdaMenu;

        if (is_top || !receiver)
        {
            if (g_btnHint)
                g_btnHint->OnRender();
            GetUICursor()->OnRender();
        }

        draw_wnds_rects();

        Fvector2 cursor_pos = GetUICursor()->GetCursorPosition();
        Fvector2 cursor_pos_dif{cursor_pos};
        cursor_pos_dif.sub(pGameSP->PdaMenu->last_cursor_pos);
        pGameSP->PdaMenu->last_cursor_pos.set(cursor_pos);
        pGameSP->PdaMenu->MouseMovement(cursor_pos_dif.x, cursor_pos_dif.y);

        Render->AfterUIRender();
    }

    HUD().RenderUI();

    if (g_btnHint)
        g_btnHint->OnRender();

    draw_wnds_rects();

#ifndef DEBUG

    if (psActorFlags.test(AF_ZONES_DBG))
    {
        for (u32 I = 0; I < Level().Objects.o_count(); I++)
        {
            auto _O = Level().Objects.o_get_by_iterator(I);
            auto space_restrictor = smart_cast<CSpaceRestrictor*>(_O);
            if (space_restrictor)
                space_restrictor->OnRender();

            auto level_changer = smart_cast<CLevelChanger*>(_O);
            if (level_changer)
                level_changer->OnRender();

            auto climable = smart_cast<CClimableObject*>(_O);
            if (climable)
                climable->OnRender();
        }
    }

    if (psActorFlags.test(AF_VERTEX_DBG))
    {
        if (ai().get_level_graph())
            ai().level_graph().render();
    }

    if (dbg_net_Draw_Flags.test(1 << 11)) // draw skeleton
    {
        for (u32 I = 0; I < Level().Objects.o_count(); I++)
        {
            CObject* _O = Level().Objects.o_get_by_iterator(I);

            CGameObject* pGO = smart_cast<CGameObject*>(_O);
            if (pGO /*&& pGO != Level().CurrentViewEntity()*/ && !pGO->H_Parent())
            {
                if (pGO->Position().distance_to_sqr(Device.vCameraPosition) < 400.0f)
                {
                    //CPhysicObject* physic_object = smart_cast<CPhysicObject*>(_O);
                    //if (physic_object)
                    //    physic_object->OnRender();

                    pGO->dbg_DrawSkeleton();
                }
            }
        }
    }

    //-- static shown debug items
    Level().debug_renderer().OnRenderStaticItems();

#else

    ph_world->OnRender();

    if (ai().get_level_graph())
        ai().level_graph().render();

#ifdef DEBUG_PRECISE_PATH
    test_precise_path();
#endif

    CAI_Stalker* stalker = smart_cast<CAI_Stalker*>(Level().CurrentEntity());
    if (stalker)
        stalker->OnRender();

    if (bDebug)
    {
        ObjectSpace.dbgRender();

        //---------------------------------------------------------------------
        HUD().Font().pFontStat->OutSet(170, 630);
        HUD().Font().pFontStat->SetHeight(16.0f);
        HUD().Font().pFontStat->SetColor(0xffff0000);

        if (Server)
            HUD().Font().pFontStat->OutNext("Client Objects:      [%d]", Server->GetEntitiesNum());
        HUD().Font().pFontStat->OutNext("Server Objects:      [%d]", Objects.o_count());
        HUD().Font().pFontStat->OutNext("Interpolation Steps: [%d]", Level().GetInterpolationSteps());
        HUD().Font().pFontStat->SetHeight(8.0f);
        //---------------------------------------------------------------------
    }

    ScriptDebugRender();

    if (psActorFlags.test(AF_ZONES_DBG))
    {
        DBG().draw_object_info();
        DBG().draw_text();
        DBG().draw_level_info();
    }
#endif

    debug_renderer().render();

#ifdef DEBUG

    if (psAI_Flags.is(aiVision))
    {
        for (u32 I = 0; I < Level().Objects.o_count(); I++)
        {
            CObject* object = Objects.o_get_by_iterator(I);
            CAI_Stalker* stalker = smart_cast<CAI_Stalker*>(object);
            if (!stalker)
                continue;
            stalker->dbg_draw_vision();
        }
    }

    if (psAI_Flags.test(aiDrawVisibilityRays))
    {
        for (u32 I = 0; I < Level().Objects.o_count(); I++)
        {
            CObject* object = Objects.o_get_by_iterator(I);
            CAI_Stalker* stalker = smart_cast<CAI_Stalker*>(object);
            if (!stalker)
                continue;

            stalker->dbg_draw_visibility_rays();
        }
    }

#endif
}

void CLevel::OnEvent(EVENT E, u64 P1, u64 /**P2/**/)
{
    if (E == eEntitySpawn)
    {
        char Name[128];
        Name[0] = 0;
        sscanf(LPCSTR(P1), "%s", Name);
        Level().g_cl_Spawn(Name, 0xff, M_SPAWN_OBJECT_LOCAL, Fvector().set(0, 0, 0));
    }
    else if (E == eChangeRP && P1)
    {}
    else if (E == eDemoPlay && P1)
    {
        char* name = (char*)P1;
        string_path RealName;
        strcpy_s(RealName, name);
        strcat_s(RealName, ".xrdemo");
        Cameras().AddCamEffector(xr_new<CDemoPlay>(RealName, 1.3f, 0));
    }
    else if (E == eChangeTrack && P1)
    {
        // int id = atoi((char*)P1);
        // Environment->Music_Play(id);
    }
    else if (E == eEnvironment)
    {
        // int id=0; float s=1;
        // sscanf((char*)P1,"%d,%f",&id,&s);
        // Environment->set_EnvMode(id,s);
    }
    else
        return;
}

void CLevel::PhisStepsCallback(u32, u32) {}

ALife::_TIME_ID CLevel::GetGameTime()
{
    return (game->GetGameTime());
    //	return			(Server->game->GetGameTime());
}

ALife::_TIME_ID CLevel::GetEnvironmentGameTime()
{
    return (game->GetEnvironmentGameTime());
    //	return			(Server->game->GetGameTime());
}

u8 CLevel::GetDayTime()
{
    u32 dummy32;
    u32 hours;
    GetGameDateTime(dummy32, dummy32, dummy32, hours, dummy32, dummy32, dummy32);
    VERIFY(hours < 256);
    return u8(hours);
}

float CLevel::GetGameDayTimeSec() { return (float(s64(GetGameTime() % (24 * 60 * 60 * 1000))) / 1000.f); }

u32 CLevel::GetGameDayTimeMS() { return (u32(s64(GetGameTime() % (24 * 60 * 60 * 1000)))); }

float CLevel::GetEnvironmentGameDayTimeSec() { return (float(s64(GetEnvironmentGameTime() % (24 * 60 * 60 * 1000))) / 1000.f); }

void CLevel::ScriptDebugRender()
{
    if (m_debug_render_queue.empty())
        return;

    bool hasVisibleObj = false;

    xr_map<u16, DBG_ScriptObject*>::iterator it = m_debug_render_queue.begin();
    xr_map<u16, DBG_ScriptObject*>::iterator it_e = m_debug_render_queue.end();
    for (; it != it_e; ++it)
    {
        DBG_ScriptObject* obj = (*it).second;
        if (obj->m_visible)
        {
            obj->Render();
            hasVisibleObj = true;
        }
    }

	// demonized: fix of showing console window when there are no visible gizmos
    if (hasVisibleObj)
        DRender->OnFrameEnd();
}

void CLevel::GetGameDateTime(u32& year, u32& month, u32& day, u32& hours, u32& mins, u32& secs, u32& milisecs)
{
    split_time(GetGameTime(), year, month, day, hours, mins, secs, milisecs);
}

float CLevel::GetGameTimeFactor()
{
    return (game->GetGameTimeFactor());
}

void CLevel::SetGameTimeFactor(const float fTimeFactor)
{
    game->SetGameTimeFactor(fTimeFactor);
}

void CLevel::SetGameTimeFactor(ALife::_TIME_ID GameTime, const float fTimeFactor)
{
    game->SetGameTimeFactor(GameTime, fTimeFactor);
}

void CLevel::GetGameTimeForShaders(u32& hours, u32& minutes, u32& seconds, u32& milliseconds)
{
    u32 unused;
    split_time(GetGameTime(), unused, unused, unused, hours, minutes, seconds, milliseconds);
}

//bool CLevel::IsServer() // always false
//{
//    //if (!Server)
//    //    return false;
//
//    bool r = !Server ? false : (Server->client_Count() != 0);
//    Msg("IsServer = %d", r ? 1 : 0);
//    return r;
//}
//
//bool CLevel::IsClient() // always false
//{
//    //if (!Server)
//    //    return true;
//
//    bool r = !Server ? true : (Server->client_Count() == 0);
//    Msg("IsClient = %d", r ? 1 : 0);
//    return r;
//}

void CLevel::OnSessionTerminate(LPCSTR reason) { MainMenu()->OnSessionTerminate(reason); }

void CLevel::OnDestroyObject(u16 id) { m_just_destroyed.push_back(id); }

void CLevel::OnChangeCurrentWeather(const char* sect)
{
    if (on_change_weather_callback.empty())
        return;
    luabind::functor<void> funct;
    if (ai().script_engine().functor(on_change_weather_callback.c_str(), funct))
        funct(sect);
}

u32 GameID() { return Game().Type(); }

#include "..\xr_3da\IGame_Persistent.h"

GlobalFeelTouch::GlobalFeelTouch() {}

GlobalFeelTouch::~GlobalFeelTouch() {}

struct delete_predicate_by_time
{
    bool operator()(Feel::Touch::DenyTouch const& left, DWORD const expire_time) const
    {
        if (left.Expire <= expire_time)
            return true;
        return false;
    };
};
struct objects_ptrs_equal
{
    bool operator()(Feel::Touch::DenyTouch const& left, CObject const* const right) const
    {
        if (left.O == right)
            return true;
        return false;
    }
};

void GlobalFeelTouch::update()
{
    // we ignore P and R arguments, we need just delete evaled denied objects...
    xr_vector<Feel::Touch::DenyTouch>::iterator new_end =
        std::remove_if(feel_touch_disable.begin(), feel_touch_disable.end(), std::bind(delete_predicate_by_time(), std::placeholders::_1, Device.dwTimeGlobal));
    feel_touch_disable.erase(new_end, feel_touch_disable.end());
}

bool GlobalFeelTouch::is_object_denied(CObject const* O)
{
    /*Fvector temp_vector;
    feel_touch_update(temp_vector, 0.f);*/
    if (std::find_if(feel_touch_disable.begin(), feel_touch_disable.end(), std::bind(objects_ptrs_equal(), std::placeholders::_1, O)) == feel_touch_disable.end())
    {
        return false;
    }
    return true;
}

void CLevel::script_gc() const
{
    ZoneScoped;

    //int memory_before_kb = lua_gc(ai().script_engine().lua(), LUA_GCCOUNT, 0);

    switch (ps_lua_gc_method)
    {
    case gc_step: {
        // делает один шаг очистки памяти в lua. там у него свое понимание сколько надо очистить
        lua_gc(ai().script_engine().lua(), LUA_GCSTEP, psLUA_GCSTEP);

        lua_gc(ai().script_engine().lua(), LUA_GCSTOP, 0);
        break;
    }
    case gc_timeout: {
        // чистит столько раз пока не вышел timeout. это типо лучше, НО иногда бывает что какой то шаг очистки может занять сильно больше времени
        lua_gc(ai().script_engine().lua(), LUA_GCTIMEOUT, psLUA_GCTIMEOUT);

        lua_gc(ai().script_engine().lua(), LUA_GCSTOP, 0);
        break;
    }
    case gc_default: {
        // луаджит чистит себе память сам когда захочет.
        lua_gc(ai().script_engine().lua(), LUA_GCRESTART, 0);
        break;
    }
    }

    //int memory_after_kb = lua_gc(ai().script_engine().lua(), LUA_GCCOUNT, 0);

    //Msg("##[%s] script_gc [timeout: %d]: before [%d]kb after [%d]kb", __FUNCTION__, psLUA_GCTIMEOUT, memory_before_kb, memory_after_kb);
}
