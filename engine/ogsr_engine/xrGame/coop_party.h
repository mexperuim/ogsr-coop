#pragma once
// COOP: quest turn-ins count for the whole party (user rule, 2026-11-28): if either player has what a dialog asks for,
// it can be handed in, and what the dialog gives goes to BOTH players. Dialogs run on the host with the host's player as
// the speaker (coop_talk.cpp), so all of this is host-side, while a dialog runs and a guest is in the game:
//  - db.actor:object(section) also finds the item on a guest; transfer_item takes it from whoever holds it
//  - money given to the host's player and items created in its inventory are given to every guest as well (not quest
//    items: those are the story's, one copy)
//  - OGSR's reward picker (ui_ogse_random_reward_choose_item, patched copy in gamedata\scripts) sends its offer to the
//    guests: each guest picks from the same offer in its own window; the host checks the pick and spawns it

class NET_Packet;
class CScriptGameObject;
class CGameObject;

bool coop_party_dialog_running(); // host: a dialog runs (the host's own or a guest's) and a guest is in the game
CScriptGameObject* coop_party_find_item(LPCSTR section); // host: a guest's item, while a dialog runs or in a party scope (nullptr = none)
// host: a quest check scope - the story's own item checks (task objectives, level_tasks.proceed, quest pick-up hooks)
// look in every player's bag, not only the host's (db.actor:object). Nested calls count. lua: coop.party_items(on)
void coop_party_items(bool on);
void coop_party_scope_items(xr_vector<CScriptGameObject*>& out); // host, in a party scope: every guest's items (iterate_inventory)
class CActor;
class CInventoryItem;
void coop_party_guest_took(CActor* guest, CInventoryItem* item); // host: a guest picked an item up - the story's pick-up hooks run
void coop_party_on_actor_money(int money); // host: the host's player got money from a script
void coop_party_on_actor_item(LPCSTR section, u16 parent); // host: a script created an item in parent's inventory

// lua (level.*), host
void coop_reward_private(bool on); // the host's own pick in its picker: don't copy it to the guests
void coop_reward_offer_begin(LPCSTR task, u32 money);
void coop_reward_offer_item(LPCSTR section, u32 count, u32 price);
void coop_reward_offer_send();

// network
void coop_reward_host_pick(NET_Packet& P, u16 from_actor); // ctRewardPick
void coop_reward_guest_offer(NET_Packet& P); // ctReward
void coop_reward_guest_send_pick(bool money, const xr_vector<std::pair<shared_str, u32>>& picks);
void coop_party_test_update(); // host, -coop_test_reward (see coop_party.cpp)
