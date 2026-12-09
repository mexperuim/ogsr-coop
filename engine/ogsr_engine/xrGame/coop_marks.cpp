// COOP: shared map markers (the PDA map's user spots). They live on the host (saved with its game); either player can add,
// rename or remove one: the guest asks the host (ctMarkEdit), the host does it, and sends the whole list (ctMarks) on any
// change and every 2 s - the guest's map mirrors that list (a late joiner or a lost packet heals by itself).
#include "stdafx.h"
#include "coop_marks.h"
#include "coop_trade.h"
#include "Level.h"
#include "xrServer.h"
#include "xrServer_Objects.h"
#include "map_manager.h"
#include "map_location.h"
#include "Actor.h"

static LPCSTR sz(const shared_str& s) { return s.size() ? s.c_str() : ""; }

static void write_list(NET_Packet& P)
{
    P.w_begin(M_COOP_TRADE);
    P.w_u8(ctMarks);
    const u32 n_pos = P.w_tell();
    u16 n = 0;
    P.w_u16(0);
    for (auto& k : Level().MapManager().Locations())
    {
        CMapLocation* l = k.location;
        if (!l || !l->IsUserDefined() || n >= 100)
            continue;
        P.w_u16(k.object_id);
        P.w_stringZ(sz(k.spot_type));
        P.w_stringZ(sz(l->LevelName()));
        P.w_vec3(l->GetLastPosition());
        P.w_stringZ(l->GetHint() ? l->GetHint() : "");
        ++n;
    }
    P.w_seek(n_pos, &n, sizeof(n));
}

void coop_marks_host_update()
{
    if (!Level().Server || Level().CoopRemote())
        return;
    static u32 next_check = 0, next_send = 0, last_crc = 0;
    if (Device.dwTimeGlobal < next_check)
        return;
    next_check = Device.dwTimeGlobal + 500;
    NET_Packet P;
    write_list(P);
    const u32 crc = crc32(P.B.data, P.B.count);
    if (crc == last_crc && Device.dwTimeGlobal < next_send)
        return;
    if (crc != last_crc)
        Msg("* COOP marks: host list changed (%u bytes)", P.B.count);
    last_crc = crc;
    next_send = Device.dwTimeGlobal + 2000;
    Level().Server->coop_for_each_guest([&](CSE_Abstract* E, LPCSTR) { Level().Server->coop_send_to_actor(E->ID, P); });
}

static CMapLocation* user_loc(u16 id)
{
    for (auto& k : Level().MapManager().Locations())
        if (k.object_id == id && k.location && k.location->IsUserDefined())
            return k.location;
    return nullptr;
}

void coop_marks_host_edit(NET_Packet& P, u16 from_actor)
{
    const u8 kind = P.r_u8();
    if (kind == 0)
    {
        shared_str type, level, hint;
        Fvector pos;
        P.r_stringZ(type);
        P.r_stringZ(level);
        P.r_vec3(pos);
        P.r_stringZ(hint);
        // co-op (2026-12-09 security review): a guest can only add the marker players place (an unknown type hit an
        // R_ASSERT in CMapLocation and stopped the host)
        const shared_str user_type = READ_IF_EXISTS(pSettings, r_string, "user_spots", "spot_type", "red_location");
        if (type != user_type || P.r_overflow)
        {
            Msg("! COOP marks: guest [%u] sent a marker of type [%s] - ignored", from_actor, sz(type));
            return;
        }
        CMapLocation* ml = Level().MapManager().AddUserLocation(type, level, pos);
        ml->SetHint(hint);
        ml->SetSerializable(true);
        Msg("* COOP marks: guest [%u] adds [%s] on [%s]", from_actor, sz(hint), sz(level));
        return;
    }
    const u16 id = P.r_u16();
    CMapLocation* ml = user_loc(id);
    if (!ml)
        return;
    if (kind == 1)
    {
        shared_str hint;
        P.r_stringZ(hint);
        ml->SetHint(hint);
        Msg("* COOP marks: guest [%u] renames [%u] to [%s]", from_actor, id, sz(hint));
    }
    else
    {
        Level().MapManager().RemoveMapLocation(ml);
        Msg("* COOP marks: guest [%u] removes [%u]", from_actor, id);
    }
}

// guest -----------------------------------------------------------------------------------------------------------

static void send_edit(NET_Packet& P) { Level().Send(P, net_flags(TRUE, TRUE)); }

