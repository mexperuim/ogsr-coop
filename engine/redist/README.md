# Redistributables shipped next to the co-op exe

- `steam_api64.dll` - Valve's Steamworks API (signed by Valve Corp., version 9.60.44.10), the redistributable
  file of the Steamworks SDK. Used only for Steam join (`xr_3da/NET_Server_Trash/NET_Steam.cpp` loads it at run
  time); without it, IP join still works.
