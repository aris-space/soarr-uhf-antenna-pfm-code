# Plan: pre-flight model (PFM) firmware

Status: **implemented 2026-11-21 (slices 1–4), not yet tested on the board** (see `docs/bench-checklist.md`). Board spec: `uhf_antenna_thesis/docs/docmost/05-release-circuit.md` ("Firmware interface"). Decisions below come from the 2026-11-21 design session.

## Decisions

### Architecture
- Own repo (`aris-soarr-paind/uhf-antenna-pfm-code`), started from the burn-rig firmware at `9f0d559` (`integration/burn-rig-firmware` of `uhf-antenna-test-code`). The rig keeps its own repo; no build switch.
- Rig-only modules are removed: `burn`, `gate_ctl`, `start_rules`, `deploy`, their host tests and the rig serial tests.
- Kept from the rig: `cli_line`, `report` (note sanitising, number parsing; the CSV line is rewritten for PFM), `debounce` (fed with the polled door state changes), `tickCount`, the CLI task and its input path.
- New modules: `src/pfm_exp.c/.h` (`PFMX_`, TCA6408A access over I2C), `src/pfm_rules.c/.h` (`PFMR_`, pure interlock and register rules, SDK-free, host-tested), `src/pfm_burn.c/.h` (`PFMB_`, groups, burn task, polling, CSV rows), command handlers in `src/cli.c`.
- Scope of the tests: bring-up, path checks, burns with timing. Not in scope: fault-case testing, the automatic primary-then-back-up sequence, fixed-duration burns without readback (the flight case of a lost bus).

### Hardware and pins (`lib/pins.h`, the only place)

| Signal | GPIO |
|---|---|
| I2C0 SDA (bus B, connector pin 4) | GP16 |
| I2C0 SCL (bus B, connector pin 5) | GP17 |
| GPIO primary group (connector pin 7) | GP18 |
| GPIO back-up group (connector pin 8) | GP19 |
| GND (connector pins 3, 6) | Pico GND |

- I2C at 100 kHz. External pull-ups 4.7 kΩ to the Pico's 3V3 on the harness; internal pull-ups off.
- GP18/19: active high (high = group on). Driven low as the first thing at boot, no internal pull-up. The RP2350 pads come out of reset with a pull-down `[UNVERIFIED — check RP2350 datasheet, pad reset state]`, which the board page allows.
- Expanders: expA = 0x20, expB = 0x21. P0–P3 doors (1 = stowed, 0 = released), P4 primary gate, P5 back-up gate (0 = on), P6/P7 spare.
- 5 V from a bench supply at 5 V CV, current limit about 1.5 A, switched by hand. The Pico has no power control. An expander that does not answer is reported with `ERR`; the user power-cycles.

### Expander configuration
- Before every high-level command that touches an expander: read config (0x03). If it is not 0xCF, write output (0x01) = 0xFF, then config = 0xCF, then read both back. No answer or wrong readback: `ERR expA|expB not responding` (or `not configured`).
- The raw `i2c` command never configures anything on its own.

### Safety
- **Never both groups, on any combination of paths.** Before any action that can turn a group on, the firmware checks the logic state and the pin levels it can see (GP18/19 output levels, input bits 4–5 of every expander that answers). If the other group is on anywhere, the command is refused. No override, also not for raw `i2c`.
- Raw `i2c write` to 0x01 or 0x03 is checked on the effective gate state (a gate is on when its pin is an output in config and low in the output register): refused if it would turn on both groups, a second group, or a group while a burn or a `group` is on. Other registers are written as given.
- Every error path, boot and reset: GP18/19 low, and an attempt to write 0xFF to the output register of both expanders.
- Fault hooks (stack overflow, malloc failed, assert wrapper): GP18/19 low, then a blocking I2C write of 0xFF to both expanders' output register (the SDK's blocking I2C is polled, no IRQ needed). Decided in this plan, not in the session: check.
- Gate off always precedes any `printf`, as on the rig.
- I2C failure during a burn: 3 retries, then the group goes off on every path (GPIO low, 0xFF to both expanders), the rows print `BUSERR`, and every command except `help`, `status`, `abort` is refused until a `status` finds both expanders answering.
- LED on while any group is on, on any path.

### CLI

