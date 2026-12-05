#pragma once

// ENet-транспорт под IPureClient/IPureServer для кооператива.
// Сокет обслуживается отдельным потоком; все колбэки приходят ИЗ этого потока —
// потребитель обязан либо быть потокобезопасным, либо складывать данные в свою очередь.

class ENGINE_API IXRNetServerSink
{
public:
    virtual ~IXRNetServerSink() = default;
    virtual void net_OnPeerConnect(u32 peer_id, const char* name, const char* key) = 0;
    virtual void net_OnPeerPacket(u32 peer_id, const void* data, u32 size) = 0;
    virtual void net_OnPeerDisconnect(u32 peer_id) = 0;
};

class ENGINE_API IXRNetClientSink
{
public:
    virtual ~IXRNetClientSink() = default;
    virtual void net_OnServerPacket(const void* data, u32 size) = 0;
    virtual void net_OnServerDisconnect() = 0;
};

class ENGINE_API XRNetServer
{
public:
    XRNetServer();
    ~XRNetServer();

    bool Listen(u16 port, IXRNetServerSink* sink);
    void Stop();

    void SendPacket(u32 peer_id, const void* data, u32 size, bool reliable);
    void Kick(u32 peer_id, u32 reason = 0); // reason reaches the client (xrnet_kick_reason)
    bool Listening() const;

private:
    struct Impl;
    Impl* impl{};
};

class ENGINE_API XRNetClient
{
public:
    XRNetClient();
    ~XRNetClient();

    // Блокирует вызывающий поток до успеха/таймаута; поток обслуживания стартует после успеха.
    bool ConnectTo(const char* address, u16 port, const char* player_name, const char* claim_key, u32 timeout_ms, IXRNetClientSink* sink);
    void Stop();

    void SendPacket(const void* data, u32 size, bool reliable);
    void TestReplayLast(); // test (-coop_test_integrity): send the last reliable message again, as captured (a replay)
    bool Connected() const;

private:
    struct Impl;
    Impl* impl{};
};

constexpr u16 XRNET_DEFAULT_PORT = 5445;

// Ключи запуска кооператива:
//   -coop_listen          — хост: слушать входящие подключения
//   -coop_connect <ip>    — гость: подключиться к хосту
//   -coop_nettest         — самопроверка: свой же клиент через сокет на 127.0.0.1 (подразумевает -coop_listen)
//   -coop_port <port>     — нестандартный порт (по умолчанию XRNET_DEFAULT_PORT)
ENGINE_API bool xrnet_listen_requested();
ENGINE_API const char* xrnet_connect_address(); // nullptr, если процесс не кооп-клиент
ENGINE_API bool xrnet_is_guest(); // чистый гость (-coop_connect): без своего сервера и мира
ENGINE_API u32 xrnet_kick_reason(); // why the host refused/dropped us (0 = no reason; ECoopKick in xrGame)
ENGINE_API u16 xrnet_port();

// join password (both sides; "" = none): mixed into the session key, so another password can't connect
ENGINE_API void xrnet_set_password(const char* pw);
// kick reasons the network layer itself sends (the game's ECoopKick uses the same numbers)
constexpr u32 XRNET_KICK_PASSWORD = 4; // the guest's password isn't the host's
constexpr u32 XRNET_KICK_FILES = 5; // | (mask << 8): 1 the co-op build, 2 the game archives, 4 loose gamedata files differ
constexpr u32 XRNET_KICK_VERSION = 6; // another protocol version (another co-op build)
