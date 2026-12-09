// COOP: player names. A guest's name is its identity on the host (its items/money/condition are kept per name with each
// host save), so a name is claimed: the first guest to use it leaves its key, and later only that key gets the name.
// Host: $app_data_root$\coop_names.ltx [claims] name = key. Guest: <game>\_appdata_guest_\coop_identity.ltx [identity] name,
// key, address (the co-op panel reads/writes it from either profile) + [last] refused = why the host sent us away.
#include "stdafx.h"
#include "coop_names.h"
#include "string_table.h"
#include "../xr_3da/NET_Server_Trash/NET_ENet.h"
#include "../xr_3da/NET_Server_Trash/NET_Steam.h"
#include <random>
#include <bcrypt.h>
#pragma comment(lib, "bcrypt.lib")
#include "../xr_3da/XR_IOConsole.h"

static void ltx_path(string_path& out, LPCSTR file) { FS.update_path(out, "$app_data_root$", file); }

static LPCSTR tr(LPCSTR id)
{
    static string1024 buf[4];
    static int n = 0;
    char* b = buf[n++ & 3];
    xr_strcpy(b, sizeof(buf[0]), CStringTable().translate(id).c_str());
    return b;
}

// shown on the guest: in its own language
LPCSTR coop_kick_text(u32 reason)
{
    switch (reason & 0xff)
    {
    case ckNameInUse: return tr("coop_kick_name_in_use");
    case ckNameClaimed: return tr("coop_kick_name_claimed");
    case ckBadName: return tr("coop_kick_bad_name");
    case ckWrongPassword: return tr("coop_kick_password");
    case ckVersion: return tr("coop_kick_version");
    case ckGameEnded: return tr("coop_kick_game_ended");
    case ckFilesDiffer: {
        static string1024 t;
        const u32 m = reason >> 8;
        xr_string parts;
        for (auto [bit, id] : {std::pair{1u, "coop_files_build"}, std::pair{2u, "coop_files_archives"}, std::pair{4u, "coop_files_loose"}})
            if (m & bit)
                parts += (parts.empty() ? "" : ", ") + xr_string(tr(id));
        const xr_string pat = tr("coop_kick_files");
        const size_t at = pat.find("%s");
        xr_strcpy(t, (at == xr_string::npos ? pat : pat.substr(0, at) + parts + pat.substr(at + 2)).c_str());
        return t;
    }
    default: return tr("coop_kick_other");
    }
}

// Names are kept in windows-1251, the game's own text encoding (Russian/Ukrainian letters are one byte each and every
// game font shows them). A UTF-8 name (an edit box with a multibyte font gives UTF-8) is converted first.
static xr_string name_cp1251(LPCSTR n)
{
    xr_string s = n ? n : "";
    bool high = false;
    for (unsigned char c : s)
        high = high || c >= 0x80;
    if (!high)
        return s;
    wchar_t w[64];
    const int nw = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.c_str(), -1, w, 64);
    if (nw <= 0)
        return s; // not UTF-8: already single-byte
    char b[64];
    BOOL lost = FALSE;
    if (WideCharToMultiByte(1251, 0, w, -1, b, sizeof(b), nullptr, &lost) <= 0 || lost)
        return s; // a letter 1251 can't hold: name_ok refuses it
    return b;
}

static bool cyrillic_1251(unsigned char c)
{
    return c >= 0xC0 || c == 0xA8 || c == 0xB8 /*Ёё*/ || c == 0xA5 || c == 0xB4 /*Ґґ*/ || c == 0xAA || c == 0xBA /*Єє*/ || c == 0xB2 ||
        c == 0xB3 /*Іі*/ || c == 0xAF || c == 0xBF /*Її*/;
}

static bool name_ok(LPCSTR n)
{
    const size_t l = xr_strlen(n);
    if (!l || l > 24)
        return false;
    for (const char* c = n; *c; ++c)
    {
        const unsigned char u = (unsigned char)*c;
        if (!(u < 0x80 && isalnum(u)) && !cyrillic_1251(u) && u != ' ' && u != '-' && u != '_')
            return false;
    }
    return true;
}

// .ltx files drop spaces outside quotes: values are written quoted, and names used as keys spell a space "%20"
static xr_string quoted(LPCSTR v) { return xr_string("\"") + (v ? v : "") + "\""; }
static xr_string unquoted(LPCSTR v)
{
    xr_string s = v ? v : "";
    if (s.size() >= 2 && s.front() == '"' && s.back() == '"')
        s = s.substr(1, s.size() - 2);
    return s;
}
// and a Cyrillic letter is spelled %XX (its 1251 byte), so the key is plain ASCII whatever the .ltx reader does
static xr_string name_key(LPCSTR name)
{
    xr_string s;
    for (const char* c = name; *c; ++c)
    {
        const unsigned char u = (unsigned char)*c;
        if (u == ' ' || u >= 0x80)
        {
            string16 h;
            xr_sprintf(h, "%%%02X", u);
            s += h;
        }
        else
            s += *c;
    }
    return s;
}

