#include "stdafx.h"
// COOP: the guest's kit (items + money) is kept by the host as plain data, per guest name, and written next to each
// host save (<save>.coop). When the guest leaves, its items are removed from the world (xrServer, eDisconnect) after
// being recorded here; when it joins again - later that session, after a level change, or another day from a save -
// the same items are recreated in its inventory instead of the starter loadout.
//
// What the host knows about a guest item: which items it carries (authoritative - every pickup/give/trade goes through
// the host). What only the guest knows exactly: ammo left in magazines and boxes, condition. The guest reports those
// every 2 s (ctKitState) and the host uses the latest report when it records the kit.

#include "coop_trade.h"
#include "coop_kit.h"
#include "coop_names.h"
#include "../xr_3da/NET_Server_Trash/NET_ENet.h"
#include "Level.h"
#include "xrServer.h"
#include "xrServer_Objects_ALife_Items.h"
#include "xrServer_Objects_ALife_Monsters.h"
#include "Actor.h"
#include "Inventory.h"
#include "Artifact.h"
#include "CustomOutfit.h"
#include "inventory_item.h"
#include "Weapon.h"
#include "WeaponAmmo.h"
#include "Bolt.h"
#include "ActorCondition.h"
#include "game_news.h"
#include "string_table.h"

namespace
{
struct SKitItem
{
    shared_str section;
    float condition{1.f};
    u8 kind{}; // 0 plain, 1 weapon, 2 ammo box
    u16 count{}; // weapon: rounds in the magazine; ammo: rounds in the box
    u8 ammo_type{};
    u8 addons{};
    bool equipped{}; // was in a slot (worn armour, weapons in hand slots)
};
struct SCondition
{
    float health{1.f}, radiation{}, psy_health{1.f}, satiety{1.f}, thirst{}, power{1.f};
};
struct SKit
{
    u32 money{};
    xr_vector<SKitItem> items;
    SCondition cond;
    shared_str level; // where the guest was (empty = unknown): it comes back there on the same level
    Fvector pos{};
    float yaw{};
};
xr_map<shared_str, SKit> g_kits; // guest name -> kit

struct SItemState
{
    float condition;
    u16 count;
    u8 ammo_type;
    u8 addons;
    bool equipped;
    bool on_belt;
};
xr_map<u16, xr_map<u16, SItemState>> g_reports; // guest actor id -> item id -> last reported state
struct SPending
{
    u32 money{};
    xr_vector<u16> equip;
    SCondition cond;
};
xr_map<u16, SPending> g_pending; // guest actor id -> what to tell the guest once it is in
xr_map<u16, SCondition> g_cond_reports; // guest actor id -> last reported condition
} // namespace

// ---- guest: report the exact state of what it carries -----------------------------------------------------------

// ---- durability of what a guest carries -----------------------------------------------------------------------------
// Only the host knows an item's real durability (scripts set it on the host's copy). When a guest takes an item, the host
// sends it until the guest's kit report says it has it; from then on the guest's wear is copied back to the host.
static xr_map<u16, u16> g_cond_pending; // host: item -> guest that still needs its durability
static xr_set<u16> g_cond_known; // guest: items whose durability came from the host

void coop_kit_cond_needed(u16 item, u16 guest_actor) { g_cond_pending[item] = guest_actor; }

static void coop_kit_cond_send()
{
    static u32 next = 0;
    if (g_cond_pending.empty() || Device.dwTimeGlobal < next || !Level().Server)
        return;
    next = Device.dwTimeGlobal + 1000;
    for (auto it = g_cond_pending.begin(); it != g_cond_pending.end();)
    {
        CInventoryItem* I = smart_cast<CInventoryItem*>(Level().Objects.net_Find(it->first));
        if (!I || !I->object().H_Parent() || I->object().H_Parent()->ID() != it->second) // gone / not the guest's any more
        {
            it = g_cond_pending.erase(it);
            continue;
        }
        NET_Packet P;
        P.w_begin(M_COOP_TRADE);
        P.w_u8(ctItemCond);
        P.w_u16(it->first);
        P.w_float(I->GetCondition());
        Level().Server->coop_send_to_actor(it->second, P);
        ++it;
    }
}

void coop_kit_apply_item_cond(NET_Packet& P)
{
    const u16 id = P.r_u16();
    const float c = P.r_float();
    if (CInventoryItem* I = smart_cast<CInventoryItem*>(Level().Objects.net_Find(id)))
    {
        if (!g_cond_known.count(id) || _abs(I->GetCondition() - c) > 0.001f)
            Msg("* COOP kit: [%s] id[%u] durability %.2f (from the host)", I->object().cNameSect().c_str(), id, c);
        I->SetCondition(c);
        g_cond_known.insert(id);
    }
}

