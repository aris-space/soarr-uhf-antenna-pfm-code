// clang-format off
#ifndef DEBOUNCE_H
#define DEBOUNCE_H

/* Release debounce for the control switch (pure logic, no SDK, no FreeRTOS, host-tested
 * by tests/host/run.sh). The burn task feeds it the timestamped edges that the GPIO ISR
 * queued. A RELEASED edge opens a DEBO_WINDOW_US window. STOWED inside the window is a
 * glitch: it is ignored and the burn goes on. If the window expires with the switch
 * still released the cut is confirmed, and the cut time is the time of the FIRST edge. */

#include <stdbool.h>
#include <stdint.h>

#define DEBO_WINDOW_US  (10000u)
#define DEBO_IDLE       (UINT64_MAX)    /* DEBO_remaining_us(): no window open */

typedef enum {
    DEBO_NONE,          /* nothing confirmed */
    DEBO_CONFIRMED      /* the release stayed stable for the whole window */
} debo_result_t;

typedef struct {
    bool     pending;       /* a RELEASED edge is waiting for its window to expire */
    uint64_t t_first_us;    /* timestamp of that first edge */
} debo_t;

void          DEBO_init(debo_t *d);

/* Feed an edge: released = true for a RELEASED edge, false for STOWED; t_us is the
 * edge's own timestamp. DEBO_CONFIRMED (and *t_cut_us set) if the window had already
 * expired by t_us. */
debo_result_t DEBO_edge(debo_t *d, bool released, uint64_t t_us, uint64_t *t_cut_us);

/* Call when the wait for the next edge timed out. DEBO_CONFIRMED (and *t_cut_us set to
 * the first edge's timestamp) once the window has expired at now_us. *t_cut_us is
 * untouched otherwise. */
debo_result_t DEBO_poll(debo_t *d, uint64_t now_us, uint64_t *t_cut_us);

/* How long to wait for the next edge before polling: DEBO_IDLE if no window is open,
 * else the part of the window left (0 if expired). */
uint64_t      DEBO_remaining_us(const debo_t *d, uint64_t now_us);

#endif /*DEBOUNCE_H*/
// clang-format on
