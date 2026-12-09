#include "stdafx.h"
#include "NET_Steam.h"

#include <winsock2.h>
#include <ws2tcpip.h>
#include <thread>
#include <atomic>
#include <map>
#pragma comment(lib, "ws2_32.lib")

// Steam's flat C API (steam_api_flat.h), declared here: only these calls are used, from steam_api64.dll loaded at run time
namespace
{
#pragma pack(push, 8)
struct SNIdentity // SteamNetworkingIdentity
{
    int type;
    int size;
    union
    {
        u64 id64;
        char reserved[128];
    };
};
struct SNMessage // SteamNetworkingMessage_t (the leading fields)
{
    void* data;
    int size;
    u32 conn;
    SNIdentity peer;
};
struct CallbackMsg // CallbackMsg_t
{
    int user;
    int id;
    u8* param;
    int param_size;
};
#pragma pack(pop)
static_assert(sizeof(SNIdentity) == 136, "SteamNetworkingIdentity layout");
static_assert(offsetof(SNMessage, peer) == 16, "SteamNetworkingMessage_t layout");

constexpr int kCbSessionRequest = 1251; // SteamNetworkingMessagesSessionRequest_t
constexpr int kCbSessionFailed = 1252; // SteamNetworkingMessagesSessionFailed_t
constexpr int kCbJoinRequested = 337; // GameRichPresenceJoinRequested_t: "Join Game" / an accepted invite in Steam
constexpr int kSendFlags = 1 /*NoNagle*/ | 32 /*AutoRestartBrokenSession*/; // unreliable: ENet does its own resends
constexpr int kChannel = 0;

struct SteamApi
{
    HMODULE dll{};
    int(__cdecl* InitFlat)(char* err1024){};
    bool(__cdecl* Init)(){};
    void(__cdecl* Shutdown)(){};
    void(__cdecl* ManualDispatch_Init)(){};
    int(__cdecl* GetHSteamPipe)(){};
    void(__cdecl* ManualDispatch_RunFrame)(int){};
    bool(__cdecl* ManualDispatch_GetNextCallback)(int, CallbackMsg*){};
    void(__cdecl* ManualDispatch_FreeLastCallback)(int){};
    void*(__cdecl* Messages)(){};
    void*(__cdecl* Utils)(){};
    void*(__cdecl* User)(){};
    void*(__cdecl* Friends)(){};
    bool(__cdecl* SetRichPresence)(void*, const char*, const char*){};
    int(__cdecl* SendMessageToUser)(void*, const SNIdentity*, const void*, u32, int, int){};
    int(__cdecl* ReceiveMessagesOnChannel)(void*, int, SNMessage**, int){};
    bool(__cdecl* AcceptSessionWithUser)(void*, const SNIdentity*){};
    bool(__cdecl* CloseSessionWithUser)(void*, const SNIdentity*){};
    void(__cdecl* InitRelayNetworkAccess)(void*){};
    u64(__cdecl* GetSteamID)(void*){};
    void(__cdecl* MessageRelease)(SNMessage*){};
    void(__cdecl* IdentitySetSteamID64)(SNIdentity*, u64){};
    u64(__cdecl* IdentityGetSteamID64)(const SNIdentity*){};

