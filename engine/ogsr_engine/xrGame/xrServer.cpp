// xrServer.cpp: implementation of the xrServer class.
//
//////////////////////////////////////////////////////////////////////

#include "stdafx.h"
#include "xrServer.h"
#include "coop_names.h"
#include "xrMessages.h"
#include "xrServer_Objects_ALife_All.h"
#include "level.h"
#include "game_cl_base.h"
#include "ai_space.h"
#include "..\xr_3da\IGame_Persistent.h"

#include "..\xr_3da\XR_IOConsole.h"
#include "ui/UIInventoryUtilities.h"

xrClientData::xrClientData() : IClient(Device.GetTimerGlobal())
{
    ps = Level().Server->game->createPlayerState();
    ps->clear();
    ps->m_online_time = Level().timeServer();

    Clear();
}

void xrClientData::Clear()
{
    owner = NULL;
    net_Ready = FALSE;
    net_Accepted = FALSE;
    net_PassUpdates = TRUE;
};

xrClientData::~xrClientData() { xr_delete(ps); }

xrServer::xrServer() : IPureServer(Device.GetTimerGlobal())
{
    m_iCurUpdatePacket = 0;
    m_aUpdatePackets.emplace_back();
    m_aDelayedPackets.clear();
}

xrServer::~xrServer()
{
    while (net_Players.size())
    {
        client_Destroy(net_Players[0]);
    }

    while (net_Players_disconnected.size())
    {
        client_Destroy(net_Players_disconnected[0]);
    }
    m_aUpdatePackets.clear();
    m_aDelayedPackets.clear();
}

//--------------------------------------------------------------------

CSE_Abstract* xrServer::ID_to_entity(u16 ID)
{
    // #pragma todo("??? to all : ID_to_entity - must be replaced to 'game->entity_from_eid()'")
    if (0xffff == ID)
        return 0;
    xrS_entities::iterator I = entities.find(ID);
    if (entities.end() != I)
        return I->second;
    else
        return 0;
}

//--------------------------------------------------------------------
IClient* xrServer::client_Create() { return xr_new<xrClientData>(); }

IClient* xrServer::client_Find_Get(ClientID ID)
{
    ip_address cAddress;

    cAddress.set("127.0.0.1");

    IClient* newCL = client_Create();
    newCL->ID = ID;

    csPlayers.Enter();
    net_Players.push_back(newCL);
    net_Players.back()->server = this;
    csPlayers.Leave();

    Msg("# Player not found. New player created.");
    return newCL;
};

INT g_sv_Client_Reconnect_Time = 0;

void xrServer::client_Destroy(IClient* C)
{
    csPlayers.Enter();

    // сущности отключившегося клиента не должны держать висячий owner
    for (auto& it : entities)
    {
        if (it.second->owner == C)
        {
            it.second->owner = nullptr;
            it.second->net_Ready = FALSE;
        }
    }

    // Delete assosiated entity
    // xrClientData*	D = (xrClientData*)C;
    // CSE_Abstract* E = D->owner;
    for (u32 DI = 0; DI < net_Players_disconnected.size(); DI++)
    {
        if (net_Players_disconnected[DI] == C)
        {
            xr_delete(C);
            net_Players_disconnected.erase(net_Players_disconnected.begin() + DI);
            break;
        };
    };

    for (u32 I = 0; I < net_Players.size(); I++)
    {
        if (net_Players[I] == C)
        {
            {
                DelayedPacket pp;
                pp.SenderID = C->ID;

                xr_deque<DelayedPacket>::iterator it;
                do
                {
                    it = std::find(m_aDelayedPackets.begin(), m_aDelayedPackets.end(), pp);
                    if (it != m_aDelayedPackets.end())
                    {
                        m_aDelayedPackets.erase(it);
                        Msg("removing packet from delayed event storage");
                    }
                    else
                        break;
                } while (true);
            }

            if (!g_sv_Client_Reconnect_Time || !C->flags.bVerified)
            {
                xr_delete(C);
            }
            else
            {
                C->dwTime_LastUpdate = Device.dwTimeGlobal;
                net_Players_disconnected.push_back(C);
                ((xrClientData*)C)->Clear();
            };
            net_Players.erase(net_Players.begin() + I);
            break;
        };
    }

    csPlayers.Leave();
}

//--------------------------------------------------------------------
int g_Dump_Update_Write = 0;

#ifdef DEBUG
INT g_sv_SendUpdate = 0;
#endif

