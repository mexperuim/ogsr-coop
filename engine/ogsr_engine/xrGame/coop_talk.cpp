#include "stdafx.h"
#include "coop_talk.h"
#include "WeaponBinoculars.h"
#include "Weapon.h"
#include "script_engine.h"
#include "ai_space.h"
#include "coop_trade.h"
#include "Level.h"
#include "xrServer.h"
#include "Actor.h"
#include "Inventory.h"
#include "inventory_item.h"
#include "InventoryOwner.h"
#include "PhraseDialog.h"
#include "Phrase.h"
#include "PhraseDialogManager.h"
#include "HUDManager.h"
#include "UIGameSP.h"
#include "ui/UITalkWnd.h"
#include "game_cl_base.h"
#include "ai_object_location.h"
#include "ai/trader/ai_trader.h"
#include "UsableScriptObject.h"
#include "../xr_3da/xr_ioconsole.h"
#include "../Include/xrRender/Kinematics.h"

void coop_host_give_item(CObject* item, CActor* from, CActor* to);
void coop_host_move_money(CActor* from, CActor* to, u32 amount);
void coop_host_notice_to(u16 actor, LPCSTR text);

static LPCSTR sz(const shared_str& s) { return s.size() ? s.c_str() : ""; }

struct SCoopTalkLine
{
    u8 kind = 0; // 0 = text id (translated + voiced on the guest), 1 = script text, 2 = iconed message
    u8 theirs = 0; // said by the NPC
    shared_str text, texture, templ;
    Frect rect{};
};

static CUIGameSP* ui_sp() { return HUD().GetUI() ? smart_cast<CUIGameSP*>(HUD().GetUI()->UIGame()) : nullptr; }

// ---------------------------------------------------------------------------------------------------------------
// host

struct SCoopTalkSession
{
    bool active = false;
    u16 guest = 0xffff, npc = 0xffff;
    DIALOG_SHARED_PTR cur;
    xr_vector<SCoopTalkLine> lines; // not sent yet
    xr_vector<std::pair<shared_str, shared_str>> choices;
    bool forced = false; // the NPC started it
};
static SCoopTalkSession g_s;
static bool g_capturing = false;
static void ht_update(); // NPC trading, below
static void ht_close();
static void gt_reset(); // guest: forget the trade prices
static void npctrade_test_step(int& stage); // -coop_test_npctrade

bool coop_talk_busy() { return g_s.active; }

u16 coop_talk_acting_guest() { return g_capturing && g_s.active ? g_s.guest : u16(0xffff); }

bool coop_talk_redirect_condition(CObject* target, float health, float power, float radiation, float psy)
{
    const u16 g = coop_talk_acting_guest();
    if (g == 0xffff || !target || target != Actor())
        return false;
    coop_guest_condition(g, health, power, radiation, psy);
    Msg("* COOP talk: the dialog changes the talking guest [%u]'s condition, not the host's", g);
    return true;
}

static CActor* actor_of(u16 id)
{
    CActor* A = smart_cast<CActor*>(Level().Objects.net_Find(id));
    return A && !A->getDestroy() ? A : nullptr;
}
static CInventoryOwner* npc_of(u16 id)
{
    CObject* O = Level().Objects.net_Find(id);
    return O && !O->getDestroy() ? smart_cast<CInventoryOwner*>(O) : nullptr;
}

static void host_send(u16 guest, ECoopTalk status, LPCSTR reason = nullptr)
{
    NET_Packet P;
    P.w_begin(M_COOP_TRADE);
    P.w_u8(ctTalk);
    P.w_u8(status);
    P.w_u16(g_s.npc);
    if (status == ctkRefused)
        P.w_stringZ(reason ? reason : "");
    else if (status == ctkOpen)
    {
        // lines that don't fit wait for the next message
        u32 n_pos = P.w_tell();
        u8 n = 0;
        P.w_u8(0);
        u32 used = 0;
        for (auto& l : g_s.lines)
        {
            if (l.kind == 0 && !l.text.size())
            {
                ++used; // nothing to show
                continue;
            }
            if (P.w_tell() > 5000 || n == 255)
                break;
            P.w_u8(l.kind);
            P.w_u8(l.theirs);
            P.w_stringZ(sz(l.text));
            if (l.kind == 2)
            {
                P.w_stringZ(sz(l.texture));
                P.w_float(l.rect.x1);
                P.w_float(l.rect.y1);
                P.w_float(l.rect.x2);
                P.w_float(l.rect.y2);
                P.w_stringZ(sz(l.templ));
            }
            ++n, ++used;
        }
        P.w_seek(n_pos, &n, sizeof(n));
        g_s.lines.erase(g_s.lines.begin(), g_s.lines.begin() + used);
        u8 nc = 0;
        const u32 c_pos = P.w_tell();
        P.w_u8(0);
        for (auto& c : g_s.choices)
        {
            if (P.w_tell() > 7000 || nc == 255)
                break;
            P.w_stringZ(sz(c.first));
            P.w_stringZ(sz(c.second));
            ++nc;
        }
        P.w_seek(c_pos, &nc, sizeof(nc));
    }
    Level().Server->coop_send_to_actor(guest, P);
}

static CPhraseDialogManager* our_mgr() { return smart_cast<CPhraseDialogManager*>(Actor()); }
static CPhraseDialogManager* their_mgr() { return smart_cast<CPhraseDialogManager*>(npc_of(g_s.npc)); }

static void host_say(const shared_str& phrase_id)
{
    CPhraseDialogManager* our = our_mgr();
    SCoopTalkLine l;
    l.text = g_s.cur->GetPhraseText(phrase_id);
    g_s.lines.push_back(l);
    if (strstr(Core.Params, "-coop_trace"))
        if (CPhrase* ph = g_s.cur->GetPhrase(phrase_id))
            for (const auto& a : ph->GetPhraseScript()->Actions())
                Msg("* COOP talk: phrase [%s] action [%s]", phrase_id.c_str(), a.c_str());
    g_capturing = true;
    // -coop_test_talkfx (host): this dialog step also runs a script that hurts the actor and plays a screen effect
    // (as quest dialogs do): the talking guest must get both, the host neither
    if (strstr(Core.Params, "-coop_test_talkfx"))
    {
        luabind::functor<void> f;
        if (ai().script_engine().functor<void>("coop_zones.test_talk", f))
            f();
    }
    our->SayPhrase(g_s.cur, phrase_id); // the NPC answers into the talk window -> captured
    g_capturing = false;
    if (!g_s.cur || g_s.cur->IsFinished())
        g_s.cur = DIALOG_SHARED_PTR((CPhraseDialog*)NULL);
}

