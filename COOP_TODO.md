# OGSR co-op — to-do

## Now (M3)
- [x] **Guest can shoot** — loadout copied from host's weapons; guest hits NPCs, host and gets shot (confirmed 2026-11-23)
- [x] Host sees the guest's shots (weapon state events; auto-tested)
- [x] NPCs / monsters move on the guest (20 Hz multi-packet world updates + remote interpolation; auto-tested)
- [ ] Items / physics objects move on the guest
- [ ] Shared level transitions (either player exits -> both travel)
- [ ] No pause anywhere; saves made by the host only
- [ ] PDA messages sync — news, task updates and NPC messages the host gets also show for the guest

## Bugs
- [ ] **Emissions (blowouts) don't sync** (reported 2026-11-23) — blowouts are script-driven on the host; the guest
      runs no scripts, so it never gets the sky/weather change, effects, sounds or the damage. Likely fix: sync the
      host's weather + game time to the guest, and send blowout start/stop + damage as events.
- [ ] Bodies land in different spots per player (each machine ragdolls on its own; 1.5-3.2 m apart measured).
      Guest now moves a settled body to the host's position — needs a kill-test to confirm (no body was ever removed)

## Secondary
- [ ] Guest has a full inventory of its own: pick up items, drop, trade/share items between players

## Later
- [ ] **Co-op panel** (like the MENACE co-op mod's): in-game UI to host / join (direct IP), a lobby
      showing connected players, and starting or continuing a co-op campaign — replaces the .bat launchers

## Done
- [x] M0 engine builds from source; M1 ENet transport; M2 guest joins with own actor
- [x] Both players visible to each other; guest stable through hits, physics splits, suit equips
- [x] Coop-AutoTest.ps1 (unattended host+guest run, report, screenshots)
- [x] Guest reload, intro skipped, saves during co-op load fine, guest leave/rejoin (incl. after a host save)
