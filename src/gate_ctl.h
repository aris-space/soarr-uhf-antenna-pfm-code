// clang-format off
#ifndef GATE_CTL_H
#define GATE_CTL_H

/* Pure rules for the raw gate (no SDK, no FreeRTOS, host-tested by tests/host/run.sh).
 * Tracks which gate is on and since when. It does not touch pins and does not lock:
 * burn.c wraps it with the GPIO writes and the mutex. */

#include <stdbool.h>
#include <stdint.h>

/* The rig layout: 4 doors x 2 resistors. This is the one definition of the counts for all
 * SDK-free code; burn.h aliases it, and burn.c asserts at compile time that lib/pins.h (the
 * pin tables) has the same sizes. */
#define GATEC_NUM_DOORS      (4)
#define GATEC_NUM_POSITIONS  (2)    /* 0 = rear, 1 = backup */

typedef enum {
    GATEC_OK,
    GATEC_BUSY,         /* a gate is already on */
    GATEC_NOT_ON,       /* off/abort for a gate that is not on (or nothing is on) */
    GATEC_BAD_CHANNEL   /* door/position out of range */
} gatec_result_t;

typedef struct {
    bool     on;
    int      door;      /* 0..3 */
    int      pos;       /* 0 = rear, 1 = backup */
    uint64_t t0_us;
} gatec_t;

void           GATEC_init(gatec_t *g);
bool           GATEC_is_on(const gatec_t *g);

/* Record gate (door 0..3, pos 0..1) as on at now_us. Refused while any gate is on. */
gatec_result_t GATEC_on(gatec_t *g, int door, int pos, uint64_t now_us);

/* Record the gate as off. Only valid for the gate that is on. *elapsed_ms is the time
 * since GATEC_on, rounded to the nearest ms; untouched on error. */
gatec_result_t GATEC_off(gatec_t *g, int door, int pos, uint64_t now_us, uint32_t *elapsed_ms);

/* Turn off whichever gate is on and report it. GATEC_NOT_ON if nothing is on. */
gatec_result_t GATEC_abort(gatec_t *g, uint64_t now_us, int *door, int *pos, uint32_t *elapsed_ms);

#endif /*GATE_CTL_H*/
// clang-format on
