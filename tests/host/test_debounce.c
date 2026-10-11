/* Host-side tests for the release debounce (src/debounce.c).
 * Seam under test: DEBO_edge / DEBO_poll / DEBO_remaining_us. Behaviour: a RELEASED edge
 * opens a 10 ms window; STOWED inside it is a glitch and cancels it; if the window
 * expires with the switch still released the cut is confirmed and t_cut is the time of
 * the FIRST edge, not of the end of the window. No SDK, no FreeRTOS.
 * Build and run: tests/host/run.sh */
#include <stdio.h>
#include "debounce.h"

static int g_fail = 0;
static int g_run = 0;

#define CHECK(cond)                                                              \
    do {                                                                         \
        g_run++;                                                                 \
        if (!(cond)) {                                                           \
            g_fail++;                                                            \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);               \
        }                                                                        \
    } while (0)

#define MS(x) ((uint64_t)(x) * 1000u)

static void test_idle_does_nothing(void)
{
    debo_t d;
    uint64_t t = 7;
    DEBO_init(&d);
    CHECK(DEBO_remaining_us(&d, MS(5)) == DEBO_IDLE);
    CHECK(DEBO_poll(&d, MS(500), &t) == DEBO_NONE);
    CHECK(t == 7);                                      /* untouched */
    CHECK(DEBO_edge(&d, false, MS(1), &t) == DEBO_NONE);   /* STOWED while idle: ignored */
    CHECK(DEBO_remaining_us(&d, MS(5)) == DEBO_IDLE);
}

static void test_cut_confirmed_after_10ms_with_first_edge_time(void)
{
    debo_t d;
    uint64_t t = 0;
    DEBO_init(&d);
    CHECK(DEBO_edge(&d, true, 2000000, &t) == DEBO_NONE);
    CHECK(DEBO_remaining_us(&d, 2000000) == 10000);
    CHECK(DEBO_remaining_us(&d, 2004000) == 6000);
    CHECK(DEBO_poll(&d, 2009999, &t) == DEBO_NONE);
    CHECK(DEBO_poll(&d, 2010000, &t) == DEBO_CONFIRMED);
    CHECK(t == 2000000);                                /* first edge, not 2010000 */
}

static void test_glitch_inside_window_is_ignored(void)
{
    debo_t d;
    uint64_t t = 0;
    DEBO_init(&d);
    CHECK(DEBO_edge(&d, true, 1000000, &t) == DEBO_NONE);
    CHECK(DEBO_edge(&d, false, 1003000, &t) == DEBO_NONE);   /* back to stowed after 3 ms */
    CHECK(DEBO_remaining_us(&d, 1003000) == DEBO_IDLE);
    CHECK(DEBO_poll(&d, 1050000, &t) == DEBO_NONE);          /* nothing pending, burn goes on */
}

static void test_real_cut_after_a_glitch_uses_the_later_first_edge(void)
{
    debo_t d;
    uint64_t t = 0;
    DEBO_init(&d);
    DEBO_edge(&d, true, 1000000, &t);
    DEBO_edge(&d, false, 1002000, &t);                       /* glitch */
    CHECK(DEBO_edge(&d, true, 5000000, &t) == DEBO_NONE);    /* real release */
    CHECK(DEBO_poll(&d, 5010000, &t) == DEBO_CONFIRMED);
    CHECK(t == 5000000);
}

static void test_repeated_released_does_not_restart_window(void)
{
    debo_t d;
    uint64_t t = 0;
    DEBO_init(&d);
    DEBO_edge(&d, true, 1000000, &t);
    CHECK(DEBO_edge(&d, true, 1006000, &t) == DEBO_NONE);    /* duplicate event */
    CHECK(DEBO_poll(&d, 1010000, &t) == DEBO_CONFIRMED);
    CHECK(t == 1000000);
}

static void test_stowed_edge_after_window_expired_still_confirms(void)
{
    /* The poll timer has not fired yet but the event at 12 ms shows the switch stayed
     * released for >= 10 ms, so the cut counts (and t_cut is still the first edge). */
    debo_t d;
    uint64_t t = 0;
    DEBO_init(&d);
    DEBO_edge(&d, true, 1000000, &t);
    CHECK(DEBO_edge(&d, false, 1012000, &t) == DEBO_CONFIRMED);
    CHECK(t == 1000000);
}

static void test_stowed_edge_exactly_at_10ms_confirms_and_just_before_does_not(void)
{
    debo_t d;
    uint64_t t = 0;
    DEBO_init(&d);
    DEBO_edge(&d, true, 0, &t);
    CHECK(DEBO_edge(&d, false, 9999, &t) == DEBO_NONE);
    DEBO_edge(&d, true, 20000, &t);
    CHECK(DEBO_edge(&d, false, 30000, &t) == DEBO_CONFIRMED);
    CHECK(t == 20000);
}

static void test_remaining_is_zero_when_expired(void)
{
    debo_t d;
    uint64_t t;
    DEBO_init(&d);
    DEBO_edge(&d, true, 100, &t);
    CHECK(DEBO_remaining_us(&d, 10100) == 0);
    CHECK(DEBO_remaining_us(&d, 99999) == 0);
}

static void test_init_clears_pending(void)
{
    debo_t d;
    uint64_t t;
    DEBO_init(&d);
    DEBO_edge(&d, true, 100, &t);
    DEBO_init(&d);
    CHECK(DEBO_remaining_us(&d, 200) == DEBO_IDLE);
    CHECK(DEBO_poll(&d, 99999999, &t) == DEBO_NONE);
}

int main(void)
{
    test_idle_does_nothing();
    test_cut_confirmed_after_10ms_with_first_edge_time();
    test_glitch_inside_window_is_ignored();
    test_real_cut_after_a_glitch_uses_the_later_first_edge();
    test_repeated_released_does_not_restart_window();
    test_stowed_edge_after_window_expired_still_confirms();
    test_stowed_edge_exactly_at_10ms_confirms_and_just_before_does_not();
    test_remaining_is_zero_when_expired();
    test_init_clears_pending();
    printf("%d checks, %d failed\n", g_run, g_fail);
    return g_fail ? 1 : 0;
}
