#pragma once
// COOP: the guest's items and money persist on the host (per guest name, next to each host save) - see coop_kit.cpp
#include <functional>

class CSE_Abstract;
class NET_Packet;

void coop_kit_guest_update(); // guest, every frame (reports every 2 s)
void coop_kit_receive_state(NET_Packet& P, u16 guest_actor); // host
void coop_kit_capture(CSE_Abstract* guest_actor, LPCSTR name); // host: record what the guest carries now
// host: recreate the recorded kit as children of the new guest actor; false = no record (give the starter loadout).
// spawn(section, setup) creates one child item, calling setup on its server entity before it is sent out
bool coop_kit_restore(LPCSTR name, CSE_Abstract* guest_actor, const std::function<CSE_Abstract*(LPCSTR, const std::function<void(CSE_Abstract*)>&)>& spawn);
void coop_kit_host_update(); // host, every frame
// host: where this guest was when its kit was recorded, if that was on the current level
bool coop_kit_position(LPCSTR name, Fvector& pos, float& yaw);
void coop_kit_apply_equip(NET_Packet& P); // guest
void coop_kit_apply_item_cond(NET_Packet& P); // guest: ctItemCond
void coop_kit_cond_needed(u16 item, u16 guest_actor); // host: a guest took this item - send it the durability
void coop_kit_apply_condition(NET_Packet& P); // guest
u32 coop_kit_hold(u16 guest, LPCSTR tag); // host: a story scene takes the guest's gear (kept under tag, saved)
u32 coop_kit_hold_only(u16 guest, LPCSTR tag, LPCSTR sections); // host: the same, only items of these sections ("a,b,c")
u32 coop_kit_give_back(LPCSTR tag); // host: every guest gets that gear back (absent guests: into their kit)
u32 coop_kit_held_count(LPCSTR tag); // host: items held under tag
void coop_kit_on_save(LPCSTR sav_path); // host save: write <save>.coop
void coop_kit_on_load(LPCSTR sav_path); // host load: read it (none = no guest kits)
