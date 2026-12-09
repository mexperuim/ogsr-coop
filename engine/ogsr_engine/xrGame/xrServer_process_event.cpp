#include "stdafx.h"
#include "xrServer.h"
#include "game_sv_single.h"
#include "alife_simulator.h"
#include "xrserver_objects.h"
#include "game_base.h"
#include "game_cl_base.h"
#include "ai_space.h"
#include "alife_object_registry.h"
#include "xrServer_Objects_ALife_Items.h"
#include "xrServer_Objects_ALife_Monsters.h"

#pragma todo("KRodin: заменить на прямые вызовы вместо этих всратых ивентов!")

// Co-op (2026-12-09 security review) -----------------------------------------------------------------------------
// The handlers in Process_event were written for the host's own game and trust the sender completely: a guest could
// hit or kill anyone in another player's name, move or teleport any object, take items out of any inventory, or
// crash the host with an unknown event. A guest's events may only act on the guest's own actor or what it carries
// (or an object the server already counts as the guest's, e.g. its thrown grenade); its hits must name itself (or
// its weapon) as the attacker. Every distinct (event, verdict) a guest sends is logged once, so a legitimate event
// this check forgot shows up as "DROPPED" in the host's log. -coop_net_survey logs without dropping (tests only).
extern bool coop_net_survey();
extern bool coop_guest_may_destroy(u16 item, u16 guest_actor); // coop_trade.cpp: the guest last carried it

bool xrServer::coop_guest_event_ok(NET_Packet& P, ClientID sender, u16 type, u16 destination)
{
    xrClientData* CL = ID_to_client(sender);
    if (!CL)
        return false; // a peer with no client record: nothing to act for
    if (CL->flags.bLocal)
        return true; // the host's own game

    const u16 me = CL->owner ? CL->owner->ID : u16(-1);
    // the guest's actor, something it carries (any depth), or an object the server already gives to this guest
    auto own = [&](u16 id) -> bool {
        for (int depth = 0; id != u16(-1) && depth < 8; ++depth)
        {
            if (id == me)
                return true;
            CSE_Abstract* e = game->get_entity_from_eid(id);
            if (!e)
                return false;
            if (e->owner == CL)
                return true;
            id = e->ID_Parent;
        }
        return false;
    };

    bool known = true;
    bool ok = false;
    LPCSTR why = "";
    switch (type)
    {
    case GE_HIT: {
        // the attacker named in the hit must be this guest (or its weapon / thrown grenade) - or the guest reports a
        // hit it took itself (an NPC or anomaly hit its actor)
        if (P.r_elapsed() < 4)
        {
            why = "a hit too short to read";
            break;
        }
        const u32 pos = P.r_tell();
        const u16 who = P.r_u16();
        const u16 weapon = P.r_u16();
        P.r_seek(pos);
        // (a thrown grenade has left the guest by the time it explodes: the guest was its last carrier)
        ok = own(who) || own(weapon) || destination == me || coop_guest_may_destroy(who, me) || coop_guest_may_destroy(weapon, me);
        why = "the hit names another attacker and is not on the guest";
    }
    break;
    case GE_ASSIGN_KILLER: {
        // kill credit: on the guest itself, or naming the guest as the killer of what it shot
        if (P.r_elapsed() < 2)
        {
            why = "too short to read";
            break;
        }
        const u32 pos = P.r_tell();
        const u16 killer = P.r_u16();
        P.r_seek(pos);
        ok = own(destination) || own(killer);
        why = "it names another killer";
    }
    break;
    case GE_WPN_STATE_CHANGE:
        // its weapon / grenade - also one it just dropped (it died) or threw: the guest was its last carrier
        ok = own(destination) || coop_guest_may_destroy(destination, me);
        why = "it acts on an object that is not the guest's";
        break;
    case GE_INFO_TRANSFER:
    case GEG_PLAYER_ATTACH_HOLDER:
    case GEG_PLAYER_DETACH_HOLDER:
    case GEG_PLAYER_ACTIVATEARTEFACT:
    case GEG_PLAYER_ITEM2SLOT:
    case GEG_PLAYER_ITEM2BELT:
    case GEG_PLAYER_ITEM2RUCK:
        // the guest's own actor or what it carries (the guest's copy of another player sends these too: dropped)
        ok = own(destination);
        why = "it acts on an object that is not the guest's";
        break;
    case GE_TRADE_BUY:
    case GE_OWNERSHIP_TAKE:
    case GE_TRANSFER_TAKE:
    case GE_TRADE_SELL:
    case GE_OWNERSHIP_REJECT:
    case GE_TRANSFER_REJECT:
    case GE_LAUNCH_ROCKET: {
        // (security audit 2026-12-09) what moves must be an item (never an NPC, a player or a car: re-parenting one
        // under the guest crashed the host), and it moves into / out of the guest, what it carries, or a stash or
        // dead body (Process_event_ownership / _reject check the rest: a taken item must be loose, etc.)
        if (P.r_elapsed() < 2)
        {
            why = "too short to read";
            break;
        }
        const u32 pos = P.r_tell();
        const u16 id_entity = P.r_u16();
        P.r_seek(pos);
        CSE_Abstract* e = game->get_entity_from_eid(id_entity);
        CSE_Abstract* d = game->get_entity_from_eid(destination);
        const bool body = e && (smart_cast<CSE_ALifeCreatureAbstract*>(e) || smart_cast<CSE_ALifeCar*>(e) || smart_cast<CSE_ALifeHelicopter*>(e));
        CSE_ALifeCreatureAbstract* dc = d ? smart_cast<CSE_ALifeCreatureAbstract*>(d) : nullptr;
        const bool shared = d && (smart_cast<CSE_InventoryBox*>(d) || (dc && !dc->g_Alive() && !smart_cast<CSE_ALifeCreatureActor*>(d)));
        if (destination == me)
            ok = e && smart_cast<CSE_ALifeInventoryItem*>(e);
        else
            ok = e && !body && (own(destination) || shared);
        why = "it moves something that is not an item, or into/out of something that is not the guest's";
    }
    break;
    case GE_DESTROY:
        // what it carries - or just dropped (an emptied ammo box is dropped, then destroyed): Process_event_destroy
        ok = own(destination) || coop_guest_may_destroy(destination, me);
        why = "it destroys an object that is not the guest's";
        break;
    case GE_GRENADE_EXPLODE:
    case GE_CHANGE_VISUAL:
    case GE_DIE:
    case GE_CHANGE_POS:
    case GE_TELEPORT_OBJECT:
    case GE_ADD_RESTRICTION:
    case GE_REMOVE_RESTRICTION:
    case GE_REMOVE_ALL_RESTRICTIONS:
    case GE_FREEZE_OBJECT:
        // taking / dropping / using / changing: only on the guest itself or what it carries
        ok = own(destination);
        why = "it acts on an object that is not the guest's";
        break;
    default:
        known = false;
        why = "an event type the host does not take from guests";
        break;
    }

    // log each distinct (event, verdict) once per session
    static xr_set<u32> seen;
    if (seen.insert(u32(type) << 1 | u32(ok)).second)
        Msg("%s COOP net: guest [%s] sends event %u to [%u]%s%s", ok ? "*" : "!", CL->name.c_str(), type, destination,
            ok ? "" : coop_net_survey() ? " - would be DROPPED (survey: allowed): " : " - DROPPED: ", ok ? "" : why);
    (void)known;
    return ok || coop_net_survey();
}

