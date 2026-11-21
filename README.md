# UHF Antenna PFM Release Board Firmware (Pico 2 + FreeRTOS)

Bench firmware for testing the pre-flight model (PFM) of the release board of a CubeSat UHF antenna (ARIS SOARR, HSLU PAIND). A Raspberry Pi Pico 2 (RP2350) stands in for the satellite computer: it switches the board's two burn-resistor groups over I2C (two TCA6408A port expanders) or over the two GPIO back-up lines, polls the door switches, and times each door's release. You drive it from a serial CLI over USB and paste the CSV output into a spreadsheet.

- The board runs from a bench supply at **5 V CV**. The Pico does **not** measure current or voltage: you enter the resistance and the voltage over one resistor with `meta`.
- **Never both groups:** the firmware refuses anything that would turn on both groups, on any combination of paths.
- **There is no firmware timeout.** A burn runs until every watched door is released or you send `abort`. To stop everything, switch the supply off.

The spec is [`CLAUDE.md`](CLAUDE.md), the vocabulary is [`GLOSSARY.md`](GLOSSARY.md), the decisions are in [`docs/plans/2026-11-21-pfm-firmware.md`](docs/plans/2026-11-21-pfm-firmware.md), and the manual bench tests are in [`docs/bench-checklist.md`](docs/bench-checklist.md). The board itself is described in the thesis repo (`uhf_antenna_thesis/docs/docmost/05-release-circuit.md`).

Started from the burn-rig firmware (repo `uhf-antenna-test-code`, commit `9f0d559`).

## Prerequisites

- Raspberry Pi Pico SDK 2.2.0, picotool 2.2.0-a4, ARM GNU toolchain, CMake and Ninja. The easiest way is the VS Code extension `raspberry-pi.raspberry-pi-pico`, which installs everything into `~/.pico-sdk`.
- Git (the FreeRTOS kernel is a submodule).
- A host `gcc` for the host tests (optional).

`CMakePresets.json` and `CMakeLists.txt` hard-code the SDK and picotool versions above, so `PICO_DEV_PATH` must contain `sdk/2.2.0` and `picotool/2.2.0-a4`.

### Windows tooling setup

Set the local Pico tooling path:

```powershell
$env:PICO_DEV_PATH = "$env:USERPROFILE/.pico-sdk"
```

Set it permanently (optional):

```powershell
[Environment]::SetEnvironmentVariable("PICO_DEV_PATH", "$env:USERPROFILE/.pico-sdk", "User")
```

If your debug profile uses J-Link, check that this exists:

```powershell
Test-Path "$env:PICO_DEV_PATH/JLink/JLinkGDBServerCL.exe"
```

## Build

Initialize the submodule:

```bash
git submodule update --init --recursive
```

Configure and build with the presets (`Debug` or `Release`):

```bash
cmake --preset Debug
cmake --build --preset app-debug
```

Output is in `build/Debug`: `uhf_antenna_pfm.elf` and `uhf_antenna_pfm.uf2`. For Release use `--preset Release` and `--build --preset app-release`.

## Flash

- **UF2 (normal route):** hold BOOTSEL while plugging in USB, then copy `build/Debug/uhf_antenna_pfm.uf2` to the `RP2350` drive. The board reboots by itself.
- **SWD:** use a Debug Probe or J-Link with the generated `.elf`. `.vscode/launch.json` has two profiles: "Pico Debug (OpenOCD Cortex-Debug)" and "SEGGER edu mini (J-Link Cortex-Debug)".

### Troubleshooting

Wrong cached CMake paths after moving the project folder, or after a project rename:

```powershell
Remove-Item -Recurse -Force .\build\Debug
cmake --preset Debug
```

If the serial port refuses to open after flashing or a reset (`PermissionError ... device attached ... not functioning`), reset the board again and wait 20 to 25 s.

## Wiring

All pin numbers live in [`lib/pins.h`](lib/pins.h) and nowhere else.

| Signal | Board connector | Pico GPIO |
|---|---|---|
| 5 V | pins 1, 2 | – (bench supply) |
| GND | pins 3, 6 | GND |
| SDA, bus B | pin 4 | GP16 (I2C0) |
| SCL, bus B | pin 5 | GP17 (I2C0) |
| GPIO primary group | pin 7 | GP18 |
| GPIO back-up group | pin 8 | GP19 |

