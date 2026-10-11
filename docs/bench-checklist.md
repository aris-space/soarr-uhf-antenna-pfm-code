# Bench checklist

Manual tests on the real test PCB, in three steps that mirror GitLab issues #7 (Bench A), #8 (Bench B) and #9 (Bench C). Vocabulary: `GLOSSARY.md`. Spec: `CLAUDE.md`. Every `[UNVERIFIED — manual test required]` item left by slices #1 to #6 is placed in the bench section where it can be run.

Serial port: the Pico 2 showed up as COM16 (VID:PID 2E8A:0009) in the slice tests; the Debug Probe is a different port (2E8A:000C). Replies end with a line starting `OK` or `ERR`; `#` lines are status text.

## Wiring table

Source: `lib/pins.h` (authoritative for GPIO). Physical pin numbers come from the plan, not from a checked datasheet.

| Signal | Door | Position | GPIO | Physical pin |
|---|---|---|---|---|
| Gate | 1 | rear | GP2 | 4 `[UNVERIFIED — check against Pico 2 datasheet]` |
| Gate | 1 | backup | GP3 | 5 `[UNVERIFIED — check against Pico 2 datasheet]` |
| Gate | 2 | rear | GP4 | 6 `[UNVERIFIED — check against Pico 2 datasheet]` |
| Gate | 2 | backup | GP5 | 7 `[UNVERIFIED — check against Pico 2 datasheet]` |
| Gate | 3 | rear | GP6 | 9 `[UNVERIFIED — check against Pico 2 datasheet]` |
| Gate | 3 | backup | GP7 | 10 `[UNVERIFIED — check against Pico 2 datasheet]` |
| Gate | 4 | rear | GP8 | 11 `[UNVERIFIED — check against Pico 2 datasheet]` |
| Gate | 4 | backup | GP9 | 12 `[UNVERIFIED — check against Pico 2 datasheet]` |
| Control switch | 1 | - | GP10 | 14 `[UNVERIFIED — check against Pico 2 datasheet]` |
| Control switch | 2 | - | GP11 | 15 `[UNVERIFIED — check against Pico 2 datasheet]` |
| Control switch | 3 | - | GP12 | 16 `[UNVERIFIED — check against Pico 2 datasheet]` |
| Control switch | 4 | - | GP13 | 17 `[UNVERIFIED — check against Pico 2 datasheet]` |
| GND | - | - | - | 3 `[UNVERIFIED — check against Pico 2 datasheet]` |

Assumed in firmware, to be confirmed on the board: gate active high with a 1 kΩ pull-down per gate; switch input with internal pull-up, stowed = open = high, released = closed = low.

## Safety

- Bench supply in **constant-current (CC) mode**. Set the voltage limit just above I × 12 Ω (for example 3.3 V for 250 mA), never higher.
- Gate tests (Bench A): **low current**, and keep every gate-on short. A raw gate at burn current heats the resistor and can melt the thread, and a raw gate never watches the switch and never turns itself off.
- Supply **off** when plugging or unplugging the PCB, the Pico, USB or any jumper.
- Only one gate on at a time. `abort` turns it off at once, also during a burn. To stop everything, switch the supply off.
- A burn has no timeout. Score "no cut" by `abort` at 60 s (test plan rule).
- If COM16 refuses to open (`PermissionError ... device attached ... not functioning`, seen after flashing and resets): reset the board again and wait 20 to 25 s.

---

## Bench A: gates, pins, polarity (#7)

Setup: Pico on the test PCB, USB connected, serial terminal open on the Pico's port, multimeter, supply on the burn input (off for the first steps).

