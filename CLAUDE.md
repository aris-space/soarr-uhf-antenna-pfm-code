# PFM release-board firmware — Pico 2 + FreeRTOS

Bench firmware for testing the pre-flight model (PFM) of the release board of a CubeSat UHF antenna (ARIS SOARR, HSLU PAIND). The Pico 2 stands in for the satellite computer: it drives the board's two burn-resistor groups over I2C (two port expanders) or over the two GPIO back-up lines, polls the door switches, and times each door's release. A person drives it from a serial CLI. The board spec is `uhf_antenna_thesis/docs/docmost/05-release-circuit.md` ("Firmware interface"); the decisions are in [`docs/plans/2026-11-21-pfm-firmware.md`](docs/plans/2026-11-21-pfm-firmware.md). This file is everything the firmware needs.

Started from the burn-rig firmware (repo `uhf-antenna-test-code`, commit `9f0d559`), which stays in its own repo.

Build and flash steps are in [`README.md`](README.md). Do not build, flash or commit unless asked.

## What the board does

- 4 doors, each held by a thread over two burn resistors: a primary and a back-up. The 8 resistors form two **groups**: the 4 primary resistors and the 4 back-up resistors. A group fires all its resistors together.
- Each door has a release switch. Pole 1 is in series with the door's resistors, so a door's burn ends by itself when it opens. Pole 2 is the readback: stowed reads 1, released reads 0.
- Each group can be switched by three **paths** in parallel: expander A, expander B (TI TCA6408A on one I2C bus), or its own GPIO line. Both expanders read all four doors.
- The board has no MCU, no interrupt or ready line: the firmware polls.

## Hardware

Supply: bench supply at 5 V CV (current limit about 1.5 A, connector rating 2 A), switched by hand. The Pico has no power control; after a power cycle all expander registers are back at their defaults (both groups off).

Pins, all defined in `lib/pins.h` and nowhere else:

| Signal | Board connector | Pico |
|---|---|---|
| SDA, bus B | pin 4 | GP16 (I2C0) |
| SCL, bus B | pin 5 | GP17 (I2C0) |
| GPIO primary group | pin 7 | GP18 |
| GPIO back-up group | pin 8 | GP19 |
| GND | pins 3, 6 | GND |

