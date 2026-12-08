#pragma once
// COOP: player names + name claim keys (coop_names.cpp)

enum ECoopKick : u32
{
    ckOK = 0,
    ckNameInUse = 1, // someone in the game already has that name
    ckNameClaimed = 2, // the name was claimed on this host with another key
    ckBadName = 3,
    ckWrongPassword = 4, // = XRNET_KICK_PASSWORD (sent by the network layer)
    ckFilesDiffer = 5, // = XRNET_KICK_FILES, | (mask << 8)
    ckVersion = 6, // = XRNET_KICK_VERSION
    ckGameEnded = 7, // the host's game ended (an ending): the guest goes back to the panel instead of reconnecting
};

LPCSTR coop_kick_text(u32 reason);
// host: may this name join (in_use = a connected player has it)? Claims it for key when free.
u32 coop_names_claim(LPCSTR name, LPCSTR key, bool in_use);
// host: the id a guest's kit (items/money/condition/spot) is filed under in saves: a hash of its key, so renaming keeps
// the kit. Set when the name is claimed; a guest without a key (or a second guest with the same key online) = its name.
LPCSTR coop_kit_id(LPCSTR name);
void coop_kit_id_assign(LPCSTR name, LPCSTR key, const xr_vector<xr_string>& online_names);
// guest: our name (wanted_name if given, else the saved one, else "player") and our claim key (made once, saved)
void coop_identity(xr_string& name, xr_string& key, LPCSTR wanted_name);
// co-op panel (main menu; Lua coop.*). launch_*: "" = restarting in that mode, else why not
LPCSTR coop_saved_name();
LPCSTR coop_saved_address();
LPCSTR coop_take_refusal(); // why the host last refused us ("" = it didn't); cleared once read
bool coop_panel_requested(); // -coop_panel: open the panel at the main menu
LPCSTR coop_mode(); // "host" / "guest" / ""
LPCSTR coop_launch_host(LPCSTR save); // "" = new game
LPCSTR coop_launch_guest(LPCSTR name, LPCSTR address); // address: an IP[:port] or a Steam join code
LPCSTR coop_steam_start(); // "" = Steam running (friends' "Join Game" reaches us), else why not
LPCSTR coop_steam_code(); // "steam:<appid>:<id>" (copied to the clipboard), else why not
LPCSTR coop_steam_game(); // the game Steam runs as ("" = none)
LPCSTR coop_steam_join_request(); // a "Join Game" / accepted invite in Steam: the host's code, once
void coop_guest_back_to_panel(LPCSTR why);
LPCSTR coop_saved_password();
void coop_set_password(LPCSTR pw); // saves it and hands it to the network layer
void coop_use_saved_password(); // before hosting / joining: the network layer gets the saved password
