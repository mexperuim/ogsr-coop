#include "stdafx.h"
#include "xrserver.h"
#include "xrserver_objects.h"
#include "xrServer_Objects_ALife.h"
#include "xrServer_Objects_ALife_Monsters.h"

void ReplaceOwnershipHeader(NET_Packet& P)
{
    //способ очень грубый, но на данный момент иного выбора нет. Заранее приношу извинения
    u16 NewType = GE_OWNERSHIP_TAKE;
    CopyMemory(&P.B.data[6], &NewType, 2);
};

// COOP: a story item - quest checks, task steps and pick-up / use hooks look only at the host's player (only the host
// runs the game's scripts), so a guest's pick-up of one goes into the host's bag. Story items: the ones spawned from
// devices\quest_items\ (but not the repair kit or the psy helmets, which each player uses), and the ones the story
// scripts hook on pick-up (QUEST_AUDIT.md 3B) that live elsewhere
bool coop_story_item(LPCSTR sect)
{
    static const char* keep[] = {"repair_kit", "good_psy_helmet", "bad_psy_helmet"};
    static const char* hooked[] = {"af_ray", "af_puzir", "af_container_full", "cheb", "book_1", "book_4", "kommander_diplomat", "dar_road_detonator",
                                   "diggers_pda", "knyaz_pda", "robber_pda", "bratstvo_agent_pda", "dar_merc_planshet", "zona_bro2_pda",
                                   "pda_friend_barman", "kolba_dummy", "antena", "wpn_montirovka",
                                   "af_mayatnik", "af_light", "af_uley"}; // unique quest artefacts with take / belt hooks (gas-station trap exit, ...)
    if (!sect || !*sect)
        return false;
    for (LPCSTR k : keep)
        if (!xr_strcmp(sect, k))
            return false;
    for (LPCSTR h : hooked)
        if (!xr_strcmp(sect, h))
            return true;
    return pSettings->section_exist(sect) && pSettings->line_exist(sect, "$spawn") && strstr(pSettings->r_string(sect, "$spawn"), "quest_items");
}

void xrServer::Process_event_ownership(NET_Packet& P, ClientID sender, u32 time, u16 ID, BOOL bForced)
{
    u32 MODE = net_flags(TRUE, TRUE, FALSE, TRUE);

    u16 id_parent = ID, id_entity;
    P.r_u16(id_entity);
    CSE_Abstract* e_parent = game->get_entity_from_eid(id_parent);
    CSE_Abstract* e_entity = game->get_entity_from_eid(id_entity);

#ifdef DEBUG
    Msg("sv ownership id_parent %s id_entity %s [%d]", ent_name_safe(id_parent).c_str(), ent_name_safe(id_entity).c_str(), Device.dwFrame);
#endif

    if (!e_entity)
        return;
    R_ASSERT(/*e_entity &&*/ e_parent);
    if (0xffff != e_entity->ID_Parent)
    {
        Msg("sv !ownership (entity already has parent) new_parent %s id_parent %s id_entity %s [%d]", ent_name_safe(e_entity->ID_Parent).c_str(), ent_name_safe(id_parent).c_str(),
            ent_name_safe(id_entity).c_str(), Device.dwFrame);
        return;
    }

    xrClientData* c_parent = e_parent->owner;
    xrClientData* c_from = ID_to_client(sender);

    // COOP: stashes and bodies belong to the host's client, but a guest may put items into them too
    const bool shared_container = smart_cast<CSE_InventoryBox*>(e_parent) ||
        (smart_cast<CSE_ALifeCreatureAbstract*>(e_parent) && !smart_cast<CSE_ALifeCreatureAbstract*>(e_parent)->g_Alive());
    if ((GetServerClient() != c_from) && (c_parent != c_from) && !shared_container)
    {
        // trust only ServerClient or new_ownerClient
        return;
    }

    // COOP: a guest picks up a story item: the host's player takes it instead (coop_story_item)
    xrClientData* sv_client = static_cast<xrClientData*>(GetServerClient());
    if (sv_client && sv_client->owner && smart_cast<CSE_ALifeCreatureActor*>(e_parent) && e_parent != sv_client->owner && coop_story_item(e_entity->s_name.c_str()))
    {
        CSE_Abstract* host = sv_client->owner;
        const u16 guest_id = id_parent, host_id = host->ID;
        id_parent = host_id;
        e_parent = host;
        CopyMemory(&P.B.data[8], &host_id, 2); // the event's destination (M_EVENT: type u16, time u32, event u16, dest u16)
        Msg("* COOP: story item [%s] id[%u] picked up by guest [%u] goes to the host's player [%u]", e_entity->s_name.c_str(), id_entity, guest_id, host_id);
        extern void coop_story_item_notice(u16 guest, LPCSTR sect);
        coop_story_item_notice(guest_id, e_entity->s_name.c_str());
    }

    // Game allows ownership of entity
    if (game->OnTouch(id_parent, id_entity, bForced))
    {
        // Rebuild parentness
        e_entity->ID_Parent = id_parent;
        e_parent->children.push_back(id_entity);

        if (bForced)
        {
            ReplaceOwnershipHeader(P);
        }
        // Signal to everyone (including sender)
        SendBroadcast(BroadcastCID, P, MODE);
    }
}
