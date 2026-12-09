// xrServer.h: interface for the xrServer class.
//
//////////////////////////////////////////////////////////////////////

#pragma once

#include "../xr_3da/NET_Server_Trash/net_server.h"
#include "../xr_3da/NET_Server_Trash/NET_ENet.h"
#include "game_sv_base.h"
#include "id_generator.h"

/*#ifdef DEBUG
//. #define SLOW_VERIFY_ENTITIES
#endif*/

class CSE_Abstract;

const u32 NET_Latency = 50; // time in (ms)

// t-defs
typedef xr_map<u16, CSE_Abstract*> xrS_entities;

class xrClientData : public IClient
{
public:
    CSE_Abstract* owner;
    BOOL net_Ready;
    BOOL net_Accepted;

    BOOL net_PassUpdates;
    u32 net_LastMoveUpdateTime;

    game_PlayerState* ps;

    xrClientData();
    virtual ~xrClientData();

    virtual void Clear();
};

// main
struct svs_respawn
{
    u32 timestamp;
    u16 phantom;
};
IC bool operator<(const svs_respawn& A, const svs_respawn& B) { return A.timestamp < B.timestamp; }

class xrServer : public IPureServer, public IXRNetServerSink
{
private:
    // Кооп-транспорт: колбэки приходят из сетевого потока и складываются в очередь,
    // разбираемую в Update() на игровом потоке.
    XRNetServer m_coop_net;
    struct SCoopNetEvent
    {
        enum EType : u8
        {
            eConnect,
            ePacket,
            eDisconnect
        };
        EType type;
        u32 peer_id;
        string64 name;
        string64 key; // name claim key (eConnect)
        NET_Packet P;
    };
    xrCriticalSection m_coop_net_cs;
    xr_deque<SCoopNetEvent> m_coop_net_events;
    xr_map<u32, u32> m_coop_bad_msgs; // integrity: malformed messages per guest peer
    // security review 2026-12-09: queued messages per peer (each holds a full packet buffer). A peer past the cap is
    // flooding - its extra messages are dropped and it is kicked on the main thread (m_coop_flooders).
    static constexpr u32 COOP_PEER_QUEUE_CAP = 2048;
    xr_map<u32, u32> m_coop_queued;
    xr_set<u32> m_coop_flooders;
    bool coop_queue_add(u32 peer_id); // under m_coop_net_cs: false = over the cap, drop it
    void coop_queue_done(u32 peer_id); // under m_coop_net_cs
    void coop_check_malformed(NET_Packet& P, u32 peer_id); // after a guest message was handled
public:
    void ProceedCoopNetEvents(); // main thread only (CLevel::OnFrame)
private:

    // Репликация мира новому клиенту трогает Lua-классы серверных сущностей —
    // выполнять её можно только на главном потоке (см. CLevel::OnFrame)
    xr_vector<ClientID> m_coop_pending_connects;
    // COOP: messages from a remote guest that run game scripts (level change -> A-Life autosave) must be handled on
    // the main thread, not the network/worker thread they arrive on
    xr_deque<std::pair<ClientID, NET_Packet>> m_coop_pending_main_msgs;
    bool m_coop_main_thread_pass = false;

public:
    void ProceedPendingConnects();
    // COOP: send the host's weather (cycle + running weather effect) to remote guests; main thread only
    void coop_send_env();
    // COOP: send a packet to every remote (guest) client that is in the game; false if there was none
    bool coop_send_to_guests(NET_Packet& P);
    // COOP: send a packet to the remote client that plays this actor; false if none
    bool coop_send_to_actor(u16 actor_id, NET_Packet& P);
    // COOP: call fn(actor entity, client name) for every remote guest that has an actor
    void coop_for_each_guest(const std::function<void(CSE_Abstract*, LPCSTR)>& fn);
    void coop_kick_all(u32 why); // every remote player, with a reason it shows (ECoopKick)
    // COOP: the remote client that plays this actor (nullptr if none)
    xrClientData* coop_client_of_actor(u16 actor_id);

private:

public:
    virtual void net_OnPeerConnect(u32 peer_id, const char* name, const char* key);
    virtual void net_OnPeerPacket(u32 peer_id, const void* data, u32 size);
    virtual void net_OnPeerDisconnect(u32 peer_id);

private:
    xrS_entities entities;
    xr_multiset<svs_respawn> q_respawn;

    u16 m_iCurUpdatePacket;
    xr_vector<NET_Packet> m_aUpdatePackets;

    struct DelayedPacket
    {
        ClientID SenderID;
        NET_Packet Packet;
        bool operator==(const DelayedPacket& other) { return SenderID == other.SenderID; }
    };

    xrCriticalSection DelayedPackestCS;
    xr_deque<DelayedPacket> m_aDelayedPackets;

