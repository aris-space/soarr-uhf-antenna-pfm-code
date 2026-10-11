# Glossary

Terms used in the burn-rig firmware and its CLI.

| Term | Meaning |
|---|---|
| **Door** | One of the 4 antenna doors on the test PCB, numbered 1–4. Has one control switch. |
| **Resistor position** | `rear` or `backup`: which of a door's two burn resistors is used. |
| **Channel** | One door and resistor position pair. 8 channels, one GPIO and one MOSFET each. |
| **Gate** | The MOSFET gate line of a channel. *On* means current flows through the burn resistor. |
| **Control switch** | The per-door NC switch. Stowed = open = reads high. Released = closed = reads low. |
| **Release** | The control switch changing to the released state because the thread has melted. |
| **Burn** | One gate-on to cut or abort cycle on a channel, started with `burn`. |
| **Cut** | A burn ending because the switch released and stayed released for the 10 ms debounce. Outcome `CUT`. |
| **Abort** | A burn ended by the user with `abort`. Outcome `ABORT`, counted as "no cut" in the analysis. |
| **t0** | Moment the gate is driven on. |
| **t_cut** | Time from `t0` to the first edge of the confirmed release. |
| **Meta** | Supply current, voltage over the resistor and a note, entered with `meta` and consumed by the next burn. |
| **Run** | Counter of burns started since boot, starting at 1. |
| **Deploy** | The user's record, via `deploy`, of whether the antenna deployed after the last burn. |
| **Raw gate** | Gate control with `gate`, with no switch watching and no auto-off, used for voltage measurement. |