void xrServer::Update()
{
    // COOP: guests' packets change the world and run scripts (a guest leaving puts its items back into A-Life,
    // which calls Lua) - only on the main thread. Update itself also runs on a worker (seqFrameMT); there the
    // events wait for CLevel::OnFrame.
    if (Device.OnMainThread())
        ProceedCoopNetEvents();

    NET_Packet Packet;
    csPlayers.Enter();

    VERIFY(verify_entities());

    ProceedDelayedPackets();
    // game update
    game->ProcessDelayedEvent();
    game->Update();

    // spawn queue
    u32 svT = Device.TimerAsync();
    while (!(q_respawn.empty() || (svT < q_respawn.begin()->timestamp)))
    {
        // get
        svs_respawn R = *q_respawn.begin();
        q_respawn.erase(q_respawn.begin());

        //
        CSE_Abstract* E = ID_to_entity(R.phantom);
        E->Spawn_Write(Packet, FALSE);
        u16 ID;
        Packet.r_begin(ID);
        R_ASSERT(M_SPAWN == ID);
        ClientID clientID;
        clientID.set(0xffff);
        Process_spawn(Packet, clientID);
    }

    SendUpdatesToAll();

    if (game->sv_force_sync)
        Perform_game_export();

    VERIFY(verify_entities());
    //-----------------------------------------------------
    // Remove any of long time disconnected players
    for (u32 DI = 0; DI < net_Players_disconnected.size();)
    {
        IClient* CL = net_Players_disconnected[DI];
        if (CL->dwTime_LastUpdate + g_sv_Client_Reconnect_Time * 60000 < Device.dwTimeGlobal)
        {
            client_Destroy(CL);
            continue;
        }
        DI++;
    }

    csPlayers.Leave();
}

void xrServer::SendUpdatesToAll()
{
    m_iCurUpdatePacket = 0;
    NET_Packet* pCurUpdatePacket = &(m_aUpdatePackets[0]);
    pCurUpdatePacket->B.count = 0;
    u32 position;

    // COOP: remote guests get the world state 20x per second (not every frame), split over as many
    // ~1.2 KB packets as it takes (fits one UDP datagram, so a lost packet only loses its own entities)
    constexpr u32 COOP_UPDATE_INTERVAL_MS = 50;
    constexpr u32 COOP_UPDATE_PACKET_BYTES = 1200;
    static u32 coop_next_remote_update = 0;
    const bool coop_remote_tick = Device.dwTimeGlobal >= coop_next_remote_update;
    if (coop_remote_tick)
        coop_next_remote_update = Device.dwTimeGlobal + COOP_UPDATE_INTERVAL_MS;

    for (u32 client = 0; client < net_Players.size(); ++client)
    { // for each client
        // Initialize process and check for available bandwidth
        xrClientData* Client = (xrClientData*)net_Players[client];
        if (!Client->net_Ready)
            continue;
        if (false

#ifdef DEBUG
            && !g_sv_SendUpdate
#endif
        )
            continue;

        // Send relevant entities to client
        NET_Packet Packet;
        u16 PacketType = M_UPDATE;
        Packet.w_begin(PacketType);
        // GameUpdate
        game->net_Export_Update(Packet, Client->ID, Client->ID);
        game->net_Export_GameTime(Packet);

        if (Client->flags.bLocal) // this is server client;
        {
            SendTo(Client->ID, Packet, net_flags(FALSE, TRUE));
            continue;
        }

        // COOP remote guest: header (game update + time) repeated at the start of every packet
        {
            if (!coop_remote_tick)
                continue;
            // + the host's clock when these states were taken: the guest spaces NPC moves by it (CLevel::coop_import_entities)
            Packet.w_u32(Device.dwTimeGlobal);
            const u32 header = Packet.B.count;
            NET_Packet U;
            U.B.count = 0;
            U.w(Packet.B.data, header);
            u32 sent_packets = 0;
            NET_Packet tmpPacket;
            for (auto& it : entities)
            {
                CSE_Abstract& Test = *(it.second);
                if (0 == Test.owner || Test.owner == Client) // the guest is authoritative for its own entities
                    continue;
                if (!Test.net_Ready || Test.s_flags.is(M_SPAWN_OBJECT_PHANTOM) || !Test.Net_Relevant())
                    continue;

                tmpPacket.B.count = 0;
                tmpPacket.w_u16(Test.ID);
                tmpPacket.w_chunk_open8(position);
                Test.UPDATE_Write(tmpPacket);
                const u32 ObjectSize = u32(tmpPacket.w_tell() - position) - sizeof(u8);
                tmpPacket.w_chunk_close8(position);
                if (ObjectSize == 0)
                    continue;

                if (U.B.count + tmpPacket.B.count > COOP_UPDATE_PACKET_BYTES && U.B.count > header)
                {
                    SendTo(Client->ID, U, net_flags(FALSE, TRUE));
                    ++sent_packets;
                    U.B.count = 0;
                    U.w(Packet.B.data, header);
                }
                U.w(tmpPacket.B.data, tmpPacket.B.count);
            }
            if (U.B.count > header || sent_packets == 0)
                SendTo(Client->ID, U, net_flags(FALSE, TRUE));
            continue;
        }

        if (m_aUpdatePackets[0].B.count != 0) // not a first client in update cycle
        {
            m_aUpdatePackets[0].w_seek(0, Packet.B.data, Packet.B.count);
        }
        else
        {
            m_aUpdatePackets[0].w(Packet.B.data, Packet.B.count);

            if (g_Dump_Update_Write)
            {
                if (Client->ps)
                    Msg("---- UPDATE_Write to %s --- ", Client->ps->getName());
                else
                    Msg("---- UPDATE_Write to %s --- ", *(Client->name));
            }

            NET_Packet tmpPacket;

            xrS_entities::iterator I = entities.begin();
            xrS_entities::iterator E = entities.end();
            for (; I != E; ++I)
            { // all entities
                CSE_Abstract& Test = *(I->second);

                if (0 == Test.owner)
                    continue;
                if (!Test.net_Ready)
                    continue;
                if (Test.s_flags.is(M_SPAWN_OBJECT_PHANTOM))
                    continue; // Surely: phantom
                if (!Test.Net_Relevant())
                    continue;

                tmpPacket.B.count = 0;
                // write specific data
                {
                    tmpPacket.w_u16(Test.ID);
                    tmpPacket.w_chunk_open8(position);
                    Test.UPDATE_Write(tmpPacket);
                    u32 ObjectSize = u32(tmpPacket.w_tell() - position) - sizeof(u8);
                    tmpPacket.w_chunk_close8(position);

                    if (ObjectSize == 0)
                        continue;
#ifdef DEBUG
                    if (g_Dump_Update_Write)
                        Msg("* %s : %d", Test.name(), ObjectSize);
#endif

                    if (pCurUpdatePacket->B.count + tmpPacket.B.count >= NET_PacketSizeLimit)
                        continue; // пакет полон — остаток мира дойдёт в следующих кадрах
                    pCurUpdatePacket->w(tmpPacket.B.data, tmpPacket.B.count);
                } // all entities
            }
        }

        //.#ifdef DEBUG
        if (g_Dump_Update_Write)
            Msg("----------------------- ");
        //.#endif
        for (u32 p = 0; p <= m_iCurUpdatePacket; p++)
        {
            NET_Packet& ToSend = m_aUpdatePackets[p];
            if (ToSend.B.count > 2)
            {
                //.#ifdef DEBUG
                if (g_Dump_Update_Write && Client->ps != NULL)
                {
                    Msg("- Server Update[%d] to Client[%s]  : %d", *((u16*)ToSend.B.data), Client->ps->getName(), ToSend.B.count);
                }
                //.#endif

                SendTo(Client->ID, ToSend, net_flags(FALSE, TRUE));
            }
        }

    }; // for each client
#ifdef DEBUG
    g_sv_SendUpdate = 0;
#endif

    if (game->sv_force_sync)
        Perform_game_export();

    VERIFY(verify_entities());
}