// ---- autodoctor for a guest ------------------------------------------------------------------------------------
// The host's autodoctor is a script (ogse_autodoc) and a guest runs none, so the guest's engine runs the same rule
// for its own player: with an autodoctor on the belt it heals / restores power / gives anti-rad when below the
// device's thresholds, one charge each; cartridges used while it is on the belt refill the charges. Charges are kept
// in this player's app data (they go wherever the guest plays).
struct SCoopAutodoc
{
    bool loaded = false;
    int full = 0;
    float health_dlt = 0, stamina_dlt = 0, radiation_dlt = 0, th_h = 0, th_s = 0, th_r = 0;
    float th_r_min = 0; // long exposure: radiation at least this for longer than max_rad_ms -> anti-rad too
    u32 max_rad_ms = 0;
    u32 rad_since = 0; // when the radiation last rose to th_r_min (0 = below it)
    float bleed_begin = 0; // the bleeding when a heal started: each 300 ms a tenth of it closes, until it stops
    u32 bleed_next = 0;
    int ch_h = 0, ch_s = 0, ch_r = 0;
    u32 next = 0;
};
static SCoopAutodoc g_ad;

static void coop_autodoc_path(string_path& fn) { FS.update_path(fn, "$app_data_root$", "coop_autodoc.ltx"); }

static void coop_autodoc_load()
{
    if (g_ad.loaded || !pSettings->section_exist("autodoctor"))
        return;
    g_ad.loaded = true;
    g_ad.full = READ_IF_EXISTS(pSettings, r_s32, "autodoctor", "ad_full_charges", 10);
    g_ad.health_dlt = READ_IF_EXISTS(pSettings, r_float, "autodoctor", "ad_health_dlt", 0.3f);
    g_ad.stamina_dlt = READ_IF_EXISTS(pSettings, r_float, "autodoctor", "ad_stamina_dlt", 0.5f);
    g_ad.radiation_dlt = READ_IF_EXISTS(pSettings, r_float, "autodoctor", "ad_radiation_dlt", 0.3f);
    g_ad.th_h = READ_IF_EXISTS(pSettings, r_float, "autodoctor", "ad_threshold_h", 0.3f);
    g_ad.th_s = READ_IF_EXISTS(pSettings, r_float, "autodoctor", "ad_threshold_s", 0.2f);
    g_ad.th_r = READ_IF_EXISTS(pSettings, r_float, "autodoctor", "ad_threshold_r", 0.5f);
    g_ad.th_r_min = READ_IF_EXISTS(pSettings, r_float, "autodoctor", "ad_threshold_r_min", 0.1f);
    g_ad.max_rad_ms = u32(READ_IF_EXISTS(pSettings, r_s32, "autodoctor", "ad_max_rad_seconds", 15)) * 1000;
    string_path fn;
    coop_autodoc_path(fn);
    if (FS.exist(fn))
    {
        CInifile ini(fn);
        if (ini.section_exist("charges"))
        {
            g_ad.ch_h = READ_IF_EXISTS((&ini), r_s32, "charges", "h", 0);
            g_ad.ch_s = READ_IF_EXISTS((&ini), r_s32, "charges", "s", 0);
            g_ad.ch_r = READ_IF_EXISTS((&ini), r_s32, "charges", "r", 0);
        }
    }
}

static void coop_autodoc_save()
{
    string_path fn;
    coop_autodoc_path(fn);
    CInifile ini(fn, FALSE, FALSE, TRUE);
    ini.w_s32("charges", "h", g_ad.ch_h);
    ini.w_s32("charges", "s", g_ad.ch_s);
    ini.w_s32("charges", "r", g_ad.ch_r);
}

static void coop_autodoc_news(LPCSTR msg_id, LPCSTR sound)
{
    GAME_NEWS_DATA news;
    string1024 buf;
    xr_sprintf(buf, "%%c[255,160,160,160]%s\\n%%c[default]%s", CStringTable().translate("ogse_autodoc_message_head_text").c_str(), CStringTable().translate(msg_id).c_str());
    news.news_text = buf;
    news.texture_name = "ui\\ui_iconsTotal";
    news.tex_rect.set(0.f, 188.f, 83.f, 47.f);
    news.show_time = 3000;
    Actor()->AddGameNews(news);
    if (sound)
    {
        string_path f;
        if (FS.exist(f, "$game_sounds$", sound, ".ogg"))
        {
            ref_sound snd;
            snd.create(sound, st_Effect, sg_SourceType);
            Fvector zero{};
            snd.play_no_feedback(Actor(), sm_2D, 0.f, &zero);
        }
    }
    Msg("* COOP autodoc: %s (charges h%d s%d r%d)", msg_id, g_ad.ch_h, g_ad.ch_s, g_ad.ch_r);
}

static bool coop_autodoc_on_belt()
{
    for (PIItem I : Actor()->inventory().m_belt)
        if (I && I->object().cNameSect() == "autodoctor")
            return true;
    return false;
}

// guest: an item of ours was used (eaten) - cartridges refill the autodoctor on the belt
void coop_autodoc_item_used(LPCSTR section)
{
    if (!g_pGameLevel || !Level().CoopRemote() || !Actor() || !section || strncmp(section, "cartridge_", 10))
        return;
    coop_autodoc_load();
    if (!g_ad.loaded || !coop_autodoc_on_belt())
        return;
    const char k = section[10];
    if (k == 'a' || k == 'h')
        g_ad.ch_h = g_ad.full;
    if (k == 'a' || k == 's')
        g_ad.ch_s = g_ad.full;
    if (k == 'a' || k == 'r')
        g_ad.ch_r = g_ad.full;
    coop_autodoc_save();
    coop_autodoc_news("ogse_autodoc_start_check_text", "device\\pda\\pda_news");
}

