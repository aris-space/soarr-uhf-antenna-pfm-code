#ifndef BURN_H
#define BURN_H

#include <stdbool.h>
#include <stdint.h>

#define BURN_NUM_DOORS      (4)
#define BURN_NUM_POSITIONS  (2)     /* 0 = rear, 1 = backup */

/* Set up gate, switch and LED pins. Drives every gate to the off level first. Call before
 * USB init and before the scheduler starts. */
void BURN_init(void);

/* Drive every gate to the off level and switch the LED off. GPIO writes only: no locks, no
 * printf, no RTOS calls, so it is safe from hooks, asserts and ISRs. */
void BURN_all_off(void);

/* Drive one gate (door 0..3, position 0..1) and update the LED (on while any gate is on).
 * No safety rules here, those belong to the burn/gate commands. */
void BURN_gate_set(int door, int pos, bool on);

/* True if the gate's output pin currently drives the on level (read back from the pin). */
bool BURN_gate_is_on(int door, int pos);

/* True if any gate is on. */
bool BURN_any_gate_on(void);

/* True if the door's control switch reads released (closed, low). */
bool BURN_switch_released(int door);

/* Burns started since boot. */
uint32_t BURN_run_count(void);

/* True if a meta is waiting for the next burn. */
bool BURN_meta_pending(void);

#endif /*BURN_H*/