// what CUITalkWnd::UpdateQuestions shows, for the host's player talking to the NPC
static void host_build_choices(int depth = 0)
{
    g_s.choices.clear();
    CPhraseDialogManager* our = our_mgr();
    CPhraseDialogManager* their = their_mgr();
    if (!our || !their || depth > 8)
        return;
    if (!g_s.cur)
    {
        g_capturing = true;
        our->UpdateAvailableDialogs(their);
        g_capturing = false;
        for (auto& d : our->AvailableDialogs())
        {
            shared_str caption = d->DialogCaption();
            if (caption.size())
                g_s.choices.emplace_back(caption, d->GetDialogID());
        }
    }
    else if (g_s.cur->IsWeSpeaking(our))
    {
        if (!g_s.cur->PhraseList().empty() && g_s.cur->allIsDummy())
        {
            CPhrase* phrase = g_s.cur->PhraseList()[Random.randI(g_s.cur->PhraseList().size())];
            host_say(phrase->GetID());
            host_build_choices(depth + 1);
            return;
        }
        for (CPhrase* phrase : g_s.cur->PhraseList())
            if (xr_strlen(phrase->GetText()))
                g_s.choices.emplace_back(shared_str(phrase->GetText()), phrase->GetID());
    }
}


static void host_finish(bool tell_guest)
{
    if (!g_s.active)
        return;
    ht_close();
    CActor* G = actor_of(g_s.guest);
    CInventoryOwner* N = npc_of(g_s.npc);
    if (N && N->IsTalking() && N->GetTalkPartner() == smart_cast<CInventoryOwner*>(G))
        N->StopTalk();
    if (G && G->IsTalking())
        G->CInventoryOwner::StopTalk();
    if (tell_guest)
        host_send(g_s.guest, ctkClosed);
    Msg("* COOP talk: guest [%u] done talking to [%u]", g_s.guest, g_s.npc);
    g_s = SCoopTalkSession();
}

static bool g_test_unarmed = false; // quest tests: the guest talks as if unarmed (its test gun stays out)
void coop_talk_host_start(u16 guest, u16 npc, bool forced)
{
    if (g_s.active && g_s.guest == guest)
        host_finish(false);
    const u16 keep_npc = g_s.npc;
    g_s.npc = npc; // for the refusal message
    auto refuse = [&](LPCSTR why) {
        host_send(guest, ctkRefused, why);
        Msg("* COOP talk: guest [%u] -> [%u] refused: %s", guest, npc, why);
        g_s.npc = keep_npc;
    };
    if (g_s.active || (Actor() && Actor()->IsTalking()))
        return refuse(coop_msg("coop_talk_partner_busy").c_str());
    CActor* G = actor_of(guest);
    CInventoryOwner* N = npc_of(npc);
    CEntityAlive* NA = smart_cast<CEntityAlive*>(N);
    // (security review 2026-12-09: a player is never a talk partner - a guest naming another player's actor locked
    // that player in a talk it never opened)
    if (!G || !G->g_Alive() || !N || !NA || !NA->g_Alive() || smart_cast<CActor*>(N) || !Actor() || !Actor()->g_Alive())
        return refuse(coop_msg("coop_talk_cant").c_str());
    if (N->IsTalking())
        return refuse(coop_msg("coop_talk_npc_busy").c_str());
    if (!forced && G->Position().distance_to(NA->Position()) > 4.f)
        return refuse(coop_msg("coop_too_far").c_str());
    // a weapon out: the NPC may refuse, as it would the host's player (coop_zones.armed_talk_ok)
    if (const u16 held = forced || g_test_unarmed ? u16(0xffff) : coop_guest_held(guest); held != 0xffff)
        if (CWeapon* W = smart_cast<CWeapon*>(Level().Objects.net_Find(held)); W && !smart_cast<CWeaponBinoculars*>(W))
        {
            luabind::functor<bool> ok;
            if (ai().script_engine().functor<bool>("coop_zones.armed_talk_ok", ok) && !ok(smart_cast<CGameObject*>(N)->lua_game_object()))
                return refuse(coop_msg("coop_talk_weapon").c_str());
        }
    if (forced)
        N->CInventoryOwner::StartTalk(G, false); // the NPC starts it (meet "use = self"): no "will it talk" check
    else if (!N->OfferTalk(G)) // the NPC's talk partner is the guest's player (it faces it)
        return refuse(coop_msg("coop_talk_refused").c_str());
    G->CInventoryOwner::StartTalk(N, false);

    g_s.active = true;
    g_s.forced = forced;
    g_s.guest = guest;
    g_s.npc = npc;
    Msg("* COOP talk: guest [%u] talks to [%s] id[%u]%s", guest, smart_cast<CObject*>(N)->cName().c_str(), npc, forced ? " (the NPC started it)" : "");

    // the NPC's opening dialog, as CUITalkWnd::InitOthersStartDialog
    CPhraseDialogManager* our = our_mgr();
    CPhraseDialogManager* their = their_mgr();
    g_capturing = true;
    their->UpdateAvailableDialogs(our);
    if (!their->AvailableDialogs().empty())
    {
        g_s.cur = their->AvailableDialogs().front();
        their->InitDialog(our, g_s.cur);
        SCoopTalkLine l;
        l.theirs = 1;
        l.text = g_s.cur->GetPhraseText("0");
        g_s.lines.push_back(l);
        their->SayPhrase(g_s.cur, "0");
        if (!g_s.cur || g_s.cur->IsFinished())
            g_s.cur = DIALOG_SHARED_PTR((CPhraseDialog*)NULL);
    }
    g_capturing = false;
    host_build_choices();
    host_send(guest, ctkOpen);
}

