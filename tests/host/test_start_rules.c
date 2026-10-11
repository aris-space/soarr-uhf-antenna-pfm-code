/* Host-side tests for the burn refusal rules (src/start_rules.c).
 * Seam under test: BSTART_check(), the single decision "may this burn start, and if not,
 * why not". Expected replies come from the ticket (#5) and CLAUDE.md "Serial CLI" rules:
 * burn is refused if no meta was given, if any gate is already on (or a burn runs), or if
 * that door's switch already reads released. No SDK, no FreeRTOS. Run: tests/host/run.sh */
#include <stdio.h>
#include "start_rules.h"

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

static bstart_state_t ok_state(void)
{
    bstart_state_t s = { .burn_active = false, .gate_on = false, .meta_valid = true, .switch_released = false };
    return s;
}

static void test_everything_in_order_starts(void)
{
    bstart_state_t s = ok_state();
    CHECK(BSTART_check(&s) == BSTART_OK);
}

static void test_no_meta_is_refused(void)
{
    bstart_state_t s = ok_state();
    s.meta_valid = false;
    CHECK(BSTART_check(&s) == BSTART_NO_META);
}

static void test_a_gate_on_is_refused(void)
{
    bstart_state_t s = ok_state();
    s.gate_on = true;
    CHECK(BSTART_check(&s) == BSTART_BUSY);
}

static void test_a_running_burn_is_refused(void)
{
    bstart_state_t s = ok_state();
    s.burn_active = true;
    CHECK(BSTART_check(&s) == BSTART_BUSY);
}

static void test_a_pending_abort_line_is_refused(void)
{
    /* The previous burn was aborted but its ABORT CSV line is not printed yet: a new burn
     * must wait, or the line (which needs the old burn's data) would be lost. */
    bstart_state_t s = ok_state();
    s.abort_pending = true;
    CHECK(BSTART_check(&s) == BSTART_BUSY);
    s.abort_pending = false;
    CHECK(BSTART_check(&s) == BSTART_OK);
}

static void test_switch_already_released_is_refused(void)
{
    bstart_state_t s = ok_state();
    s.switch_released = true;
    CHECK(BSTART_check(&s) == BSTART_SWITCH_RELEASED);
}

static void test_busy_is_reported_before_the_other_reasons(void)
{
    /* The reason shown to the user is the most basic one that cannot be fixed with one
     * more command: busy first, then missing meta, then the switch. */
    bstart_state_t s = ok_state();
    s.gate_on = true;
    s.meta_valid = false;
    s.switch_released = true;
    CHECK(BSTART_check(&s) == BSTART_BUSY);
    s.gate_on = false;
    CHECK(BSTART_check(&s) == BSTART_NO_META);
    s.meta_valid = true;
    CHECK(BSTART_check(&s) == BSTART_SWITCH_RELEASED);
}

int main(void)
{
    test_everything_in_order_starts();
    test_no_meta_is_refused();
    test_a_gate_on_is_refused();
    test_a_running_burn_is_refused();
    test_a_pending_abort_line_is_refused();
    test_switch_already_released_is_refused();
    test_busy_is_reported_before_the_other_reasons();
    printf("%d checks, %d failed\n", g_run, g_fail);
    return g_fail ? 1 : 0;
}
