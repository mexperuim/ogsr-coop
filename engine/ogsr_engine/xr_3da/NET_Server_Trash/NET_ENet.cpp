#include "stdafx.h"
#include "NET_ENet.h"
#include "NET_Steam.h"

#include <enet/enet.h>
#include <thread>
#include <atomic>
#include <bcrypt.h>
#pragma comment(lib, "bcrypt.lib")
extern std::atomic<u32> g_xrnet_kick_reason;

// enet_initialize/enet_deinitialize глобальны — считаем ссылки
static xrCriticalSection g_enet_lib_cs;
static int g_enet_lib_refs = 0;

static bool enet_lib_acquire()
{
    g_enet_lib_cs.Enter();
    bool ok = true;
    if (g_enet_lib_refs == 0 && enet_initialize() != 0)
    {
        Msg("! XRNET: enet_initialize failed");
        ok = false;
    }
    if (ok)
        ++g_enet_lib_refs;
    g_enet_lib_cs.Leave();
    return ok;
}

static void enet_lib_release()
{
    g_enet_lib_cs.Enter();
    if (g_enet_lib_refs > 0 && --g_enet_lib_refs == 0)
        enet_deinitialize();
    g_enet_lib_cs.Leave();
}

// Handshake (proto 4):
//   guest -> host  hello1: [u32 magic][u16 version][72-byte ECDH P-256 public key]   (plain)
//   host  -> guest reply : [u32 magic][72-byte public key]                           (plain)
//   both: key = SHA-256 KDF over the ECDH secret with the join password appended (no password = "")
//   guest -> host  hello2: encrypted [stringZ name][stringZ claim key][u64 files digest x3]
// The host can't open hello2 = a different password -> kick xkWrongPassword. Everything after is AES-256-GCM:
//   [u64 counter][ciphertext][16-byte tag], nonce = [u32 direction][u64 counter]. The password never goes over the wire.
static constexpr u32 XRNET_HELLO_MAGIC = 0x58524350; // "XRCP"
static constexpr u16 XRNET_PROTO_VERSION = 10; // 2: claim key; 3: co-op host->player ops from 128; 4: encryption, password, files check; 5: CRC32, per-channel counters; 6: item-use animations (1.5); 7: 1.6 (more item animations); 8: 1.7 (story items, death rejoin); 9: 1.8 (host-only reload, party arena, held gear); 10: 1.9 (passenger lean, NPC-started talks with guests)
static constexpr u32 XRNET_MAX_PACKET = 8192 + 8 + 16; // a NET_Packet (NET_PacketSizeLimit) + counter + tag
static constexpr u32 XRNET_PUB_SIZE = 72; // BCRYPT_ECCKEY_BLOB (8) + X (32) + Y (32)

enum : u8
{
    kChannelReliable = 0,
    kChannelUnreliable = 1,
    kChannelCount = 2,
};

static void xrnet_send_raw(ENetPeer* peer, const void* data, u32 size, bool reliable)
{
    ENetPacket* pkt = enet_packet_create(data, size, reliable ? ENET_PACKET_FLAG_RELIABLE : 0);
    if (pkt)
        enet_peer_send(peer, reliable ? kChannelReliable : kChannelUnreliable, pkt);
}

//------------------------------------------------------------------------------
// crypto (Windows CNG)
//------------------------------------------------------------------------------

static xrCriticalSection g_pw_cs;
static xr_string g_password;
ENGINE_API void xrnet_set_password(const char* pw)
{
    g_pw_cs.Enter();
    g_password = pw ? pw : "";
    g_pw_cs.Leave();
}
static xr_string xrnet_password()
{
    g_pw_cs.Enter();
    xr_string p = g_password;
    g_pw_cs.Leave();
    return p;
}

struct SXrEcdh // our half of a key exchange
{
    BCRYPT_ALG_HANDLE alg{};
    BCRYPT_KEY_HANDLE key{};
    u8 pub[XRNET_PUB_SIZE]{};
    bool make()
    {
        ULONG cb = 0;
        return BCryptOpenAlgorithmProvider(&alg, BCRYPT_ECDH_P256_ALGORITHM, nullptr, 0) == 0 && BCryptGenerateKeyPair(alg, &key, 256, 0) == 0 &&
            BCryptFinalizeKeyPair(key, 0) == 0 && BCryptExportKey(key, nullptr, BCRYPT_ECCPUBLIC_BLOB, pub, sizeof(pub), &cb, 0) == 0 && cb == sizeof(pub);
    }
    ~SXrEcdh()
    {
        if (key)
            BCryptDestroyKey(key);
        if (alg)
            BCryptCloseAlgorithmProvider(alg, 0);
    }
};