void xrServer::Process_event(NET_Packet& P, ClientID sender)
{
#ifdef SLOW_VERIFY_ENTITIES
    VERIFY(verify_entities());
#endif

    u32 timestamp;
    u16 type;
    u16 destination;
    u32 MODE = net_flags(TRUE, TRUE);

    // correct timestamp with server-unique-time (note: direct message correction)
    P.r_u32(timestamp);

    // read generic info
    P.r_u16(type);
    P.r_u16(destination);

    if (!coop_guest_event_ok(P, sender, type, destination))
        return;

    CSE_Abstract* receiver = game->get_entity_from_eid(destination);
    if (receiver)
    {
        if (!receiver->owner)
        {
            Msg("!![%s] Cnt't find owner for receiver with id [%u]. May be it already destroyed.", __FUNCTION__, destination);
            return;
        }

        receiver->OnEvent(P, type, timestamp, sender);
    }

    switch (type)
    {
    case GE_INFO_TRANSFER:
    case GE_WPN_STATE_CHANGE:
    case GEG_PLAYER_ATTACH_HOLDER:
    case GEG_PLAYER_DETACH_HOLDER:
    case GEG_PLAYER_ACTIVATEARTEFACT:
    case GEG_PLAYER_ITEM2SLOT:
    case GEG_PLAYER_ITEM2BELT:
    case GEG_PLAYER_ITEM2RUCK:
    case GE_GRENADE_EXPLODE: {
        SendBroadcast(BroadcastCID, P, MODE);
    }
    break;
    case GE_TRADE_BUY:
    case GE_OWNERSHIP_TAKE:
    case GE_TRANSFER_TAKE: {
        Process_event_ownership(P, sender, timestamp, destination);
        VERIFY(verify_entities());
    }
    break;
    case GE_TRADE_SELL:
    case GE_OWNERSHIP_REJECT:
    case GE_TRANSFER_REJECT:
    case GE_LAUNCH_ROCKET: {
        Process_event_reject(P, sender, timestamp, destination, P.r_u16());
        VERIFY(verify_entities());
    }
    break;
    case GE_DESTROY: {
        Process_event_destroy(P, sender, timestamp, destination, NULL);
        VERIFY(verify_entities());
    }
    break;
    case GE_TRANSFER_AMMO: {
        u16 id_entity;
        P.r_u16(id_entity);
        CSE_Abstract* e_parent = receiver; // кто забирает (для своих нужд)
        CSE_Abstract* e_entity = game->get_entity_from_eid(id_entity); // кто отдает
        if (!e_entity)
            break;
        if (0xffff != e_entity->ID_Parent)
            break; // this item already taken
        xrClientData* c_parent = e_parent->owner;
        xrClientData* c_from = ID_to_client(sender);
        R_ASSERT(c_from == c_parent); // assure client ownership of event

        // Signal to everyone (including sender)
        SendBroadcast(BroadcastCID, P, MODE);

        // Perfrom real destroy
        entity_Destroy(e_entity);
        VERIFY(verify_entities());
    }
    break;
    case GE_HIT:{
        P.r_pos -= 2;
        game->AddDelayedEvent(P, GAME_EVENT_ON_HIT, 0, ClientID());
    }
    break;
    case GE_ASSIGN_KILLER: {
        u16 id_src;
        P.r_u16(id_src);

        CSE_Abstract* e_dest = receiver; // кто умер
        // this is possible when hit event is sent before destroy event
        if (!e_dest)
            break;

        CSE_ALifeCreatureAbstract* creature = smart_cast<CSE_ALifeCreatureAbstract*>(e_dest);
        if (creature)
            creature->m_killer_id = id_src;

        //		Msg							("[%d][%s] killed [%d][%s]",id_src,id_src==u16(-1) ? "UNKNOWN" :
        //game->get_entity_from_eid(id_src)->name_replace(),id_dest,e_dest->name_replace());

        break;
    }
    case GE_CHANGE_VISUAL: {
        CSE_Visual* visual = smart_cast<CSE_Visual*>(receiver);
        VERIFY(visual);
        string256 tmp;
        P.r_stringZ(tmp);
        visual->set_visual(tmp);
    }
    break;
    case GE_DIE: {
        // Parse message
        u16 id_src;
        P.r_u16(id_src);

        VERIFY(game && ID_to_client(sender));

        CSE_Abstract* e_dest = receiver; // кто умер
        // this is possible when hit event is sent before destroy event
        if (!e_dest)
            break;

        CSE_Abstract* e_src = game->get_entity_from_eid(id_src); // кто убил
        if (!e_src)
        {
            xrClientData* C = (xrClientData*)game->get_client(id_src);
            if (C)
                e_src = C->owner;
        };
        if (!e_src)
            e_src = e_dest;
        VERIFY(e_src);
        //			R_ASSERT2			(e_dest && e_src, "Killer or/and being killed are offline or not exist at all :(");

        game->on_death(e_dest, e_src);

        xrClientData* c_src = e_src->owner; // клиент, чей юнит убил

        if (c_src->owner->ID == id_src)
        {
            // Main unit
            P.w_begin(M_EVENT);
            P.w_u32(timestamp);
            P.w_u16(type);
            P.w_u16(destination);
            P.w_u16(id_src);
            P.w_clientID(c_src->ID);
        }

        SendBroadcast(BroadcastCID, P, MODE);

        //////////////////////////////////////////////////////////////////////////
        P.w_begin(M_EVENT);
        P.w_u32(timestamp);
        P.w_u16(GE_KILL_SOMEONE);
        P.w_u16(id_src);
        P.w_u16(destination);
        SendTo(c_src->ID, P, net_flags(TRUE, TRUE));
        //////////////////////////////////////////////////////////////////////////

        VERIFY(verify_entities());
    }
    break;
    case GE_CHANGE_POS: {
        SendTo(SV_Client->ID, P, net_flags(TRUE, TRUE));
    }
    break;
    case GEG_PLAYER_ACTIVATE_SLOT:
    case GEG_PLAYER_ITEM_EAT: {
        SendTo(SV_Client->ID, P, net_flags(TRUE, TRUE));
#ifdef SLOW_VERIFY_ENTITIES
        VERIFY(verify_entities());
#endif
    }
    break;
    /*case GEG_PLAYER_ITEM_SELL: {
    }
    break;*/
    case GE_TELEPORT_OBJECT: {
        game->teleport_object(P, destination);
    }
    break;
    case GE_ADD_RESTRICTION: {
        game->add_restriction(P, destination);
    }
    break;
    case GE_REMOVE_RESTRICTION: {
        game->remove_restriction(P, destination);
    }
    break;
    case GE_REMOVE_ALL_RESTRICTIONS: {
        game->remove_all_restrictions(P, destination);
    }
    break;
    //case GE_MONEY: {
    //    CSE_Abstract* e_dest = receiver;
    //    CSE_ALifeTraderAbstract* pTa = smart_cast<CSE_ALifeTraderAbstract*>(e_dest);
    //    pTa->m_dwMoney = P.r_u32();
    //}
    //break;
    case GE_FREEZE_OBJECT: break;
    default: R_ASSERT2(0, "Game Event not implemented!!!"); break;
    }
}