- I2C at 100 kHz, with **4.7 kΩ pull-ups to the Pico's 3V3 on the harness** (the internal pull-ups are off).
- GP18/19 are active high and driven low first thing at boot. Never enable an internal pull-up on them.
- Expanders: expA = 0x20, expB = 0x21. Doors on P0–P3 (1 = stowed), primary gate on P4, back-up gate on P5 (0 = on).
- The status LED (the board's default LED) is on while a group is on.

## Using it

Connect to the Pico's USB serial port (it shows up as `2E8A:0009`; the Debug Probe is `2E8A:000C`) with any terminal. Commands are one line each and case-insensitive. Every reply ends with a line starting `OK` or `ERR`. Lines starting with `#` are status text. `<group>` is `primary|backup`, `<path>` is `expA|expB|both|gpio`, `<exp>` is `expA|expB`.

| Command | Action |
|---|---|
| `help` | List commands |
| `status` | Groups per path, expanders answering, action, pending `meta`, run counter, BUSERR lock |
| `status <exp>` | That expander's registers, doors and gates as it sees them |
| `i2c <exp\|0xNN> read <reg>` | Raw register read |
| `i2c <exp\|0xNN> write <reg> <val>` | Raw register write (refused if it would turn on both groups, or touches a gate or the polarity register during a group action) |
| `meta <R_ohm> <Vres_mV> [note…]` | Tag the **next** burn with the resistance and the voltage over one resistor. One `burn` consumes it. |
| `group <group> <path> <on\|off>` | Raw group control for your voltage measurement. No auto-off, no switch watching. |
| `burn <group> <path> [read <exp>]` | Group on, poll the doors, group off when every door stowed at the start is released. 4 CSV rows. No timeout. |
| `abort` | Everything off at once. Works during a burn. |

`burn` polls expA, or expB for the `expB` path, unless `read <exp>` says otherwise. It is refused without `meta`, while a group or burn is on, if a group already reads on, or if all four doors read released.

A typical burn:

```
group primary both on
OK
(measure the voltage over one resistor)
group primary both off
GROUP,primary,both,off,4210
OK
meta 18 4200 room 22 C
OK
burn primary both
OK
(threads melt, doors release)
1,primary,both,expA,1,18,4200,980.0,5123,5020.5,CUT,"room 22 C",<ok|fail>,""
1,primary,both,expA,2,18,4200,980.0,4870,4772.6,CUT,"room 22 C",<ok|fail>,""
1,primary,both,expA,3,18,4200,980.0,,,SKIP,"room 22 C",<ok|fail>,""
1,primary,both,expA,4,18,4200,980.0,6011,5890.8,CUT,"room 22 C",<ok|fail>,""
```

The header is printed once per boot (on the first connection after a boot):

```
run,group,path,read,door,R_ohm,Vres_mV,P_mW,t_cut_ms,E_mJ,outcome,note,deploy,deploy_note
```

- `P_mW = Vres_mV² / R_ohm / 1000`, `E_mJ = P_mW × t_cut_ms / 1000`.
- `outcome`: `CUT` (door released), `ABORT` (you sent `abort` first), `SKIP` (door already released at the start), `BUSERR` (I2C failed during the burn).
- After a `BUSERR`, every command except `help`, `status` and `abort` is refused until a `status` finds both expanders answering.
- Copy the terminal log into a spreadsheet, drop the `#` lines, and replace `<ok|fail>` and `""` with what you saw for each door.

**Safety:** a group on heats four resistors at about 1 W each. Keep raw `group … on` periods short and keep the supply off when plugging or unplugging anything.

## Tests

Host unit tests (pure logic, no SDK; needs a host `gcc`):

```bash
sh tests/host/run.sh
```

Manual tests on the real board are in [`docs/bench-checklist.md`](docs/bench-checklist.md).

## Project layout

- `src/`: firmware (`pfm_exp` expander access, `pfm_rules` pure rules, `pfm_burn` groups and burn task, `cli`, `cli_line`, `debounce`, `report`, plus the template's `application`, `platform`, `main`)
- `lib/`: `pins.h` (the pin table), `FreeRTOSConfig.h`, `tickCount` helper
- `tests/host/`: host unit tests
- `docs/`: bench checklist, plan, and agent notes
- `FreeRTOS/`: FreeRTOS kernel (submodule)
- `SEGGER_RTT/` and `SEGGER_SystemView/`: tracing sources