struct SXrCipher // one session's AES-256-GCM key
{
    BCRYPT_ALG_HANDLE alg{};
    BCRYPT_KEY_HANDLE key{};
    // Integrity: each channel has its own message counter (sealed with the message, so it can't be altered).
    // Reliable messages must arrive exactly in order (last + 1): a gap means one was lost after the transport
    // accepted it - the stream can't be trusted any more and the connection is dropped (the guest reconnects and
    // gets a fresh copy of the world). Unreliable ones (snapshots) must only go forward: older or repeated = dropped.
    static constexpr u64 ctr_unreliable = 1ull << 63;
    u64 send_rel{}, send_unrel{};
    u64 recv_rel{}, recv_unrel{};
    u32 send_dir{}, recv_dir{}; // nonce prefixes: 1 host -> guest, 2 guest -> host
    enum EOpen
    {
        openOk,
        openBad, // doesn't decrypt (corrupt, forged, other key)
        openOld, // unreliable: older than or same as one already taken
        openGap, // reliable: not the next one
    };

    // from our ECDH half + the other side's public key + the password
    bool make(const SXrEcdh& mine, const u8* their_pub, const xr_string& password, bool is_host)
    {
        BCRYPT_KEY_HANDLE theirs{};
        BCRYPT_SECRET_HANDLE secret{};
        u8 k[32]{};
        ULONG cb = 0;
        bool ok = BCryptImportKeyPair(mine.alg, nullptr, BCRYPT_ECCPUBLIC_BLOB, &theirs, (PUCHAR)their_pub, XRNET_PUB_SIZE, 0) == 0 &&
            BCryptSecretAgreement(mine.key, theirs, &secret, 0) == 0;
        if (ok)
        {
            xr_string append = "ogsr-coop:" + password;
            BCryptBuffer b[2];
            b[0].BufferType = KDF_HASH_ALGORITHM;
            b[0].cbBuffer = (ULONG)((wcslen(BCRYPT_SHA256_ALGORITHM) + 1) * sizeof(wchar_t));
            b[0].pvBuffer = (PVOID)BCRYPT_SHA256_ALGORITHM;
            b[1].BufferType = KDF_SECRET_APPEND;
            b[1].cbBuffer = (ULONG)append.size();
            b[1].pvBuffer = (PVOID)append.data();
            BCryptBufferDesc desc{BCRYPTBUFFER_VERSION, 2, b};
            ok = BCryptDeriveKey(secret, BCRYPT_KDF_HASH, &desc, k, sizeof(k), &cb, 0) == 0 && cb == sizeof(k);
        }
        if (secret)
            BCryptDestroySecret(secret);
        if (theirs)
            BCryptDestroyKey(theirs);
        ok = ok && BCryptOpenAlgorithmProvider(&alg, BCRYPT_AES_ALGORITHM, nullptr, 0) == 0 &&
            BCryptSetProperty(alg, BCRYPT_CHAINING_MODE, (PUCHAR)BCRYPT_CHAIN_MODE_GCM, sizeof(BCRYPT_CHAIN_MODE_GCM), 0) == 0 &&
            BCryptGenerateSymmetricKey(alg, &key, nullptr, 0, k, sizeof(k), 0) == 0;
        SecureZeroMemory(k, sizeof(k));
        send_dir = is_host ? 1 : 2;
        recv_dir = is_host ? 2 : 1;
        return ok;
    }
    ~SXrCipher()
    {
        if (key)
            BCryptDestroyKey(key);
        if (alg)
            BCryptCloseAlgorithmProvider(alg, 0);
    }

    static void nonce(u8 (&n)[12], u32 dir, u64 ctr)
    {
        memcpy(n, &dir, 4);
        memcpy(n + 4, &ctr, 8);
    }
    // [u64 counter][ciphertext][16-byte tag]
    bool seal(const void* data, u32 size, xr_vector<u8>& out, bool reliable = true)
    {
        const u64 ctr = reliable ? ++send_rel : (++send_unrel | ctr_unreliable);
        out.resize(8 + size + 16);
        memcpy(out.data(), &ctr, 8);
        u8 n[12];
        nonce(n, send_dir, ctr);
        BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO info;
        BCRYPT_INIT_AUTH_MODE_INFO(info);
        info.pbNonce = n;
        info.cbNonce = sizeof(n);
        info.pbTag = out.data() + 8 + size;
        info.cbTag = 16;
        ULONG cb = 0;
        return BCryptEncrypt(key, (PUCHAR)data, size, &info, nullptr, 0, out.data() + 8, size, &cb, 0) == 0;
    }
    EOpen open(const u8* data, u32 size, xr_vector<u8>& out)
    {
        if (size < 8 + 16)
            return openBad;
        u64 ctr;
        memcpy(&ctr, data, 8);
        const u32 n_ct = size - 8 - 16;
        out.resize(n_ct ? n_ct : 1);
        u8 n[12];
        nonce(n, recv_dir, ctr);
        BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO info;
        BCRYPT_INIT_AUTH_MODE_INFO(info);
        info.pbNonce = n;
        info.cbNonce = sizeof(n);
        info.pbTag = (PUCHAR)data + 8 + n_ct;
        info.cbTag = 16;
        ULONG cb = 0;
        const bool ok = BCryptDecrypt(key, (PUCHAR)data + 8, n_ct, &info, nullptr, 0, out.data(), n_ct, &cb, 0) == 0;
        out.resize(n_ct);
        if (!ok)
            return openBad;
        if (ctr & ctr_unreliable)
        {
            if (ctr <= recv_unrel)
                return openOld;
            recv_unrel = ctr;
            return openOk;
        }
        if (ctr != recv_rel + 1)
            return openGap;
        recv_rel = ctr;
        return openOk;
    }
};