static void coop_autodoc_guest_update()
{
    if (!Actor()->g_Alive())
        return;
    CActorCondition& cb = Actor()->conditions();
    if (g_ad.bleed_begin > 0.f && Device.dwTimeGlobal >= g_ad.bleed_next) // the heal closes the wounds bit by bit
    {
        g_ad.bleed_next = Device.dwTimeGlobal + 300;
        cb.ChangeBleeding(g_ad.bleed_begin / 10.f);
        if (cb.BleedingSpeed() <= 0.f)
        {
            Msg("* COOP autodoc: bleeding stopped");
            g_ad.bleed_begin = 0.f;
        }
    }
    if (Device.dwTimeGlobal < g_ad.next)
        return;
    g_ad.next = Device.dwTimeGlobal + 500;
    coop_autodoc_load();
    if (!g_ad.loaded || !coop_autodoc_on_belt())
        return;
    CActorCondition& c = Actor()->conditions();
    bool changed = false;
    if (g_ad.ch_h > 0 && c.GetHealth() < g_ad.th_h)
    {
        c.ChangeHealth(g_ad.health_dlt);
        if (c.BleedingSpeed() > 0.f) // and it starts closing the wounds (ogse_autodoc heal_wounds_per_turn)
        {
            g_ad.bleed_begin = _max(g_ad.bleed_begin, c.BleedingSpeed());
            if (!g_ad.bleed_next || Device.dwTimeGlobal >= g_ad.bleed_next)
                g_ad.bleed_next = Device.dwTimeGlobal;
            Msg("* COOP autodoc: closing the wounds (bleeding %.3f)", c.BleedingSpeed());
        }
        --g_ad.ch_h, changed = true;
        coop_autodoc_news("ogse_autodoc_ad_healing_msg_text", "HEV\\administering-anti-rad");
    }
    if (g_ad.ch_s > 0 && c.GetPower() <= g_ad.th_s)
    {
        c.ChangePower(g_ad.stamina_dlt);
        --g_ad.ch_s, changed = true;
        coop_autodoc_news("ogse_autodoc_ad_stimulator_msg_text", "HEV\\administering-anti-rad");
    }
    // radiation: high now, or above the low mark for too long (ogse_autodoc long_time_exposure)
    if (c.GetRadiation() >= g_ad.th_r_min)
    {
        if (!g_ad.rad_since)
            g_ad.rad_since = Device.dwTimeGlobal;
    }
    else
        g_ad.rad_since = 0;
    const bool long_exposure = g_ad.rad_since && g_ad.max_rad_ms && Device.dwTimeGlobal - g_ad.rad_since > g_ad.max_rad_ms;
    if (g_ad.ch_r > 0 && (c.GetRadiation() >= g_ad.th_r || long_exposure))
    {
        c.ChangeRadiation(-g_ad.radiation_dlt);
        --g_ad.ch_r, changed = true;
        g_ad.rad_since = 0;
        coop_autodoc_news(long_exposure ? "ogse_autodoc_rad_long_exposure_2_text" : "ogse_autodoc_antirad_sys_name_text", "HEV\\administering-anti-rad");
    }
    if (changed)
    {
        g_ad.next = Device.dwTimeGlobal + 2000; // let the change land before judging again
        coop_autodoc_save();
    }
}

