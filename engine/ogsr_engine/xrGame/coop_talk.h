#pragma once
// COOP: the guest talking to NPCs. Dialogs are scripts on top of A-Life, which only the host has, so the host runs a
// guest's dialog with its own player as the speaker (quests and info portions are the host's = shared) and sends the
// guest the lines and choices; the guest's talk window only shows them and sends back what was picked. What the dialog
// gives goes to both players (coop_party.cpp).
// One dialog at a time for the whole party: the host's player is the speaker of every dialog.

class NET_Packet;
class CInventoryOwner;
class CUITalkWnd;
class CObject;

enum ECoopTalk : u8
{
    ctkOpen = 0, // u8 n lines (u8 kind, u8 theirs, stringZ text [, kind 2: stringZ texture, 4 floats rect, stringZ template]),
                 // u8 n choices (stringZ text, stringZ value)
    ctkClosed, // the dialog is over (NPC stopped, too far, ...)
    ctkRefused, // stringZ reason
};

// guest
bool coop_talk_guest_request(CInventoryOwner* partner); // true = sent to the host (the caller does nothing locally)
bool coop_talk_remote(); // the talk window shows the host-run dialog
void coop_talk_guest_receive(NET_Packet& P); // ctTalk
void coop_talk_fill_questions(CUITalkWnd* wnd); // the current choices
void coop_talk_guest_pick(const shared_str& value);
void coop_talk_guest_closed(); // the guest's talk window was closed

// host
bool coop_talk_busy(); // a guest is in a dialog (the host's player is its speaker)
void coop_talk_host_start(u16 guest, u16 npc, bool forced = false); // forced: the NPC starts it (meet "use = self")
bool coop_talk_busy();
void coop_talk_host_pick(u16 guest, NET_Packet& P);
void coop_talk_host_end(u16 guest);
void coop_talk_host_update(); // every frame
// the NPC's lines go to the host's own talk window: while a guest's dialog runs, take them for the guest instead
bool coop_talk_capture(LPCSTR text, LPCSTR speaker_name);
bool coop_talk_capture_script(LPCSTR text, bool is_actor);
bool coop_talk_capture_iconed(LPCSTR text, LPCSTR texture, const Frect& rect, LPCSTR templ);
void coop_talk_test_update(); // guest, -coop_test_talk: walk up to the nearest trader, talk, pick 3 choices, close

// trading with the NPC of the guest's dialog: the host prices everything (the NPC's trade settings, relations and price
// scripts live there; the NPC trades with the host's player = the party) and sends the price list (ctNpcTradePrices,
// again whenever an inventory changes); the guest's normal trade window uses it and sends the deal (ctNpcDeal); the
// host checks it against its own prices and money, then moves the items and money.
// guest
bool coop_npctrade_ready(); // prices have arrived (the trade window can open)
void coop_npctrade_request();
bool coop_npctrade_price(u16 item, bool npc_item, u32& price); // false = not offered
bool coop_npctrade_can_sell(u16 item); // the NPC buys it
u32 coop_npctrade_npc_money();
bool coop_npctrade_npc_infinite();
void coop_npctrade_send_deal(const xr_vector<u16>& sell, const xr_vector<u16>& buy);
void coop_npctrade_closed(); // the guest's trade window closed
void coop_npctrade_guest_prices(NET_Packet& P); // ctNpcTradePrices
// host
void coop_npctrade_host_open(u16 guest);
void coop_npctrade_host_deal(u16 guest, NET_Packet& P);
void coop_npctrade_host_close(u16 guest);