void coop_talk_host_pick(u16 guest, NET_Packet& P)
{
    shared_str value;
    P.r_stringZ(value);
    if (!g_s.active || g_s.guest != guest)
        return;
    CPhraseDialogManager* our = our_mgr();
    CPhraseDialogManager* their = their_mgr();
    if (!our || !their)
        return host_finish(true);
    // only what we offered (a stale pick after the choices changed is ignored; the guest gets the current ones)
    const bool offered = std::find_if(g_s.choices.begin(), g_s.choices.end(), [&](const auto& c) { return c.second == value; }) != g_s.choices.end();
    if (offered)
    {
        Msg("* COOP talk: guest picks [%s]", sz(value));
        if (!g_s.cur)
        {
            if (our->HaveAvailableDialog(value))
            {
                g_s.cur = our->GetDialogByID(value);
                our->InitDialog(their, g_s.cur);
                host_say("0");
            }
        }
        else
            host_say(value);
    }
    host_build_choices();
    host_send(guest, ctkOpen);
}

void coop_talk_host_end(u16 guest)
{
    if (g_s.active && g_s.guest == guest)
        host_finish(false);
}

// quest tests (host scripts, coop_qtest.script): a guest's dialog through the same host path its messages take -
// start it, read the choices offered, pick one, close it
bool coop_test_talk_start(u16 guest, u16 npc)
{
    g_test_unarmed = true;
    coop_talk_host_start(guest, npc, false);
    g_test_unarmed = false;
    return g_s.active && g_s.guest == guest;
}
LPCSTR coop_test_talk_choices()
{
    static xr_string s;
    s.clear();
    for (auto& c : g_s.choices)
        s += xr_string(s.empty() ? "" : "|") + sz(c.second);
    return s.c_str();
}
bool coop_test_talk_open(u16 guest) { return g_s.active && g_s.guest == guest; }
void coop_test_talk_pick(u16 guest, LPCSTR id)
{
    NET_Packet P;
    P.write_start();
    P.w_stringZ(id);
    P.read_start();
    coop_talk_host_pick(guest, P);
}
void coop_test_talk_end(u16 guest)
{
    if (g_s.active && g_s.guest == guest)
        host_finish(true);
}

void coop_talk_host_update()
{
    // -coop_test_npctrade (host): the guest gets something to sell once it is in
    static bool test_given = false;
    extern bool g_coop_guest_live;
    if (!test_given && g_coop_guest_live && strstr(Core.Params, "-coop_test_npctrade"))
        for (u32 i = 0; i < Level().Objects.o_count(); ++i)
            if (CActor* A = smart_cast<CActor*>(Level().Objects.o_get_by_iterator(i)); A && A != Actor())
            {
                for (LPCSTR s : {"wpn_pm", "medkit"})
                    Level().spawn_item(s, A->Position(), A->ai_location().level_vertex_id(), A->ID());
                Msg("* COOP: test npctrade: gave the guest a pistol and a medkit to sell");
                test_given = true;
                break;
            }
    // -coop_test_host_away (host): walk off to the village, so the guest talks to NPCs far from the host's player
    static bool moved = false;
    if (!moved && g_coop_guest_live && Actor() && strstr(Core.Params, "-coop_test_host_away"))
    {
        moved = true;
        Actor()->MoveActor(Fvector().set(-205.1f, -20.f, -146.f), Fvector().set(0, 0, 0));
        Msg("* COOP: test: host walks away to the village");
    }
    if (!g_s.active)
        return;
    CActor* G = actor_of(g_s.guest);
    CInventoryOwner* N = npc_of(g_s.npc);
    CEntityAlive* NA = smart_cast<CEntityAlive*>(N);
    if (!G || !G->g_Alive() || !NA || !NA->g_Alive() || !N->IsTalking() || !Actor() || !Actor()->g_Alive() ||
        G->Position().distance_to(NA->Position()) > (g_s.forced ? 15.f : 6.f))
    {
        Msg("* COOP talk: ends - guest %s, npc %s, npc talking %d, %.1f m apart", G && G->g_Alive() ? "ok" : "gone/dead", NA && NA->g_Alive() ? "ok" : "gone/dead",
            N ? int(N->IsTalking()) : -1, G && NA ? G->Position().distance_to(NA->Position()) : -1.f);
        host_finish(true);
        return;
    }
    ht_update();
    if (!g_s.lines.empty()) // lines a script added later, or that didn't fit
        host_send(g_s.guest, ctkOpen);
}

bool coop_talk_capture(LPCSTR text, LPCSTR speaker_name)
{
    if (!g_capturing)
        return false;
    if (!text || !*text)
        return true;
    CInventoryOwner* N = npc_of(g_s.npc);
    SCoopTalkLine l;
    l.text = text;
    l.theirs = N && speaker_name && !xr_strcmp(speaker_name, N->Name()) ? 1 : 0;
    g_s.lines.push_back(l);
    return true;
}

bool coop_talk_capture_script(LPCSTR text, bool is_actor)
{
    if (!g_s.active)
        return false;
    SCoopTalkLine l;
    l.kind = 1;
    l.text = text ? text : "";
    l.theirs = is_actor ? 0 : 1;
    g_s.lines.push_back(l);
    return true;
}

bool coop_talk_capture_iconed(LPCSTR text, LPCSTR texture, const Frect& rect, LPCSTR templ)
{
    if (!g_s.active)
        return false;
    SCoopTalkLine l;
    l.kind = 2;
    l.text = text ? text : "";
    l.texture = texture ? texture : "";
    l.rect = rect;
    l.templ = templ ? templ : "";
    g_s.lines.push_back(l);
    return true;
}

// ---------------------------------------------------------------------------------------------------------------
// guest

static bool g_open = false;
static bool g_opening = false; // guest: inside the ctkOpen handling
static u16 g_npc = 0xffff;
static xr_vector<std::pair<shared_str, shared_str>> g_choices;

// the guest never runs a dialog itself (its scripts have no world), even once the host-run one is over
bool coop_talk_remote() { return g_pGameLevel && Level().CoopRemote(); }

bool coop_talk_guest_request(CInventoryOwner* partner)
{
    if (!g_pGameLevel || !Level().CoopRemote() || !partner)
        return false;
    if (g_open)
        return true;
    NET_Packet P;
    P.w_begin(M_COOP_TRADE);
    P.w_u8(ctTalkStart);
    P.w_u16(smart_cast<CObject*>(partner)->ID());
    Level().Send(P, net_flags(TRUE, TRUE));
    Msg("* COOP talk: guest asks to talk to [%u]", smart_cast<CObject*>(partner)->ID());
    return true;
}