void coop_kit_guest_update()
{
    if (!g_pGameLevel || !Level().CoopRemote() || !Actor())
        return;
    coop_autodoc_guest_update();
    // -coop_test_autodoc (guest): put the autodoctor on the belt, then load it with a cartridge
    static const bool ad_test = !!strstr(Core.Params, "-coop_test_autodoc");
    if (ad_test)
    {
        for (PIItem I : Actor()->inventory().m_ruck)
            if (I->object().cNameSect() == "autodoctor" && Actor()->inventory().Belt(I))
            {
                Msg("* COOP: test wears the autodoctor");
                break;
            }
        if (coop_autodoc_on_belt())
            for (PIItem I : Actor()->inventory().m_ruck)
                if (!strncmp(I->object().cNameSect().c_str(), "cartridge_", 10))
                {
                    Msg("* COOP: test uses [%s]", I->object().cNameSect().c_str());
                    Actor()->inventory().Eat(I);
                    break;
                }
    }
    // -coop_test_artbelt (guest): wear every artefact we hold
    static const bool art_test = !!strstr(Core.Params, "-coop_test_artbelt");
    if (art_test && !Actor()->GetOutfit())
        for (PIItem I : Actor()->inventory().m_ruck)
            if (smart_cast<CCustomOutfit*>(I) && Actor()->inventory().Slot(I))
            {
                Msg("* COOP: test puts on [%s] (%u belt slots)", I->object().cNameSect().c_str(), Actor()->inventory().BeltSlotsCount());
                break;
            }
    if (art_test)
        for (PIItem I : Actor()->inventory().m_ruck)
            if (smart_cast<CArtefact*>(I) && Actor()->inventory().Belt(I))
            {
                Msg("* COOP: test wears [%s] on the belt", I->object().cNameSect().c_str());
                break;
            }
    static u32 next = 0;
    if (Device.dwTimeGlobal < next)
        return;
    next = Device.dwTimeGlobal + 2000;

    NET_Packet P;
    P.w_begin(M_COOP_TRADE);
    P.w_u8(ctKitState);
    const TIItemContainer& all = Actor()->inventory().m_all;
    const u8 n = u8(_min(all.size(), size_t(250)));
    P.w_u8(n);
    for (u8 i = 0; i < n; ++i)
    {
        PIItem I = all[i];
        P.w_u16(I->object().ID());
        P.w_float(I->GetCondition());
        u16 count = 0;
        u8 type = 0, addons = 0;
        if (CWeapon* W = smart_cast<CWeapon*>(I))
        {
            count = u16(W->GetAmmoElapsed());
            type = u8(W->m_ammoType);
            addons = W->GetAddonsState();
        }
        else if (CWeaponAmmo* A = smart_cast<CWeaponAmmo*>(I))
            count = A->m_boxCurr;
        P.w_u16(count);
        P.w_u8(type);
        P.w_u8(addons);
        // bit 1: in a slot; bit 2: we got the host's durability for it (from then on our condition is the real one);
        // bit 4: on the belt (artefacts: the host's scripts judge their side effects)
        P.w_u8((I->m_eItemPlace == eItemPlaceSlot ? 1 : 0) | (g_cond_known.count(I->object().ID()) ? 2 : 0) | (I->m_eItemPlace == eItemPlaceBelt ? 4 : 0));
    }
    CActorCondition& c = Actor()->conditions();
    P.w_float(c.GetHealth());
    P.w_float(c.GetRadiation());
    P.w_float(c.GetPsyHealth());
    P.w_float(c.GetSatiety());
    P.w_float(c.GetThirst());
    P.w_float(c.GetPower());
    Level().Send(P, net_flags(TRUE, TRUE));

    // trace (auto-test): what the guest carries, whenever that changes - sorted sections + money
    static const bool trace = !!strstr(Core.Params, "-coop_trace");
    if (trace)
    {
        xr_vector<xr_string> names;
        for (PIItem I : all)
            names.push_back(I->object().cNameSect().c_str());
        std::sort(names.begin(), names.end());
        xr_string line;
        for (const xr_string& s : names)
            line += s + " ";
        static xr_string last;
        line += "| " + std::to_string(Actor()->get_money());
        if (line != last)
        {
            last = line;
            Msg("* COOP kit: guest carries: %s", line.c_str());
        }
    }
}

// host: what a guest wears on its belt, as it last reported it ("sect,sect,..."; scripts: coop.guest_belt)
LPCSTR coop_kit_guest_belt(u16 guest_actor)
{
    static xr_string out;
    out.clear();
    auto it = g_reports.find(guest_actor);
    if (it == g_reports.end())
        return "";
    for (const auto& [id, s] : it->second)
        if (s.on_belt)
            if (CObject* O = Level().Objects.net_Find(id))
                out += (out.empty() ? "" : ",") + xr_string(O->cNameSect().c_str());
    return out.c_str();
}

void coop_kit_receive_state(NET_Packet& P, u16 guest_actor)
{
    xr_map<u16, SItemState>& r = g_reports[guest_actor];
    r.clear();
    const u8 n = P.r_u8();
    for (u8 i = 0; i < n; ++i)
    {
        const u16 id = P.r_u16();
        SItemState s;
        s.condition = P.r_float();
        s.count = P.r_u16();
        s.ammo_type = P.r_u8();
        s.addons = P.r_u8();
        const u8 flags = P.r_u8();
        s.equipped = (flags & 1) != 0;
        s.on_belt = (flags & 4) != 0;
        r[id] = s;
        // durability: until the guest has our value for the item (bit 2), its 100% is just its copy's default
        if (flags & 2)
        {
            g_cond_pending.erase(id);
            if (CInventoryItem* I = smart_cast<CInventoryItem*>(Level().Objects.net_Find(id)))
                if (I->object().H_Parent() && I->object().H_Parent()->ID() == guest_actor)
                    I->SetCondition(s.condition); // the guest's wear (it shoots / gets hit with it)
        }
    }
    if (!P.r_eof())
    {
        SCondition& c = g_cond_reports[guest_actor];
        c.health = P.r_float();
        c.radiation = P.r_float();
        c.psy_health = P.r_float();
        c.satiety = P.r_float();
        c.thirst = P.r_float();
        c.power = P.r_float();
    }
}

// ---- host: record / restore ---------------------------------------------------------------------------------------

// a guest's kit by its kit id; a kit still filed under its name (saves from before ids) moves over to the id
static xr_map<shared_str, SKit>::iterator kit_find(LPCSTR name)
{
    if (!name || !name[0])
        return g_kits.end();
    LPCSTR id = coop_kit_id(name);
    auto it = g_kits.find(id);
    if (it == g_kits.end() && xr_strcmp(id, name))
    {
        auto old = g_kits.find(name);
        if (old != g_kits.end())
        {
            g_kits[id] = old->second;
            g_kits.erase(old);
            Msg("* COOP kit: [%s]'s kit now follows its key, not its name", name);
            it = g_kits.find(id);
        }
    }
    return it;
}