    bool load()
    {
        if (dll)
            return true;
        string_path path;
        GetModuleFileName(nullptr, path, sizeof(path));
        if (char* sl = strrchr(path, '\\'))
            *(sl + 1) = 0;
        xr_strcat(path, "steam_api64.dll");
        HMODULE h = LoadLibrary(path);
        if (!h)
            return false;
#define XRS_GET(field, name) *(FARPROC*)&field = GetProcAddress(h, name)
        XRS_GET(InitFlat, "SteamAPI_InitFlat");
        XRS_GET(Init, "SteamAPI_Init");
        XRS_GET(Shutdown, "SteamAPI_Shutdown");
        XRS_GET(ManualDispatch_Init, "SteamAPI_ManualDispatch_Init");
        XRS_GET(GetHSteamPipe, "SteamAPI_GetHSteamPipe");
        XRS_GET(ManualDispatch_RunFrame, "SteamAPI_ManualDispatch_RunFrame");
        XRS_GET(ManualDispatch_GetNextCallback, "SteamAPI_ManualDispatch_GetNextCallback");
        XRS_GET(ManualDispatch_FreeLastCallback, "SteamAPI_ManualDispatch_FreeLastCallback");
        XRS_GET(Messages, "SteamAPI_SteamNetworkingMessages_SteamAPI_v002");
        XRS_GET(Utils, "SteamAPI_SteamNetworkingUtils_SteamAPI_v004");
        XRS_GET(User, "SteamAPI_SteamUser_v023");
        XRS_GET(Friends, "SteamAPI_SteamFriends_v018");
        XRS_GET(SetRichPresence, "SteamAPI_ISteamFriends_SetRichPresence");
        XRS_GET(SendMessageToUser, "SteamAPI_ISteamNetworkingMessages_SendMessageToUser");
        XRS_GET(ReceiveMessagesOnChannel, "SteamAPI_ISteamNetworkingMessages_ReceiveMessagesOnChannel");
        XRS_GET(AcceptSessionWithUser, "SteamAPI_ISteamNetworkingMessages_AcceptSessionWithUser");
        XRS_GET(CloseSessionWithUser, "SteamAPI_ISteamNetworkingMessages_CloseSessionWithUser");
        XRS_GET(InitRelayNetworkAccess, "SteamAPI_ISteamNetworkingUtils_InitRelayNetworkAccess");
        XRS_GET(GetSteamID, "SteamAPI_ISteamUser_GetSteamID");
        XRS_GET(MessageRelease, "SteamAPI_SteamNetworkingMessage_t_Release");
        XRS_GET(IdentitySetSteamID64, "SteamAPI_SteamNetworkingIdentity_SetSteamID64");
        XRS_GET(IdentityGetSteamID64, "SteamAPI_SteamNetworkingIdentity_GetSteamID64");
#undef XRS_GET
        if (!(InitFlat || Init) || !Shutdown || !ManualDispatch_Init || !GetHSteamPipe || !ManualDispatch_RunFrame || !ManualDispatch_GetNextCallback ||
            !ManualDispatch_FreeLastCallback || !Messages || !Utils || !User || !SendMessageToUser || !ReceiveMessagesOnChannel || !AcceptSessionWithUser ||
            !CloseSessionWithUser || !InitRelayNetworkAccess || !GetSteamID || !Friends || !SetRichPresence || !MessageRelease || !IdentitySetSteamID64 || !IdentityGetSteamID64)
        {
            Msg("! STEAM: steam_api64.dll is too old (a call is missing)");
            FreeLibrary(h);
            ZeroMemory(this, sizeof(*this));
            return false;
        }
        dll = h;
        return true;
    }
};

SteamApi g_api;
u32 g_appid = 0; // Steam running under this app id
u64 g_my_id = 0;
string512 g_error = "";

struct GameId
{
    u32 appid;
    const char* name;
};
// the STALKER games on Steam, tried in this order when hosting; Spacewar (Valve's free test app, everyone has it) last
const GameId kGames[] = {{4500, "S.T.A.L.K.E.R.: Shadow of Chernobyl"},
                         {20510, "S.T.A.L.K.E.R.: Clear Sky"},
                         {41700, "S.T.A.L.K.E.R.: Call of Pripyat"},
                         {1643320, "S.T.A.L.K.E.R. 2: Heart of Chornobyl"},
                         {480, "Spacewar"}};

bool try_init(u32 appid, string512& why)
{
    string32 id;
    xr_sprintf(id, "%u", appid);
    SetEnvironmentVariable("SteamAppId", id);
    SetEnvironmentVariable("SteamGameId", id);
    char err[1024] = "";
    bool ok;
    if (g_api.InitFlat)
        ok = g_api.InitFlat(err) == 0;
    else
        ok = g_api.Init();
    if (!ok)
    {
        xr_strcpy(why, err[0] ? err : "SteamAPI_Init failed");
        Msg("- STEAM: can't start as app [%u]: %s", appid, why);
        return false;
    }
    g_api.ManualDispatch_Init();
    g_appid = appid;
    g_my_id = g_api.GetSteamID(g_api.User());
    g_api.InitRelayNetworkAccess(g_api.Utils());
    Msg("* STEAM: running as [%s] (app %u), id [%llu]", xrsteam_game_name(appid), appid, g_my_id);
    return true;
}

void start_pump();

// -coop_steam_fake (tests on one PC: Steam won't connect an account to itself): the "Steam" hop is a UDP datagram on
// 127.0.0.1 (the host's at kFakeHostPort) with the sender's id in front; everything else runs as with Steam
bool g_fake = false;
constexpr u16 kFakeHostPort = 27900;

// the bridge: Steam messages <-> local UDP datagrams to/from the ENet side
struct Bridge
{
    std::atomic<int> mode{0}; // 0: only Steam's callbacks (the menu: "Join Game" requests); 1 host; 2 guest
    bool host = false;
    u16 server_port = 0; // host: the ENet server
    u64 host_id = 0; // guest: the host
    SOCKET guest_sock = INVALID_SOCKET; // guest: the ENet client talks to this
    sockaddr_in guest_client{}; // guest: where the ENet client is (learned from its first datagram)
    bool guest_client_known = false;
    std::map<u64, SOCKET> peers; // host: one local socket per Steam peer (the ENet server sees each as its own address)
    std::map<u64, u64> peer_heard; // host: when each peer was last heard from, as a running count of datagrams (not time)
    u64 heard_count{};
    std::thread worker;
    std::atomic<bool> stop{false};
    SOCKET fake_sock = INVALID_SOCKET; // -coop_steam_fake: the stand-in for Steam
    std::map<u64, sockaddr_in> fake_peers;
    xrCriticalSection join_cs;
    xr_string join_request; // a "Join Game" click / accepted invite: the host's join code