void coop_talk_guest_receive(NET_Packet& P)
{
    if (!Actor())
        return;
    const u8 status = P.r_u8();
    const u16 npc = P.r_u16();
    CUIGameSP* sp = ui_sp();
    if (status == ctkRefused)
    {
        shared_str why;
        P.r_stringZ(why);
        coop_notice(sz(why));
        Msg("* COOP talk: refused: %s", sz(why));
        return;
    }
    CInventoryOwner* N = npc_of(npc);
    if (status == ctkClosed)
    {
        if (!g_open)
            return;
        g_open = false;
        if (N && N->IsTalking())
            N->CInventoryOwner::StopTalk();
        if (Actor()->IsTalking())
            Actor()->StopTalk(); // the talk window closes itself on its next update
        Msg("* COOP talk: host ended the dialog");
        gt_reset();
        return;
    }
    // ctkOpen
    if (!g_open)
    {
        if (!N || !sp)
        {
            NET_Packet E;
            E.w_begin(M_COOP_TRADE);
            E.w_u8(ctTalkEnd);
            Level().Send(E, net_flags(TRUE, TRUE));
            return;
        }
        // whatever window is open closes first (an NPC that starts the talk itself may find a talk window there):
        // only then is the talk ours, so that closing does not end it on the host
        if (sp->MainInputReceiver())
            Game().StartStopMenu(sp->MainInputReceiver(), true);
        g_open = true;
        g_npc = npc;
        g_choices.clear();
        Actor()->CInventoryOwner::StartTalk(N, false);
        N->CInventoryOwner::StartTalk(Actor(), false);
        const bool shown = sp->TalkMenu && sp->TalkMenu->IsShown();
        g_opening = true; // a window hidden while ours opens (the menu toggle) does not end the talk on the host
        if (shown) // (StartTalk toggles: it would close a talk window that is already up)
            sp->TalkMenu->InitTalkDialog();
        else
        {
            sp->StartTalk();
            if (sp->TalkMenu && !sp->TalkMenu->IsShown()) // it was still on the menu stack (a long frame): toggled off - again
            {
                Msg("* COOP talk: the talk window toggled off while opening - opened again");
                sp->StartTalk();
            }
        }
        g_opening = false;
        Msg("* COOP talk: guest window open with [%u]%s", npc, shown ? " (it was up already)" : "");
    }
    const u8 n = P.r_u8();
    for (u8 i = 0; i < n; ++i)
    {
        SCoopTalkLine l;
        l.kind = P.r_u8();
        l.theirs = P.r_u8();
        P.r_stringZ(l.text);
        if (l.kind == 2)
        {
            P.r_stringZ(l.texture);
            l.rect.x1 = P.r_float();
            l.rect.y1 = P.r_float();
            l.rect.x2 = P.r_float();
            l.rect.y2 = P.r_float();
            P.r_stringZ(l.templ);
        }
        if (!sp || !sp->TalkMenu)
            continue;
        if (l.kind == 0)
            sp->TalkMenu->AddAnswer(l.text, l.theirs && N ? N->Name() : Actor()->Name());
        else if (l.kind == 1)
            sp->TalkMenu->AddAnswerScript(sz(l.text), !l.theirs);
        else
            sp->TalkMenu->AddIconedMessage(sz(l.text), sz(l.texture), l.rect, sz(l.templ));
        Msg("* COOP talk: line %s [%s]", l.theirs ? "npc" : "us", sz(l.text));
    }
    const u8 nc = P.r_u8();
    g_choices.clear();
    for (u8 i = 0; i < nc; ++i)
    {
        shared_str text, value;
        P.r_stringZ(text);
        P.r_stringZ(value);
        g_choices.emplace_back(text, value);
    }
    Msg("* COOP talk: %u choices", u32(nc));
    if (sp && sp->TalkMenu)
        sp->TalkMenu->NeedUpdateQuestions();
}

void coop_talk_fill_questions(CUITalkWnd* wnd)
{
    int number = 0;
    for (auto& c : g_choices)
        wnd->AddQuestion(c.first, c.second, number);
}

void coop_talk_guest_pick(const shared_str& value)
{
    if (!g_open)
        return;
    NET_Packet P;
    P.w_begin(M_COOP_TRADE);
    P.w_u8(ctTalkPick);
    P.w_stringZ(sz(value));
    Level().Send(P, net_flags(TRUE, TRUE));
    g_choices.clear(); // until the host answers
    Msg("* COOP talk: guest picks [%s]", sz(value));
}

void coop_talk_guest_closed()
{
    if (!g_open || g_opening)
        return;
    g_open = false;
    if (CInventoryOwner* N = npc_of(g_npc))
        if (N->IsTalking())
            N->CInventoryOwner::StopTalk();
    NET_Packet P;
    P.w_begin(M_COOP_TRADE);
    P.w_u8(ctTalkEnd);
    Level().Send(P, net_flags(TRUE, TRUE));
    Msg("* COOP talk: guest closed the window");
    gt_reset();
}

// ---------------------------------------------------------------------------------------------------------------
// -coop_test_talk (guest): step up to the nearest trader (else the nearest NPC that talks), talk, pick up to 3
// choices (not the goodbye ones), then close the window
// -coop_test_look_trader: what stands around the trader (doors), on either side
static void look_log_near(LPCSTR who)
{
    for (u32 i = 0; i < Level().Objects.o_count(); ++i)
    {
        CObject* T = Level().Objects.o_get_by_iterator(i);
        if (!smart_cast<CAI_Trader*>(T))
            continue;
        for (u32 j = 0; j < Level().Objects.o_count(); ++j)
        {
            CObject* O = Level().Objects.o_get_by_iterator(j);
            if (O == T || O->Position().distance_to(T->Position()) > 4.f || smart_cast<CActor*>(O) || O->H_Parent())
                continue;
            float h, p, b;
            O->XFORM().getHPB(h, p, b);
            Msg("* COOP: test look (%s): near [%s] id[%u] sect [%s] pos [%.2f %.2f %.2f] hpb [%.1f %.1f %.1f] visible %d", who, O->cName().c_str(), O->ID(),
                O->cNameSect().c_str(), O->Position().x, O->Position().y, O->Position().z, rad2deg(h), rad2deg(p), rad2deg(b), O->getVisible() ? 1 : 0);
        }
    }
}