static bool kit_item_of(u16 id, const xr_map<u16, SItemState>* rep, SKitItem& k)
{
    {
        CSE_Abstract* E = Level().Server->ID_to_entity(id);
        if (!E || !smart_cast<CSE_ALifeInventoryItem*>(E))
            return false;
        k.section = E->s_name;
        CObject* O = Level().Objects.net_Find(id);
        CInventoryItem* I = O ? smart_cast<CInventoryItem*>(O) : nullptr;
        if (I && I->IsQuestItem())
            return false; // never carried over (a guest should not end up holding one anyway)
        if (O && smart_cast<CBolt*>(O))
            return false; // every actor gets its bolt on spawn anyway
        if (I)
            k.condition = I->GetCondition();
        if (CWeapon* W = O ? smart_cast<CWeapon*>(O) : nullptr)
        {
            k.kind = 1;
            k.count = u16(W->GetAmmoElapsed());
            k.ammo_type = u8(W->m_ammoType);
            k.addons = W->GetAddonsState();
        }
        else if (CWeaponAmmo* A = O ? smart_cast<CWeaponAmmo*>(O) : nullptr)
        {
            k.kind = 2;
            k.count = A->m_boxCurr;
        }
        if (rep)
            if (auto s = rep->find(id); s != rep->end())
            {
                // the guest's own report (security review 2026-12-09: bounded by what the item can hold - a report
                // could carry any count, addons it never attached, or NaN, and the kit hands it back on rejoin)
                const float c = s->second.condition;
                if (c >= 0.f && c <= 1.f)
                    k.condition = c;
                CWeapon* W = smart_cast<CWeapon*>(O);
                CWeaponAmmo* A = smart_cast<CWeaponAmmo*>(O);
                if (k.kind == 1 && W)
                    k.count = std::min<u16>(s->second.count, u16(std::max(0, W->GetAmmoMagSize())));
                else if (k.kind == 2 && A)
                    k.count = std::min<u16>(s->second.count, A->m_boxSize);
                if (k.kind == 1 && W)
                {
                    if (s->second.ammo_type < W->m_ammoTypes.size())
                        k.ammo_type = s->second.ammo_type;
                    k.addons &= s->second.addons; // the host attaches every addon (ctAddon): only removals count
                }
                k.equipped = s->second.equipped;
            }
        return true;
    }
}

void coop_kit_capture(CSE_Abstract* guest_actor, LPCSTR name)
{
    if (!guest_actor || !name || !name[0] || !Level().Server)
        return;
    SKit kit;
    if (CSE_ALifeTraderAbstract* T = smart_cast<CSE_ALifeTraderAbstract*>(guest_actor))
        kit.money = T->m_dwMoney;
    if (CObject* O = Level().Objects.net_Find(guest_actor->ID))
        if (CActor* A = smart_cast<CActor*>(O))
            kit.money = A->get_money(); // the host's copy holds the guest's money (coop_set_money)

    const xr_map<u16, SItemState>* rep = nullptr;
    if (auto it = g_reports.find(guest_actor->ID); it != g_reports.end())
        rep = &it->second;

    for (u16 id : guest_actor->children)
    {
        SKitItem k;
        if (!kit_item_of(id, rep, k))
            continue;
        kit.items.push_back(k);
    }
    if (auto c = g_cond_reports.find(guest_actor->ID); c != g_cond_reports.end())
        kit.cond = c->second;
    else if (CObject* O = Level().Objects.net_Find(guest_actor->ID))
        if (CActor* A = smart_cast<CActor*>(O))
            kit.cond.health = A->GetfHealth();
    if (CActor* A = smart_cast<CActor*>(Level().Objects.net_Find(guest_actor->ID)); A && A->g_Alive())
    {
        kit.level = Level().name();
        kit.pos = A->Position();
        if (CSE_ALifeCreatureAbstract* cr = smart_cast<CSE_ALifeCreatureAbstract*>(guest_actor))
            kit.yaw = cr->o_torso.yaw; // facing, as the guest last reported it
    }
    if (kit.cond.health <= 0.f)
        kit.cond = SCondition{}; // left dead: back at full health (and with the kit)
    if (xr_strcmp(coop_kit_id(name), name))
        g_kits.erase(name); // an old name-filed copy: the id one is current
    g_kits[coop_kit_id(name)] = kit;
    g_reports.erase(guest_actor->ID);
    g_cond_reports.erase(guest_actor->ID);
    Msg("* COOP kit: recorded [%s]: %u items, %u RU, health %.2f rad %.2f", name, u32(kit.items.size()), kit.money, kit.cond.health, kit.cond.radiation);
}

void coop_kit_capture_live()
{
    if (!g_pGameLevel || !Level().Server)
        return;
    Level().Server->coop_for_each_guest([](CSE_Abstract* actor, LPCSTR name) { coop_kit_capture(actor, name); });
}