xr_vector<shared_str> _tmp_log;
void console_log_cb(LPCSTR text) { _tmp_log.push_back(text); }

u32 xrServer::OnDelayedMessage(NET_Packet& P, ClientID sender) // Non-Zero means broadcasting with "flags" as returned
{
    u16 type;
    P.r_begin(type);

    csPlayers.Enter();

    VERIFY(verify_entities());
    xrClientData* CL = ID_to_client(sender);
    if (!CL) // co-op: the peer was refused or left before its request was handled
    {
        csPlayers.Leave();
        return 0;
    }

    switch (type)
    {
    case M_CLIENT_REQUEST_CONNECTION_DATA: {
        if (CL && !CL->flags.bLocal)
        {
            // удалённый клиент: репликация мира отложена до главного потока —
            // Spawn_Write Lua-сущностей с рабочего потока рушит LuaJIT
            m_coop_net_cs.Enter();
            // (security review 2026-12-09: one replication per request already waiting - repeats queued a whole-world
            // replication each)
            if (std::find(m_coop_pending_connects.begin(), m_coop_pending_connects.end(), sender) == m_coop_pending_connects.end())
                m_coop_pending_connects.push_back(sender);
            m_coop_net_cs.Leave();
        }
        else
            OnCL_Connected(CL);
    }
    break;
    }
    VERIFY(verify_entities());

    csPlayers.Leave();
    return 0;
}

extern float g_fCatchObjectTime;
// Co-op (2026-12-09 security review) -----------------------------------------------------------------------------
// The engine's message handlers below were written for the host's own game: nothing checked who sent a message, so
// any guest could save the game to any path, force loads, or crash the host with a host-only message. A guest's game
// only ever sends the types listed here; the host drops anything else from a guest. Every distinct type a guest sends
// is logged once per session, so a type this list forgot shows up in the log ("DROPPED") instead of failing silently.
// -coop_net_survey (tests only): log what would be dropped, drop nothing -- to check these lists against real play
bool coop_net_survey()
{
    static const bool on = !!strstr(Core.Params, "-coop_net_survey");
    return on;
}

static bool coop_guest_msg_ok(u16 type, xrClientData* CL)
{
    bool ok = false;
    switch (type)
    {
    case M_UPDATE:
    case M_EVENT:
    case M_EVENT_PACK:
    case M_CLIENTREADY:
    case M_CLIENT_REQUEST_CONNECTION_DATA:
    case M_CHANGE_LEVEL:
    case M_COOP_TRADE: ok = true; break;
    }
    static xr_set<u16> seen;
    if (seen.insert(type).second)
        Msg("%s COOP net: guest [%s] sends message type %u%s", ok ? "*" : "!", CL->name.c_str(), type,
            ok ? "" : coop_net_survey() ? " - would be DROPPED (survey: allowed)" : " - DROPPED (a guest never sends it)");
    return ok || coop_net_survey();
}