void coop_talk_test_update()
{
    static int stage = -1;
    if (Level().Server && strstr(Core.Params, "-coop_test_look_trader")) // host: log what is around him, once a guest is in
    {
        static u32 at = 0;
        extern bool g_coop_guest_live;
        if (!at && g_coop_guest_live)
            at = Device.dwTimeGlobal + 20000;
        if (at && Device.dwTimeGlobal >= at)
        {
            look_log_near("host");
            at = u32(-1);
        }
        return;
    }
    if (stage == -1)
        stage = strstr(Core.Params, "-coop_test_talk") || strstr(Core.Params, "-coop_test_look_trader") ? 0 : 99;
    if (stage >= 99 || !Actor() || !Actor()->g_Alive())
        return;
    static u16 target = 0xffff;
    static int picks = 0;
    CInventoryOwner* N = target != 0xffff ? npc_of(target) : nullptr;
    CUIGameSP* sp = ui_sp();
    switch (stage)
    {
    case 0: {
        // -coop_test_talk_village: go to the rookie village first (camp stalkers, far from the host in the bunker)
        static u32 village_at = 0;
        if (strstr(Core.Params, "-coop_test_talk_village"))
        {
            if (!village_at)
            {
                village_at = Device.dwTimeGlobal + 3000;
                Actor()->MoveActor(Fvector().set(-203.f, -20.f, -136.f), Fvector().set(0, 0, 0));
                Msg("* COOP: test talk: guest goes to the village");
            }
            if (Device.dwTimeGlobal < village_at)
                return;
        }
        CObject* best = nullptr;
        float best_d = 80.f;
        bool best_trader = false;
        for (u32 i = 0; i < Level().Objects.o_count(); ++i)
        {
            CObject* O = Level().Objects.o_get_by_iterator(i);
            CEntityAlive* EA = smart_cast<CEntityAlive*>(O);
            CInventoryOwner* IO = smart_cast<CInventoryOwner*>(O);
            if (!EA || !IO || smart_cast<CActor*>(O) || !EA->g_Alive() || !IO->IsTalkEnabled())
                continue;
            const bool trader = !!smart_cast<CAI_Trader*>(O) != !!strstr(Core.Params, "-coop_test_talk_stalker");
            if (strstr(Core.Params, "-coop_test_talk_generic")) // an ordinary stalker: no story name (theirs end in a number)
            {
                LPCSTR nm = O->cName().c_str();
                const size_t n = xr_strlen(nm);
                if (!n || !isdigit((unsigned char)nm[n - 1]) || strstr(nm, "guard"))
                    continue;
            }
            if (LPCSTR want = strstr(Core.Params, "-coop_test_talk_name ")) // -coop_test_talk_name <part of its name>
            {
                string64 nm{};
                sscanf(want + xr_strlen("-coop_test_talk_name "), "%63s", nm);
                if (!strstr(O->cName().c_str(), nm))
                    continue;
            }
            if (strstr(Core.Params, "-coop_test_talk_medkit")) // the wounded stalker the host's test part spawned
            {
                if (!strstr(O->cName().c_str(), "respawn"))
                    continue;
            }
            const float d = O->Position().distance_to(Actor()->Position());
            if ((trader && !best_trader) || (trader == best_trader && d < best_d))
                best = O, best_d = d, best_trader = trader;
        }
        if (!best)
            return;
        target = best->ID();
        Fvector pos = best->Position(), fwd = best->Direction();
        fwd.y = 0;
        fwd.normalize_safe();
        pos.mad(fwd, 1.2f);
        Fvector to;
        to.sub(best->Position(), pos);
        float h, p;
        to.getHP(h, p);
        Actor()->MoveActor(pos, Fvector().set(0.f, -h, 0.f));
        Msg("* COOP: test talk: guest steps up to [%s] id[%u] (trader %d, was %.1f m)", best->cName().c_str(), target, best_trader ? 1 : 0, best_d);
        stage = 1;
        if (strstr(Core.Params, "-coop_test_look_trader")) // look at it from where the host stands, then screenshot
        {
            {
                Fvector k = best->XFORM().k; // where he faces (across his desk)
                k.y = 0;
                k.normalize_safe();
                pos.mad(best->Position(), k, 1.4f);
                to.sub(best->Position(), pos);
                to.getHP(h, p);
                Actor()->MoveActor(pos, Fvector().set(0.f, h, 0.f));
            }
            stage = 20;
        }
    }
    break;
    case 1:
        if (!N || g_open) // (a retry waits for the last window to close)
            return;
        if (smart_cast<CObject*>(N)->Position().distance_to(Actor()->Position()) > 2.5f)
            return;
        // (unarmed, as a player would be: some NPCs - Duty - refuse anyone with a gun out)
        if (!strstr(Core.Params, "-coop_test_armed") && smart_cast<CWeapon*>(Actor()->inventory().ActiveItem()))
        {
            Actor()->inventory().Activate(NO_ACTIVE_SLOT);
            return;
        }
        // -coop_test_armed: talk with a weapon out (the NPC may refuse: "put your weapon away")
        if (strstr(Core.Params, "-coop_test_armed"))
        {
            static u32 armed_at = 0;
            if (!smart_cast<CWeapon*>(Actor()->inventory().ActiveItem()))
            {
                for (PIItem I : Actor()->inventory().m_ruck) // a weapon the host gave us: into its slot
                    if (smart_cast<CWeapon*>(I) && !smart_cast<CWeaponBinoculars*>(I) && Actor()->inventory().Slot(I))
                        break;
                for (u32 slot = 0; slot < 6; ++slot)
                    if (PIItem I = Actor()->inventory().ItemFromSlot(slot); I && smart_cast<CWeapon*>(I) && !smart_cast<CWeaponBinoculars*>(I))
                    {
                        Actor()->inventory().Activate(slot);
                        break;
                    }
                return;
            }
            if (!armed_at)
                armed_at = Device.dwTimeGlobal + 2000; // let the host learn what we hold
            if (Device.dwTimeGlobal < armed_at)
                return;
        }
        Msg("* COOP: test talk: guest talks to [%u]", target);
        if (CUsableScriptObject* U = smart_cast<CUsableScriptObject*>(N)) // as CActor::ActorUse: Use, then talk
            U->use(Actor());
        Actor()->RunTalkDialog(N);
        stage = 2;
        break;
    case 2:
    case 3: {
        if (stage == 3 && !g_open)
        {
            Msg("* COOP: test talk: the dialog ended (host) after %d picks", picks);
            stage = 99;
            return;
        }
        if (!g_open || g_choices.empty())
        {
            // -coop_test_talk_medkit: the wounded man's script may end the talk at once - ask again (60 frames on)
            static u32 waited = 0;
            if ((strstr(Core.Params, "-coop_test_talk_medkit") || strstr(Core.Params, "-coop_test_talk_name")) && stage == 2 && ++waited > 120)
                waited = 0, stage = 1;
            return;
        }
        if (stage == 2)
        {
            Msg("* COOP: test talk: window open, %u choices", u32(g_choices.size()));
            if (strstr(Core.Params, "-coop_test_npctrade")) // trade instead of picking choices
            {
                stage = 10;
                if (sp && sp->TalkMenu)
                    sp->TalkMenu->SwitchToTrade();
                return;
            }
        }
        stage = 3;
        if (picks >= 3)
        {
            Msg("* COOP: test talk: guest closes the window");
            if (sp && sp->TalkMenu)
                Game().StartStopMenu(sp->TalkMenu, true);
            stage = 99;
            return;
        }
        auto pick = g_choices.front();
        bool medkit = false;
        if (strstr(Core.Params, "-coop_test_talk_medkit")) // the choice that gives him a medkit
            for (auto& c : g_choices)
            {
                xr_string t = xr_string(sz(c.first)) + " " + sz(c.second);
                for (char& ch : t)
                    ch = (char)tolower((unsigned char)ch);
                if (strstr(t.c_str(), "medkit") || strstr(t.c_str(), "first aid"))
                {
                    pick = c, medkit = true;
                    break;
                }
            }
        if (strstr(Core.Params, "-coop_test_talk_medkit") && !medkit) // not wounded yet (no medkit choice): ask again
        {
            Msg("* COOP: test talk: no medkit choice yet - closing, will ask again");
            if (sp && sp->TalkMenu)
                Game().StartStopMenu(sp->TalkMenu, true);
            picks = 0;
            stage = 1;
            return;
        }
        bool picked = false;
        if (LPCSTR want = strstr(Core.Params, "-coop_test_talk_pick ")) // -coop_test_talk_pick <part of a choice's id>
        {
            string64 id{};
            sscanf(want + xr_strlen("-coop_test_talk_pick "), "%63s", id);
            for (auto& c : g_choices)
                if (strstr(sz(c.second), id))
                {
                    pick = c, picked = true;
                    break;
                }
        }
        for (auto& c : g_choices)
            if (medkit || picked)
                break;
            else if (!strstr(sz(c.second), "break") && !strstr(sz(c.second), "exit") && !strstr(sz(c.second), "bye"))
            {
                pick = c;
                break;
            }
        ++picks;
        if (medkit)
            picks = 3; // one medkit, then close
        Msg("* COOP: test talk: pick %d [%s] [%s]", picks, sz(pick.second), sz(pick.first));
        coop_talk_guest_pick(pick.second);
    }
    break;
    case 10:
    case 11:
        npctrade_test_step(stage);
        break;
    default:
        if (stage >= 20) // look test: wait ~15 s, log what the guest has for the trader, screenshot
        {
            static u32 t0 = Device.dwTimeGlobal;
            if (Device.dwTimeGlobal < t0 + 15000)
                return;
            CObject* O = Level().Objects.net_Find(target);
            if (!O)
            {
                stage = 99;
                return;
            }
            const Fmatrix& X = O->XFORM();
            Msg("* COOP: test look: [%s] visual [%s] visible %d enabled %d processing %d dist %.1f", O->cName().c_str(), O->cNameVisual().c_str(),
                O->getVisible() ? 1 : 0, O->getEnabled() ? 1 : 0, O->processing_enabled() ? 1 : 0, O->Position().distance_to(Actor()->Position()));
            Msg("* COOP: test look: xform i[%.2f %.2f %.2f] j[%.2f %.2f %.2f] k[%.2f %.2f %.2f] c[%.2f %.2f %.2f]", X.i.x, X.i.y, X.i.z, X.j.x, X.j.y,
                X.j.z, X.k.x, X.k.y, X.k.z, X.c.x, X.c.y, X.c.z);
            if (O->Visual())
            {
                const vis_data& V = O->Visual()->getVisData();
                Msg("* COOP: test look: vis box [%.2f %.2f %.2f]-[%.2f %.2f %.2f] sphere r %.2f", V.box.min.x, V.box.min.y, V.box.min.z, V.box.max.x,
                    V.box.max.y, V.box.max.z, V.sphere.R);
                if (IKinematics* K = O->Visual()->dcast_PKinematics())
                {
                    const Fmatrix& B = K->LL_GetTransform(0);
                    Msg("* COOP: test look: bones %u, bone0 c[%.2f %.2f %.2f] i[%.2f %.2f %.2f]", K->LL_BoneCount(), B.c.x, B.c.y, B.c.z, B.i.x, B.i.y,
                        B.i.z);
                }
            }
            if (CAI_Trader* T = smart_cast<CAI_Trader*>(O))
                Msg("* COOP: test look: trader script control %d", T->GetScriptControl() ? 1 : 0);
            look_log_near("guest");
            ::Render->Screenshot(IRender_interface::SM_NORMAL, "");
            stage = 99;
        }
        break;
    }
}

