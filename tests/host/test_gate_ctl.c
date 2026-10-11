/* Host-side tests for the raw-gate rules (src/gate_ctl.c) and the channel argument
 * parser (CLIL_parse_channel in src/cli_line.c).
 * Seams under test: GATEC_on / GATEC_off / GATEC_abort (rules: one gate at a time, off only
 * for the gate that is on, elapsed time), CLIL_parse_channel (text -> door/position).
 * No SDK, no FreeRTOS. Build and run: tests/host/run.sh */
#include <stdio.h>
#include "gate_ctl.h"
#include "cli_line.h"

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

static void test_channel_counts_are_the_rig_layout(void)
{
    /* 4 doors x 2 resistors (CLAUDE.md "Hardware"). burn.c asserts at compile time that
     * burn.h and lib/pins.h agree with these, so they cannot drift apart. */
    CHECK(GATEC_NUM_DOORS == 4);
    CHECK(GATEC_NUM_POSITIONS == 2);
    int d = -1, p = -1;
    CHECK(CLIL_parse_channel("4", "backup", &d, &p) && d == GATEC_NUM_DOORS - 1 && p == GATEC_NUM_POSITIONS - 1);
    CHECK(!CLIL_parse_channel("5", "rear", &d, &p));        /* one past the last door */
}

static void test_parse_channel(void)
{
    int d = -1, p = -1;
    CHECK(CLIL_parse_channel("1", "rear", &d, &p) && d == 0 && p == 0);
    CHECK(CLIL_parse_channel("4", "backup", &d, &p) && d == 3 && p == 1);
    CHECK(CLIL_parse_channel("2", "REAR", &d, &p) && d == 1 && p == 0);
    CHECK(CLIL_parse_channel("3", "BaCkUp", &d, &p) && d == 2 && p == 1);
    CHECK(!CLIL_parse_channel("0", "rear", &d, &p));
    CHECK(!CLIL_parse_channel("5", "rear", &d, &p));
    CHECK(!CLIL_parse_channel("10", "rear", &d, &p));
    CHECK(!CLIL_parse_channel("1x", "rear", &d, &p));
    CHECK(!CLIL_parse_channel("-1", "rear", &d, &p));
    CHECK(!CLIL_parse_channel("", "rear", &d, &p));
    CHECK(!CLIL_parse_channel("1", "front", &d, &p));
    CHECK(!CLIL_parse_channel("1", "", &d, &p));
    CHECK(!CLIL_parse_channel(NULL, "rear", &d, &p));
    CHECK(!CLIL_parse_channel("1", NULL, &d, &p));
}

static void test_on_then_off_reports_elapsed(void)
{
    gatec_t g;
    uint32_t ms = 999;
    GATEC_init(&g);
    CHECK(!GATEC_is_on(&g));
    CHECK(GATEC_on(&g, 1, 0, 1000000) == GATEC_OK);
    CHECK(GATEC_is_on(&g));
    CHECK(GATEC_off(&g, 1, 0, 3500000, &ms) == GATEC_OK);
    CHECK(ms == 2500);
    CHECK(!GATEC_is_on(&g));
}

static void test_elapsed_rounds_to_nearest_ms(void)
{
    gatec_t g;
    uint32_t ms = 0;
    GATEC_init(&g);
    GATEC_on(&g, 0, 0, 0);
    CHECK(GATEC_off(&g, 0, 0, 1499, &ms) == GATEC_OK && ms == 1);
    GATEC_on(&g, 0, 0, 0);
    CHECK(GATEC_off(&g, 0, 0, 1500, &ms) == GATEC_OK && ms == 2);
    GATEC_on(&g, 0, 0, 0);
    CHECK(GATEC_off(&g, 0, 0, 0, &ms) == GATEC_OK && ms == 0);
}

static void test_second_on_is_refused(void)
{
    gatec_t g;
    uint32_t ms;
    GATEC_init(&g);
    CHECK(GATEC_on(&g, 0, 0, 100) == GATEC_OK);
    CHECK(GATEC_on(&g, 1, 1, 200) == GATEC_BUSY);   /* other channel */
    CHECK(GATEC_on(&g, 0, 0, 300) == GATEC_BUSY);   /* same channel again */
    /* the refused calls must not disturb the running gate or its t0 */
    CHECK(GATEC_off(&g, 0, 0, 1100, &ms) == GATEC_OK && ms == 1);
}

static void test_off_of_wrong_or_idle_gate_is_refused(void)
{
    gatec_t g;
    uint32_t ms = 77;
    GATEC_init(&g);
    CHECK(GATEC_off(&g, 0, 0, 100, &ms) == GATEC_NOT_ON);       /* nothing on */
    CHECK(ms == 77);
    GATEC_on(&g, 2, 1, 100);
    CHECK(GATEC_off(&g, 2, 0, 200, &ms) == GATEC_NOT_ON);       /* other position */
    CHECK(GATEC_off(&g, 1, 1, 200, &ms) == GATEC_NOT_ON);       /* other door */
    CHECK(GATEC_is_on(&g));                                     /* still on */
    CHECK(GATEC_off(&g, 2, 1, 2100, &ms) == GATEC_OK && ms == 2);
}

static void test_abort(void)
{
    gatec_t g;
    uint32_t ms = 0;
    int d = -1, p = -1;
    GATEC_init(&g);
    CHECK(GATEC_abort(&g, 100, &d, &p, &ms) == GATEC_NOT_ON);   /* nothing running */
    GATEC_on(&g, 3, 1, 5000000);
    CHECK(GATEC_abort(&g, 12000000, &d, &p, &ms) == GATEC_OK);
    CHECK(d == 3 && p == 1 && ms == 7000);
    CHECK(!GATEC_is_on(&g));
    CHECK(GATEC_abort(&g, 13000000, &d, &p, &ms) == GATEC_NOT_ON);
}

static void test_bad_channel(void)
{
    gatec_t g;
    uint32_t ms;
    GATEC_init(&g);
    CHECK(GATEC_on(&g, -1, 0, 0) == GATEC_BAD_CHANNEL);
    CHECK(GATEC_on(&g, 4, 0, 0) == GATEC_BAD_CHANNEL);
    CHECK(GATEC_on(&g, 0, 2, 0) == GATEC_BAD_CHANNEL);
    CHECK(!GATEC_is_on(&g));
    CHECK(GATEC_off(&g, 9, 9, 0, &ms) == GATEC_BAD_CHANNEL);
}

static void test_reusable_after_off(void)
{
    gatec_t g;
    uint32_t ms;
    GATEC_init(&g);
    GATEC_on(&g, 0, 0, 0);
    GATEC_off(&g, 0, 0, 1000, &ms);
    CHECK(GATEC_on(&g, 1, 1, 5000) == GATEC_OK);
    CHECK(GATEC_off(&g, 1, 1, 8000, &ms) == GATEC_OK && ms == 3);
}

int main(void)
{
    test_channel_counts_are_the_rig_layout();
    test_parse_channel();
    test_on_then_off_reports_elapsed();
    test_elapsed_rounds_to_nearest_ms();
    test_second_on_is_refused();
    test_off_of_wrong_or_idle_gate_is_refused();
    test_abort();
    test_bad_channel();
    test_reusable_after_off();
    printf("%d checks, %d failed\n", g_run, g_fail);
    return g_fail ? 1 : 0;
}
