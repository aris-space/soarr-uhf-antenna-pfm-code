# Plan: burn-rig firmware

Status: **draft, awaiting approval**. Spec: `CLAUDE.md`. Decisions below come from the 2026-10-11 design session.

## Decisions

### Architecture
- Single core: `DUAL_CORE (0)` in `src/IncludeLibConfig.h`.
- Delete `src/test.c/.h` and the `TEST_TASK` switch. `PL_init` calls `BURN_init` then `CLI_init`.
- First thing in `PL_init`: drive all gates to the off level (before USB, before the scheduler).
- Modules: `src/burn.c/.h` (`BURN_`), `src/cli.c/.h` (`CLI_`), `lib/pins.h`.
- `lib/tickCount.c`: add `TCNT_get_time_us_64()`. Keep the 32-bit helper (FreeRTOS run-time stats use it).
- Task priorities: burn task above CLI task. Stacks 1024 words each.

### Queues
- **Input:** `stdio_set_chars_available_callback` (low-priority IRQ) reads with `getchar_timeout_us(0)` and pushes bytes to a 128-byte char queue. CLI task blocks on it, no polling. Overflow drops the line, reply `ERR line too long`. `[UNVERIFIED]` that reading stdio from IRQ context behaves on hardware. Fallback: callback sends a wake token, the CLI task drains.
- **Events:** burn task owns an 8-event queue. ISR sends `{RELEASED|STOWED, t_us64}`, `BURN_abort` sends `{ABORT, t_us64}`.
- **Debounce:** after RELEASED, `xQueueReceive` with the remaining part of 10 ms (10 ms minus time since the edge). Timeout confirms the cut. STOWED inside the window is a glitch, keep waiting. `t_cut` = timestamp of the first edge.
- ISR is armed only on the active door's switch pin, both edges, during a burn.

### Safety order
- Gate off always precedes any `printf`.
- `BURN_abort` (CLI task) drives the gate off itself under the mutex, then posts `ABORT`. The burn task only prints the CSV line.
- `BURN_all_off()` (GPIO only, no locks) is called from the stack-overflow hook (`configCHECK_FOR_STACK_OVERFLOW 2`), the malloc-failed hook, and a `configASSERT` wrapper before it asserts.

### Command semantics (beyond CLAUDE.md)
- `meta`: decimals allowed, any time, overwrites. Latched and consumed at burn start, also when the burn ends `ABORT`. A refused `burn` does not consume it.
- `run` increments when a burn actually starts.
- `abort`: turns off any gate. Burn -> `ABORT` CSV line. Raw gate -> `GATE,<door>,<res>,off,<elapsed_ms>`. Nothing running -> `ERR`.
- `gate` refused while a burn runs or another gate is on. `gate on` does not watch the switch.
- `deploy`: logs against the last finished burn, `ERR` if none, may repeat (each call adds a line).
- Input: no device echo; CR, LF or CRLF end a line; backspace handled; case-insensitive.
- CLI waits for a USB connection, then prints the `#` banner and the CSV header once.
- `note`: commas -> semicolons, double quotes -> single quotes.
- `t_cut_ms` integer (rounded from us). `P_mW`, `E_mJ` one decimal; `E_mJ` computed from the us-resolution time.
- LED (`PICO_DEFAULT_LED_PIN`) on while any gate is on.

### Pins (`lib/pins.h`, changeable at any time)

| Signal | GPIO |
|---|---|
| Gate door 1 rear / backup | GP2 / GP3 |
| Gate door 2 rear / backup | GP4 / GP5 |
| Gate door 3 rear / backup | GP6 / GP7 |
| Gate door 4 rear / backup | GP8 / GP9 |
| Switch door 1 / 2 / 3 / 4 | GP10 / GP11 / GP12 / GP13 |
| GND | one pin, physical pin 3 |

Gate: active high (1 kΩ pull-down on each MOSFET, so off while the Pico is unpowered or in reset). Switch: input, internal pull-up on, stowed = high, released = low (falling edge). Physical pin numbers are `[UNVERIFIED]` against the Pico 2 datasheet.

## Slices

No build, flash or commit unless asked.

1. **Skeleton.** `DUAL_CORE 0`; remove TEST module; `pins.h`; gates off at boot; LED; CLI task with char queue, `help`, `status`; `FreeRTOSConfig.h` hooks and stack sizes; `TCNT_get_time_us_64`.
2. **Burn core.** Channel table, `burn`, `gate`, `abort`, ISR, event queue, debounce, refusal rules.
3. **Reporting.** `meta`, CSV header and line, `deploy`, banner after USB connect.

Also delivered: `GLOSSARY.md`, `docs/bench-checklist.md` (wiring table, manual tests, a jumper wire standing in for the switch).

## Out of scope / noticed, not touched
- `PL_deinit` declares `TEST_deinit` instead of calling it (disappears with the TEST module).
- `APP_run` falls through to `PL_deinit()` if the scheduler returns.
- Anything in CLAUDE.md "Out of scope".