// ---------------------------------------------------------------------------------------------------------------
// trading with the NPC of the guest's dialog
#include "trade.h"
#include "trade_parameters.h"
#include "ui/UITradeWnd.h"
#include "script_callback_ex.h"
#include "game_object_space.h"
#include "script_game_object.h"

void coop_host_set_money(CActor* A, u32 money);

static bool g_ht_open = false; // host: the guest's trade window is open
static u32 g_ht_sig = 0, g_ht_next = 0;

static bool npc_buys(CInventoryOwner* N, CInventoryItem* I)
{
    if (I->m_flags.test(CInventoryItem::FIAlwaysUntradable))
        return false;
    const shared_str& s = I->object().cNameSect();
    if (!N->trade_parameters().enabled(CTradeParameters::action_buy(0), s))
        return false;
    return I->GetCondition() >= N->trade_parameters().factors(CTradeParameters::action_buy(0), s).min_condition();
}

static bool ht_prices(NET_Packet& P)
{
    CInventoryOwner* N = npc_of(g_s.npc);
    CActor* G = actor_of(g_s.guest);
    if (!N || !G)
        return false;
    CTrade* T = N->GetTrade();
    P.w_begin(M_COOP_TRADE);
    P.w_u8(ctNpcTradePrices);
    P.w_u32(N->get_money());
    P.w_u8(N->InfinitiveMoney() ? 1 : 0);
    TIItemContainer list;
    N->inventory().AddAvailableItems(list, true);
    u16 n = u16(std::min<size_t>(list.size(), 700));
    P.w_u16(n);
    for (u16 i = 0; i < n; ++i)
    {
        P.w_u16(list[i]->object().ID());
        P.w_u32(T->GetItemPrice(list[i], false));
    }
    // the guest's items, judged by the host player's trade settings (the guest's stand-in here has none of its own)
    list.clear();
    G->inventory().AddAvailableItems(list, false);
    list.erase(std::remove_if(list.begin(), list.end(), [](CInventoryItem* I) {
        return !I->m_flags.test(CInventoryItem::FCanTrade) || I->IsQuestItem() || !Actor()->trade_parameters().enabled(CTradeParameters::action_sell(0), I->object().cNameSect());
    }), list.end());
    n = u16(std::min<size_t>(list.size(), 700));
    P.w_u16(n);
    for (u16 i = 0; i < n; ++i)
    {
        P.w_u16(list[i]->object().ID());
        P.w_u32(T->GetItemPrice(list[i], true));
        P.w_u8(npc_buys(N, list[i]) ? 1 : 0);
    }
    return true;
}