bool coop_kit_restore(LPCSTR name, CSE_Abstract* guest_actor, const std::function<CSE_Abstract*(LPCSTR, const std::function<void(CSE_Abstract*)>&)>& spawn)
{
    auto it = kit_find(name);
    if (it == g_kits.end())
        return false;
    const SKit& kit = it->second;
    if (CSE_ALifeTraderAbstract* T = smart_cast<CSE_ALifeTraderAbstract*>(guest_actor))
        T->m_dwMoney = kit.money;
    if (CSE_ALifeCreatureAbstract* C = smart_cast<CSE_ALifeCreatureAbstract*>(guest_actor))
        C->fHealth = kit.cond.health;
    SPending& pending = g_pending[guest_actor->ID];
    pending.money = kit.money;
    pending.equip.clear();
    pending.cond = kit.cond;
    u32 n = 0;
    for (const SKitItem& k : kit.items)
    {
        CSE_Abstract* E = spawn(k.section.c_str(), [&](CSE_Abstract* I) {
            if (CSE_ALifeInventoryItem* II = smart_cast<CSE_ALifeInventoryItem*>(I))
                II->m_fCondition = k.condition;
            if (CSE_ALifeItemWeapon* W = smart_cast<CSE_ALifeItemWeapon*>(I))
            {
                W->a_elapsed = k.count;
                W->ammo_type = k.ammo_type;
                W->m_addon_flags.assign(k.addons);
            }
            else if (CSE_ALifeItemAmmo* A = smart_cast<CSE_ALifeItemAmmo*>(I))
                A->a_elapsed = k.count;
        });
        if (!E)
        {
            Msg("! COOP kit: [%s] item [%s] can't be recreated - skipped", name, k.section.c_str());
            continue;
        }
        if (k.equipped)
            pending.equip.push_back(E->ID);
        ++n;
    }
    Msg("* COOP kit: restored [%s]: %u items, %u RU, health %.2f rad %.2f", name, n, kit.money, kit.cond.health, kit.cond.radiation);
    return true;
}

// host, every frame: once the guest is in, tell it its money and which items go back into slots
void coop_kit_host_update()
{
    coop_kit_cond_send();
    extern bool g_coop_guest_live;
    if (g_pending.empty() || !g_coop_guest_live || !g_pGameLevel || !Level().Server)
        return;
    for (auto it = g_pending.begin(); it != g_pending.end();)
    {
        CObject* O = Level().Objects.net_Find(it->first);
        CActor* A = O ? smart_cast<CActor*>(O) : nullptr;
        if (!A)
        {
            ++it;
            continue;
        }
        const SPending& pd = it->second;
        A->set_money(pd.money, false);
        NET_Packet M;
        M.w_begin(M_COOP_TRADE);
        M.w_u8(ctMoney);
        M.w_u16(A->ID());
        M.w_u32(pd.money);
        Level().Server->coop_send_to_actor(A->ID(), M);
        if (!pd.equip.empty())
        {
            NET_Packet E;
            E.w_begin(M_COOP_TRADE);
            E.w_u8(ctEquip);
            E.w_u8(u8(_min(pd.equip.size(), size_t(250))));
            for (size_t i = 0; i < pd.equip.size() && i < 250; ++i)
                E.w_u16(pd.equip[i]);
            Level().Server->coop_send_to_actor(A->ID(), E);
        }
        NET_Packet C;
        C.w_begin(M_COOP_TRADE);
        C.w_u8(ctCondition);
        for (float f : {pd.cond.health, pd.cond.radiation, pd.cond.psy_health, pd.cond.satiety, pd.cond.thirst, pd.cond.power})
            C.w_float(f);
        Level().Server->coop_send_to_actor(A->ID(), C);
        it = g_pending.erase(it);
    }
}

// guest: put the restored armour / weapons back into their slots
void coop_kit_apply_equip(NET_Packet& P)
{
    const u8 n = P.r_u8();
    for (u8 i = 0; i < n; ++i)
    {
        CObject* O = Level().Objects.net_Find(P.r_u16());
        CInventoryItem* I = O ? smart_cast<CInventoryItem*>(O) : nullptr;
        if (I && Actor() && O->H_Parent() == Actor())
            Actor()->inventory().Slot(I, true);
    }
}

// guest: health, radiation, hunger... as they were when it left
void coop_kit_apply_condition(NET_Packet& P)
{
    SCondition t;
    t.health = P.r_float();
    t.radiation = P.r_float();
    t.psy_health = P.r_float();
    t.satiety = P.r_float();
    t.thirst = P.r_float();
    t.power = P.r_float();
    if (!Actor())
        return;
    CActorCondition& c = Actor()->conditions();
    c.ChangeHealth(t.health - c.GetHealth());
    c.ChangeRadiation(t.radiation - c.GetRadiation());
    c.ChangePsyHealth(t.psy_health - c.GetPsyHealth());
    c.ChangeSatiety(t.satiety - c.GetSatiety());
    c.ChangeThirst(t.thirst - c.GetThirst());
    c.ChangePower(t.power - c.GetPower());
    Msg("* COOP kit: condition restored: health %.2f rad %.2f satiety %.2f", c.GetHealth(), c.GetRadiation(), c.GetSatiety());
}

