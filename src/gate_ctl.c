#include "gate_ctl.h"

#define GATEC_DOORS      (4)
#define GATEC_POSITIONS  (2)

static uint32_t elapsed_ms(const gatec_t *g, uint64_t now_us)
{
    uint64_t us = now_us >= g->t0_us ? now_us - g->t0_us : 0;
    return (uint32_t)((us + 500) / 1000);
}

void GATEC_init(gatec_t *g)
{
    g->on = false;
    g->door = 0;
    g->pos = 0;
    g->t0_us = 0;
}

bool GATEC_is_on(const gatec_t *g)
{
    return g->on;
}

gatec_result_t GATEC_on(gatec_t *g, int door, int pos, uint64_t now_us)
{
    if (door < 0 || door >= GATEC_DOORS || pos < 0 || pos >= GATEC_POSITIONS) {
        return GATEC_BAD_CHANNEL;
    }
    if (g->on) {
        return GATEC_BUSY;
    }
    g->on = true;
    g->door = door;
    g->pos = pos;
    g->t0_us = now_us;
    return GATEC_OK;
}

gatec_result_t GATEC_off(gatec_t *g, int door, int pos, uint64_t now_us, uint32_t *ms)
{
    if (door < 0 || door >= GATEC_DOORS || pos < 0 || pos >= GATEC_POSITIONS) {
        return GATEC_BAD_CHANNEL;
    }
    if (!g->on || g->door != door || g->pos != pos) {
        return GATEC_NOT_ON;
    }
    *ms = elapsed_ms(g, now_us);
    g->on = false;
    return GATEC_OK;
}

gatec_result_t GATEC_abort(gatec_t *g, uint64_t now_us, int *door, int *pos, uint32_t *ms)
{
    if (!g->on) {
        return GATEC_NOT_ON;
    }
    *door = g->door;
    *pos = g->pos;
    *ms = elapsed_ms(g, now_us);
    g->on = false;
    return GATEC_OK;
}