//------------------------------------------------------------------------------
// files digest: both players must run the same co-op build and the same game files (mods)
//------------------------------------------------------------------------------

static u64 fnv(u64 h, const void* p, size_t n)
{
    const u8* b = (const u8*)p;
    for (size_t i = 0; i < n; ++i)
        h = (h ^ b[i]) * 1099511628211ull;
    return h;
}

static u64 file_content_hash(const char* path, u64 h)
{
    HANDLE f = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE)
        return h;
    static u8 buf[1 << 16];
    DWORD got = 0;
    while (ReadFile(f, buf, sizeof(buf), &got, nullptr) && got)
        h = fnv(h, buf, got);
    CloseHandle(f);
    return h;
}

// loose gamedata\ files: path + size of each, and the contents of the small ones (scripts, configs)
static void loose_hash(const xr_string& dir, const xr_string& rel, u64& h)
{
    WIN32_FIND_DATAA fd;
    HANDLE ff = FindFirstFileA((dir + rel + "*").c_str(), &fd);
    if (ff == INVALID_HANDLE_VALUE)
        return;
    xr_vector<xr_string> names;
    do
        if (strcmp(fd.cFileName, ".") && strcmp(fd.cFileName, ".."))
            names.push_back(xr_string(fd.cFileName) + ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ? "\\" : ""));
    while (FindNextFileA(ff, &fd));
    FindClose(ff);
    std::sort(names.begin(), names.end(), [](const xr_string& a, const xr_string& b) { return _stricmp(a.c_str(), b.c_str()) < 0; });
    for (const xr_string& n : names)
    {
        xr_string r = rel + n;
        if (r.back() == '\\')
        {
            loose_hash(dir, r, h);
            continue;
        }
        xr_string low = r;
        for (char& c : low)
            c = (char)tolower((u8)c);
        if (low == "config\\coop_spawns.ltx") // the host's own marked spawn spots
            continue;
        WIN32_FILE_ATTRIBUTE_DATA a;
        if (!GetFileAttributesExA((dir + r).c_str(), GetFileExInfoStandard, &a))
            continue;
        const u64 size = (u64(a.nFileSizeHigh) << 32) | a.nFileSizeLow;
        h = fnv(h, low.c_str(), low.size());
        h = fnv(h, &size, sizeof(size));
        if (size <= (1u << 20))
            h = file_content_hash((dir + r).c_str(), h);
    }
}

// [0] the co-op build (our exe), [1] the game archives (gamedata.db*: names + sizes), [2] loose gamedata\ files
static const u64* xrnet_files_digest()
{
    static u64 d[3]{};
    static bool done = false;
    if (done)
        return d;
    done = true;
    string_path exe;
    GetModuleFileNameA(nullptr, exe, sizeof(exe));
    d[0] = file_content_hash(exe, 1469598103934665603ull);
    string_path root;
    FS.update_path(root, "$fs_root$", "");
    xr_string r = root;
    if (!r.empty() && r.back() != '\\')
        r += '\\';
    xr_vector<std::pair<xr_string, u64>> dbs;
    WIN32_FIND_DATAA fd;
    HANDLE ff = FindFirstFileA((r + "gamedata.db*").c_str(), &fd);
    if (ff != INVALID_HANDLE_VALUE)
    {
        do
        {
            xr_string n = fd.cFileName;
            for (char& c : n)
                c = (char)tolower((u8)c);
            // the language archive (English / Russian text, set by the configurator) is left out: players with the game
            // in different languages play together (co-op text is translated on each machine)
            if (n.rfind("gamedata.db_xxlocale", 0) == 0)
                continue;
            dbs.push_back({n, (u64(fd.nFileSizeHigh) << 32) | fd.nFileSizeLow});
        } while (FindNextFileA(ff, &fd));
        FindClose(ff);
    }
    std::sort(dbs.begin(), dbs.end());
    d[1] = 1469598103934665603ull;
    for (auto& [n, s] : dbs)
    {
        d[1] = fnv(d[1], n.c_str(), n.size());
        d[1] = fnv(d[1], &s, sizeof(s));
    }
    d[2] = 1469598103934665603ull;
    loose_hash(r + "gamedata\\", "", d[2]);
    if (strstr(Core.Params, "-coop_test_files_differ")) // test: pretend our mods differ
        d[2] ^= 1;
    Msg("* XRNET: files digest: build %016llx, archives %016llx (%u), loose %016llx", d[0], d[1], u32(dbs.size()), d[2]);
    return d;
}