    SNIdentity ident(u64 id) const
    {
        SNIdentity i{};
        g_api.IdentitySetSteamID64(&i, id);
        return i;
    }

    static SOCKET local_socket()
    {
        SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        if (s == INVALID_SOCKET)
            return s;
        sockaddr_in a{};
        a.sin_family = AF_INET;
        a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        a.sin_port = 0;
        u_long nb = 1;
        int big = 1 << 20;
        if (bind(s, (sockaddr*)&a, sizeof(a)) != 0 || ioctlsocket(s, FIONBIO, &nb) != 0)
        {
            closesocket(s);
            return INVALID_SOCKET;
        }
        setsockopt(s, SOL_SOCKET, SO_RCVBUF, (const char*)&big, sizeof(big));
        setsockopt(s, SOL_SOCKET, SO_SNDBUF, (const char*)&big, sizeof(big));
        return s;
    }

    SOCKET peer_socket(u64 id)
    {
        auto it = peers.find(id);
        if (it != peers.end())
            return it->second;
        if (peers.size() >= 8)
        {
            // security review 2026-12-09: peers were never let go unless Steam reported a failed session - eight Steam
            // ids that came and went and nobody else could join through Steam. The ENet server has only four player
            // slots, so with eight bridges at least four are dead: the one heard from least recently goes.
            u64 quiet = 0, least = ~0ull;
            for (auto& [pid, heard] : peer_heard)
                if (heard < least)
                    least = heard, quiet = pid;
            if (!quiet)
                return INVALID_SOCKET;
            Msg("* STEAM: every bridge in use - letting go of the quietest peer [%llu]", quiet);
            drop_peer(quiet);
        }
        SOCKET s = local_socket();
        if (s == INVALID_SOCKET)
            return s;
        sockaddr_in srv{};
        srv.sin_family = AF_INET;
        srv.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        srv.sin_port = htons(server_port);
        connect(s, (sockaddr*)&srv, sizeof(srv)); // a UDP "connect": send() goes to the server, only its datagrams come back
        peers[id] = s;
        Msg("* STEAM: player [%llu] connected through Steam", id);
        return s;
    }

    void drop_peer(u64 id)
    {
        auto it = peers.find(id);
        if (it == peers.end())
            return;
        closesocket(it->second);
        peers.erase(it);
        peer_heard.erase(id);
    }

