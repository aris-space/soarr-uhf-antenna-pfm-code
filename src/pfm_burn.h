// clang-format off
#ifndef PFM_BURN_H
#define PFM_BURN_H

/* Groups, paths and (from slice 3 on) the burn task of the PFM release board.
 * One group action at a time (`group`, later `burn`), never both groups on any path.
 * The functions below never print: the CLI does, after the gates are already off. */

#include <stdbool.h>
#include <stdint.h>
#include "pfm_rules.h"

/* GPIO lines to the off level first, LED, then I2C (PFMX_init) and output 0xFF on both
 * expanders. Call first in PL_init, before USB and before the scheduler. */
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

/* True while a `group` or a `burn` is on. */
bool PFMB_action_active(void);

/* ---- `group` --------------------------------------------------------------- */

typedef enum {
    PFMB_OK,
    PFMB_BUSY,              /* a group or burn is on */
    PFMB_GROUP_SEEN,        /* a group is already on over some path */
    PFMB_NO_ANSWER,         /* an expander the path needs does not answer (*bad_exp) */
    PFMB_NOT_CONFIGURED,    /* an expander the path needs could not be configured (*bad_exp) */
    PFMB_NOT_ON,            /* off/abort: that group action is not on */
    PFMB_OFF_UNCONFIRMED    /* off: an off write was not acknowledged (*bad_exp) */
} pfmb_result_t;

/* Raw group on over path: configures the expanders the path uses, checks that no group is
 * seen on anywhere, then drives the gate(s). No auto-off, no switch watching. *bad_exp is
 * set (0/1) for NO_ANSWER and NOT_CONFIGURED. If the second write of `both` fails, everything
 * is switched off again. */
pfmb_result_t PFMB_group_on(int group, pfmr_path_t path, int *bad_exp);

/* Raw group off. Both groups are always driven off on every path. PFMB_NOT_ON if this group
 * and path was not the `group` that is on (nothing to report); PFMB_BUSY (nothing touched)
 * while a burn runs. On PFMB_OK or PFMB_OFF_UNCONFIRMED, *elapsed_ms is the time since on. */
pfmb_result_t PFMB_group_off(int group, pfmr_path_t path, uint32_t *elapsed_ms, int *bad_exp);

/* `abort`: both groups off on every path. If a `group` was on, PFMB_OK with its group, path
 * and elapsed time; PFMB_NOT_ON if nothing was on (everything is switched off anyway).
 * *off_ok is false if an off write was not acknowledged. */
pfmb_result_t PFMB_abort(int *group, pfmr_path_t *path, uint32_t *elapsed_ms, bool *off_ok);

/* The `group` that is on, if any (outputs may be NULL). */
bool PFMB_group_active(int *group, pfmr_path_t *path, uint32_t *elapsed_ms);

#endif /*PFM_BURN_H*/
// clang-format on
