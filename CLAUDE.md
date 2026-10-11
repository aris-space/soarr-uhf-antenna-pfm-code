# Burn-rig firmware — Pico 2 + FreeRTOS

Test rig for the burn-resistor release of a CubeSat UHF antenna (ARIS SOARR, HSLU PAIND). The Pico 2 switches one burn resistor at a time through a MOSFET and measures the time until the door's control switch releases. A person drives it from a serial CLI. The test plan lives in the thesis repo (`uhf_antenna_thesis/context/domain/burn-test.md`); this file is everything the firmware needs.

Build and flash steps are in [`README.md`](README.md). Do not build, flash or commit unless asked.

## What the rig does

- A bench supply in **constant-current (CC) mode** feeds one burn resistor (12 Ω) through its MOSFET. Only one resistor burns at a time.
- Pico drives the MOSFET gate. The thread melts, the door is freed, the **NC control switch** changes state, and the Pico turns the MOSFET off.
- Output per burn: cut time `t_cut`, plus power and energy computed from values the user enters (supply current and the voltage measured over the resistor beforehand). The Pico does not measure current or voltage.

## Hardware (test PCB, differs from the flight PCB)

- 4 doors × 2 resistors (`rear`, `backup`) = 8 burn channels. **One GPIO and one MOSFET per resistor.** There is no ARM line and no decoder on this board.
- One control switch input per door, read directly on a Pico GPIO with an internal pull-up. Intended polarity (as in flight): **stowed = open = reads high; released = closed = reads low.** `TBD`: confirm on the real board.
- All pin numbers: **`TBD`, defined in the implementation session.** Keep them in one table in a single header (for example `lib/pins.h`), nowhere else.

| Signal | Count | Pin |
|---|---|---|
| Burn gate, door 1–4 × rear/backup | 8 | `TBD` |
| Control switch, door 1–4 | 4 | `TBD` |

- Gate polarity (active-high N-MOSFET or other) is `TBD`. Read it from the board, do not assume. Define the **off** level once and drive every gate to it before anything else at boot.
- Which resistor part sits on which door is `TBD` and does not matter to the firmware: door and position are CLI arguments.

## Serial CLI

USB CDC (`pico_enable_stdio_usb` is already on, UART stdio is off). Line-based text, one command per line, case-insensitive, reply ends with a line starting `OK` or `ERR`.

| Command | Action |
|---|---|
| `help` | List commands |
| `status` | Gates on/off, switch state per door, pending `meta`, run counter |
| `meta <I_mA> <Vres_mV> [note…]` | Tags the **next** burn with supply current, voltage over the resistor and a free-text note (R, room temperature, humidity, freezer temperature …). Consumed by one `burn`. |
| `burn <door 1-4> <rear\|backup>` | Gate on, wait for the switch to release, gate off, print one CSV line. **No timeout.** |
| `abort` | Gate off at once. Must work during a burn. |
| `gate <door> <rear\|backup> <on\|off>` | Raw gate control for the user's voltage measurement. **No auto-off.** `off` prints `GATE,<door>,<res>,off,<elapsed_ms>`. |
| `deploy <ok\|fail> [note…]` | Logs whether the antenna deployed after the last burn: `DEPLOY,<run>,<ok\|fail>,<note>` |

Rules:

- `burn` is refused if `meta` has not been given, if any gate is already on, or if that door's switch already reads released (it would end at once).
- Only one gate may be on at any time. A second `gate on` or `burn` is refused.
- Every error path, boot and reset drives all gates to the off level.
- **There is no firmware timeout and no ARM.** This was decided deliberately: the user unplugs the supply if needed and stops a burn with `abort`. The user scores a burn as "no cut" by aborting it at 60 s (test plan rule).
- The CLI must stay responsive while a burn runs: read input in its own task and signal the burn task. Do not block the CLI inside `burn`.

## Timing

- `t0` = the moment the gate is driven on (timestamp taken immediately after the GPIO write).
- `t_end` = first edge of the switch to "released" that stays stable for **10 ms** (debounce). A shorter glitch is ignored and the burn continues. `t_cut` is the timestamp of that **first edge**, not of the end of the debounce window.
- When the edge is confirmed, gate off at once. The ~10 ms of extra heating is accepted.
- Timestamp edges with the hardware timer in a GPIO interrupt (or `time_us_64()`), **not** by polling inside a FreeRTOS tick. Resolution needed is about 1 ms. Cut times are expected in seconds. The existing `lib/tickCount.c` is a 32-bit µs helper and may be reused.
- Do not hold a mutex or call `printf` between the gate write and the `t0` timestamp.

## Output format

One CSV line per finished burn, nothing else on the line. Header printed once at boot.

```
run,door,res,I_mA,Vres_mV,P_mW,t_cut_ms,E_mJ,outcome,note
```

- `run`: counter since boot, starting at 1. `res`: `rear` or `backup`.
- `P_mW = Vres_mV * I_mA / 1000`, `E_mJ = P_mW * t_cut_ms / 1000`. Use floating point or 64-bit integers; print with 1 decimal.
- `outcome`: `CUT` (switch released) or `ABORT` (user `abort`). An `ABORT` counts as "no cut" in the analysis, and its `t_cut_ms` is the time until abort.
- `note`: the text from `meta`, quoted, commas replaced by semicolons.
- Status or debug text must start with `#` so the user can paste the log straight into a spreadsheet.
- Remove the template's periodic "My test task is running…" print. It would pollute the log.

## Code structure

Follow the existing layout and prefixes (`APP_`, `PL_`, `TEST_`). Suggested modules in `src/`:

- `burn.c/.h` (`BURN_`): channel table, gate control, burn state machine, edge timestamping.
- `cli.c/.h` (`CLI_`): line input, parser, command handlers.
- `lib/pins.h`: the pin table above.

`PL_init` creates the tasks. The two demo tasks in `test.c` (core-ID printer, LED blink) are template code. Keep the LED as a status indicator (on while a gate is on) if wanted, drop the rest.

## Test context (so the code makes sense)

Three resistor groups are compared at the same power (all 12 Ω, a test value only; the flight resistance is calculated later and does not affect this firmware): 0612 TE 3430B2F12RTDF, 1206 Vishay CRCW120612R0FKEAHP, 1206 Vishay RCS120612R0JNEA. Ratings are not verified yet. Power levels of interest: 0.35 W (171 mA, 2.1 V), 0.5 W (204 mA, 2.45 V), 0.75 W (250 mA, 3.0 V). After each burn the user rethreads the thread, re-stows the antenna, and logs deployment with `deploy`. Some runs happen inside a household freezer at about −18 °C with the cables through the door seal.

## Out of scope

- No measurement of current or voltage on the Pico, no ADC, no temperature sensing.
- No flight firmware. This is a bench tool.
- No ARM, `pulse`, timeout or watchdog logic (decided against).

## Open points

- Pin table, gate polarity, switch polarity and debounce hardware on the test PCB.
- Whether the user wants a status LED behaviour.

## Agent skills

### Issue tracker

Issues are tracked in GitLab Issues (`aris-soarr-paind/uhf-antenna-test-code`) via the `glab` CLI. See `docs/agents/issue-tracker.md`.

### Domain docs

Single-context: one `GLOSSARY.md` + `docs/adr/` at the repo root. See `docs/agents/domain.md`.