u32 xrServer::OnMessage(NET_Packet& P, ClientID sender) // Non-Zero means broadcasting with "flags" as returned
{
    u16 type;
    P.r_begin(type);

    csPlayers.Enter();

    VERIFY(verify_entities());
    xrClientData* CL = ID_to_client(sender);

    // Co-op: a message from a peer with no client record (refused, or already gone) is not handled at all -- the
    // handlers assume a client and crashed on it. A guest may only send what a guest's game sends.
    if (!CL || (!CL->flags.bLocal && !coop_guest_msg_ok(type, CL)))
    {
        csPlayers.Leave();
        return 0;
    }

    switch (type)
    {
    case M_UPDATE: {
        Process_update(P, sender); // No broadcast
        VERIFY(verify_entities());
    }
    break;
    case M_SPAWN: {
        if (CL->flags.bLocal)
            Process_spawn(P, sender);

        VERIFY(verify_entities());
    }
    break;
    case M_EVENT: {
        Process_event(P, sender);
        VERIFY(verify_entities());
    }
    break;
    case M_EVENT_PACK: {
        NET_Packet tmpP;
        while (!P.r_eof())
        {
            tmpP.B.count = P.r_u8();
            if (!tmpP.B.count) // an empty entry: r() would assert (co-op: a guest could crash the host with one byte)
                break;
            P.r(&tmpP.B.data, tmpP.B.count);
            if (P.r_overflow) // the entry runs past the message
                break;
            // a pack inside a pack: each level put 8 KB on the stack - deep enough, it ran out (security audit)
            if (tmpP.B.count >= 2 && *(const u16*)tmpP.B.data == M_EVENT_PACK)
                continue;

            OnMessage(tmpP, sender);
        }
    }
    break;
    case M_CLIENTREADY: {
        xrClientData* CL = ID_to_client(sender);
        if (CL)
        {
            CL->net_Ready = TRUE;
            CL->ps->DeathTime = Device.dwTimeGlobal;
            CL->ps->setName(CL->name.c_str());
        };
        game->signal_Syncronize();
        VERIFY(verify_entities());
    }
    break;
    case M_SWITCH_DISTANCE: {
        game->switch_distance(P, sender);
        VERIFY(verify_entities());
    }
    break;
    case M_CHANGE_LEVEL: {
        if (IClient* src = ID_to_client(sender); src && !src->flags.bLocal && !m_coop_main_thread_pass)
        {
            // guest-led level change: runs A-Life save scripts -> defer to the main thread (ProceedPendingConnects)
            NET_Packet copy = P;
            copy.r_pos = 0;
            m_coop_net_cs.Enter();
            if (coop_queue_add(sender.value()))
                m_coop_pending_main_msgs.emplace_back(sender, copy);
            m_coop_net_cs.Leave();
            Msg("* COOP: level change requested by guest [%s] - handled on the main thread", src->name.c_str());
            break;
        }
        if (game->change_level(P, sender))
        {
            SendBroadcast(BroadcastCID, P, net_flags(TRUE, TRUE));
        }
        VERIFY(verify_entities());
    }
    break;
    case M_COOP_TRADE: {
        // COOP: a guest's give/trade request. Moving items runs ownership events + A-Life -> main thread.
        if (CL && !CL->flags.bLocal && !m_coop_main_thread_pass)
        {
            NET_Packet copy = P;
            copy.r_pos = 0;
            m_coop_net_cs.Enter();
            if (coop_queue_add(sender.value()))
                m_coop_pending_main_msgs.emplace_back(sender, copy);
            m_coop_net_cs.Leave();
            break;
        }
        if (CL && CL->owner)
        {
            extern void coop_trade_host_receive(NET_Packet & P, u16 from_actor);
            coop_trade_host_receive(P, CL->owner->ID);
        }
    }
    break;
    case M_SAVE_GAME: {
        game->save_game(P, sender);
        VERIFY(verify_entities());
    }
    break;
    case M_LOAD_GAME: {
        game->load_game(P, sender);
        SendBroadcast(BroadcastCID, P, net_flags(TRUE, TRUE));
        VERIFY(verify_entities());
    }
    break;
    case M_RELOAD_GAME: {
        SendBroadcast(BroadcastCID, P, net_flags(TRUE, TRUE));
        VERIFY(verify_entities());
    }
    break;
    case M_SAVE_PACKET: {
        Process_save(P, sender);
        VERIFY(verify_entities());
    }
    break;
    case M_CLIENT_REQUEST_CONNECTION_DATA: {
        AddDelayedPacket(P, sender);
    }
    break;
    case M_CHANGE_LEVEL_GAME: {
        ClientID CID;
        CID.set(0xffffffff);
        SendBroadcast(CID, P, net_flags(TRUE, TRUE));
    }
    break;
    case M_CL_AUTH: {
        game->AddDelayedEvent(P, GAME_EVENT_PLAYER_AUTH, 0, sender);
    }
    break;
    case M_STATISTIC_UPDATE: {
        if (SV_Client)
            SendBroadcast(SV_Client->ID, P, net_flags(TRUE, TRUE));
        else
            SendBroadcast(BroadcastCID, P, net_flags(TRUE, TRUE));
    }
    break;
    case M_STATISTIC_UPDATE_RESPOND: {
        if (SV_Client)
            SendTo(SV_Client->ID, P, net_flags(TRUE, TRUE));
    }
    break;
    }

    VERIFY(verify_entities());

    csPlayers.Leave();

    return IPureServer::OnMessage(P, sender);
}