// guest name -> kit id ("#" + 32 hex of SHA-256 over the key; "#" can't be in a name, so ids and old name-filed kits
// never mix up). The key itself never goes into a save.
static xr_map<xr_string, xr_string> g_kit_ids;

static xr_string key_hash(LPCSTR key)
{
    const xr_string in = xr_string("ogsr-coop-kit:") + key;
    u8 h[32]{};
    BCRYPT_ALG_HANDLE alg{};
    bool ok = BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) == 0 &&
        BCryptHash(alg, nullptr, 0, (PUCHAR)in.data(), ULONG(in.size()), h, sizeof(h)) == 0;
    if (alg)
        BCryptCloseAlgorithmProvider(alg, 0);
    if (!ok)
        return "";
    string128 hex;
    for (int i = 0; i < 16; ++i)
        xr_sprintf(hex + i * 2, sizeof(hex) - i * 2, "%02x", h[i]);
    return xr_string("#") + hex;
}

LPCSTR coop_kit_id(LPCSTR name)
{
    auto it = name ? g_kit_ids.find(name) : g_kit_ids.end();
    return it != g_kit_ids.end() ? it->second.c_str() : name;
}

void coop_kit_id_assign(LPCSTR name, LPCSTR key, const xr_vector<xr_string>& online_names)
{
    xr_string id = key && *key ? key_hash(key) : "";
    for (const xr_string& o : online_names) // same PC twice at once: the second keeps a kit of its own
        if (!id.empty() && o != name && g_kit_ids.count(o) && g_kit_ids[o] == id)
            id.clear();
    if (id.empty())
        g_kit_ids.erase(name);
    else
        g_kit_ids[name] = id;
}

u32 coop_names_claim(LPCSTR name, LPCSTR key, bool in_use)
{
    if (!name_ok(name)) // a guest sends its name already in 1251
        return ckBadName;
    if (in_use)
        return ckNameInUse;
    // co-op (2026-12-09 security review): the key goes into coop_names.ltx as a value -- a key carrying a line break
    // could write its own sections ("Duplicate section" on every later join) or forge another name's claim. Keys are
    // made as hex (coop_identity.ltx, 16 digits); anything else is treated as no key at all.
    if (key && *key)
    {
        const size_t n = xr_strlen(key);
        bool hex = n <= 64;
        for (size_t i = 0; hex && i < n; ++i)
            hex = isxdigit((unsigned char)key[i]) != 0;
        if (!hex)
        {
            Msg("! COOP: [%s] sent a malformed name key - treated as none", name);
            key = nullptr;
        }
    }
    string_path p;
    ltx_path(p, "coop_names.ltx");
    CInifile ini(p, FALSE, TRUE, TRUE); // read + write back
    const xr_string nk = name_key(name);
    if (ini.line_exist("claims", nk.c_str()))
    {
        LPCSTR have = ini.r_string("claims", nk.c_str());
        if (xr_strcmp(have, key ? key : ""))
            return ckNameClaimed;
        return ckOK;
    }
    if (!key || !*key)
        return ckOK; // an old guest without a key: let it in, but nothing to claim with
    ini.w_string("claims", nk.c_str(), key);
    Msg("* COOP: name [%s] claimed", name);
    return ckOK;
}

static void ident_path(string_path& out) { FS.update_path(out, "$fs_root$", "_appdata_guest_\\coop_identity.ltx"); }

void coop_identity(xr_string& name, xr_string& key, LPCSTR wanted_name)
{
    string_path p;
    ident_path(p);
    CInifile ini(p, FALSE, TRUE, TRUE);
    name = wanted_name && *wanted_name ? wanted_name : (ini.line_exist("identity", "name") ? unquoted(ini.r_string("identity", "name")) : "");
    name = name_cp1251(name.c_str());
    if (name.empty())
        name = "player";
    if (ini.line_exist("identity", "key"))
        key = ini.r_string("identity", "key");
    else
    {
        string64 k;
        std::random_device rd;
        xr_sprintf(k, "%08x%08x", u32(rd()), u32(rd()));
        key = k;
        ini.w_string("identity", "key", key.c_str());
    }
    ini.w_string("identity", "name", quoted(name.c_str()).c_str());
}