//------------------------------------------------------------------------------
// XRNetServer
//------------------------------------------------------------------------------

struct XRNetServer::Impl
{
    ENetHost* host{};
    IXRNetServerSink* sink{};
    std::thread worker;
    std::atomic_bool stop_flag{false};
    xrCriticalSection cs;
    u32 next_peer_id{2}; // id 1 занят прямым (loopback) клиентом хоста
    SXrEcdh ecdh; // our half of every guest's key exchange

    struct SPeer // ENetPeer::data while connected
    {
        u32 id{}; // 0 until hello2 (not shown outside)
        SXrCipher cipher;
        bool keyed{};
        u32 seq{}; // order of connection (oldest half-open peer goes first, below)
    };
    u32 next_seq{1};

    // security review 2026-12-09: a peer that connects and never finishes the handshake held its slot forever - four
    // of them and nobody could join. When a connection takes the last free slot, the oldest peer still in the
    // handshake (no hello2 yet) is let go, so there is always room for the next one. By state, not by a timer.
    void free_a_slot(ENetPeer* newcomer)
    {
        ENetPeer* oldest = nullptr;
        for (size_t i = 0; i < host->peerCount; ++i)
        {
            ENetPeer* p = &host->peers[i];
            if (p->state == ENET_PEER_STATE_DISCONNECTED)
                return; // a slot is still free
            SPeer* sp = (SPeer*)p->data;
            if (p != newcomer && sp && !sp->id && (!oldest || sp->seq < ((SPeer*)oldest->data)->seq))
                oldest = p;
        }
        if (!oldest)
            return;
        Msg("! XRNET: every slot taken - letting go of a peer that never finished connecting");
        SPeer* gone = (SPeer*)oldest->data;
        xr_delete(gone);
        oldest->data = nullptr;
        enet_peer_reset(oldest);
    }

    struct SOut
    {
        ENetEventType type;
        u32 id;
        xr_vector<u8> data; // receive: the opened packet
        string64 name;
        string64 key;
    };

    void loop();
    void kick(ENetPeer* p, u32 reason)
    {
        Msg("! XRNET: refusing a guest (reason %u)", reason);
        enet_peer_disconnect_later(p, reason);
    }
    ENetPeer* find_peer(u32 id) // только под cs
    {
        for (size_t i = 0; i < host->peerCount; ++i)
        {
            ENetPeer* p = &host->peers[i];
            if (p->state == ENET_PEER_STATE_CONNECTED && p->data && ((SPeer*)p->data)->id == id)
                return p;
        }
        return nullptr;
    }
};