void xrServer::SendTo_LL(ClientID ID, void* data, u32 size, u32 dwFlags, u32 dwTimeout)
{
    IClient* pClient = ID_to_client(ID);
    if (!pClient)
        return;

    if (pClient->flags.bLocal)
    {
        // optimize local traffic
        Level().OnMessage(data, size);
    }
    else if (m_coop_net.Listening())
    {
        m_coop_net.SendPacket(ID.value(), data, size, (dwFlags & DPNSEND_GUARANTEED) != 0);
    }
    // else: COOP - a remote guest after the co-op port was closed (level unload in progress): nothing to send to
}

//------------------------------------------------------------------------------
// Кооп-транспорт: приём событий из сетевого потока и разбор на игровом
//------------------------------------------------------------------------------

void xrServer::net_OnPeerConnect(u32 peer_id, const char* name, const char* key)
{
    m_coop_net_cs.Enter();
    SCoopNetEvent& e = m_coop_net_events.emplace_back();
    e.type = SCoopNetEvent::eConnect;
    e.peer_id = peer_id;
    strcpy_s(e.name, name);
    strcpy_s(e.key, key ? key : "");
    m_coop_net_cs.Leave();
}

bool xrServer::coop_queue_add(u32 peer_id)
{
    u32& n = m_coop_queued[peer_id];
    if (n >= COOP_PEER_QUEUE_CAP)
    {
        m_coop_flooders.insert(peer_id);
        return false;
    }
    ++n;
    return true;
}

void xrServer::coop_queue_done(u32 peer_id)
{
    auto it = m_coop_queued.find(peer_id);
    if (it != m_coop_queued.end() && it->second && --it->second == 0)
        m_coop_queued.erase(it);
}

void xrServer::net_OnPeerPacket(u32 peer_id, const void* data, u32 size)
{
    m_coop_net_cs.Enter();
    if (!coop_queue_add(peer_id))
    {
        m_coop_net_cs.Leave();
        return;
    }
    SCoopNetEvent& e = m_coop_net_events.emplace_back();
    e.type = SCoopNetEvent::ePacket;
    e.peer_id = peer_id;
    e.name[0] = 0;
    e.P.construct(data, size);
    m_coop_net_cs.Leave();
}

void xrServer::net_OnPeerDisconnect(u32 peer_id)
{
    m_coop_net_cs.Enter();
    SCoopNetEvent& e = m_coop_net_events.emplace_back();
    e.type = SCoopNetEvent::eDisconnect;
    e.peer_id = peer_id;
    e.name[0] = 0;
    m_coop_net_cs.Leave();
}

void xrServer::ProceedPendingConnects()
{
    while (true)
    {
        m_coop_net_cs.Enter();
        if (m_coop_pending_connects.empty())
        {
            m_coop_net_cs.Leave();
            break;
        }
        ClientID cid = m_coop_pending_connects.back();
        m_coop_pending_connects.pop_back();
        m_coop_net_cs.Leave();

        if (IClient* CL = ID_to_client(cid))
        {
            Msg("* COOP: performing world replication for client [%u] on main thread", cid.value());
            OnCL_Connected(CL);
        }
    }

    while (true)
    {
        m_coop_net_cs.Enter();
        if (m_coop_pending_main_msgs.empty())
        {
            m_coop_net_cs.Leave();
            break;
        }
        auto msg = std::move(m_coop_pending_main_msgs.front());
        m_coop_pending_main_msgs.pop_front();
        coop_queue_done(msg.first.value());
        m_coop_net_cs.Leave();

        if (ID_to_client(msg.first))
        {
            m_coop_main_thread_pass = true;
            OnMessage(msg.second, msg.first);
            m_coop_main_thread_pass = false;
            coop_check_malformed(msg.second, msg.first.value());
        }
    }
}

// integrity: a guest message read past its end (truncated / malformed - another build or a bug). Its values came out as
// zeros. Logged; a guest that keeps sending them is dropped (it reconnects with a fresh world).
void xrServer::coop_check_malformed(NET_Packet& P, u32 peer_id)
{
    if (!P.r_overflow)
        return;
    u16 type = 0;
    memcpy(&type, P.B.data, sizeof(type));
    const u32 n = ++m_coop_bad_msgs[peer_id];
    u16 ev = 0xffff, dest = 0xffff; // M_EVENT: [u16 type][u32 time][u16 event][u16 destination]
    if (type == M_EVENT && P.B.count >= 10)
        memcpy(&ev, P.B.data + 6, 2), memcpy(&dest, P.B.data + 8, 2);
    Msg("! COOP: malformed message from peer [%u]: type %u (event %u to [%u]), %u bytes (%u so far)", peer_id, u32(type), u32(ev), u32(dest), P.B.count, n);
    if (n == 20)
    {
        Msg("! COOP: peer [%u] keeps sending malformed messages - dropping it", peer_id);
        m_coop_net.Kick(peer_id, 0);
    }
}