// co-op panel (main menu, Lua: coop.*) -------------------------------------------------------------------------------
static xr_string ident_read(LPCSTR sect, LPCSTR line)
{
    string_path p;
    ident_path(p);
    CInifile ini(p, TRUE, TRUE, FALSE);
    return ini.line_exist(sect, line) ? unquoted(ini.r_string(sect, line)) : "";
}

static void ident_write(LPCSTR sect, LPCSTR line, LPCSTR v)
{
    string_path p;
    ident_path(p);
    CInifile ini(p, FALSE, TRUE, TRUE);
    ini.w_string(sect, line, quoted(v).c_str());
}

LPCSTR coop_saved_name()
{
    static xr_string s;
    s = ident_read("identity", "name");
    return s.c_str();
}

LPCSTR coop_saved_address()
{
    static xr_string s;
    s = ident_read("identity", "address");
    return s.c_str();
}

// Steam join (NET_Steam.h) ------------------------------------------------------------------------------------------
static void clipboard_set(LPCSTR text)
{
    if (!OpenClipboard(nullptr))
        return;
    EmptyClipboard();
    const size_t n = xr_strlen(text) + 1;
    if (HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, n))
    {
        memcpy(GlobalLock(h), text, n);
        GlobalUnlock(h);
        if (!SetClipboardData(CF_TEXT, h))
            GlobalFree(h);
    }
    CloseClipboard();
}

// start Steam (the menu: so a friend's "Join Game" / invite reaches us); "" = running, else why not
LPCSTR coop_steam_start()
{
    if (strstr(Core.Params, "-coop_background")) // auto-test runs: no Steam
        return "off";
    const xr_string app = ident_read("steam", "appid"); // the game of the last Steam join, else the first STALKER owned
    return xrsteam_init(app.empty() ? 0 : (u32)atoi(app.c_str()));
}

// the host's join code ("steam:<appid>:<id>", also put on the clipboard), or why there's none (no "steam:" in front)
LPCSTR coop_steam_code()
{
    static string512 s;
    LPCSTR err = coop_steam_start();
    if (*err)
    {
        xr_strcpy(s, err);
        return s;
    }
    xr_sprintf(s, "steam:%u:%llu", xrsteam_appid(), xrsteam_my_id());
    clipboard_set(s);
    return s;
}

LPCSTR coop_steam_game() { return xrsteam_appid() ? xrsteam_game_name(xrsteam_appid()) : ""; }
LPCSTR coop_steam_join_request() { return xrsteam_take_join_request(); }

LPCSTR coop_take_refusal()
{
    static xr_string s;
    s = ident_read("last", "refused");
    if (!s.empty())
        ident_write("last", "refused", "");
    return s.c_str();
}

bool coop_panel_requested() { return !!strstr(Core.Params, "-coop_panel"); }

LPCSTR coop_mode() { return strstr(Core.Params, "-coop_connect ") ? "guest" : strstr(Core.Params, "-coop_listen") ? "host" : ""; }

// the guest profile (own saves/logs/settings, so host and guest can share a PC): fsgame_guest.ltx = fsgame.ltx with
// _appdata_ -> _appdata_guest_, and the player's settings copied over once
static bool file_there(LPCSTR p) { return GetFileAttributes(p) != INVALID_FILE_ATTRIBUTES; }

static void make_guest_profile()
{
    string_path fs, fsg, ud, udg, dir;
    FS.update_path(fs, "$fs_root$", "fsgame.ltx");
    FS.update_path(fsg, "$fs_root$", "fsgame_guest.ltx");
    FS.update_path(ud, "$fs_root$", "_appdata_\\user.ltx");
    FS.update_path(udg, "$fs_root$", "_appdata_guest_\\user.ltx");
    FS.update_path(dir, "$fs_root$", "_appdata_guest_");
    if (!file_there(fsg))
        if (IReader* r = FS.r_open(fs))
        {
            xr_string t((const char*)r->pointer(), r->length());
            FS.r_close(r);
            for (size_t at = 0; (at = t.find("_appdata_\\", at)) != xr_string::npos; at += xr_strlen("_appdata_guest_\\"))
                t.replace(at, xr_strlen("_appdata_\\"), "_appdata_guest_\\");
            if (IWriter* w = FS.w_open(fsg))
            {
                w->w(t.data(), u32(t.size()));
                FS.w_close(w);
            }
        }
    if (!file_there(udg) && file_there(ud))
    {
        CreateDirectory(dir, nullptr);
        CopyFile(ud, udg, TRUE);
    }
}

