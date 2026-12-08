#pragma once

// Steam join: the co-op connection (ENet's datagrams, unchanged and still encrypted) carried over Steam's relay
// (ISteamNetworkingMessages), so a guest joins with a code instead of an IP address and nobody opens a port.
// steam_api64.dll (Valve's redistributable, next to the exe) is loaded at run time; without it or Steam, IP join
// still works. Steam needs an app id the player owns: the host's code carries it, the guest must own that game too.
//
//   host:  -coop_listen -coop_steam <appid>     the bridge feeds Steam peers into the ENet server on 127.0.0.1
//   guest: -coop_connect steam:<appid>:<id64>   the ENet client connects to a local port the bridge forwards

// "steam:<appid>:<steamid64>" -> true
ENGINE_API bool xrsteam_parse_code(const char* code, u32& appid, u64& host_id);
// start Steam under appid (0 = the first STALKER game the player owns); "" = running, else why not (for the player)
ENGINE_API const char* xrsteam_init(u32 appid);
ENGINE_API u32 xrsteam_appid(); // 0 = Steam not running here
ENGINE_API u64 xrsteam_my_id();
ENGINE_API const char* xrsteam_game_name(u32 appid);
// host: forward every Steam peer to the ENet server on 127.0.0.1:server_port
ENGINE_API bool xrsteam_start_host(u32 appid, u16 server_port);
// guest: a local UDP port that leads to the host; 0 = failed (xrsteam_last_error says why)
ENGINE_API u16 xrsteam_start_guest(u32 appid, u64 host_id);
ENGINE_API const char* xrsteam_last_error();
// a "Join Game" click on the host in Steam (or an accepted invite) while this game runs: the join code, once ("" = none)
ENGINE_API const char* xrsteam_take_join_request();
