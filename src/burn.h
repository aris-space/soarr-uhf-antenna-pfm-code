#ifndef BURN_H
#define BURN_H

#include <stdbool.h>
#include <stdint.h>
#include "gate_ctl.h"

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

/* ---- raw gate (the `gate` and `abort` commands) -----------------------------------
 * All three take the burn mutex, write the pin first and take the timestamp right after
 * (no printf, no further locks in between). They never print: the caller does, after the
 * gate is already off. Raw gate = no switch watching, no auto-off. */

/* Raw gate on for (door 0..3, pos 0..1). GATEC_BUSY if any gate is on (checked on the
 * logic state and on the real pin levels), GATEC_BAD_CHANNEL for a bad channel. */
gatec_result_t BURN_gate_on(int door, int pos);

/* Raw gate off. The pin is always driven off. GATEC_NOT_ON (nothing to report) if this
 * channel was not the raw gate that is on; otherwise GATEC_OK and *elapsed_ms is the
 * time since BURN_gate_on. */
gatec_result_t BURN_gate_off(int door, int pos, uint32_t *elapsed_ms);

/* The `abort` command: drive every gate off. If a raw gate was on, GATEC_OK and its
 * channel and elapsed time are returned; if nothing was running, GATEC_NOT_ON.
 * Slice 3 extends this to end a running burn. */
gatec_result_t BURN_abort(int *door, int *pos, uint32_t *elapsed_ms);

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