    void callbacks(int pipe)
    {
        if (g_fake)
            return;
        g_api.ManualDispatch_RunFrame(pipe);
        CallbackMsg cb;
        while (g_api.ManualDispatch_GetNextCallback(pipe, &cb))
        {
            if (cb.id == kCbSessionRequest && cb.param)
            {
                const SNIdentity* who = (const SNIdentity*)cb.param;
                const u64 id = g_api.IdentityGetSteamID64(who);
                // the host takes anyone (the co-op handshake checks password, build and files); a guest only its host
                if (host || id == host_id)
                    g_api.AcceptSessionWithUser(g_api.Messages(), who);
                else
                    Msg("- STEAM: ignored a connection from [%llu] (not the host)", id);
            }
            else if (cb.id == kCbJoinRequested && cb.param && cb.param_size >= 8 + 1)
            {
                // GameRichPresenceJoinRequested_t: CSteamID friend (8), char connect[256]
                string256 code;
                strncpy_s(code, (const char*)cb.param + 8, _TRUNCATE);
                Msg("* STEAM: Steam asks to join [%s]", code);
                join_cs.Enter();
                join_request = code;
                join_cs.Leave();
            }
            else if (cb.id == kCbSessionFailed && cb.param)
            {
                // SteamNetworkingMessagesSessionFailed_t = SteamNetConnectionInfo_t: identity (136), user data (8), listen
                // socket (4), remote address (18), pad (2), 2 POP ids (8), state (4) @176, end reason (4) @180, debug text @184
                const u64 id = g_api.IdentityGetSteamID64((const SNIdentity*)cb.param);
                string128 dbg = "";
                if (cb.param_size >= 184 + 128)
                    strncpy_s(dbg, (const char*)cb.param + 184, _TRUNCATE);
                Msg("- STEAM: the Steam connection with [%llu] failed (reason %d: %s)", id, cb.param_size >= 184 ? *(const int*)(cb.param + 180) : 0, dbg);
                if (host)
                    drop_peer(id);
            }
            g_api.ManualDispatch_FreeLastCallback(pipe);
        }
    }

    // a datagram from the other side (Steam or the stand-in) -> the local ENet end
    void from_remote(u64 id, const void* data, int size)
    {
        if (host)
        {
            SOCKET s = peer_socket(id);
            if (s != INVALID_SOCKET)
                peer_heard[id] = ++heard_count;
            if (s != INVALID_SOCKET)
                send(s, (const char*)data, size, 0);
        }
        else if (id == host_id && guest_client_known)
            sendto(guest_sock, (const char*)data, size, 0, (sockaddr*)&guest_client, sizeof(guest_client));
    }

    void to_remote(void* msgs, u64 id, const char* data, int size)
    {
        if (!g_fake)
        {
            const SNIdentity to = ident(id);
            g_api.SendMessageToUser(msgs, &to, data, (u32)size, kSendFlags, kChannel);
            return;
        }
        static char out[65536 + 8];
        if (size > 65536)
            return;
        memcpy(out, &g_my_id, 8);
        memcpy(out + 8, data, size);
        sockaddr_in a{};
        if (host)
        {
            auto it = fake_peers.find(id);
            if (it == fake_peers.end())
                return;
            a = it->second;
        }
        else
        {
            a.sin_family = AF_INET;
            a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
            a.sin_port = htons(kFakeHostPort);
        }
        sendto(fake_sock, out, size + 8, 0, (sockaddr*)&a, sizeof(a));
    }