static void ht_send_prices(bool force)
{
    NET_Packet P;
    if (!ht_prices(P))
        return;
    const u32 sig = crc32(P.B.data, P.B.count);
    if (!force && sig == g_ht_sig)
        return;
    g_ht_sig = sig;
    Level().Server->coop_send_to_actor(g_s.guest, P);
}

// host, every frame while the guest trades: new prices when an inventory (or money) changed
static void ht_update()
{
    if (!g_ht_open || Device.dwTimeGlobal < g_ht_next)
        return;
    g_ht_next = Device.dwTimeGlobal + 300;
    ht_send_prices(false);
}

void coop_npctrade_host_open(u16 guest)
{
    CInventoryOwner* N = g_s.active && g_s.guest == guest ? npc_of(g_s.npc) : nullptr;
    if (!N || !N->IsTradeEnabled())
    {
        coop_host_notice_to(guest, coop_msg("coop_npc_no_trade").c_str());
        return;
    }
    // the NPC trades with the host's player (prices by its relation to the party; the trade scripts run as usual)
    N->GetTrade()->StartTrade(Actor());
    N->GetTrade()->TradeCB(true);
    g_ht_open = true;
    Msg("* COOP trade: guest [%u] trades with [%u]", guest, g_s.npc);
    ht_send_prices(true);
}

static void ht_close()
{
    if (!g_ht_open)
        return;
    g_ht_open = false;
    if (CInventoryOwner* N = npc_of(g_s.npc))
    {
        N->GetTrade()->TradeCB(false);
        N->GetTrade()->StopTrade();
    }
    Msg("* COOP trade: guest stopped trading");
}

void coop_npctrade_host_close(u16 guest)
{
    if (g_s.guest == guest)
        ht_close();
}

static void ht_move(CGameObject* from, CGameObject* to, CObject* item)
{
    NET_Packet P;
    from->u_EventGen(P, GE_TRADE_SELL, from->ID());
    P.w_u16(item->ID());
    from->u_EventSend(P);
    to->u_EventGen(P, GE_TRADE_BUY, to->ID());
    P.w_u16(item->ID());
    to->u_EventSend(P);
}

static void ht_refuse(u16 guest, LPCSTR why)
{
    coop_host_notice_to(guest, why);
    Msg("* COOP trade: guest [%u] deal refused: %s", guest, why);
    ht_send_prices(true);
}

void coop_npctrade_host_deal(u16 guest, NET_Packet& P)
{
    xr_vector<u16> sell, buy;
    for (u16 n = P.r_u16(); n; --n)
        sell.push_back(P.r_u16());
    for (u16 n = P.r_u16(); n; --n)
        buy.push_back(P.r_u16());
    CInventoryOwner* N = npc_of(g_s.npc);
    CActor* G = actor_of(guest);
    if (!g_ht_open || g_s.guest != guest || !N || !G)
        return;
    CTrade* T = N->GetTrade();
    CGameObject* NO = smart_cast<CGameObject*>(N);
    TIItemContainer offered;
    N->inventory().AddAvailableItems(offered, true);

    // check everything against the host's own world and prices
    u32 sell_sum = 0, buy_sum = 0;
    xr_vector<CInventoryItem*> si, bi;
    for (u16 id : sell)
    {
        CInventoryItem* I = smart_cast<CInventoryItem*>(Level().Objects.net_Find(id));
        if (!I || I->object().H_Parent() != G || !npc_buys(N, I))
            return ht_refuse(guest, coop_msg("coop_deal_changed").c_str());
        sell_sum += T->GetItemPrice(I, true);
        si.push_back(I);
    }
    for (u16 id : buy)
    {
        CInventoryItem* I = smart_cast<CInventoryItem*>(Level().Objects.net_Find(id));
        if (!I || I->object().H_Parent() != NO || std::find(offered.begin(), offered.end(), I) == offered.end())
            return ht_refuse(guest, coop_msg("coop_deal_changed").c_str());
        buy_sum += T->GetItemPrice(I, false);
        bi.push_back(I);
    }
    const s64 guest_money = s64(G->get_money()) + sell_sum - buy_sum;
    const s64 npc_money = s64(N->get_money()) - sell_sum + buy_sum;
    if (guest_money < 0)
        return ht_refuse(guest, coop_msg("coop_not_enough_money").c_str());
    if (!N->InfinitiveMoney() && npc_money < 0)
        return ht_refuse(guest, coop_msg("coop_npc_not_enough_money").c_str());

    T->OnPerformTrade(buy_sum, sell_sum);
    for (CInventoryItem* I : si)
    {
        G->on_before_sell(I);
        N->on_before_buy(I);
        ht_move(G, NO, &I->object());
        Actor()->callback(GameObject::eTradeSellBuyItem)(I->object().lua_game_object(), true, T->GetItemPrice(I, true));
    }
    for (CInventoryItem* I : bi)
    {
        N->on_before_sell(I);
        G->on_before_buy(I);
        ht_move(NO, G, &I->object());
        Actor()->callback(GameObject::eTradeSellBuyItem)(I->object().lua_game_object(), false, T->GetItemPrice(I, false));
    }
    coop_host_set_money(G, u32(guest_money));
    if (!N->InfinitiveMoney())
        N->set_money(u32(npc_money), true);
    Msg("* COOP trade: guest [%u] deal with [%u]: sold %u items for %u, bought %u items for %u", guest, g_s.npc, u32(si.size()), sell_sum, u32(bi.size()), buy_sum);
}