void XRNetServer::Impl::loop()
{
    xr_vector<SOut> outs;
    xr_vector<u8> plain;
    while (!stop_flag.load())
    {
        outs.clear();
        cs.Enter();
        ENetEvent ev;
        while (enet_host_service(host, &ev, 0) > 0)
        {
            switch (ev.type)
            {
            case ENET_EVENT_TYPE_CONNECT: { // ждём hello
                SPeer* sp = xr_new<SPeer>();
                sp->seq = next_seq++;
                ev.peer->data = sp;
                free_a_slot(ev.peer);
            }
            break;
            case ENET_EVENT_TYPE_RECEIVE: {
                SPeer* sp = (SPeer*)ev.peer->data;
                const u8* d = ev.packet->data;
                const u32 n = (u32)ev.packet->dataLength;
                if (!sp)
                    ;
                else if (!sp->keyed) // hello1
                {
                    u32 magic = 0;
                    u16 ver = 0;
                    if (n >= 6)
                        memcpy(&magic, d, 4), memcpy(&ver, d + 4, 2);
                    if (magic != XRNET_HELLO_MAGIC || n != 6 + XRNET_PUB_SIZE)
                    {
                        Msg("! XRNET: bad hello from peer, disconnecting");
                        enet_peer_disconnect(ev.peer, 0);
                    }
                    else if (ver != XRNET_PROTO_VERSION)
                        kick(ev.peer, XRNET_KICK_VERSION);
                    else if (!sp->cipher.make(ecdh, d + 6, xrnet_password(), true))
                        kick(ev.peer, XRNET_KICK_VERSION);
                    else
                    {
                        sp->keyed = true;
                        u8 reply[4 + XRNET_PUB_SIZE];
                        memcpy(reply, &XRNET_HELLO_MAGIC, 4);
                        memcpy(reply + 4, ecdh.pub, XRNET_PUB_SIZE);
                        xrnet_send_raw(ev.peer, reply, sizeof(reply), true);
                    }
                }
                else if (n > XRNET_MAX_PACKET)
                {
                    Msg("! XRNET: peer [%u] sent a %u-byte message (limit %u) - dropping the connection", sp->id, n, XRNET_MAX_PACKET);
                    enet_peer_disconnect(ev.peer, 0);
                }
                else if (const auto r = sp->cipher.open(d, n, plain); r != SXrCipher::openOk)
                {
                    if (!sp->id) // hello2 we can't open: another password
                        kick(ev.peer, XRNET_KICK_PASSWORD);
                    else if (r == SXrCipher::openOld)
                        ; // a late snapshot: harmless, just not used
                    else
                    {
                        // a message that doesn't decrypt (forged/corrupt) or a lost reliable one: the guest's stream
                        // is broken. Drop it; the guest reconnects and the host re-sends the whole world.
                        Msg("! XRNET: peer [%u] %s - dropping the connection (it reconnects)", sp->id,
                            r == SXrCipher::openBad ? "sent a message that doesn't decrypt" : "skipped a reliable message");
                        enet_peer_disconnect(ev.peer, 0);
                    }
                }
                else if (!sp->id) // hello2: [stringZ name][stringZ key][u64 digest x3]
                    do
                    {
                    SOut o;
                    o.type = ENET_EVENT_TYPE_CONNECT;
                    const char* s = (const char*)plain.data();
                    const size_t nl = strnlen(s, plain.size());
                    const size_t kl = nl + 1 < plain.size() ? strnlen(s + nl + 1, plain.size() - nl - 1) : 0;
                    if (nl + 1 + kl + 1 + 24 != plain.size() || nl >= sizeof(o.name) || kl >= sizeof(o.key))
                    {
                        enet_peer_disconnect(ev.peer, 0);
                        break;
                    }
                    u64 theirs[3];
                    memcpy(theirs, s + nl + 1 + kl + 1, sizeof(theirs));
                    const u64* ours = xrnet_files_digest();
                    u32 differ = 0;
                    for (int i = 0; i < 3; ++i)
                        if (theirs[i] != ours[i])
                            differ |= 1u << i;
                    if (differ)
                    {
                        Msg("! XRNET: guest [%s] has other files (mask %u): build %016llx, archives %016llx, loose %016llx", s, differ, theirs[0], theirs[1], theirs[2]);
                        kick(ev.peer, XRNET_KICK_FILES | (differ << 8));
                        break;
                    }
                    xr_strcpy(o.name, s);
                    xr_strcpy(o.key, s + nl + 1);
                    o.id = sp->id = next_peer_id++;
                    outs.push_back(std::move(o));
                    } while (false);
                else
                {
                    SOut o;
                    o.type = ENET_EVENT_TYPE_RECEIVE;
                    o.id = sp->id;
                    o.data.swap(plain);
                    o.name[0] = 0;
                    outs.push_back(std::move(o));
                }
                enet_packet_destroy(ev.packet);
            }
            break;
            case ENET_EVENT_TYPE_DISCONNECT:
                if (SPeer* sp = (SPeer*)ev.peer->data)
                {
                    if (sp->id)
                    {
                        SOut o;
                        o.type = ENET_EVENT_TYPE_DISCONNECT;
                        o.id = sp->id;
                        o.name[0] = 0;
                        outs.push_back(std::move(o));
                    }
                    xr_delete(sp);
                    ev.peer->data = nullptr;
                }
                break;
            default: break;
            }
        }
        cs.Leave();

        // колбэки вне cs, чтобы потребитель мог безопасно слать ответы
        for (SOut& o : outs)
        {
            switch (o.type)
            {
            case ENET_EVENT_TYPE_CONNECT:
                Msg("* XRNET: peer [%u] connected as [%s] (encrypted)", o.id, o.name);
                sink->net_OnPeerConnect(o.id, o.name, o.key);
                break;
            case ENET_EVENT_TYPE_RECEIVE: sink->net_OnPeerPacket(o.id, o.data.data(), (u32)o.data.size()); break;
            case ENET_EVENT_TYPE_DISCONNECT:
                Msg("* XRNET: peer [%u] disconnected", o.id);
                sink->net_OnPeerDisconnect(o.id);
                break;
            default: break;
            }
        }
        Sleep(1);
    }
}

