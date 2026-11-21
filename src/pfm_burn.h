// clang-format off
#ifndef PFM_BURN_H
#define PFM_BURN_H

/* Groups, paths and the burn task of the PFM release board.
 * One group action at a time (`group` or `burn`), never both groups on any path.
 * The functions below never print, except the burn task, which prints the CSV rows of a
 * finished burn after the gates are already off. */

#include <stdbool.h>
#include <stdint.h>
#include "pfm_rules.h"

#define PFMB_POLL_MS    (2)     /* door polling period during a burn */

/* GPIO lines to the off level first, LED, then I2C (PFMX_init) and output 0xFF on both
 * expanders; creates the burn task. Call first in PL_init, before USB and the scheduler. */
void PFMB_init(void);

/* GPIO lines off, LED off, output 0xFF on both expanders. No locks, no printf, no RTOS calls:
 * safe from hooks and asserts. */
void PFMB_all_off(void);

/* True if the group's GPIO line is driven to the on level (read back from the pin). */
bool PFMB_gpio_is_on(int group);

/* Groups seen on over every path: GPIO lines and input bits 4-5 of each expander. An
 * expander that does not answer counts as off; answered[] (may be NULL) tells which did,
 * exp_groups[] (may be NULL) what each one shows (0 if it did not answer). */
unsigned PFMB_seen_groups(bool answered[PFMR_NUM_EXP], unsigned exp_groups[PFMR_NUM_EXP]);

/* LED on/off. Set by the group functions; the raw i2c write sets it from what it sees. */
void PFMB_set_led(bool on);

/* True while a `group` or a `burn` is on (a burn until its rows are printed). */
bool PFMB_action_active(void);

typedef enum {
    PFMB_OK,
    PFMB_BUSY,              /* a group or burn is on */
    PFMB_GROUP_SEEN,        /* a group is already on over some path */
    PFMB_NO_ANSWER,         /* an expander the path needs does not answer (*bad_exp) */
    PFMB_NOT_CONFIGURED,    /* an expander the path needs could not be configured (*bad_exp) */
    PFMB_NOT_ON,            /* off/abort: that group action is not on */
    PFMB_OFF_UNCONFIRMED,   /* off: an off write was not acknowledged (*bad_exp) */
    PFMB_LOCKED,            /* the BUSERR lock is set */
    PFMB_NO_META,           /* burn: no meta given */
    PFMB_ALL_RELEASED       /* burn: no door is stowed */
} pfmb_result_t;

/* ---- BUSERR lock -------------------------------------------------------------- */

/* Set when I2C failed during a burn. While set, every command except help, status and abort
 * is refused. */
bool PFMB_locked(void);
/* Clear the lock; call only when both expanders answered. */
void PFMB_clear_lock(void);

/* ---- `group` --------------------------------------------------------------- */

/* Raw group on over path: configures the expanders the path uses, checks that no group is
 * seen on anywhere, then drives the gate(s). No auto-off, no switch watching. *bad_exp is
 * set (0/1) for NO_ANSWER and NOT_CONFIGURED. If the second write of `both` fails, everything
 * is switched off again. */
pfmb_result_t PFMB_group_on(int group, pfmr_path_t path, int *bad_exp);

/* Raw group off. Both groups are always driven off on every path. PFMB_NOT_ON if this group
 * and path was not the `group` that is on (nothing to report); PFMB_BUSY (nothing touched)
 * while a burn runs. On PFMB_OK or PFMB_OFF_UNCONFIRMED, *elapsed_ms is the time since on. */
pfmb_result_t PFMB_group_off(int group, pfmr_path_t path, uint32_t *elapsed_ms, int *bad_exp);

/* The `group` that is on, if any (outputs may be NULL). */
bool PFMB_group_active(int *group, pfmr_path_t *path, uint32_t *elapsed_ms);

/* ---- `meta` and `burn` ---------------------------------------------------------- */

/* Store the values for the next burn (overwrites a pending one). The note is sanitised and
 * truncated (RPT_sanitise_note). */
void     PFMB_meta_set(double R_ohm, double Vres_mV, const char *note);
bool     PFMB_meta_pending(void);

/* Start a burn of group over path, polling expander read_exp. Refusals in the order of
 * PFMR_check_burn_start, plus NO_ANSWER / NOT_CONFIGURED (*bad_exp) for an expander the path
 * or the read needs. Nothing is consumed or counted on a refusal. On PFMB_OK the gate is on,
 * the meta is consumed and the run counter incremented; the burn task ends the burn and
 * prints its 4 rows. */
pfmb_result_t PFMB_burn_start(int group, pfmr_path_t path, int read_exp, int *bad_exp);

/* The burn that runs, if any (outputs may be NULL). */
bool     PFMB_burn_running(int *group, pfmr_path_t *path, int *read_exp, uint32_t *run,
                           uint32_t *elapsed_ms);

/* Burns started since boot. */
uint32_t PFMB_run_count(void);

/* ---- `abort` ------------------------------------------------------------------ */

/* Both groups off on every path, at once. A `group` that was on: PFMB_OK with its group, path
 * and elapsed time (*was_burn false). A burn that was on: PFMB_OK with *was_burn true; the
 * burn task then prints its rows (ABORT for the doors not cut yet). Nothing on: PFMB_NOT_ON
 * (everything is switched off anyway). *off_ok is false if an off write the action needed
 * was not acknowledged. */
pfmb_result_t PFMB_abort(int *group, pfmr_path_t *path, uint32_t *elapsed_ms, bool *was_burn,
                         bool *off_ok);

#endif /*PFM_BURN_H*/
// clang-format on
