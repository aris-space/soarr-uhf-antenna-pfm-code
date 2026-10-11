// clang-format off
#ifndef START_RULES_H
#define START_RULES_H

/* Pure refusal rules for `burn` (no SDK, no FreeRTOS, host-tested by tests/host/run.sh).
 * burn.c gathers the state under its mutex and asks BSTART_check(); nothing is consumed or
 * counted unless the answer is BSTART_OK. */

#include <stdbool.h>

typedef struct {
    bool burn_active;       /* a burn is running */
    bool abort_pending;     /* the last burn was aborted, its ABORT line is not printed yet */
    bool gate_on;           /* any gate is on (raw gate, or read back from the pins) */
    bool meta_valid;        /* a meta is waiting for this burn */
    bool switch_released;   /* the door's control switch already reads released */
} bstart_state_t;

typedef enum {
    BSTART_OK,
    BSTART_BUSY,                /* a gate is on, a burn is running or an ABORT line is pending */
    BSTART_NO_META,             /* no meta given */
    BSTART_SWITCH_RELEASED      /* the burn would end at once */
} bstart_result_t;

/* Decide whether a burn may start. If several reasons apply, the first of busy, no meta,
 * switch released is reported. */
bstart_result_t BSTART_check(const bstart_state_t *s);

#endif /*START_RULES_H*/
// clang-format on