    void loop()
    {
        const int pipe = g_fake ? 0 : g_api.GetHSteamPipe();
        void* msgs = g_fake ? nullptr : g_api.Messages();
        static char buf[65536 + 8];
        while (!stop.load())
        {
            callbacks(pipe);
            if (mode.load() == 0)
            {
                Sleep(20);
                continue;
            }

            // remote -> local
            if (!g_fake)
            {
                SNMessage* in[64];
                for (int n; (n = g_api.ReceiveMessagesOnChannel(msgs, kChannel, in, 64)) > 0;)
                    for (int i = 0; i < n; ++i)
                    {
                        from_remote(g_api.IdentityGetSteamID64(&in[i]->peer), in[i]->data, in[i]->size);
                        g_api.MessageRelease(in[i]);
                    }
            }

            // local -> remote (waits up to 1 ms for a datagram)
            fd_set rd;
            FD_ZERO(&rd);
            if (host)
                for (auto& p : peers)
                    FD_SET(p.second, &rd);
            else
                FD_SET(guest_sock, &rd);
            if (fake_sock != INVALID_SOCKET)
                FD_SET(fake_sock, &rd);
            timeval tv{0, 1000};
            if (rd.fd_count == 0)
            {
                Sleep(1);
                continue;
            }
            if (select(0, &rd, nullptr, nullptr, &tv) <= 0)
                continue;
            if (fake_sock != INVALID_SOCKET && FD_ISSET(fake_sock, &rd))
            {
                sockaddr_in from{};
                int from_len = sizeof(from);
                for (int len; (len = recvfrom(fake_sock, buf, sizeof(buf), 0, (sockaddr*)&from, &from_len)) > 8; from_len = sizeof(from))
                {
                    u64 id;
                    memcpy(&id, buf, 8);
                    if (host)
                        fake_peers[id] = from;
                    from_remote(id, buf + 8, len - 8);
                }
            }
            if (host)
            {
                for (auto& p : peers)
                {
                    if (!FD_ISSET(p.second, &rd))
                        continue;
                    for (int len; (len = recv(p.second, buf, 65536, 0)) > 0;)
                        to_remote(msgs, p.first, buf, len);
                }
            }
            else if (FD_ISSET(guest_sock, &rd))
            {
                sockaddr_in from{};
                int from_len = sizeof(from);
                for (int len; (len = recvfrom(guest_sock, buf, 65536, 0, (sockaddr*)&from, &from_len)) > 0; from_len = sizeof(from))
                {
                    guest_client = from;
                    guest_client_known = true;
                    to_remote(msgs, host_id, buf, len);
                }
            }
        }
    }
};

Bridge* g_bridge = nullptr;
bool g_wsa = false;

SOCKET fake_socket(u16 port)
{
    SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    a.sin_port = htons(port);
    u_long nb = 1;
    if (s == INVALID_SOCKET || bind(s, (sockaddr*)&a, sizeof(a)) != 0 || ioctlsocket(s, FIONBIO, &nb) != 0)
    {
        if (s != INVALID_SOCKET)
            closesocket(s);
        return INVALID_SOCKET;
    }
    return s;
}

void start_pump()
{
    g_bridge = new Bridge();
    g_bridge->worker = std::thread([] { g_bridge->loop(); });
}

void shutdown_all()
{
    if (g_bridge)
    {
        g_bridge->stop.store(true);
        if (g_bridge->worker.joinable())
            g_bridge->worker.join();
        if (g_bridge->host_id && !g_fake)
        {
            const SNIdentity i = g_bridge->ident(g_bridge->host_id);
            g_api.CloseSessionWithUser(g_api.Messages(), &i);
        }
        for (auto& p : g_bridge->peers)
        {
            if (!g_fake)
            {
                const SNIdentity i = g_bridge->ident(p.first);
                g_api.CloseSessionWithUser(g_api.Messages(), &i);
            }
            closesocket(p.second);
        }
        if (g_bridge->guest_sock != INVALID_SOCKET)
            closesocket(g_bridge->guest_sock);
        if (g_bridge->fake_sock != INVALID_SOCKET)
            closesocket(g_bridge->fake_sock);
        delete g_bridge;
        g_bridge = nullptr;
    }
    if (g_appid)
    {
        if (!g_fake)
            g_api.Shutdown();
        g_appid = 0;
    }
}

bool wsa()
{
    if (!g_wsa)
    {
        WSADATA d;
        g_wsa = WSAStartup(MAKEWORD(2, 2), &d) == 0;
    }
    return g_wsa;
}
} // namespace

bool xrsteam_parse_code(const char* code, u32& appid, u64& host_id)
{
    appid = 0;
    host_id = 0;
    if (!code)
        return false;
    while (*code == ' ')
        ++code;
    if (_strnicmp(code, "steam:", 6))
        return false;
    unsigned long long id = 0;
    if (sscanf(code + 6, "%u:%llu", &appid, &id) != 2 || !appid || !id)
        return false;
    host_id = id;
    return true;
}

const char* xrsteam_game_name(u32 appid)
{
    for (const GameId& g : kGames)
        if (g.appid == appid)
            return g.name;
    static string32 s;
    xr_sprintf(s, "Steam app %u", appid);
    return s;
}