bool coop_marks_guest_add(const shared_str& type, const shared_str& level, const Fvector& pos, LPCSTR hint)
{
    if (!g_pGameLevel || !Level().CoopRemote())
        return false;
    NET_Packet P;
    P.w_begin(M_COOP_TRADE);
    P.w_u8(ctMarkEdit);
    P.w_u8(0);
    P.w_stringZ(sz(type));
    P.w_stringZ(sz(level));
    P.w_vec3(pos);
    P.w_stringZ(hint ? hint : "");
    send_edit(P);
    Msg("* COOP marks: guest asks to add [%s]", hint ? hint : "");
    return true;
}

bool coop_marks_guest_hint(u16 id, LPCSTR hint)
{
    if (!g_pGameLevel || !Level().CoopRemote())
        return false;
    NET_Packet P;
    P.w_begin(M_COOP_TRADE);
    P.w_u8(ctMarkEdit);
    P.w_u8(1);
    P.w_u16(id);
    P.w_stringZ(hint ? hint : "");
    send_edit(P);
    return true;
}

bool coop_marks_guest_remove(u16 id)
{
    if (!g_pGameLevel || !Level().CoopRemote())
        return false;
    NET_Packet P;
    P.w_begin(M_COOP_TRADE);
    P.w_u8(ctMarkEdit);
    P.w_u8(2);
    P.w_u16(id);
    send_edit(P);
    return true;
}

void coop_marks_guest_list(NET_Packet& P)
{
    CMapManager& M = Level().MapManager();
    xr_set<u16> keep;
    u32 added = 0, changed = 0, removed = 0;
    for (u16 n = P.r_u16(); n; --n)
    {
        const u16 id = P.r_u16();
        shared_str type, level, hint;
        Fvector pos;
        P.r_stringZ(type);
        P.r_stringZ(level);
        P.r_vec3(pos);
        P.r_stringZ(hint);
        keep.insert(id);
        CMapLocation* l = user_loc(id);
        if (!l)
        {
            l = xr_new<CMapLocation>(type.c_str(), id, true);
            M.Locations().emplace_back(SLocationKey(type, id));
            M.Locations().back().location = l;
            ++added;
        }
        else if (!l->GetLastPosition().similar(pos) || xr_strcmp(l->GetHint() ? l->GetHint() : "", sz(hint)))
            ++changed;
        l->InitUserSpot(level, pos);
        l->SetHint(hint);
    }
    xr_vector<CMapLocation*> gone;
    for (auto& k : M.Locations())
        if (k.location && k.location->IsUserDefined() && !keep.count(k.object_id))
            gone.push_back(k.location);
    for (CMapLocation* l : gone)
        M.RemoveMapLocation(l), ++removed;
    if (added || changed || removed)
        Msg("* COOP marks: guest map now %u markers (+%u ~%u -%u)", u32(keep.size()), added, changed, removed);
}

// -coop_test_marks: the host adds "host mark"; the guest then adds "guest mark", renames the host's to "renamed by
// guest" and removes its own - each step once the host's list shows the previous one
static CMapLocation* by_hint(LPCSTR hint, u16* id = nullptr)
{
    for (auto& k : Level().MapManager().Locations())
        if (k.location && k.location->IsUserDefined() && k.location->GetHint() && !xr_strcmp(k.location->GetHint(), hint))
        {
            if (id)
                *id = k.object_id;
            return k.location;
        }
    return nullptr;
}

void coop_marks_test_update()
{
    static int stage = -1;
    if (stage == -1)
        stage = strstr(Core.Params, "-coop_test_marks") ? 0 : 99;
    extern bool g_coop_guest_live;
    if (stage >= 99 || !Actor())
        return;
    const shared_str type = READ_IF_EXISTS(pSettings, r_string, "user_spots", "spot_type", "red_location");
    u16 id = 0;
    if (!Level().CoopRemote())
    {
        if (!g_coop_guest_live)
            return;
        CMapLocation* ml = Level().MapManager().AddUserLocation(type, Level().name(), Actor()->Position());
        ml->SetHint("host mark");
        ml->SetSerializable(true);
        Msg("* COOP: test marks: host added [host mark]");
        stage = 99;
        return;
    }
    switch (stage)
    {
    case 0:
        if (!by_hint("host mark"))
            return;
        coop_marks_guest_add(type, Level().name(), Actor()->Position(), "guest mark");
        stage = 1;
        break;
    case 1:
        if (!by_hint("guest mark") || !by_hint("host mark", &id))
            return;
        coop_marks_guest_hint(id, "renamed by guest");
        stage = 2;
        break;
    case 2:
        if (!by_hint("renamed by guest") || !by_hint("guest mark", &id))
            return;
        coop_marks_guest_remove(id);
        stage = 3;
        break;
    case 3:
        if (by_hint("guest mark"))
            return;
        Msg("* COOP: test marks: done (guest saw: host's mark, its own, the rename, its removal)");
        stage = 99;
        break;
    }
}