// start the game again with these switches (no paths in them); true = started
static bool coop_relaunch(LPCSTR args)
{
    string_path exe, dir;
    GetModuleFileName(nullptr, exe, sizeof(exe));
    xr_strcpy(dir, exe);
    if (char* sl = strrchr(dir, '\\'))
        *sl = 0;
    // a window tiled to one half of the screen comes back on the same half
    LPCSTR tile = strstr(Core.Params, "-coop_tile right") ? " -coop_tile right" : strstr(Core.Params, "-coop_tile") ? " -coop_tile left" : "";
    string2048 cl;
    xr_sprintf(cl, "\"%s\" %s%s", exe, args, tile);
    STARTUPINFO si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (!CreateProcess(exe, cl, nullptr, nullptr, FALSE, 0, nullptr, dir, &si, &pi))
    {
        Msg("! COOP: could not start the game again (error %u)", GetLastError());
        return false;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    Msg("* COOP: restarting with [%s]", args);
    return true;
}

// panel buttons: "" = this game restarts in that mode, else why it can't
// save = the save to host ("" = a new game): the game restarts as the host straight into it
LPCSTR coop_launch_host(LPCSTR save)
{
    if (save && (strchr(save, '(') || strchr(save, ')') || strchr(save, '/')))
        return tr("coop_panel_bad_save_name");
    // Steam running here (the menu starts it): the hosted game takes Steam joins too, under the same game
    string32 steam = "";
    if (xrsteam_appid())
        xr_sprintf(steam, " -coop_steam %u", xrsteam_appid());
    string512 args;
    if (save && *save)
        xr_sprintf(args, "-multi_instances -coop_listen%s -start server(%s/single/alife/load)client(localhost)", steam, save);
    else
        xr_sprintf(args, "-multi_instances -coop_listen%s -start server(all/single/alife/new)client(localhost)", steam);
    if (!coop_relaunch(args))
        return tr("coop_panel_cant_start");
    Console->Execute("quit");
    return "";
}

LPCSTR coop_launch_guest(LPCSTR name_typed, LPCSTR address)
{
    const xr_string name_s = name_cp1251(name_typed);
    LPCSTR name = name_s.c_str();
    if (!name_ok(name))
        return coop_kick_text(ckBadName);
    string64 host = "";
    u32 port = 0;
    u32 steam_app;
    u64 steam_host;
    const bool steam = xrsteam_parse_code(address, steam_app, steam_host);
    if (steam)
    {
        // Steam must start under the host's game here (the guest owns it too); the joining game starts it again
        static string512 err;
        xr_strcpy(err, xrsteam_init(steam_app));
        if (err[0])
            return err;
        string32 app;
        xr_sprintf(app, "%u", steam_app);
        ident_write("steam", "appid", app);
        xr_sprintf(host, "steam:%u:%llu", steam_app, steam_host);
    }
    else if (!address || sscanf(address, " %63[^: ]:%u", host, &port) < 1 || !host[0])
        return tr("coop_panel_need_address");
    xr_string n, k;
    coop_identity(n, k, name); // saves the name (and makes our claim key the first time)
    ident_write("identity", "address", address);
    make_guest_profile();
    string64 port_arg = "";
    if (port)
        xr_sprintf(port_arg, " -coop_port %u", port);
    string512 args;
    xr_sprintf(args, "-multi_instances -fsltx fsgame_guest.ltx -coop_connect %s%s -start server(all/single/alife/new)client(localhost)", host, port_arg);
    if (!coop_relaunch(args))
        return tr("coop_panel_cant_start");
    Console->Execute("quit");
    return "";
}

// guest: refused by / can't reach the host - back to the main menu with the panel open, saying why
void coop_guest_back_to_panel(LPCSTR why)
{
    ident_write("last", "refused", why ? why : "");
    if (strstr(Core.Params, "-coop_background")) // auto-test runs: the harness reads the log, no new window
        return;
    if (coop_relaunch("-multi_instances -fsltx fsgame_guest.ltx -coop_panel"))
        TerminateProcess(GetCurrentProcess(), 0);
}

LPCSTR coop_saved_password()
{
    static xr_string s;
    s = ident_read("identity", "password");
    return s.c_str();
}

void coop_set_password(LPCSTR pw)
{
    ident_write("identity", "password", pw ? pw : "");
    xrnet_set_password(pw);
}

void coop_use_saved_password()
{
    // -coop_password <pw> wins over the panel's (scripts / tests); no spaces in it
    if (const char* p = strstr(Core.Params, "-coop_password "))
    {
        string64 pw = "";
        sscanf(p + xr_strlen("-coop_password "), "%63s", pw);
        xrnet_set_password(pw);
        return;
    }
    xrnet_set_password(coop_saved_password());
}