- I2C at 100 kHz. 4.7 kΩ pull-ups to the Pico's 3V3 on the harness; internal pull-ups off.
- GP18/19: high = group on. Driven low first thing at boot. **Never enable an internal pull-up on them** (it would partly turn the group on against the board's 10 kΩ pull-down).

Expanders (TCA6408A, 7-bit address **expA = 0x20**, **expB = 0x21**), same pins on both:

| Pin | Direction | Meaning |
|---|---|---|
| P0–P3 | input | door 1–4: 1 = stowed, 0 = released |
| P4 | output | primary group: **0 = on**, 1 = off |
| P5 | output | back-up group: **0 = on**, 1 = off |
| P6, P7 | input | spare, read 1 |

Registers: 0x00 input (read only), 0x01 output (default 0xFF), 0x02 polarity (0x00), 0x03 configuration (1 = input, default 0xFF). Configured = output 0xFF, then configuration **0xCF**. Primary on = output 0xEF, back-up on = 0xDF. **0xCF in the output register (both on) is never written.** Input bits 4–5 read the actual gate pin levels.

## Safety rules

- **Never both groups on, across any combination of paths** (expA, expB, GPIO). Before anything that can turn a group on, check the logic state and the pin levels the firmware can see (GP18/19, input bits 4–5 of every expander that answers). Raw `i2c` writes to 0x01 and 0x03 go through the same check on the effective gate state (a gate is on when its pin is an output and low). While a group or burn is on, raw writes to 0x01, 0x02 (polarity, it would invert the door readback) and 0x03 are refused. No override.
- Only one group action at a time: a second `group on` or `burn` is refused.
- Boot, every error path and every fault hook: GP18/19 low, then output 0xFF to both expanders.
- Gate off before any `printf`.
- I2C failure during a burn: 3 retries, then everything off, rows with outcome `BUSERR`, and every command except `help`, `status`, `abort` refused until a `status` finds both expanders answering.
- **No firmware timeout.** The user aborts at the test plan's limit or unplugs the supply.

## Serial CLI

USB CDC. Line-based, one command per line, case-insensitive, reply ends with a line starting `OK` or `ERR`. `<group>` = `primary|backup`, `<path>` = `expA|expB|both|gpio`, `<exp>` = `expA|expB`.

| Command | Action |
|---|---|
| `help` | List commands |
| `status` | Each group on each path, which expanders answer, burn state, meta pending, run counter, uptime. Clears the `BUSERR` lock if both expanders answer. |
| `status <exp>` | That expander's input register (hex), decoded doors and gates as that chip sees them, configuration register |
| `i2c <exp\|0xNN> read <reg>` | Raw register read: `#I2C <addr> <reg> <val>` |
| `i2c <exp\|0xNN> write <reg> <val>` | Raw register write, with the safety check |
| `meta <R_ohm> <Vres_mV> [note…]` | Tags the next burn: resistance and voltage over one resistor (same for all). Consumed by one burn. |
| `group <group> <path> <on\|off>` | Raw group control for the voltage measurement. No auto-off, no switch watching. `off` prints `GROUP,<group>,<path>,off,<elapsed_ms>`. |
| `burn <group> <path> [read <exp>]` | Group on, poll the doors, group off when every door stowed at the start reads released. Returns at once, 4 CSV rows at the end. |
| `abort` | Everything off at once; ends a burn or a `group` |

- `both` drives the group on both expanders; `gpio` drives the GPIO line, doors still read over I2C.
- Polled expander: `expA` → expA, `expB` → expB, `both` and `gpio` → expA, unless `read <exp>` overrides.
- `burn` is refused without meta, while a group or a burn is on, if all four doors already read released, or if the polled expander does not answer.
- Before every high-level command that uses an expander: if its configuration register is not 0xCF, write output 0xFF, then configuration 0xCF, and read both back; no answer → `ERR`. Raw `i2c` never configures.
- LED on while any group is on.

## Timing

- `t0` = timestamp right after the write that turns the group on (for `both`, after the second expander). No mutex or `printf` in between.
- The burn task reads the polled expander's input register every 2 ms.
- A door's release counts once it reads released for 10 ms (5 polls); shorter glitches are ignored. `t_cut` = time of the first poll that saw it released.
- Doors released at `t0` are not watched (`SKIP`). When the last watched door is confirmed, group off at once.

## Output format

Header once per boot, then 4 rows per burn (one per door), nothing else on those lines:

```
run,group,path,read,door,R_ohm,Vres_mV,P_mW,t_cut_ms,E_mJ,outcome,note,deploy,deploy_note
```

- `P_mW = Vres_mV² / R_ohm / 1000`, `E_mJ = P_mW * t_cut_ms / 1000`. One decimal.
- `outcome`: `CUT`, `ABORT` (time until abort), `SKIP` (released at start, `t_cut_ms` and `E_mJ` empty), `BUSERR`.
- `note`: from `meta`, quoted, commas replaced by semicolons.
- `deploy`, `deploy_note`: placeholders `<ok|fail>` and `""` on every row, filled in by the user after copying the log.
- Status or debug text starts with `#`.

## Code structure

Prefixes as before (`APP_`, `PL_`, `CLI_`, `CLIL_`, `RPT_`, `DEBO_`, `TCNT_`). Modules in `src/`:

- `pfm_exp.c/.h` (`PFMX_`): TCA6408A access over I2C (read, write, configure, retries).
- `pfm_rules.c/.h` (`PFMR_`): pure interlock and register rules, argument parsing. No SDK, host-tested.
- `pfm_burn.c/.h` (`PFMB_`): groups, burn task, polling, CSV rows.
- `cli.c`, `cli_line.c`, `report.c`, `debounce.c`: CLI and shared logic.

Host tests: `tests/host/run.sh` (pure logic only).

## Out of scope

- Fault-case testing (unreachable expander, lost bus, readback disagreement): part of the flight software work.
- The automatic primary-then-back-up sequence: the user runs the two burns.
- Fixed-duration burns without readback (the flight case of a lost bus).
- Current or voltage measurement on the Pico.

## Open points

- Physical Pico 2 pin numbers for GP16–19 `[UNVERIFIED]`.
- RP2350 pad reset state (pull-down) `[UNVERIFIED]`.

## Agent skills

### Issue tracker

Issues are tracked in GitLab Issues (`aris-soarr-paind/uhf-antenna-pfm-code`) via the `glab` CLI. See `docs/agents/issue-tracker.md`.

### Domain docs

Single-context: one `GLOSSARY.md` + `docs/adr/` at the repo root. See `docs/agents/domain.md`.
