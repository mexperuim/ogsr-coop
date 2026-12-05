#pragma once
// COOP: shared map markers - see coop_marks.cpp
class NET_Packet;

void coop_marks_host_update(); // host, every frame
void coop_marks_host_edit(NET_Packet& P, u16 from_actor); // ctMarkEdit
void coop_marks_guest_list(NET_Packet& P); // ctMarks
// guest: true = sent to the host (the caller does nothing locally)
bool coop_marks_guest_add(const shared_str& type, const shared_str& level, const Fvector& pos, LPCSTR hint);
bool coop_marks_guest_hint(u16 id, LPCSTR hint);
bool coop_marks_guest_remove(u16 id);
void coop_marks_test_update(); // -coop_test_marks (both sides)