- [ ] **Wiring matches.** Wiring table above agrees with the board and with `lib/pins.h`, and the physical pin numbers are checked against the Pico 2 datasheet. Correct the table (and `lib/pins.h` if the board differs) and record the result.
- [ ] **Terminal sanity.** On connect: `#` banner (printed on every connect). On the first connection after a boot, the CSV header `run,door,res,I_mA,Vres_mV,P_mW,t_cut_ms,E_mJ,outcome,note` follows; a reconnect without a reboot prints only the banner. Send `status`: eight gates `off`, four `switch=stowed`, `#BURN idle`, `#META none`, `#RUN 0`, then `OK`.
- [ ] **Gates off at power-up and in reset.** With the supply on and a meter on a resistor (or gate): unplug and replug USB, then reset the board (re-plug, or `reset` from the Debug Probe). Voltage stays 0 V on every channel throughout (1 kΩ pull-downs); `status` after boot shows all gates off.
- [ ] **Per channel (8x), supply in CC mode at low current.** Table below. For each channel:
  1. `gate <door> <rear|backup> on` -> `OK`. Meter: expected voltage at the resistor (about I × 12 Ω) and gate high. `status` shows that gate `on`.
  2. `gate <door> <rear|backup> off` -> `GATE,<door>,<res>,off,<elapsed_ms>` then `OK`. Meter: 0 V.

  | Channel | `gate … on` voltage ok | `gate … off` = 0 V | Notes |
  |---|---|---|---|
  | 1 rear (GP2) | [ ] | [ ] | |
  | 1 backup (GP3) | [ ] | [ ] | |
  | 2 rear (GP4) | [ ] | [ ] | |
  | 2 backup (GP5) | [ ] | [ ] | |
  | 3 rear (GP6) | [ ] | [ ] | |
  | 3 backup (GP7) | [ ] | [ ] | |
  | 4 rear (GP8) | [ ] | [ ] | |
  | 4 backup (GP9) | [ ] | [ ] | |

- [ ] **Gate polarity.** Active high confirmed on the PCB (gate on = current flows). If not, fix `PINS_GATE_ON_LEVEL`/`PINS_GATE_OFF_LEVEL` in `lib/pins.h` and record it.
- [ ] **Slice #2, LED follows a gate** `[UNVERIFIED — manual test required]`: `gate 1 rear on` -> `OK`, on-board LED on; `abort` -> `GATE,1,rear,off,<ms>` then `OK`, LED off.
- [ ] **Slice #2, `status` shows the output register, not the pin voltage** `[UNVERIFIED — manual test required]`: covered by the per-channel meter readings above.
- [ ] **Slice #2, fail-safe hooks** (stack overflow, malloc failed, assert -> all gates off) `[UNVERIFIED — manual test required]`: only build-checked, no firing procedure exists in the issues or code. Optional; skip unless a way to force one is added.
- [ ] **CLAUDE.md open points** for pins and gate polarity updated (pin table, gate polarity). Left to the orchestrator/user, not done by this file.

---

## Bench B: CUT, debounce, switch polarity (#8)

### Jumper wire stands in for the switch

Door 1's switch is GP10 (physical pin 14 `[UNVERIFIED — check against Pico 2 datasheet]`). Stowed = open = pull-up = high. A jumper from GP10 to GND (physical pin 3 `[UNVERIFIED — check against Pico 2 datasheet]`) reads **released** (low). Doors 2 to 4: GP11, GP12, GP13. Do the jumper steps with the real switch disconnected from that GPIO, or at least open.

- Supply for these steps: CC mode at low current, resistor connected, or supply off if you only want to see the firmware behaviour (the cut path does not depend on current).
- Touch and remove the jumper by hand; keep the gate-on window short.

### Checklist