    void ProceedDelayedPackets();
    void AddDelayedPacket(NET_Packet& Packet, ClientID Sender);
    u32 OnDelayedMessage(NET_Packet& P, ClientID sender); // Non-Zero means broadcasting with "flags" as returned

    void SendUpdatesToAll();

private:
    typedef CID_Generator<u32, // time identifier type
                          u8, // compressed id type
                          u16, // id type
                          u8, // block id type
                          u16, // chunk id type
                          0, // min value
                          u16(-2), // max value
                          256, // block size
                          u16(-1) // invalid id
                          >
        id_generator_type;

private:
    id_generator_type m_tID_Generator;

public:
    game_sv_GameState* game{};

    void Export_game_type(IClient* CL);
    void Perform_game_export();
    BOOL PerformRP(CSE_Abstract* E);

    IC void clear_ids() { m_tID_Generator = id_generator_type(); }
    IC u16 PerformIDgen(u16 ID) { return (m_tID_Generator.tfGetID(ID)); }
    IC void FreeID(u16 ID, u32 time) { return (m_tID_Generator.vfFreeID(ID, time)); }

    void Perform_connect_spawn(CSE_Abstract* E, xrClientData* to, NET_Packet& P);
    void Perform_transfer(NET_Packet& PR, NET_Packet& PT, CSE_Abstract* what, CSE_Abstract* from, CSE_Abstract* to);
    void Perform_reject(CSE_Abstract* what, CSE_Abstract* from, int delta);
    void Perform_destroy(CSE_Abstract* tpSE_Abstract, u32 mode);

    CSE_Abstract* Process_spawn(NET_Packet& P, ClientID sender, BOOL bSpawnWithClientsMainEntityAsParent = FALSE, CSE_Abstract* tpExistedEntity = 0);
    void Process_update(NET_Packet& P, ClientID sender);
    void Process_save(NET_Packet& P, ClientID sender);
    void Process_event(NET_Packet& P, ClientID sender);
    void Process_event_ownership(NET_Packet& P, ClientID sender, u32 time, u16 ID, BOOL bForced = FALSE);
    bool coop_guest_event_ok(NET_Packet& P, ClientID sender, u16 type, u16 destination); // co-op: may this guest send it?
    bool Process_event_reject(NET_Packet& P, const ClientID sender, const u32 time, const u16 id_parent, const u16 id_entity, bool send_message = true);
    void Process_event_destroy(NET_Packet& P, ClientID sender, u32 time, u16 ID, NET_Packet* pEPack);

    xrClientData* SelectBestClientToMigrateTo(CSE_Abstract* E, BOOL bForceAnother = FALSE);
    void SendConnectResult(IClient* CL, u8 res, u8 res1, const char* ResultStr);

    void AttachNewClient(IClient* CL);
    void spawn_coop_actor(IClient* CL);
    // COOP: close the co-op port at the start of a level unload, so a guest cannot join a server that is going away
    void coop_stop_listening() { m_coop_net.Stop(); }
    virtual void OnBuildVersionRespond(IClient* CL, NET_Packet& P);

protected:
    virtual IClient* new_client(SClientConnectData* cl_data);

    virtual void Check_BuildVersion_Success(IClient* CL);

    void SendConnectionData(IClient* CL);

public:
    // constr / destr
    xrServer();
    virtual ~xrServer();

    // extended functionality
    virtual u32 OnMessage(NET_Packet& P, ClientID sender); // Non-Zero means broadcasting with "flags" as returned
    virtual void OnCL_Connected(IClient* CL);
    virtual void SendTo_LL(ClientID ID, void* data, u32 size, u32 dwFlags = DPNSEND_GUARANTEED, u32 dwTimeout = 0);

    virtual IClient* client_Create(); // create client info
    virtual IClient* client_Find_Get(ClientID ID); // Find earlier disconnected client
    virtual void client_Destroy(IClient* C); // destroy client info

    // utilities
    CSE_Abstract* entity_Create(LPCSTR name);
    void entity_Destroy(CSE_Abstract*& P);

    xrClientData* ID_to_client(ClientID ID, bool ScanAll = false) { return (xrClientData*)(IPureServer::ID_to_client(ID, ScanAll)); }
    CSE_Abstract* ID_to_entity(u16 ID);

    // main
    virtual EConnect Connect(shared_str& session_name);
    virtual void Disconnect();
    virtual void Update();

    void SLS_Default();
    void SLS_Clear();
    void SLS_Save(IWriter& fs);

    shared_str level_name(const shared_str& server_options) const;

    void create_direct_client();

public:
    xr_string ent_name_safe(u16 eid);

#ifdef DEBUG
    bool verify_entities() const;
    void verify_entity(const CSE_Abstract* entity) const;
#endif
};
