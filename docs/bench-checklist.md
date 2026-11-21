# Bench checklist

Manual tests of the PFM release board with this firmware, in three steps: Bench A (wiring and bring-up), Bench B (path checks), Bench C (burns). Spec: `CLAUDE.md`. Vocabulary: `GLOSSARY.md`. Fault cases (unreachable expander, lost bus, readback disagreement) are out of scope.

Serial port: the Pico 2 shows up as VID:PID `2E8A:0009`; the Debug Probe is a different port (`2E8A:000C`). Replies end with a line starting `OK` or `ERR`; `#` lines are status text.

## Wiring table

Source: `lib/pins.h` (authoritative for GPIO). Physical pin numbers are not checked against the Pico 2 datasheet yet.

| Signal | Board connector | Pico GPIO | Pico physical pin |
|---|---|---|---|
| 5 V | pins 1, 2 | – (bench supply) | – |
| GND | pins 3, 6 | GND | 23 `[UNVERIFIED — check against Pico 2 datasheet]` |
| SDA, bus B | pin 4 | GP16 | 21 `[UNVERIFIED — check against Pico 2 datasheet]` |
| SCL, bus B | pin 5 | GP17 | 22 `[UNVERIFIED — check against Pico 2 datasheet]` |
| GPIO primary group | pin 7 | GP18 | 24 `[UNVERIFIED — check against Pico 2 datasheet]` |
| GPIO back-up group | pin 8 | GP19 | 25 `[UNVERIFIED — check against Pico 2 datasheet]` |
| Pull-ups 4.7 kΩ (SDA, SCL) | – | to 3V3(OUT) | 36 `[UNVERIFIED — check against Pico 2 datasheet]` |

The bench supply's ground and the Pico's ground must be connected (through connector pin 3 or 6).

## Safety

