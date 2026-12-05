#pragma once
// COOP: quest sync. Each player has its own PDA, but the quest list is the host's: the host drives every task
// (scripts and info portions only run there) and picks the active one; the guest shows a mirror of it.
// The host sends the list (task id + checksum, and the active task) on change and every 2 s; the guest asks for every
// task it lacks or holds an older copy of - so a late joiner or a lost packet heals by itself.

class NET_Packet;

void coop_tasks_host_update(); // host, every frame
void coop_tasks_host_receive_need(NET_Packet& P, u16 from_actor); // host: ctTaskNeed
void coop_tasks_client_receive_task(NET_Packet& P); // guest: ctTask
void coop_tasks_client_receive_list(NET_Packet& P); // guest: ctTaskList
bool coop_tasks_mirrored(); // guest: true = the task list is the host's (no local task updates / active-task picks)
