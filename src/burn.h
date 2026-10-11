#ifndef BURN_H
#define BURN_H

#include <stdbool.h>
#include <stdint.h>
#include "gate_ctl.h"
#include "report.h"

#define BURN_NUM_DOORS      GATEC_NUM_DOORS         /* defined once in gate_ctl.h */
#define BURN_NUM_POSITIONS  GATEC_NUM_POSITIONS     /* 0 = rear, 1 = backup */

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
 * time since BURN_gate_on. GATEC_BUSY (pin untouched) while a burn is running: only
 * `abort` ends a burn. */
gatec_result_t BURN_gate_off(int door, int pos, uint32_t *elapsed_ms);

/* The `abort` command: drive every gate off. If a raw gate or a burn was on, GATEC_OK and
 * its channel and elapsed time are returned; if nothing was running, GATEC_NOT_ON.
 * *was_burn (may be NULL) tells whether a burn was ended. A burn ends with the gate off
 * (done here, in the caller's task, under the mutex) and then the burn task prints one CSV
 * line with outcome ABORT and t_cut_ms = t0 to the abort; the caller then prints only OK,
 * no GATE line. The meta of the burn was consumed at its start. */
gatec_result_t BURN_abort(int *door, int *pos, uint32_t *elapsed_ms, bool *was_burn);

/* True if the gate's output pin currently drives the on level (read back from the pin). */
bool BURN_gate_is_on(int door, int pos);

/* True if any gate is on. */
bool BURN_any_gate_on(void);

/* True if the door's control switch reads released (closed, low). */
bool BURN_switch_released(int door);

/* ---- burn (the `meta` and `burn` commands) --------------------------------------- */

/* Store the values for the next burn (overwrites a pending one). The note is sanitised
 * (RPT_sanitise_note: commas become semicolons, double quotes single quotes) and truncated
 * to RPT_NOTE_MAX-1 characters. */
void BURN_meta_set(double I_mA, double Vres_mV, const char *note);

typedef enum {
    BURN_START_OK,
    BURN_START_BUSY,            /* a gate is on or a burn is running */
    BURN_START_NO_META,         /* no meta given for this burn */
    BURN_START_SWITCH_RELEASED, /* the door's switch already reads released: would end at once */
    BURN_START_BAD_CHANNEL
} burn_start_t;

/* Start a burn on (door 0..3, pos 0..1): consumes the pending meta, increments the run
 * counter, arms the switch interrupt, drives the gate on and takes t0 right after the
 * write (same mutex as the raw gate, so `gate on` and `burn` exclude each other). Returns
 * at once; the burn task ends the burn on a confirmed cut, switches the gate off and
 * prints one CSV line (RPT_format_line). Nothing is consumed or counted on a refusal. */
burn_start_t BURN_start(int door, int pos);

/* True while a burn runs, and which channel (outputs may be NULL). */
bool BURN_running(int *door, int *pos);

/* Burns started since boot. */
uint32_t BURN_run_count(void);

/* Run number of the last burn that has finished (CUT or ABORT, its CSV line printed), or
 * 0 if none has since boot. `deploy` logs against this run. */
uint32_t BURN_last_finished_run(void);

/* True if a meta is waiting for the next burn. */
bool BURN_meta_pending(void);

#endif /*BURN_H*/