XRNetServer::XRNetServer() = default;

XRNetServer::~XRNetServer() { Stop(); }

bool XRNetServer::Listen(u16 port, IXRNetServerSink* sink)
{
    R_ASSERT(sink);
    if (impl)
        return true;
    if (!enet_lib_acquire())
        return false;

    ENetAddress addr;
    addr.host = ENET_HOST_ANY;
    addr.port = port;

    ENetHost* host = enet_host_create(&addr, 4, kChannelCount, 0, 0);
    if (host)
    {
        host->checksum = enet_crc32; // integrity: corrupted datagrams are dropped by the transport (and resent)
        // co-op (2026-12-09 security review): ENet's defaults let any peer -- before the handshake, a stranger too --
        // make the host hold 32 MB per message and 32 MB of queued data. No co-op message is bigger than one packet.
        host->maximumPacketSize = XRNET_MAX_PACKET;
        host->maximumWaitingData = 4 * 1024 * 1024;
    }
    if (!host)
    {
        Msg("! XRNET: can't listen on port [%u]", port);
        enet_lib_release();
        return false;
    }

    impl = xr_new<Impl>();
    if (!impl->ecdh.make())
    {
        Msg("! XRNET: can't set up encryption");
        xr_delete(impl);
        enet_host_destroy(host);
        enet_lib_release();
        return false;
    }
    xrnet_files_digest();
    impl->host = host;
    impl->sink = sink;
    impl->worker = std::thread([this] { impl->loop(); });
    Msg("* XRNET: listening on port [%u]%s", port, xrnet_password().empty() ? "" : " (password set)");
    // -coop_steam <appid>: friends can also join through Steam (the bridge feeds them into this server on 127.0.0.1)
    if (const char* p = strstr(Core.Params, "-coop_steam "))
    {
        u32 app = 0;
        sscanf(p + xr_strlen("-coop_steam "), "%u", &app);
        xrsteam_start_host(app, port);
    }
    return true;
}

void XRNetServer::Stop()
{
    if (!impl)
        return;
    impl->stop_flag.store(true);
    if (impl->worker.joinable())
        impl->worker.join();
    for (size_t i = 0; i < impl->host->peerCount; ++i)
        if (impl->host->peers[i].data)
        {
            Impl::SPeer* sp = (Impl::SPeer*)impl->host->peers[i].data;
            xr_delete(sp);
            impl->host->peers[i].data = nullptr;
        }
    enet_host_destroy(impl->host);
    xr_delete(impl);
    enet_lib_release();
}

void XRNetServer::SendPacket(u32 peer_id, const void* data, u32 size, bool reliable)
{
    if (!impl)
        return;
    static xr_vector<u8> sealed; // under cs
    impl->cs.Enter();
    if (ENetPeer* peer = impl->find_peer(peer_id))
        if (((Impl::SPeer*)peer->data)->cipher.seal(data, size, sealed, reliable))
            xrnet_send_raw(peer, sealed.data(), (u32)sealed.size(), reliable);
    impl->cs.Leave();
}

void XRNetServer::Kick(u32 peer_id, u32 reason)
{
    if (!impl)
        return;
    impl->cs.Enter();
    if (ENetPeer* peer = impl->find_peer(peer_id))
        enet_peer_disconnect(peer, reason);
    impl->cs.Leave();
}

bool XRNetServer::Listening() const { return impl != nullptr; }

//------------------------------------------------------------------------------
// XRNetClient
//------------------------------------------------------------------------------

struct XRNetClient::Impl
{
    ENetHost* host{};
    ENetPeer* peer{};
    IXRNetClientSink* sink{};
    std::thread worker;
    std::atomic_bool stop_flag{false};
    std::atomic_bool connected{false};
    xrCriticalSection cs;
    SXrCipher cipher;
    xr_vector<u8> last_sealed; // test only: the last reliable message as sent

    void loop();
};

