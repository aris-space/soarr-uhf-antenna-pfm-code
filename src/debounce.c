#include "debounce.h"

void DEBO_init(debo_t *d)
{
    d->pending = false;
    d->t_first_us = 0;
}

static bool expired(const debo_t *d, uint64_t now_us)
{
    return now_us >= d->t_first_us && now_us - d->t_first_us >= DEBO_WINDOW_US;
}

debo_result_t DEBO_poll(debo_t *d, uint64_t now_us, uint64_t *t_cut_us)
{
    if (d->pending && expired(d, now_us)) {
        *t_cut_us = d->t_first_us;
        d->pending = false;
        return DEBO_CONFIRMED;
    }
    return DEBO_NONE;
}

debo_result_t DEBO_edge(debo_t *d, bool released, uint64_t t_us, uint64_t *t_cut_us)
{
    /* The window may have run out before this edge was processed. */
    if (DEBO_poll(d, t_us, t_cut_us) == DEBO_CONFIRMED) {
        return DEBO_CONFIRMED;
    }
    if (released) {
        if (!d->pending) {
            d->pending = true;
            d->t_first_us = t_us;   /* repeated RELEASED does not restart the window */
        }
    } else {
        d->pending = false;         /* glitch: back to stowed inside the window */
    }
    return DEBO_NONE;
}

uint64_t DEBO_remaining_us(const debo_t *d, uint64_t now_us)
{
    if (!d->pending) {
        return DEBO_IDLE;
    }
    if (expired(d, now_us)) {
        return 0;
    }
    if (now_us < d->t_first_us) {
        return DEBO_WINDOW_US;
    }
    return DEBO_WINDOW_US - (now_us - d->t_first_us);
}
