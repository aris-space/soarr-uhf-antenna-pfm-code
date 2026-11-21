# Glossary

Terms used in the PFM release-board firmware and its CLI.

| Term | Meaning |
|---|---|
| **PFM** | Pre-flight model of the release board: the board under test. |
| **Door** | One of the 4 antenna doors, numbered 1–4 (door n has release switch SWn). Each door's thread lies over a primary and a back-up resistor. |
| **Group** | `primary` or `backup`: the four resistors of that kind, which always fire together. Never both groups on at once. |
| **Path** | How a group is switched: `expA`, `expB` (one expander's MOSFET), `both` (both expanders' MOSFETs) or `gpio` (the group's GPIO back-up line and its own MOSFET). |
| **Expander** | One of the two TCA6408A I2C port expanders, expA (0x20) and expB (0x21). Each can switch both groups and reads all four doors. |
| **Configured** | An expander whose configuration register is 0xCF (gate pins as outputs, output register 0xFF). Done automatically before a `group` or `burn` that uses it. |
| **Gate** | An expander's gate pin (P4 primary, P5 back-up) or a GPIO line. *On* means that path switches its group's current on. |
| **Release switch** | The per-door switch. Its readback reads 1 when stowed and 0 when released. |
| **Release** | A door's readback changing to released because the thread has melted (or by hand on the bench). |
| **Polled expander** | The expander whose input register a burn reads every 2 ms (`read` column): expA, or expB for the `expB` path, unless `read <exp>` overrides it. |
| **Watched door** | A door that reads stowed at the start of a burn. Only watched doors are timed; the burn ends when all of them are released. |
| **Burn** | One group-on to all-released, abort or bus-error cycle, started with `burn`. Prints one CSV row per door. |
| **Cut** | A watched door released and stayed released for the 10 ms debounce. Outcome `CUT`. |
| **Skip** | A door already released at the start of a burn: not watched. Outcome `SKIP`, empty `t_cut_ms` and `E_mJ`. |
| **Abort** | A burn or raw group ended by the user with `abort`. Outcome `ABORT` for doors not cut yet, counted as "no cut" in the analysis. |
| **BUSERR** | The polled expander did not answer during a burn (after the retries). Everything goes off, the rows get outcome `BUSERR`, and the lock is set. |
| **Lock** | Set by a BUSERR: every command except `help`, `status` and `abort` is refused until a `status` finds both expanders answering. |
| **t0** | Moment right after the write that turns the group on. |
| **t_cut** | Time from `t0` to the first poll that saw the confirmed release. |
| **Meta** | Resistance and voltage over one resistor (the same for all resistors of the group) and a note, entered with `meta` and consumed by the next burn. |
| **Run** | Counter of burns started since boot, starting at 1. |
| **Deploy** | Whether the antenna element deployed after the burn: filled in by the user in the `deploy` and `deploy_note` columns after copying the log. |
| **Raw group** | Group control with `group`, with no switch watching and no auto-off, used for the voltage measurement and the path checks. |