void XRNetClient::Impl::loop()
{
    struct SOut
    {
        ENetEventType type;
        xr_vector<u8> data;
    };
    xr_vector<SOut> outs;
    xr_vector<u8> plain;
    while (!stop_flag.load())
    {
        outs.clear();
        cs.Enter();
        ENetEvent ev;
        while (enet_host_service(host, &ev, 0) > 0)
        {
            if (ev.type == ENET_EVENT_TYPE_RECEIVE)
            {
                const u32 n = (u32)ev.packet->dataLength;
                const auto r = n > XRNET_MAX_PACKET ? SXrCipher::openBad : cipher.open(ev.packet->data, n, plain);
                if (r == SXrCipher::openOk)
                    outs.push_back({ev.type, std::move(plain)});
                else if (r != SXrCipher::openOld)
                {
                    // broken stream (forged/corrupt/oversize message, or a reliable one lost): drop the connection like
                    // a lost link - the guest reconnects and gets a fresh copy of the world
                    Msg("! XRNET: %s from the host - dropping the connection to reconnect",
                        n > XRNET_MAX_PACKET ? "an oversize message" : r == SXrCipher::openBad ? "a message that doesn't decrypt" : "a reliable message skipped");
                    enet_packet_destroy(ev.packet);
                    enet_peer_disconnect_now(peer, 0);
                    outs.push_back({ENET_EVENT_TYPE_DISCONNECT, {}});
                    break;
                }
                enet_packet_destroy(ev.packet);
            }
            else if (ev.type == ENET_EVENT_TYPE_DISCONNECT)
            {
                g_xrnet_kick_reason.store(ev.data); // why the host sent us away (0 = no reason)
                outs.push_back({ev.type, {}});
            }
        }
        cs.Leave();

        for (SOut& o : outs)
        {
            if (o.type == ENET_EVENT_TYPE_RECEIVE)
                sink->net_OnServerPacket(o.data.data(), (u32)o.data.size());
            else
            {
                Msg("! XRNET: connection to server lost");
                connected.store(false);
                sink->net_OnServerDisconnect();
                return;
            }
        }
        Sleep(1);
    }
}

XRNetClient::XRNetClient() = default;

XRNetClient::~XRNetClient() { Stop(); }

std::atomic<u32> g_xrnet_kick_reason{0};
ENGINE_API u32 xrnet_kick_reason() { return g_xrnet_kick_reason.load(); }

bool XRNetClient::ConnectTo(const char* address, u16 port, const char* player_name, const char* claim_key, u32 timeout_ms, IXRNetClientSink* sink)
{
    R_ASSERT(sink);
    if (impl)
        return true;
    if (!enet_lib_acquire())
        return false;
    g_xrnet_kick_reason.store(0);

    ENetHost* host = enet_host_create(nullptr, 1, kChannelCount, 0, 0);
    if (host)
        host->checksum = enet_crc32;
    if (!host)
    {
        enet_lib_release();
        return false;
    }

    ENetAddress addr;
    addr.port = port;
    if (enet_address_set_host(&addr, address) != 0)
    {
        Msg("! XRNET: can't resolve [%s]", address);
        enet_host_destroy(host);
        enet_lib_release();
        return false;
    }

    ENetPeer* peer = enet_host_connect(host, &addr, kChannelCount, 0);
    if (!peer)
    {
        enet_host_destroy(host);
        enet_lib_release();
        return false;
    }

    auto fail = [&](LPCSTR why) {
        Msg("! XRNET: connection to [%s:%u] failed: %s", address, port, why);
        enet_peer_reset(peer);
        enet_host_destroy(host);
        enet_lib_release();
        return false;
    };

    Msg("* XRNET: connecting to [%s:%u]...", address, port);
    ENetEvent ev;
    if (enet_host_service(host, &ev, timeout_ms) <= 0 || ev.type != ENET_EVENT_TYPE_CONNECT)
        return fail("no answer");

    // hello1: our public key; the host answers with its own
    SXrEcdh ecdh;
    if (!ecdh.make())
        return fail("can't set up encryption");
    {
        u8 hello1[6 + XRNET_PUB_SIZE];
        memcpy(hello1, &XRNET_HELLO_MAGIC, 4);
        memcpy(hello1 + 4, &XRNET_PROTO_VERSION, 2);
        memcpy(hello1 + 6, ecdh.pub, XRNET_PUB_SIZE);
        xrnet_send_raw(peer, hello1, sizeof(hello1), true);
        enet_host_flush(host);
    }
    impl = xr_new<Impl>();
    bool keyed = false;
    for (const u32 end = GetTickCount() + timeout_ms; !keyed && GetTickCount() < end;)
    {
        if (enet_host_service(host, &ev, 50) <= 0)
            continue;
        if (ev.type == ENET_EVENT_TYPE_DISCONNECT)
        {
            g_xrnet_kick_reason.store(ev.data);
            xr_delete(impl);
            enet_host_destroy(host);
            enet_lib_release();
            Msg("! XRNET: the host closed the connection (reason %u)", ev.data);
            return false;
        }
        if (ev.type == ENET_EVENT_TYPE_RECEIVE)
        {
            u32 magic = 0;
            if (ev.packet->dataLength == 4 + XRNET_PUB_SIZE)
                memcpy(&magic, ev.packet->data, 4);
            keyed = magic == XRNET_HELLO_MAGIC && impl->cipher.make(ecdh, ev.packet->data + 4, xrnet_password(), false);
            enet_packet_destroy(ev.packet);
        }
    }
    if (!keyed)
    {
        xr_delete(impl);
        return fail("no key exchange");
    }

    // hello2 (encrypted): [stringZ name][stringZ key][u64 files digest x3]
    {
        xr_vector<u8> h;
        LPCSTR nm = player_name && player_name[0] ? player_name : "player";
        h.insert(h.end(), nm, nm + std::min<size_t>(strlen(nm), 63));
        h.push_back(0);
        LPCSTR k = claim_key ? claim_key : "";
        h.insert(h.end(), k, k + std::min<size_t>(strlen(k), 63));
        h.push_back(0);
        const u64* dg = xrnet_files_digest();
        h.insert(h.end(), (const u8*)dg, (const u8*)dg + 24);
        xr_vector<u8> sealed;
        impl->cipher.seal(h.data(), (u32)h.size(), sealed);
        xrnet_send_raw(peer, sealed.data(), (u32)sealed.size(), true);
        enet_host_flush(host);
    }

    impl->host = host;
    impl->peer = peer;
    impl->sink = sink;
    impl->connected.store(true);
    impl->worker = std::thread([this] { impl->loop(); });
    Msg("* XRNET: connected to [%s:%u] (encrypted%s)", address, port, xrnet_password().empty() ? "" : ", with password");
    return true;
}