void xrServer::ProceedCoopNetEvents()
{
    while (true)
    {
        m_coop_net_cs.Enter();
        if (m_coop_net_events.empty())
        {
            m_coop_net_cs.Leave();
            break;
        }
        SCoopNetEvent e = std::move(m_coop_net_events.front());
        m_coop_net_events.pop_front();
        if (e.type == SCoopNetEvent::ePacket)
            coop_queue_done(e.peer_id);
        xr_set<u32> flooders;
        flooders.swap(m_coop_flooders);
        m_coop_net_cs.Leave();
        for (u32 f : flooders)
        {
            Msg("! COOP: peer [%u] sent more than %u messages at once - dropping it", f, COOP_PEER_QUEUE_CAP);
            m_coop_net.Kick(f, 0);
        }

        ClientID cid;
        cid.set(e.peer_id);
        switch (e.type)
        {
        case SCoopNetEvent::eConnect: {
            // COOP: the name is the guest's identity here - no two players with one name, and a claimed name only for its key
            bool in_use = false;
            coop_for_each_guest([&](CSE_Abstract*, LPCSTR n) { in_use = in_use || !xr_strcmp(n, e.name); });
            if (const u32 why = coop_names_claim(e.name, e.key, in_use))
            {
                Msg("! COOP: refused [%s]: %s", e.name, coop_kick_text(why));
                m_coop_net.Kick(e.peer_id, why);
                break;
            }
            {
                xr_vector<xr_string> online;
                coop_for_each_guest([&](CSE_Abstract*, LPCSTR n) { online.push_back(n); });
                coop_kit_id_assign(e.name, e.key, online); // its kit follows its key, not its name
            }
            SClientConnectData cl_data;
            cl_data.clientID = cid;
            strcpy_s(cl_data.name, e.name);
            cl_data.process_id = 0; // удалённый клиент — процесс не наш
            new_client(&cl_data);
        }
        break;
        case SCoopNetEvent::ePacket: {
            OnMessage(e.P, cid);
            coop_check_malformed(e.P, e.peer_id); // (a message deferred to the main thread is checked there)
        }
        break;
        case SCoopNetEvent::eDisconnect: {
            if (IClient* CL = ID_to_client(cid))
            {
                // COOP: the guest's actor and its items leave the world with the guest (otherwise a frozen
                // copy stays behind on the host, and a rejoin adds another one)
                xrClientData* D = static_cast<xrClientData*>(CL);
                if (CSE_Abstract* A = D->owner; A && A->ID_Parent == 0xffff && ID_to_entity(A->ID) == A)
                {
                    Msg("* COOP: guest [%s] left - removing its actor id[%u] and %u item(s)", CL->name.c_str(), A->ID, u32(A->children.size()));
                    extern void coop_kit_capture(CSE_Abstract * guest_actor, LPCSTR name);
                    coop_kit_capture(A, CL->name.c_str()); // recorded first: they come back when the guest does
                    D->owner = nullptr;
                    Perform_destroy(A, net_flags(TRUE, TRUE));
                }
                extern bool g_coop_guest_live;
                g_coop_guest_live = false;
                client_Destroy(CL);
            }
        }
        break;
        }
    }
}

//--------------------------------------------------------------------
CSE_Abstract* xrServer::entity_Create(LPCSTR name) { return F_entity_Create(name); }

void xrServer::entity_Destroy(CSE_Abstract*& P)
{
#ifdef DEBUG
    Msg("xrServer::entity_Destroy : [%d][%s][%s]", P->ID, P->name(), P->name_replace());
#endif
    R_ASSERT(P);
    entities.erase(P->ID);
    {
        extern xr_set<u16> g_coop_guest_owned; // COOP: freed IDs get reused by unrelated entities
        g_coop_guest_owned.erase(P->ID);
    }
    m_tID_Generator.vfFreeID(P->ID, Device.TimerAsync());

    if (P->owner && P->owner->owner == P)
        P->owner->owner = NULL;

    P->owner = NULL;
    if (!ai().get_alife() || !P->m_bALifeControl)
    {
        F_entity_Destroy(P);
    }
}

#ifdef DEBUG

static BOOL _ve_initialized = FALSE;
static BOOL _ve_use = TRUE;