// ---- next to each host save ---------------------------------------------------------------------------------------


// ---- gear a story scene takes from a guest (Duty capture) ----------------------------------------------------------
// The host's gear goes into a story box (the game's code); a guest's items are not A-Life objects (they would not
// survive a save in that box), so they are recorded here per guest kit id + tag, removed from the guest, and handed
// back with coop_kit_give_back. A guest not in the game then gets them in its kit record (back on its next join).
// Saved in <save>.coop with the kits.
xr_map<shared_str, xr_map<shared_str, xr_vector<SKitItem>>> g_held; // kit id -> tag -> items

static u32 kit_hold(u16 guest, LPCSTR tag, LPCSTR only);
u32 coop_kit_hold(u16 guest, LPCSTR tag) { return kit_hold(guest, tag, nullptr); }
// only the items of these sections ("a,b,c")
u32 coop_kit_hold_only(u16 guest, LPCSTR tag, LPCSTR sections) { return kit_hold(guest, tag, sections ? sections : ""); }

static u32 kit_hold(u16 guest, LPCSTR tag, LPCSTR only)
{
    if (xrnet_is_guest() || !g_pGameLevel || !Level().Server || !tag || !tag[0])
        return 0;
    CSE_Abstract* GE = nullptr;
    shared_str name;
    Level().Server->coop_for_each_guest([&](CSE_Abstract* E, LPCSTR n) {
        if (E->ID == guest)
        {
            GE = E;
            name = n;
        }
    });
    if (!GE || !name.size())
        return 0;
    const xr_map<u16, SItemState>* rep = nullptr;
    if (auto it = g_reports.find(GE->ID); it != g_reports.end())
        rep = &it->second;
    xr_vector<SKitItem>& held = g_held[coop_kit_id(name.c_str())][tag];
    xr_vector<u16> take;
    for (u16 id : GE->children)
    {
        CSE_Abstract* E = Level().Server->ID_to_entity(id);
        if (!E)
            continue;
        const shared_str& sect = E->s_name;
        if (sect == "device_pda" || sect == "device_torch") // what the game leaves the host too
            continue;
        if (only)
        {
            string256 want;
            xr_sprintf(want, ",%s,", sect.c_str());
            string4096 list;
            xr_sprintf(list, ",%s,", only);
            if (!strstr(list, want))
                continue;
        }
        SKitItem k;
        if (!kit_item_of(id, rep, k))
            continue;
        held.push_back(k);
        take.push_back(id);
    }
    for (u16 id : take)
        if (CGameObject* GO = smart_cast<CGameObject*>(Level().Objects.net_Find(id)))
            GO->DestroyObject();
    Msg("* COOP kit: [%s] gear held for [%s]: %u items", name.c_str(), tag, u32(take.size()));
    return u32(take.size());
}

u32 coop_kit_give_back(LPCSTR tag)
{
    if (xrnet_is_guest() || !g_pGameLevel || !Level().Server || !tag || !tag[0])
        return 0;
    u32 total = 0;
    for (auto it = g_held.begin(); it != g_held.end();)
    {
        auto t = it->second.find(tag);
        if (t != it->second.end())
        {
            u16 gid = u16(-1);
            Level().Server->coop_for_each_guest([&](CSE_Abstract* E, LPCSTR n) {
                if (!xr_strcmp(coop_kit_id(n), it->first.c_str()))
                    gid = E->ID;
            });
            CActor* A = gid != u16(-1) ? smart_cast<CActor*>(Level().Objects.net_Find(gid)) : nullptr;
            for (const SKitItem& k : t->second)
            {
                if (A)
                    coop_lua_spawn_for_guest(gid, k.section.c_str(), k.condition, k.kind ? int(k.count) : -1, k.kind == 1 ? int(k.addons) : -1,
                                             k.kind == 1 ? int(k.ammo_type) : -1);
                else
                {
                    SKitItem b = k;
                    b.equipped = false;
                    g_kits[it->first].items.push_back(b);
                }
            }
            Msg("* COOP kit: [%s] gear [%s] given back: %u items %s", it->first.c_str(), tag, u32(t->second.size()),
                A ? "to the guest" : "into its kit (not in the game)");
            total += u32(t->second.size());
            it->second.erase(t);
        }
        if (it->second.empty())
            it = g_held.erase(it);
        else
            ++it;
    }
    return total;
}

u32 coop_kit_held_count(LPCSTR tag)
{
    u32 n = 0;
    for (const auto& [id, tags] : g_held)
        if (auto t = tags.find(tag); t != tags.end())
            n += u32(t->second.size());
    return n;
}

static void kit_item_write(IWriter* w, const SKitItem& k)
{
    w->w_stringZ(k.section.c_str());
    w->w_float(k.condition);
    w->w_u8(k.kind);
    w->w_u16(k.count);
    w->w_u8(k.ammo_type);
    w->w_u8(k.addons);
    w->w_u8(k.equipped ? 1 : 0);
}