| Command | Action |
|---|---|
| `help` | List commands |
| `status` | Each group on each path (GPIO level, bits 4–5 per answering expander), whether each expander answers, burn state, meta pending, run counter, uptime. No door read. Clears the `BUSERR` lock if both answer. |
| `status <expA\|expB>` | That expander's input register (hex), decoded `#DOOR n stowed\|released`, `#GATE primary\|backup on\|off` as that chip sees it, and its config register. |
| `i2c <expA\|expB\|0xNN> read <reg>` | Raw register read. Prints `#I2C <addr> <reg> <val>`. |
| `i2c <expA\|expB\|0xNN> write <reg> <val>` | Raw register write, with the safety check above. |
| `meta <R_ohm> <Vres_mV> [note…]` | Tags the next burn. Required, consumed by one burn. |
| `group <primary\|backup> <expA\|expB\|both\|gpio> <on\|off>` | Raw group control for the voltage measurement. No auto-off, no switch watching. `off` prints `GROUP,<group>,<path>,off,<elapsed_ms>`. |
| `burn <primary\|backup> <expA\|expB\|both\|gpio> [read <expA\|expB>]` | Group on, poll the doors, group off when every door that was stowed at the start reads released. Returns at once; 4 CSV rows when it ends. **No timeout.** |
| `abort` | Everything off at once. Ends a burn (rows `ABORT` for doors not yet cut) or a `group` (prints its `GROUP` line). |

- No `deploy` command (replaced by the CSV columns below).
- `both` drives the group on expA and expB. `gpio` drives the group's GPIO line; the doors are still read over I2C.
- `burn` is refused if: no meta; a group or a burn is on; all four doors already read released; the polled expander does not answer or cannot be configured.
- `group on` is refused while a group or a burn is on (only one active at a time, also for the same group on another path).
- Polled expander: `expA` → expA, `expB` → expB, `both` and `gpio` → expA, unless `read` overrides.

### Timing
- `t0` = timestamp right after the gate write (GPIO write, or the end of the I2C write that drives the gate; for `both`, after the second expander). No mutex or `printf` in between.
- Burn task polls the input register of the polled expander every 2 ms (about 0.4 ms per read at 100 kHz).
- Per door: release is confirmed when it reads released for 10 ms in a row (5 polls). A shorter glitch is ignored. `t_cut` = time of the first poll that saw the release (±2 ms).
- Doors released at `t0` are not watched (outcome `SKIP`).
- When the last watched door is confirmed, group off at once.

### Output
Header once per boot:

```
run,group,path,read,door,R_ohm,Vres_mV,P_mW,t_cut_ms,E_mJ,outcome,note,deploy,deploy_note
```

- 4 rows per burn, one per door, always.
- `P_mW = Vres_mV² / R_ohm / 1000`, `E_mJ = P_mW * t_cut_ms / 1000`, the same R and Vres for every door. One decimal.
- `outcome`: `CUT`, `ABORT` (time until abort), `SKIP` (released at start, `t_cut_ms` and `E_mJ` empty), `BUSERR` (time until the failure).
- `note`: from `meta`, quoted, commas to semicolons.
- `deploy`, `deploy_note`: placeholders `<ok|fail>` and `""` on every row, filled in by the user after copying the log.
- Status and debug text starts with `#`.

## Slices

No build, flash or commit unless asked.

1. **Cleanup and bring-up.** Remove the rig modules and tests; `CLAUDE.md` as PFM spec; pins; GP18/19 low at boot; I2C0 init; `pfm_exp` (read, write, configure); `i2c`, `status`, `status <exp>`, `help`. Host tests for register decode.
2. **Groups.** `pfm_rules` interlock (host-tested: both groups, second group, raw writes to 0x01/0x03); `group`; `abort`; LED; fault hooks.
3. **Burn.** `meta`; burn task with 2 ms polling and debounce; `burn` refusals; `BUSERR` path; CSV rows. Host tests for row formatting and P/E.
4. **Docs.** `GLOSSARY.md` (group, path, expander, PFM terms), `README.md` (project description), `docs/bench-checklist.md` (PFM wiring and manual tests).

## Open
- Physical Pico pin numbers for GP16–19 `[UNVERIFIED]` against the Pico 2 datasheet.
- RP2350 pad reset state (pull-down) `[UNVERIFIED]`.
- Fault-hook I2C write: decided in this plan, confirm.

## Implementation notes (decided while implementing)
- `status` and `status <exp>` never write: they show an unconfigured expander as it is.
- While a `group` or `burn` is on, raw writes to 0x01, 0x02 (polarity) and 0x03 are refused, also ones that would only turn a gate off (`abort` does that).
- In the both-groups check, an expander that does not answer counts as off (so a board can be brought up with one expander missing).
- `abort` always replies `OK` and always switches everything off, also when nothing was on (a raw write may have left a gate on).
- `DEBO_remaining_us()` was removed with the rig's event queue; the debounce is fed from the polls.
