# UHF Antenna Burn Rig (Pico 2 + FreeRTOS)

Test rig for the burn-resistor release of a CubeSat UHF antenna (ARIS SOARR, HSLU PAIND). A Raspberry Pi Pico 2 (RP2350) switches one burn resistor at a time through a MOSFET and measures the time until the door's control switch releases. You drive it from a serial CLI over USB and paste the CSV output into a spreadsheet.

- A bench supply in **constant-current mode** feeds the burn resistor (12 Ω). The Pico only switches it.
- The Pico does **not** measure current or voltage. You enter both with `meta`.
- **There is no firmware timeout and no ARM line.** A burn runs until the switch releases or you send `abort`. To stop everything, switch the supply off.

The spec is [`CLAUDE.md`](CLAUDE.md), the vocabulary is [`GLOSSARY.md`](GLOSSARY.md), and the manual bench tests are in [`docs/bench-checklist.md`](docs/bench-checklist.md).

## Prerequisites

- Raspberry Pi Pico SDK 2.2.0, picotool 2.2.0-a4, ARM GNU toolchain, CMake and Ninja. The easiest way is the VS Code extension `raspberry-pi.raspberry-pi-pico`, which installs everything into `~/.pico-sdk`.
- Git (the FreeRTOS kernel is a submodule).
- Python 3 with `pyserial` for the serial tests, and a host `gcc` for the host tests (optional).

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

Output is in `build/Debug`: `uhf_antenna_test.elf` and `uhf_antenna_test.uf2`. For Release use `--preset Release` and `--build --preset app-release`.

## Flash

- **UF2 (normal route):** hold BOOTSEL while plugging in USB, then copy `build/Debug/uhf_antenna_test.uf2` to the `RP2350` drive. The board reboots by itself.
- **SWD:** use a Debug Probe or J-Link with the generated `.elf`. `.vscode/launch.json` has two profiles: "Pico Debug (OpenOCD Cortex-Debug)" and "SEGGER edu mini (J-Link Cortex-Debug)".

### Troubleshooting

Wrong cached CMake paths after moving the project folder:

```powershell
Remove-Item -Recurse -Force .\build\Debug
cmake --preset Debug
```

If the serial port refuses to open after flashing or a reset (`PermissionError ... device attached ... not functioning`), reset the board again and wait 20 to 25 s.

## Pinout

All pin numbers live in [`lib/pins.h`](lib/pins.h) and nowhere else. Gates are active high, with a 1 kΩ pull-down on each gate. Control switches use the internal pull-up: stowed = open = high, released = closed = low. Polarities are assumed in firmware and still to be confirmed on the board (Bench A and B in the checklist).

| Signal | Door | Position | GPIO | Physical pin |
|---|---|---|---|---|
| Gate | 1 | rear | GP2 | 4 |
| Gate | 1 | backup | GP3 | 5 |
| Gate | 2 | rear | GP4 | 6 |
| Gate | 2 | backup | GP5 | 7 |
| Gate | 3 | rear | GP6 | 9 |
| Gate | 3 | backup | GP7 | 10 |
| Gate | 4 | rear | GP8 | 11 |
| Gate | 4 | backup | GP9 | 12 |
| Control switch | 1 | - | GP10 | 14 |
| Control switch | 2 | - | GP11 | 15 |
| Control switch | 3 | - | GP12 | 16 |
| Control switch | 4 | - | GP13 | 17 |
| GND | - | - | - | 3 |

The status LED (the board's default LED) is on while any gate is on.

## Using the rig

Connect to the Pico's USB serial port (it shows up as `2E8A:0009`; the Debug Probe is `2E8A:000C`) with any terminal. Commands are one line each and case-insensitive. Every reply ends with a line starting `OK` or `ERR`. Lines starting with `#` are status text.

| Command | Action |
|---|---|
| `help` | List commands |
| `status` | Gates on/off, switch state per door, pending `meta`, run counter |
| `meta <I_mA> <Vres_mV> [note…]` | Tag the **next** burn with supply current, voltage over the resistor and a note. One `burn` consumes it. |
| `burn <door 1-4> <rear\|backup>` | Gate on, wait for the switch to release, gate off, print one CSV line. No timeout. |
| `abort` | Gate off at once. Works during a burn. |
| `gate <door> <rear\|backup> <on\|off>` | Raw gate control for your voltage measurement. No auto-off, and it does not watch the switch. |
| `deploy <ok\|fail> [note…]` | Log whether the antenna deployed after the last burn. |

Only one gate may be on at a time. `burn` is refused without `meta`, while a gate is on, or if that door's switch already reads released.

A typical burn:

```
meta 204 2450 R=12 room temp 21C
OK
burn 1 rear
OK
(thread melts, the switch releases)
1,1,rear,204,2450,499.8,<t_cut_ms>,<E_mJ>,CUT,"R=12 room temp 21C"
deploy ok
DEPLOY,1,ok,
OK
```

Output is one CSV line per finished burn, with the header printed once per boot (on the first connection after a boot):

```
run,door,res,I_mA,Vres_mV,P_mW,t_cut_ms,E_mJ,outcome,note
```

`outcome` is `CUT` (switch released) or `ABORT` (you sent `abort`; counts as "no cut"). To score "no cut" per the test plan, `abort` at 60 s. Copy the whole terminal log into a spreadsheet and drop the `#` lines.

**Safety:** keep the bench supply off or at low current when plugging or unplugging anything, and keep raw `gate on` periods short. A raw gate at burn current heats the resistor and can melt the thread.

## Tests

Host unit tests (pure logic, no SDK; needs a host `gcc`):

```bash
sh tests/host/run.sh
```

Serial tests against the real board (`pip install pyserial`; default port `COM16`, pass another port as the first argument):

```bash
python -I tests/serial/cli_skeleton_test.py COM16
```

The other scripts in `tests/serial/` (`burn_test.py`, `abort_test.py`, `gate_test.py`, `deploy_test.py`, `refusal_test.py`, `header_test.py`, `abort_burst_test.py`) work the same way. **Switch the bench supply off or disconnect it first: these tests turn gates on.** Each script's docstring lists what it covers, and `burn_test.py --mode sim-cut` needs the Debug Probe.

Manual tests on the real PCB are in [`docs/bench-checklist.md`](docs/bench-checklist.md).

## Project layout

- `src/`: firmware (`burn`, `cli`, `cli_line`, `gate_ctl`, `debounce`, `report`, `deploy`, `start_rules`, plus the template's `application`, `platform`, `main`)
- `lib/`: `pins.h` (the pin table), `FreeRTOSConfig.h`, `tickCount` helper
- `tests/host/`: host unit tests; `tests/serial/`: on-board serial tests
- `docs/`: bench checklist, plans, and agent notes
- `FreeRTOS/`: FreeRTOS kernel (submodule)
- `SEGGER_RTT/` and `SEGGER_SystemView/`: tracing sources