- [ ] **Switch polarity on the PCB.** With the real switch: stowed -> `status` shows `switch=stowed`; released/closed -> `switch=released`. Expected polarity (as in flight): stowed = open = reads high, released = closed = reads low. If the board differs, correct `CLAUDE.md` and the firmware (`PINS_SWITCH_RELEASED_LEVEL`).
- [ ] **Refusal when already released** (slices #3/#5 `[UNVERIFIED — manual test required]`): hold the door's switch closed (jumper or real). `meta 204 2450 x` -> `OK`; `burn 1 rear` -> `ERR door 1 switch already reads released, nothing to burn`; `status` still shows `#META pending`, `#RUN` unchanged, all gates off.
- [ ] **Jumper release gives CUT** (slice #3 `[UNVERIFIED — manual test required]`): jumper out, `meta 204 2450 test` -> `OK`; `burn 1 rear` -> `OK`; touch GP10 to GND and leave it. One CSV line: `1,1,rear,204,2450,499.8,<t_cut_ms>,<E_mJ>,CUT,"test"`, with plausible `t_cut_ms` (about your reaction time) and `E_mJ` = 499.8 × `t_cut_ms` / 1000. The gate goes off at once (meter 0 V, LED off). `status`: gates off, `#BURN idle`, `#META none`, `#RUN 1`.
- [ ] **Debounce, release < 10 ms ignored** (slice #3 `[UNVERIFIED — manual test required]`): during a burn, brush the jumper against GND for a moment, then remove it. The burn continues (`status` -> `#BURN running door=1 res=rear`, gate on). The firmware ignores a release that returns to stowed within 10 ms. A hand cannot time 10 ms, so this is best effort; the slice tests only showed it with a 705 µs pulse driven by openocd. End the burn with `abort`.
- [ ] **Debounce, release > 10 ms confirmed at the first edge** (slice #3 `[UNVERIFIED — manual test required]`): hold the jumper; the burn ends as `CUT` and `t_cut_ms` is the time of the *first* edge, not 10 ms later.
- [ ] **Real switch bounce** (slice #3 `[UNVERIFIED — manual test required]`): run a burn with the real switch contact released by the melting thread (or by hand). Repeat a few times and look for a false early `CUT` or a double line. One CSV line per burn, nothing else on the line.
- [ ] **Debounce hardware on the PCB** checked for extra bounce (scope or repeated runs).
- [ ] **CSV P/E at other power levels** (slice #3 `[UNVERIFIED — manual test required]`; host tests only so far): for each level run `meta`, `burn 1 rear`, jumper, and compare `P_mW`. `meta 171 2100 x` -> 359.1; `meta 204 2450 x` -> 499.8; `meta 250 3000 x` -> 750.0. `E_mJ` = `P_mW` × `t_cut_ms` / 1000, one decimal.
- [ ] **`abort` during a burn on hardware.** `meta 204 2450 x`, `burn 1 rear`, wait about 3 s, `abort` -> one CSV line with outcome `ABORT` and `t_cut_ms` of about 3000, then `OK`, gates off. (Verified over serial in #4; this confirms the physical gate drops.)
- [ ] **Slice results recorded** for #3, #4, #5 in the table at the end.

---

## Bench C: full run on the real PCB (#9)

Setup: real PCB, bench supply in CC mode, thread and antenna fitted, test plan from the thesis repo (`uhf_antenna_thesis/context/domain/burn-test.md`).

Power levels of interest: 0.35 W (171 mA, 2.1 V), 0.5 W (204 mA, 2.45 V), 0.75 W (250 mA, 3.0 V).

- [ ] **Voltage over the resistor.** With the supply in CC at the chosen current, `gate <door> <rear|backup> on`, read the voltage over the resistor, `gate … off` (prints `GATE,<door>,<res>,off,<elapsed_ms>`). Keep it brief, thread melting is not detected in raw gate.
- [ ] **One real burn.** `meta <I_mA> <Vres_mV> <note: R, room temp, humidity …>` -> `OK`; `burn <door> <rear|backup>` -> `OK`; wait for the thread to melt. One CSV line `run,door,res,I_mA,Vres_mV,P_mW,t_cut_ms,E_mJ,outcome,note` with outcome `CUT`, sensible `P_mW` (`Vres_mV × I_mA / 1000`) and `E_mJ` (`P_mW × t_cut_ms / 1000`). Then re-stow/check the antenna and log it (next item).
- [ ] **`deploy` logged.** `deploy ok` (or `deploy fail <note>`) -> `DEPLOY,<run>,ok,` (or `DEPLOY,<run>,fail,<sanitised note>`) then `OK`. Repeating `deploy` adds a line each time. `deploy` before any finished burn -> `ERR no burn has finished yet`.
- [ ] **`deploy` after an aborted burn** (slice #6 `[UNVERIFIED — manual test required]`; slice #4 reported it passing over serial): `meta 204 2450 x`, `burn 1 rear`, `abort`, then `deploy ok` -> `DEPLOY,<run>,ok,` then `OK`.
- [ ] **Abort at 60 s.** `meta …`, `burn …`, no cut by 60 s, `abort` at 60 s -> one CSV line with outcome `ABORT`, `t_cut_ms` about 60000. This counts as "no cut" in the analysis. Gates off afterwards (`status`).
- [ ] **Log in a spreadsheet.** Copy the whole terminal log and paste it into a spreadsheet. CSV lines parse into 10 columns; `#` lines are the only non-data lines and are easy to remove. The CSV header is printed once per boot (first connection after a boot), so a log spanning reconnects has no repeated header lines; a reboot gives a new header. Notes have commas turned into semicolons and `"` into `'`.
- [ ] **Freezer, about −18 °C.** Cables through the door seal; supply and Pico connected, terminal open outside. `status` replies (all gates off, switches `stowed`); `help` replies; CLI stays reachable for the whole run (USB cable length/seal permitting). One burn run inside the freezer works as above, `abort` still works.
- [ ] **CLAUDE.md open points** closed or updated (pin table, gate polarity, switch polarity, debounce hardware, status LED behaviour). Left to the orchestrator/user.

---

## Results

| # | Item | Bench | Expected | Result (fill in) | Pass / fail | Date |
|---|---|---|---|---|---|---|
| 1 | Wiring table vs board and datasheet | A | all match | | | |
| 2 | Gates off at power-up and in reset | A | 0 V on all 8 channels | | | |
| 3 | `gate on` voltage, `gate off` 0 V, 8 channels | A | about I × 12 Ω / 0 V | | | |
| 4 | Gate polarity | A | active high | | | |
| 5 | LED follows gate (#2) | A | on with gate, off after `abort` | | | |
| 6 | Hook firing (#2), optional | A | all gates off | | | |
| 7 | Switch polarity | B | stowed high, released low | | | |
| 8 | `burn` refused, switch already released (#5) | B | `ERR door 1 switch already reads released, nothing to burn`, `#META pending` | | | |
| 9 | Jumper release gives CUT (#3) | B | one `CUT` line, `t_cut_ms` plausible, gate off at once | | | |
| 10 | Glitch under 10 ms ignored (#3) | B | burn continues | | | |
| 11 | Release over 10 ms, first-edge `t_cut` (#3) | B | `CUT`, `t_cut` at first edge | | | |
| 12 | Real switch bounce / debounce hardware (#3) | B | no early CUT, one line | | | |
| 13 | P and E at 171/204/250 mA (#3) | B | 359.1 / 499.8 / 750.0 mW | | | |
| 14 | `abort` on hardware (#4) | B | `ABORT` line, gate off | | | |
| 15 | One real burn with `deploy` (#6) | C | `CUT` line, sensible P and E, `DEPLOY` line | | | |
| 16 | `deploy` after an aborted burn (#6) | C | `DEPLOY,<run>,ok,` | | | |
| 17 | Abort at 60 s | C | `ABORT`, about 60000 ms | | | |
| 18 | Log pastes into a spreadsheet | C | 10 columns, `#` lines separable | | | |
| 19 | Freezer, about −18 °C | C | CLI reachable, burn works | | | |
| 20 | `CLAUDE.md` open points updated | A/B/C | closed or updated | | | |
