# Console queue

Tests waiting for a person at the console, to run in one sitting. Start each from hbmenu in title takeover (hold R).

## Q-1: capability probe (on the card since 2026-12-24, ready to run)
- File: `platform/switch2/probe/bg3nx-probe.nro` -> `/switch/bg3nx-probe.nro`
- Steps: start it and wait for "All other tests are done". Leave it about 10 s docked, 10 s handheld on the charger and
  10 s handheld on battery. Press +.
- Writes and removes a 256 MB scratch file in `/bg3-nx2`.
- If it closes by itself, that is a result too: the log's last line names the step.
- Log: `/bg3-nx2/logs/probe.txt`