bool xrServer::verify_entities() const
{
    if (!_ve_initialized)
    {
        _ve_initialized = TRUE;
        if (strstr(Core.Params, "-~ve"))
            _ve_use = FALSE;
    }
    if (!_ve_use)
        return true;

    xrS_entities::const_iterator I = entities.begin();
    xrS_entities::const_iterator E = entities.end();
    for (; I != E; ++I)
    {
        VERIFY2((*I).first != 0xffff, "SERVER : Invalid entity id as a map key - 0xffff");
        VERIFY2((*I).second, "SERVER : Null entity object in the map");
        VERIFY3((*I).first == (*I).second->ID, "SERVER : ID mismatch - map key doesn't correspond to the real entity ID", (*I).second->name_replace());
        verify_entity((*I).second);
    }
    return (true);
}

void xrServer::verify_entity(const CSE_Abstract* entity) const
{
    VERIFY(entity->m_wVersion != 0);
    if (entity->ID_Parent != 0xffff)
    {
        xrS_entities::const_iterator J = entities.find(entity->ID_Parent);
        VERIFY3(J != entities.end(), "SERVER : Cannot find parent in the map", entity->name_replace());
        VERIFY3((*J).second, "SERVER : Null entity object in the map", entity->name_replace());
        VERIFY3((*J).first == (*J).second->ID, "SERVER : ID mismatch - map key doesn't correspond to the real entity ID", (*J).second->name_replace());
        VERIFY3(std::find((*J).second->children.begin(), (*J).second->children.end(), entity->ID) != (*J).second->children.end(),
                "SERVER : Parent/Children relationship mismatch - Object has parent, but corresponding parent doesn't have children", (*J).second->name_replace());
    }

    xr_vector<u16>::const_iterator I = entity->children.begin();
    xr_vector<u16>::const_iterator E = entity->children.end();
    for (; I != E; ++I)
    {
        VERIFY3(*I != 0xffff, "SERVER : Invalid entity children id - 0xffff", entity->name_replace());
        xrS_entities::const_iterator J = entities.find(*I);
        VERIFY3(J != entities.end(), "SERVER : Cannot find children in the map", entity->name_replace());
        VERIFY3((*J).second, "SERVER : Null entity object in the map", entity->name_replace());
        VERIFY3((*J).first == (*J).second->ID, "SERVER : ID mismatch - map key doesn't correspond to the real entity ID", (*J).second->name_replace());
        VERIFY3((*J).second->ID_Parent == entity->ID, "SERVER : Parent/Children relationship mismatch - Object has children, but children doesn't have parent",
                (*J).second->name_replace());
    }
}

#endif // DEBUG

shared_str xrServer::level_name(const shared_str& server_options) const { return (game->level_name(server_options)); }

void xrServer::create_direct_client()
{
    SClientConnectData cl_data;
    cl_data.clientID.set(1);
    strcpy_s(cl_data.name, "single_player");
    cl_data.process_id = GetCurrentProcessId();

    new_client(&cl_data);
}

void xrServer::ProceedDelayedPackets()
{
    DelayedPackestCS.Enter();
    while (!m_aDelayedPackets.empty())
    {
        DelayedPacket& DPacket = *m_aDelayedPackets.begin();
        OnDelayedMessage(DPacket.Packet, DPacket.SenderID);
        //		OnMessage(DPacket.Packet, DPacket.SenderID);
        m_aDelayedPackets.pop_front();
    }
    DelayedPackestCS.Leave();
};

void xrServer::AddDelayedPacket(NET_Packet& Packet, ClientID Sender)
{
    DelayedPackestCS.Enter();

    DelayedPacket* NewPacket = &(m_aDelayedPackets.emplace_back());
    NewPacket->SenderID = Sender;
    CopyMemory(&(NewPacket->Packet), &Packet, sizeof(NET_Packet));

    DelayedPackestCS.Leave();
}
// COOP: the guest runs no scripts, so it never picks weather by itself. The host sends its current weather cycle
// and any running weather effect (blowout skies etc.) on every change and once a second, reliably; the guest applies
// whatever differs. Game time already travels in every M_UPDATE header.
// COOP: the weather cycle a sky frame comes from (Current[1], the frame the sky blends to, may be from the NEXT weather
// the host's weather script queued - level.set_weather_next; its fog etc. differed on the guest without it)
shared_str coop_env_cycle_of(CEnvironment& env, const CEnvDescriptor* d)
{
    if (d)
        for (auto& [name, vec] : env.WeatherCycles)
            for (const CEnvDescriptor* e : vec)
                if (e == d)
                    return name;
    return {};
}

