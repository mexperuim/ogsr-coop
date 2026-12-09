#include "stdafx.h"
#include "xrServer.h"
#include "xrServer_Objects.h"
#include "xrServer_Objects_ALife_Monsters.h"
#include "Level.h"
#include "Actor.h"

int g_Dump_Update_Read = 0;
bool g_coop_guest_live = false; // COOP: a remote guest's actor has sent at least one update

void xrServer::Process_update(NET_Packet& P, ClientID sender)
{
    xrClientData* CL = ID_to_client(sender);
    R_ASSERT2(CL, "Process_update client not found");

    if (g_Dump_Update_Read)
        Msg("---- UPDATE_Read --- ");

    // while has information
    while (!P.r_eof())
    {
        // find entity
        u16 ID;
        u8 size;

        P.r_u16(ID);
        P.r_u8(size);
        u32 _pos = P.r_tell();
        CSE_Abstract* E = ID_to_entity(ID);

        // удалённый (кооп) клиент может обновлять только свои сущности
        if (E && !CL->flags.bLocal && E->owner != CL)
        {
            P.r_advance(size);
            continue;
        }

        if (E)
        {
            // Msg				("sv_import: %d '%s'",E->ID,E->name_replace());
            E->net_Ready = TRUE;
            E->UPDATE_Read(P);

            if (g_Dump_Update_Read)
                Msg("* %s : %d - %d", E->name(), size, P.r_tell() - _pos);

            if ((P.r_tell() - _pos) != size)
            {
                if (!CL->flags.bLocal)
                {
                    // co-op: a guest's update that doesn't match its size used to stop the host (Debug.fatal below);
                    // the rest of this message can't be trusted -- drop it, as the guest side does (Level_network.cpp)
                    Msg("! COOP net: guest [%s] sent a malformed update for [%u] - dropped", CL->name.c_str(), ID);
                    break;
                }
                string16 tmp;
                CLSID2TEXT(E->m_tClassID, tmp);
                Debug.fatal(DEBUG_INFO, "Beer from the creator of '%s'", tmp);
            }

            // состояние актора гостя доводим до локального игрового объекта хоста
            if (!CL->flags.bLocal && g_pGameLevel)
            {
                if (CSE_ALifeCreatureActor* remote_actor = smart_cast<CSE_ALifeCreatureActor*>(E))
                {
                    if (CActor* A = smart_cast<CActor*>(Level().Objects.net_Find(ID)))
                    {
                        A->coop_net_ImportCSE(remote_actor);
                        g_coop_guest_live = true;
                    }
                }
            }
        }
        else
            P.r_advance(size);
    }
    if (g_Dump_Update_Read)
        Msg("-------------------- ");
}

void xrServer::Process_save(NET_Packet& P, ClientID sender)
{
    xrClientData* CL = ID_to_client(sender);
    R_ASSERT2(CL, "Process_save client not found");
    CL->net_Ready = TRUE;

    R_ASSERT(CL->flags.bLocal);
    // while has information
    while (!P.r_eof())
    {
        // find entity
        u16 ID;
        u16 size;

        P.r_u16(ID);
        P.r_u16(size);
        s32 _pos_start = P.r_tell();
        CSE_Abstract* E = ID_to_entity(ID);

        if (E)
        {
            E->net_Ready = TRUE;
            E->load(P);
        }
        else
            P.r_advance(size);
        s32 _pos_end = P.r_tell();
        s32 _size = size;
        // Msg("!![%s] load/save info, object: [%s], size: [%d], _pos_end-_pos_start: [%d], ID_to_entity(ID) is [%s]", __FUNCTION__, E ? E->name_replace() : "unknown", _size,
        // _pos_end - _pos_start, E ? "true" : "false");
        if (_size != (_pos_end - _pos_start))
        {
            Msg("!![%s] load/save mismatch, object: [%s], size: [%d], _pos_end-_pos_start: [%d], ID_to_entity(ID) is [%s]", __FUNCTION__, E ? E->name_replace() : "unknown", _size,
                _pos_end - _pos_start, E ? "true" : "false");
            s32 _rollback = _pos_start + _size;
            P.r_seek(_rollback);
        }
    }
}