void XRNetClient::Stop()
{
    if (!impl)
        return;
    impl->stop_flag.store(true);
    if (impl->worker.joinable())
        impl->worker.join();
    impl->cs.Enter();
    if (impl->connected.load())
        enet_peer_disconnect_now(impl->peer, 0);
    impl->cs.Leave();
    enet_host_destroy(impl->host);
    xr_delete(impl);
    enet_lib_release();
}

void XRNetClient::SendPacket(const void* data, u32 size, bool reliable)
{
    if (!impl || !impl->connected.load())
        return;
    static xr_vector<u8> sealed; // under cs
    impl->cs.Enter();
    if (impl->cipher.seal(data, size, sealed, reliable))
    {
        xrnet_send_raw(impl->peer, sealed.data(), (u32)sealed.size(), reliable);
        if (reliable)
            impl->last_sealed = sealed;
    }
    impl->cs.Leave();
}

void XRNetClient::TestReplayLast()
{
    if (!impl || !impl->connected.load())
        return;
    impl->cs.Enter();
    if (!impl->last_sealed.empty())
        xrnet_send_raw(impl->peer, impl->last_sealed.data(), (u32)impl->last_sealed.size(), true);
    impl->cs.Leave();
}

bool XRNetClient::Connected() const { return impl && impl->connected.load(); }

//------------------------------------------------------------------------------
// Разбор ключей запуска
//------------------------------------------------------------------------------

bool xrnet_listen_requested() { return strstr(Core.Params, "-coop_listen") || strstr(Core.Params, "-coop_nettest"); }

const char* xrnet_connect_address()
{
    if (strstr(Core.Params, "-coop_nettest"))
        return "127.0.0.1";
    const char* p = strstr(Core.Params, "-coop_connect ");
    if (!p)
        return nullptr;
    static string64 addr;
    addr[0] = 0;
    sscanf(p + xr_strlen("-coop_connect "), "%63s", addr);
    // a Steam join code: the ENet client connects to the local end of the Steam bridge (xrnet_port)
    u32 app;
    u64 id;
    if (xrsteam_parse_code(addr, app, id))
        return "127.0.0.1";
    return addr[0] ? addr : nullptr;
}

bool xrnet_is_guest() { return !strstr(Core.Params, "-coop_nettest") && strstr(Core.Params, "-coop_connect "); }

u16 xrnet_port()
{
    if (const char* p = strstr(Core.Params, "-coop_connect "))
    {
        string64 code = "";
        sscanf(p + xr_strlen("-coop_connect "), "%63s", code);
        u32 app;
        u64 id;
        if (xrsteam_parse_code(code, app, id))
        {
            const u16 port = xrsteam_start_guest(app, id);
            if (!port)
                Msg("! STEAM: can't join through Steam: %s", xrsteam_last_error());
            return port;
        }
    }
    if (const char* p = strstr(Core.Params, "-coop_port "))
    {
        u32 port = 0;
        if (sscanf(p + xr_strlen("-coop_port "), "%u", &port) == 1 && port > 0 && port < 0x10000)
            return (u16)port;
    }
    return XRNET_DEFAULT_PORT;
}