const char* xrsteam_last_error() { return g_error; }

const char* xrsteam_init(u32 appid)
{
    g_error[0] = 0;
    if (g_appid && (!appid || appid == g_appid))
        return "";
    if (g_appid) // another game's code: start again under that one
        shutdown_all();
    if (strstr(Core.Params, "-coop_steam_fake"))
    {
        g_fake = true;
        g_appid = appid ? appid : 480;
        g_my_id = strstr(Core.Params, "-coop_listen") ? 1 : 2; // the host's code: steam:<app>:1; a guest keeps its id when it rejoins, as with Steam
        Msg("* STEAM: test stand-in for Steam (no Steam), app %u, id [%llu]", g_appid, g_my_id);
        start_pump();
        return "";
    }
    if (!g_api.load())
    {
        xr_strcpy(g_error, "steam_api64.dll is missing next to the game's exe");
        return g_error;
    }
    static bool at_exit = false;
    if (!at_exit)
    {
        at_exit = true;
        atexit(shutdown_all);
    }
    string512 why = "";
    if (appid)
    {
        if (try_init(appid, why))
        {
            start_pump();
            return "";
        }
        xr_sprintf(g_error, "Steam could not start as %s (do you own it on Steam, and is Steam running?) - %s", xrsteam_game_name(appid), why);
        return g_error;
    }
    for (const GameId& g : kGames)
        if (try_init(g.appid, why))
        {
            start_pump();
            return "";
        }
    xr_sprintf(g_error, "Steam could not start (is Steam running?) - %s", why);
    return g_error;
}

u32 xrsteam_appid() { return g_appid; }
u64 xrsteam_my_id() { return g_my_id; }

bool xrsteam_start_host(u32 appid, u16 server_port)
{
    if (g_bridge && g_bridge->mode.load())
        return g_bridge->host;
    if (*xrsteam_init(appid) || !wsa())
    {
        Msg("! STEAM: no Steam join: %s", g_error);
        return false;
    }
    g_bridge->host = true;
    g_bridge->server_port = server_port;
    if (g_fake && (g_bridge->fake_sock = fake_socket(kFakeHostPort)) == INVALID_SOCKET)
    {
        Msg("! STEAM: test stand-in: port %u is taken", kFakeHostPort);
        return false;
    }
    g_bridge->mode.store(1);
    // friends see "Join Game" on us in Steam, and can be invited from the friends list
    string64 code;
    xr_sprintf(code, "steam:%u:%llu", g_appid, g_my_id);
    if (!g_fake)
    {
        g_api.SetRichPresence(g_api.Friends(), "connect", code);
        g_api.SetRichPresence(g_api.Friends(), "status", "Hosting OGSR Gunslinger co-op");
    }
    Msg("* STEAM: hosting through Steam, join code [%s]", code);
    return true;
}

const char* xrsteam_take_join_request()
{
    static xr_string s;
    s.clear();
    if (!g_bridge)
        return "";
    g_bridge->join_cs.Enter();
    s.swap(g_bridge->join_request);
    g_bridge->join_cs.Leave();
    return s.c_str();
}

u16 xrsteam_start_guest(u32 appid, u64 host_id)
{
    static u16 port = 0;
    if (g_bridge && g_bridge->mode.load())
        return port;
    if (*xrsteam_init(appid))
        return 0;
    if (!wsa())
    {
        xr_strcpy(g_error, "network sockets unavailable");
        return 0;
    }
    SOCKET s = Bridge::local_socket();
    sockaddr_in a{};
    int len = sizeof(a);
    if (s == INVALID_SOCKET || getsockname(s, (sockaddr*)&a, &len) != 0)
    {
        if (s != INVALID_SOCKET)
            closesocket(s);
        xr_strcpy(g_error, "no local port for the Steam connection");
        return 0;
    }
    port = ntohs(a.sin_port);
    g_bridge->host_id = host_id;
    g_bridge->guest_sock = s;
    if (g_fake)
        g_bridge->fake_sock = fake_socket(0);
    g_bridge->mode.store(2);
    Msg("* STEAM: joining [%llu] through Steam (local port %u)", host_id, port);
    return port;
}