void xrServer::coop_send_env()
{
    if (!g_pGamePersistent)
        return;
    CEnvironment& env = g_pGamePersistent->Environment();
    const shared_str& cycle = env.GetCycleName();
    if (cycle.empty())
        return;
    const bool wfx = env.IsWeatherFXPlaying();
    const shared_str fx = wfx ? env.GetWeather() : shared_str();

    const shared_str first = wfx ? shared_str() : coop_env_cycle_of(env, env.Current[0]);
    const shared_str next = wfx ? shared_str() : coop_env_cycle_of(env, env.Current[1]);
    static shared_str last_cycle, last_fx, last_next, last_first;
    static const CEnvDescriptor *last_d0 = nullptr, *last_d1 = nullptr;
    static float last_wind[2] = {-1.f, -1.f};
    static u32 next_send = 0;
    // a new sky frame (or new wind the weather script rolled for one) goes out at once too: the guest picks its next
    // frame by itself until the host's arrives
    const bool frames_changed = !wfx && (env.Current[0] != last_d0 || env.Current[1] != last_d1 ||
                                         (env.Current[0] && env.Current[0]->wind_velocity != last_wind[0]) || (env.Current[1] && env.Current[1]->wind_velocity != last_wind[1]));
    const bool changed = cycle != last_cycle || fx != last_fx || next != last_next || first != last_first || frames_changed;
    if (!changed && Device.dwTimeGlobal < next_send)
        return;

    NET_Packet P;
    P.w_begin(M_COOP_ENV);
    P.w_stringZ(cycle.size() ? cycle.c_str() : ""); // (an empty shared_str has no c_str)
    P.w_u8(wfx ? 1 : 0);
    if (wfx)
    {
        P.w_stringZ(fx.size() ? fx.c_str() : "");
        P.w_float(env.GetWeatherFXElapsed());
    }
    P.w_stringZ(first.size() ? first.c_str() : ""); // the weathers of the two sky frames the blend runs between (empty while an effect plays)
    P.w_stringZ(next.size() ? next.c_str() : "");
    // ... and what the weather script rolls per sky frame (dsh_cop_weather: random wind speed + direction, sun-ray
    // strength) - the guest runs no scripts, so it had no wind at all and other sun rays
    const bool frames = !wfx && env.Current[0] && env.Current[1];
    P.w_u8(frames ? 1 : 0);
    if (frames)
        for (const CEnvDescriptor* d : {env.Current[0], env.Current[1]})
        {
            P.w_float(d->wind_velocity);
            P.w_float(d->wind_direction);
            P.w_float(d->m_fSunShaftsIntensity);
        }

    if (!coop_send_to_guests(P))
        return;

    if (changed)
        Msg("* COOP: env -> guest: weather [%s] frames from [%s] -> [%s] wfx [%s]", cycle.c_str(), first.size() ? first.c_str() : "-", next.size() ? next.c_str() : "-", wfx ? fx.c_str() : "-");
    last_next = next;
    last_first = first;
    last_d0 = env.Current[0];
    last_d1 = env.Current[1];
    last_wind[0] = env.Current[0] ? env.Current[0]->wind_velocity : -1.f;
    last_wind[1] = env.Current[1] ? env.Current[1]->wind_velocity : -1.f;
    last_cycle = cycle;
    last_fx = fx;
    next_send = Device.dwTimeGlobal + 1000;
}

void xrServer::coop_for_each_guest(const std::function<void(CSE_Abstract*, LPCSTR)>& fn)
{
    csPlayers.Enter();
    for (u32 i = 0; i < net_Players.size(); ++i)
    {
        xrClientData* CL = (xrClientData*)net_Players[i];
        if (!CL->flags.bLocal && CL->owner && ID_to_entity(CL->owner->ID) == CL->owner)
            fn(CL->owner, CL->name.c_str());
    }
    csPlayers.Leave();
}

void xrServer::coop_kick_all(u32 why)
{
    csPlayers.Enter();
    for (u32 i = 0; i < net_Players.size(); ++i)
    {
        xrClientData* CL = (xrClientData*)net_Players[i];
        if (!CL->flags.bLocal)
        {
            Msg("* COOP: sending [%s] away (reason %u)", CL->name.c_str(), why);
            m_coop_net.Kick(CL->ID.value(), why);
        }
    }
    csPlayers.Leave();
}

xrClientData* xrServer::coop_client_of_actor(u16 actor_id)
{
    xrClientData* found = nullptr;
    csPlayers.Enter();
    for (u32 i = 0; i < net_Players.size() && !found; ++i)
    {
        xrClientData* CL = (xrClientData*)net_Players[i];
        if (!CL->flags.bLocal && CL->owner && CL->owner->ID == actor_id)
            found = CL;
    }
    csPlayers.Leave();
    return found;
}

bool xrServer::coop_send_to_actor(u16 actor_id, NET_Packet& P)
{
    bool sent = false;
    csPlayers.Enter();
    for (u32 i = 0; i < net_Players.size(); ++i)
    {
        xrClientData* CL = (xrClientData*)net_Players[i];
        if (CL->flags.bLocal || !CL->net_Ready || !CL->owner || CL->owner->ID != actor_id)
            continue;
        SendTo(CL->ID, P, net_flags(TRUE, TRUE));
        sent = true;
    }
    csPlayers.Leave();
    return sent;
}

bool xrServer::coop_send_to_guests(NET_Packet& P)
{
    bool sent = false;
    csPlayers.Enter();
    for (u32 i = 0; i < net_Players.size(); ++i)
    {
        xrClientData* CL = (xrClientData*)net_Players[i];
        if (CL->flags.bLocal || !CL->net_Ready)
            continue;
        SendTo(CL->ID, P, net_flags(TRUE, TRUE));
        sent = true;
    }
    csPlayers.Leave();
    return sent;
}
