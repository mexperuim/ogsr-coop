#include "stdafx.h"
#include "xrServer.h"

void xrServer::Disconnect()
{
    m_coop_net.Stop();
    IPureServer::Disconnect();
    SLS_Clear();
    xr_delete(game);
}