- Bench supply at **5 V CV**, current limit about **1.5 A** (above one group, up to about 1.26 A; below the connector's 2 A).
- A group on heats **four resistors at about 1 W each**. Keep every raw `group … on` short, and only with the threads you mean to cut (or without threads).
- Supply **off** when plugging or unplugging the board, the Pico, USB or the harness.
- Never both groups: the firmware refuses it, but do not try to force it with the supply connected.
- `abort` switches everything off at once. To stop everything, switch the supply off.
- A burn has no timeout. Score "no cut" by `abort` at the test plan's limit.
- If the serial port refuses to open after flashing or a reset (`PermissionError ... device attached ... not functioning`), reset the board again and wait 20 to 25 s.

---

## Bench A: wiring and bring-up

Setup: harness connected, no threads needed, supply **off** at first, serial terminal open.

- [ ] **Wiring matches.** The table above agrees with the harness and with `lib/pins.h`; the physical pin numbers are checked against the Pico 2 datasheet. Correct the table (and `lib/pins.h` if needed) and record the result.
- [ ] **Bus idle level.** Supply off, Pico on: SDA and SCL read about 3.3 V (the harness pull-ups).
- [ ] **GPIO lines low.** GP18 and GP19 read 0 V after boot and after a reset, also during the reset.
- [ ] **Terminal sanity.** On the first connection after a boot: `#` banner, then the header `run,group,path,read,door,R_ohm,Vres_mV,P_mW,t_cut_ms,E_mJ,outcome,note,deploy,deploy_note`. A reconnect without a reboot prints only the banner.
- [ ] **Board off.** `status`: both `#GROUP` lines `gpio=off expA=? expB=?`, both `#EXP … no answer`, `#ACTION idle`, `#META none`, `#RUN 0`, `#LOCK none`, then `OK`.
- [ ] **Board on.** Supply on. `status`: both `#EXP … answers`, groups `off` on every path.
- [ ] **Power-up state.** `status expA` and `status expB`: `output=0xFF config=0xFF not configured`, both `#GATE … off`.
- [ ] **Raw read.** `i2c expA read 0x03` → `#I2C 0x20 0x03 0xFF`, `OK`. `i2c 0x21 read 3` → the same for 0x21.
- [ ] **Door readback, both expanders.** With all elements stowed (or the switches pressed by hand), then each door released one at a time, `status expA` and `status expB` show the same door states:

  | Door | Stowed: expA / expB | Released: expA / expB |
  |---|---|---|
  | 1 | [ ] / [ ] | [ ] / [ ] |
  | 2 | [ ] / [ ] | [ ] / [ ] |
  | 3 | [ ] / [ ] | [ ] / [ ] |
  | 4 | [ ] / [ ] | [ ] / [ ] |

- [ ] **Interlock.** Without threads, keep each step short:
  1. `group primary expA on` → `OK` (configures expA). `status expA` → `config=0xCF configured`, `#GATE primary on`.
  2. `group backup gpio on` → `ERR a group or burn is on …`.
  3. `i2c expB write 0x01 0xDF` → `ERR a group or burn is on …`.
  4. `abort` → `GROUP,primary,expA,off,<ms>`, `OK`.
  5. `i2c expA write 0x01 0xCF` → `ERR refused: both groups would be on`.
  6. `i2c expA write 0x01 0xEF` → `OK` (primary on by raw write), then `group backup expB on` → `ERR a group already reads on …`. `abort` → `OK`.
- [ ] **Power cycle.** Supply off and on: `status expA` → `not configured` again; the next `group … on` configures it again.

## Bench B: path checks

Setup: no threads (or threads you do not mind cutting), multimeter on one resistor of the group under test.

For each row: `group <g> <path> on` → `OK`; meter shows the expected voltage over the resistor; `status` shows the group `on` where expected; LED on. Then `group <g> <path> off` → `GROUP,<g>,<path>,off,<ms>`, `OK`; meter 0 V; LED off. On the `gpio` path, the expanders' readback stays `off` (the GPIO path has its own MOSFET) and only `gpio=on` is shown.

| Group | Path | Voltage on | `status` | Off: 0 V | Notes |
|---|---|---|---|---|---|
| primary | expA | [ ] | [ ] | [ ] | |
| primary | expB | [ ] | [ ] | [ ] | |
| primary | both | [ ] | [ ] | [ ] | |
| primary | gpio | [ ] | [ ] | [ ] | |
| backup | expA | [ ] | [ ] | [ ] | |
| backup | expB | [ ] | [ ] | [ ] | |
| backup | both | [ ] | [ ] | [ ] | |
| backup | gpio | [ ] | [ ] | [ ] | |

- [ ] **Voltage for `meta`.** Record the voltage over one resistor per group (this is the `Vres_mV` for `meta`): primary ____ mV, back-up ____ mV.

## Bench C: burns

Setup as for real tests. The first items need no thread: press and release the switches by hand.

- [ ] **Refusals.** Without `meta`: `burn primary expA` → `ERR no meta …`. With `meta 18 4200 x` and all doors released: `ERR all doors read released on expA …`; `status` still shows `#META pending` and `#RUN` unchanged.
- [ ] **Burn by hand.** All four stowed, `meta 18 4200 hand test` → `OK`, `burn primary expA` → `OK`. Release the doors one after the other by hand. When the last one is released the group goes off at once (meter 0 V, LED off) and 4 rows print, outcome `CUT`, `t_cut_ms` in the order you released them, `P_mW` 980.0, `E_mJ` = 980.0 × `t_cut_ms` / 1000.
- [ ] **Door not under test.** Door 3 released at the start, the others stowed: the burn ends when doors 1, 2 and 4 are released; door 3's row is `SKIP` with empty `t_cut_ms` and `E_mJ`.
- [ ] **Short glitch ignored.** During a burn, tap one switch open for a moment and let it close again: the burn goes on. (A hand cannot time 10 ms; best effort.)
- [ ] **Abort.** During a burn, wait about 3 s, `abort` → `OK`, gates off at once; then 4 rows: released doors `CUT`, the others `ABORT` with `t_cut_ms` of about 3000.
- [ ] **Read override.** `burn backup both read expB`: rows show `read` = `expB`.
- [ ] **GPIO path burn.** `burn primary gpio`: rows show `path` = `gpio`, `read` = `expA`, timing as above.
- [ ] **Real burn.** Threads on, elements stowed. `meta <R_ohm> <Vres_mV> <note: room temp, humidity …>` → `OK`; `burn <group> <path>` → `OK`; wait for the cuts. 4 rows with outcome `CUT` and sensible `t_cut_ms` (about 5 s at 1 W at room temperature so far). Copy the log, fill in `deploy` and `deploy_note` per door.

## Results

| # | Item | Bench | Expected | Result | Date | Notes |
|---|---|---|---|---|---|---|
| 1 | Wiring matches | A | table and `lib/pins.h` agree | | | |
| 2 | Bus idle, GPIO low | A | 3.3 V / 0 V | | | |
| 3 | Banner and header | A | header once per boot | | | |
| 4 | Board off / on | A | `no answer` / `answers` | | | |
| 5 | Door readback both expanders | A | same states | | | |
| 6 | Interlock | A | refusals as listed | | | |
| 7 | Power cycle | A | reconfigured | | | |
| 8 | Path checks (8 rows) | B | voltage on, 0 V off | | | |
| 9 | Refusals | C | `ERR`, meta kept | | | |
| 10 | Burn by hand | C | 4 `CUT` rows | | | |
| 11 | Door not under test | C | `SKIP` row | | | |
| 12 | Short glitch | C | burn continues | | | |
| 13 | Abort | C | `CUT`/`ABORT` rows | | | |
| 14 | Read override, GPIO path | C | `read`/`path` columns | | | |
| 15 | Real burn | C | 4 `CUT` rows | | | |