static void kit_item_read(IReader* r, SKitItem& k)
{
    r->r_stringZ(k.section);
    k.condition = r->r_float();
    k.kind = r->r_u8();
    k.count = r->r_u16();
    k.ammo_type = r->r_u8();
    k.addons = r->r_u8();
    k.equipped = r->r_u8() != 0;
}

static void coop_kit_path(string_path& out, LPCSTR sav_path)
{
    strcpy_s(out, sav_path);
    if (char* ext = strrchr(out, '.'))
        *ext = 0;
    strcat_s(out, ".coop");
}

void coop_kit_on_save(LPCSTR sav_path)
{
    if (xrnet_is_guest())
        return;
    coop_kit_capture_live(); // guests still in the game: what they carry right now
    string_path path;
    coop_kit_path(path, sav_path);
    if (g_kits.empty() && g_held.empty())
    {
        if (FS.exist(path))
            FS.file_delete(path);
        return;
    }
    IWriter* w = FS.w_open(path);
    if (!w)
        return;
    w->w_u32(u32('TIKC'));
    w->w_u16(4);
    w->w_u16(u16(g_kits.size()));
    for (const auto& [name, kit] : g_kits)
    {
        w->w_stringZ(name.c_str());
        w->w_u32(kit.money);
        for (float f : {kit.cond.health, kit.cond.radiation, kit.cond.psy_health, kit.cond.satiety, kit.cond.thirst, kit.cond.power})
            w->w_float(f);
        w->w_stringZ(kit.level.size() ? kit.level.c_str() : "");
        w->w_fvector3(kit.pos);
        w->w_float(kit.yaw);
        w->w_u16(u16(kit.items.size()));
        for (const SKitItem& k : kit.items)
            kit_item_write(w, k);
    }
    // v4: held gear
    w->w_u16(u16(g_held.size()));
    for (const auto& [id, tags] : g_held)
    {
        w->w_stringZ(id.c_str());
        w->w_u16(u16(tags.size()));
        for (const auto& [tag, items] : tags)
        {
            w->w_stringZ(tag.c_str());
            w->w_u16(u16(items.size()));
            for (const SKitItem& k : items)
                kit_item_write(w, k);
        }
    }
    FS.w_close(w);
    Msg("* COOP kit: saved %u guest kit(s) to [%s]", u32(g_kits.size()), path);
}

void coop_kit_on_load(LPCSTR sav_path)
{
    if (xrnet_is_guest())
        return;
    g_kits.clear();
    g_held.clear();
    g_reports.clear();
    g_pending.clear();
    string_path path;
    coop_kit_path(path, sav_path);
    IReader* r = FS.exist(path) ? FS.r_open(path) : nullptr;
    if (!r)
        return;
    u16 ver = 0;
    if (r->length() >= 8 && r->r_u32() == u32('TIKC') && ((ver = r->r_u16()) >= 1 && ver <= 4))
    {
        const u16 nk = r->r_u16();
        for (u16 i = 0; i < nk && !r->eof(); ++i)
        {
            shared_str name;
            r->r_stringZ(name);
            SKit& kit = g_kits[name];
            kit.money = r->r_u32();
            if (ver >= 2)
            {
                kit.cond.health = r->r_float();
                kit.cond.radiation = r->r_float();
                kit.cond.psy_health = r->r_float();
                kit.cond.satiety = r->r_float();
                kit.cond.thirst = r->r_float();
                kit.cond.power = r->r_float();
            }
            if (ver >= 3)
            {
                r->r_stringZ(kit.level);
                r->r_fvector3(kit.pos);
                kit.yaw = r->r_float();
            }
            const u16 ni = r->r_u16();
            for (u16 j = 0; j < ni && !r->eof(); ++j)
            {
                SKitItem k;
                kit_item_read(r, k);
                kit.items.push_back(k);
            }
        }
        if (ver >= 4 && !r->eof())
        {
            const u16 nh = r->r_u16();
            for (u16 i = 0; i < nh && !r->eof(); ++i)
            {
                shared_str id;
                r->r_stringZ(id);
                const u16 nt = r->r_u16();
                for (u16 t = 0; t < nt && !r->eof(); ++t)
                {
                    shared_str tag;
                    r->r_stringZ(tag);
                    xr_vector<SKitItem>& items = g_held[id][tag];
                    const u16 ni = r->r_u16();
                    for (u16 j = 0; j < ni && !r->eof(); ++j)
                    {
                        SKitItem k;
                        kit_item_read(r, k);
                        items.push_back(k);
                    }
                }
            }
            if (!g_held.empty())
                Msg("* COOP kit: %u guest(s) have gear held by a story scene", u32(g_held.size()));
        }
        Msg("* COOP kit: loaded %u guest kit(s) from [%s]", u32(g_kits.size()), path);
    }
    FS.r_close(r);
}

bool coop_kit_position(LPCSTR name, Fvector& pos, float& yaw)
{
    auto it = kit_find(name);
    if (it == g_kits.end() || !it->second.level.size() || it->second.level != Level().name())
        return false;
    pos = it->second.pos;
    yaw = it->second.yaw;
    return true;
}