// guest -----------------------------------------------------------------------------------------------------------

static bool g_gt_ready = false;
static xr_map<u16, u32> g_gt_npc_price, g_gt_guest_price;
static xr_set<u16> g_gt_buys;
static u32 g_gt_npc_money = 0;
static bool g_gt_infinite = false;

bool coop_npctrade_ready() { return g_gt_ready; }

void coop_npctrade_request()
{
    NET_Packet P;
    P.w_begin(M_COOP_TRADE);
    P.w_u8(ctNpcTradeOpen);
    Level().Send(P, net_flags(TRUE, TRUE));
    Msg("* COOP trade: guest asks to trade");
}

bool coop_npctrade_price(u16 item, bool npc_item, u32& price)
{
    auto& m = npc_item ? g_gt_npc_price : g_gt_guest_price;
    auto it = m.find(item);
    if (it == m.end())
        return false;
    price = it->second;
    return true;
}

bool coop_npctrade_can_sell(u16 item) { return g_gt_buys.count(item) != 0; }
u32 coop_npctrade_npc_money() { return g_gt_npc_money; }
bool coop_npctrade_npc_infinite() { return g_gt_infinite; }

void coop_npctrade_send_deal(const xr_vector<u16>& sell, const xr_vector<u16>& buy)
{
    NET_Packet P;
    P.w_begin(M_COOP_TRADE);
    P.w_u8(ctNpcDeal);
    P.w_u16(u16(sell.size()));
    for (u16 id : sell)
        P.w_u16(id);
    P.w_u16(u16(buy.size()));
    for (u16 id : buy)
        P.w_u16(id);
    Level().Send(P, net_flags(TRUE, TRUE));
    Msg("* COOP trade: guest deal: sells %u, buys %u", u32(sell.size()), u32(buy.size()));
}

void coop_npctrade_closed()
{
    if (!g_gt_ready)
        return;
    g_gt_ready = false;
    NET_Packet P;
    P.w_begin(M_COOP_TRADE);
    P.w_u8(ctNpcTradeClose);
    Level().Send(P, net_flags(TRUE, TRUE));
    Msg("* COOP trade: guest closed the trade window");
}

void coop_npctrade_guest_prices(NET_Packet& P)
{
    g_gt_npc_money = P.r_u32();
    g_gt_infinite = !!P.r_u8();
    g_gt_npc_price.clear();
    g_gt_guest_price.clear();
    g_gt_buys.clear();
    for (u16 n = P.r_u16(); n; --n)
    {
        const u16 id = P.r_u16();
        g_gt_npc_price[id] = P.r_u32();
    }
    for (u16 n = P.r_u16(); n; --n)
    {
        const u16 id = P.r_u16();
        g_gt_guest_price[id] = P.r_u32();
        if (P.r_u8())
            g_gt_buys.insert(id);
    }
    CUIGameSP* sp = ui_sp();
    if (!sp || !sp->TalkMenu || !g_open)
        return;
    const bool first = !g_gt_ready;
    g_gt_ready = true;
    Msg("* COOP trade: prices: %u npc items, %u ours (%u they buy), npc money %u%s", u32(g_gt_npc_price.size()), u32(g_gt_guest_price.size()),
        u32(g_gt_buys.size()), g_gt_npc_money, g_gt_infinite ? " (infinite)" : "");
    if (first)
        sp->TalkMenu->SwitchToTrade();
    else if (sp->TalkMenu->GetTradeWnd()->IsShown())
        sp->TalkMenu->GetTradeWnd()->CoopRefresh();
}

static void gt_reset() { g_gt_ready = false; }

// -coop_test_npctrade (guest, with -coop_test_talk): once the prices are in, buy the cheapest NPC item we can afford and
// sell one item the NPC buys; done when both moved
static void npctrade_test_step(int& stage)
{
    static u16 bought = 0xffff, sold = 0xffff;
    static u32 money0 = 0;
    if (stage == 10)
    {
        if (!g_gt_ready || g_gt_buys.empty()) // the prices, with something of ours the NPC buys
            return;
        u32 sold_for = 0; // sell the item the NPC pays most for, then buy the cheapest we can afford with that
        for (u16 id : g_gt_buys)
            if (g_gt_guest_price[id] > sold_for)
                sold_for = g_gt_guest_price[id], sold = id;
        u32 best = u32(-1);
        for (auto& p : g_gt_npc_price)
            if (p.second && p.second <= Actor()->get_money() + sold_for && p.second < best)
                best = p.second, bought = p.first;
        money0 = Actor()->get_money();
        xr_vector<u16> s, b;
        if (sold != 0xffff)
            s.push_back(sold);
        if (bought != 0xffff)
            b.push_back(bought);
        Msg("* COOP: test npctrade: buy [%u] for %u, sell [%u] for %u, money %u", bought, bought != 0xffff ? g_gt_npc_price[bought] : 0,
            sold, sold != 0xffff ? g_gt_guest_price[sold] : 0, money0);
        coop_npctrade_send_deal(s, b);
        stage = 11;
        return;
    }
    CObject* B = bought != 0xffff ? Level().Objects.net_Find(bought) : nullptr;
    CObject* S = sold != 0xffff ? Level().Objects.net_Find(sold) : nullptr;
    const bool b_ok = !B || B->H_Parent() == Actor();
    const bool s_ok = !S || S->H_Parent() != Actor();
    if (!b_ok || !s_ok || Actor()->get_money() == money0)
        return;
    Msg("* COOP: test npctrade: done - bought here %d, sold away %d, money %u -> %u", B ? 1 : 0, S ? 1 : 0, money0, Actor()->get_money());
    if (CUIGameSP* sp = ui_sp())
        Game().StartStopMenu(sp->TalkMenu, true);
    stage = 99;
}
