/* Host-side tests for the PFM board rules (src/pfm_rules.c): names, argument parsing,
 * TCA6408A register decoding and the "never both groups" check for raw writes.
 * Expected values come from CLAUDE.md ("Hardware", "Safety rules"). No SDK, no FreeRTOS.
 * Build and run: tests/host/run.sh */
#include <stdio.h>
#include <string.h>
#include "pfm_rules.h"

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

static void test_names_and_addresses(void)
{
    CHECK(strcmp(PFMR_group_name(0), "primary") == 0);
    CHECK(strcmp(PFMR_group_name(1), "backup") == 0);
    CHECK(strcmp(PFMR_path_name(PFMR_PATH_EXPA), "expA") == 0);
    CHECK(strcmp(PFMR_path_name(PFMR_PATH_EXPB), "expB") == 0);
    CHECK(strcmp(PFMR_path_name(PFMR_PATH_BOTH), "both") == 0);
    CHECK(strcmp(PFMR_path_name(PFMR_PATH_GPIO), "gpio") == 0);
    CHECK(PFMR_exp_addr(0) == 0x20);
    CHECK(PFMR_exp_addr(1) == 0x21);
}

static void test_parse_group_path_exp(void)
{
    int g = -1, e = -1;
    pfmr_path_t p = PFMR_PATH_GPIO;
    CHECK(PFMR_parse_group("PRIMARY", &g) && g == 0);
    CHECK(PFMR_parse_group("backup", &g) && g == 1);
    g = 7;
    CHECK(!PFMR_parse_group("rear", &g) && g == 7);
    CHECK(!PFMR_parse_group(NULL, &g));
    CHECK(PFMR_parse_path("expa", &p) && p == PFMR_PATH_EXPA);
    CHECK(PFMR_parse_path("EXPB", &p) && p == PFMR_PATH_EXPB);
    CHECK(PFMR_parse_path("Both", &p) && p == PFMR_PATH_BOTH);
    CHECK(PFMR_parse_path("gpio", &p) && p == PFMR_PATH_GPIO);
    CHECK(!PFMR_parse_path("expC", &p));
    CHECK(PFMR_parse_exp("expB", &e) && e == 1);
    CHECK(!PFMR_parse_exp("both", &e));
}

static void test_parse_addr(void)
{
    uint8_t a = 0;
    int e = 9;
    CHECK(PFMR_parse_addr("expA", &a, &e) && a == 0x20 && e == 0);
    CHECK(PFMR_parse_addr("0x21", &a, &e) && a == 0x21 && e == 1);
    CHECK(PFMR_parse_addr("0x50", &a, &e) && a == 0x50 && e == -1);
    CHECK(!PFMR_parse_addr("0x07", &a, &e));     /* reserved */
    CHECK(!PFMR_parse_addr("0x78", &a, &e));     /* reserved */
    CHECK(!PFMR_parse_addr("32", &a, &e));       /* hex only */
    CHECK(!PFMR_parse_addr("0x", &a, &e));
    CHECK(!PFMR_parse_addr("0x123", &a, &e));
}

static void test_parse_byte(void)
{
    uint8_t v = 0;
    CHECK(PFMR_parse_byte("0xCF", &v) && v == 0xCF);
    CHECK(PFMR_parse_byte("0xff", &v) && v == 0xFF);
    CHECK(PFMR_parse_byte("3", &v) && v == 3);
    CHECK(PFMR_parse_byte("255", &v) && v == 255);
    v = 42;
    CHECK(!PFMR_parse_byte("256", &v) && v == 42);
    CHECK(!PFMR_parse_byte("", &v));
    CHECK(!PFMR_parse_byte("-1", &v));
    CHECK(!PFMR_parse_byte("0x1G", &v));
    CHECK(!PFMR_parse_byte("1000", &v));
}

static void test_input_decoding(void)
{
    /* All stowed, both gates off, spares high. */
    CHECK(!PFMR_door_released(0xFF, 0));
    CHECK(PFMR_input_groups(0xFF) == 0);
    /* Door 2 (bit 1) and door 4 (bit 3) released. */
    CHECK(PFMR_door_released(0xF5, 1) && PFMR_door_released(0xF5, 3));
    CHECK(!PFMR_door_released(0xF5, 0) && !PFMR_door_released(0xF5, 2));
    /* Bit 4 low: primary gate on; bit 5 low: backup. */
    CHECK(PFMR_input_gate_on(0xEF, 0) && !PFMR_input_gate_on(0xEF, 1));
    CHECK(PFMR_input_groups(0xEF) == PFMR_MASK_PRIMARY);
    CHECK(PFMR_input_groups(0xDF) == PFMR_MASK_BACKUP);
    CHECK(PFMR_input_groups(0xCF) == PFMR_MASK_BOTH);
}

static void test_driven_groups_and_output_values(void)
{
    /* Power-up defaults: all inputs, nothing driven. */
    CHECK(PFMR_driven_groups(0xFF, 0xFF) == 0);
    /* Output low but pins still inputs: nothing driven. */
    CHECK(PFMR_driven_groups(0xCF, 0xFF) == 0);
    /* Configured, all off. */
    CHECK(PFMR_driven_groups(0xFF, 0xCF) == 0);
    CHECK(PFMR_driven_groups(0xEF, 0xCF) == PFMR_MASK_PRIMARY);
    CHECK(PFMR_driven_groups(0xDF, 0xCF) == PFMR_MASK_BACKUP);
    CHECK(PFMR_driven_groups(0xCF, 0xCF) == PFMR_MASK_BOTH);
    /* Only P4 an output. */
    CHECK(PFMR_driven_groups(0xCF, 0xEF) == PFMR_MASK_PRIMARY);
    CHECK(PFMR_output_for_group(0) == 0xEF);
    CHECK(PFMR_output_for_group(1) == 0xDF);
}

static void test_raw_write_check(void)
{
    /* Polarity: fine when idle, refused while a group or burn is on. */
    CHECK(PFMR_check_raw_write(PFMR_REG_POLARITY, 0x0F, 0, 0, 0, false) == PFMR_RAW_OK);
    CHECK(PFMR_check_raw_write(PFMR_REG_POLARITY, 0x0F, 0, 0, 0, true) == PFMR_RAW_BUSY);
    CHECK(PFMR_check_raw_write(PFMR_REG_POLARITY, 0x00, 0, 0, 0, true) == PFMR_RAW_BUSY);
    /* Other registers are never checked. */
    CHECK(PFMR_check_raw_write(PFMR_REG_INPUT, 0x00, 0xFF, 0xCF, 0, true) == PFMR_RAW_OK);
    CHECK(PFMR_check_raw_write(0x07, 0x00, 0xFF, 0xCF, PFMR_MASK_BOTH, true) == PFMR_RAW_OK);
    /* Configure and switch one group: fine. */
    CHECK(PFMR_check_raw_write(PFMR_REG_CONFIG, 0xCF, 0xFF, 0xFF, 0, false) == PFMR_RAW_OK);
    CHECK(PFMR_check_raw_write(PFMR_REG_OUTPUT, 0xEF, 0xFF, 0xCF, 0, false) == PFMR_RAW_OK);
    /* 0xCF in the output register of a configured expander: refused. */
    CHECK(PFMR_check_raw_write(PFMR_REG_OUTPUT, 0xCF, 0xFF, 0xCF, 0, false) == PFMR_RAW_BOTH_GROUPS);
    /* 0xCF in the output register while still unconfigured: harmless now ... */
    CHECK(PFMR_check_raw_write(PFMR_REG_OUTPUT, 0xCF, 0xFF, 0xFF, 0, false) == PFMR_RAW_OK);
    /* ... but configuring afterwards would turn both on: refused. */
    CHECK(PFMR_check_raw_write(PFMR_REG_CONFIG, 0xCF, 0xCF, 0xFF, 0, false) == PFMR_RAW_BOTH_GROUPS);
    /* Backup on this expander while primary is on over GPIO or the other expander: refused. */
    CHECK(PFMR_check_raw_write(PFMR_REG_OUTPUT, 0xDF, 0xFF, 0xCF, PFMR_MASK_PRIMARY, false) == PFMR_RAW_BOTH_GROUPS);
    /* Same group as on the other path: fine (parallel MOSFETs of one group). */
    CHECK(PFMR_check_raw_write(PFMR_REG_OUTPUT, 0xEF, 0xFF, 0xCF, PFMR_MASK_PRIMARY, false) == PFMR_RAW_OK);
    /* Switching from primary to backup on this expander alone: fine. */
    CHECK(PFMR_check_raw_write(PFMR_REG_OUTPUT, 0xDF, 0xEF, 0xCF, 0, false) == PFMR_RAW_OK);
    /* Turning off is fine when nothing else runs ... */
    CHECK(PFMR_check_raw_write(PFMR_REG_OUTPUT, 0xFF, 0xEF, 0xCF, 0, false) == PFMR_RAW_OK);
    /* ... but every gate register write is refused while a group or burn is on. */
    CHECK(PFMR_check_raw_write(PFMR_REG_OUTPUT, 0xFF, 0xEF, 0xCF, 0, true) == PFMR_RAW_BUSY);
    CHECK(PFMR_check_raw_write(PFMR_REG_CONFIG, 0xFF, 0xEF, 0xCF, 0, true) == PFMR_RAW_BUSY);
}

static void test_path_uses_exp(void)
{
    CHECK(PFMR_path_uses_exp(PFMR_PATH_EXPA, 0) && !PFMR_path_uses_exp(PFMR_PATH_EXPA, 1));
    CHECK(!PFMR_path_uses_exp(PFMR_PATH_EXPB, 0) && PFMR_path_uses_exp(PFMR_PATH_EXPB, 1));
    CHECK(PFMR_path_uses_exp(PFMR_PATH_BOTH, 0) && PFMR_path_uses_exp(PFMR_PATH_BOTH, 1));
    CHECK(!PFMR_path_uses_exp(PFMR_PATH_GPIO, 0) && !PFMR_path_uses_exp(PFMR_PATH_GPIO, 1));
}

static void test_group_on_check(void)
{
    CHECK(PFMR_check_group_on(false, 0) == PFMR_ON_OK);
    /* A group or burn already on: busy, whatever is seen. */
    CHECK(PFMR_check_group_on(true, 0) == PFMR_ON_BUSY);
    CHECK(PFMR_check_group_on(true, PFMR_MASK_PRIMARY) == PFMR_ON_BUSY);
    /* Something left on by a raw write, any group: refused. */
    CHECK(PFMR_check_group_on(false, PFMR_MASK_PRIMARY) == PFMR_ON_GROUP_SEEN);
    CHECK(PFMR_check_group_on(false, PFMR_MASK_BACKUP) == PFMR_ON_GROUP_SEEN);
    CHECK(PFMR_check_group_on(false, PFMR_MASK_BOTH) == PFMR_ON_GROUP_SEEN);
}

static void test_burn_start_check(void)
{
    /* 0xFF: all doors stowed, gates off. */
    CHECK(PFMR_check_burn_start(false, false, true, 0, 0xFF) == PFMR_BURN_OK);
    /* One door stowed is enough (the others are not under test). */
    CHECK(PFMR_check_burn_start(false, false, true, 0, 0xF4) == PFMR_BURN_OK);
    CHECK(PFMR_check_burn_start(false, false, true, 0, 0xF0) == PFMR_BURN_ALL_RELEASED);
    CHECK(PFMR_check_burn_start(false, false, false, 0, 0xFF) == PFMR_BURN_NO_META);
    CHECK(PFMR_check_burn_start(false, true, true, 0, 0xFF) == PFMR_BURN_BUSY);
    CHECK(PFMR_check_burn_start(true, false, true, 0, 0xFF) == PFMR_BURN_LOCKED);
    CHECK(PFMR_check_burn_start(false, false, true, PFMR_MASK_BACKUP, 0xFF) == PFMR_BURN_GROUP_SEEN);
    /* Order: lock, busy, meta, group seen, all released. */
    CHECK(PFMR_check_burn_start(true, true, false, PFMR_MASK_BOTH, 0xF0) == PFMR_BURN_LOCKED);
    CHECK(PFMR_check_burn_start(false, true, false, PFMR_MASK_BOTH, 0xF0) == PFMR_BURN_BUSY);
    CHECK(PFMR_check_burn_start(false, false, false, PFMR_MASK_BOTH, 0xF0) == PFMR_BURN_NO_META);
    CHECK(PFMR_check_burn_start(false, false, true, PFMR_MASK_BOTH, 0xF0) == PFMR_BURN_GROUP_SEEN);
}

/* Feed the same input every 2 ms from t_from to t_to (inclusive). */
static bool feed(pfmr_doors_t *s, uint8_t input, uint64_t t_from, uint64_t t_to)
{
    bool all = false;
    for (uint64_t t = t_from; t <= t_to; t += 2000) {
        all = PFMR_doors_poll(s, input, t);
    }
    return all;
}

static void test_doors_cut_times_per_door(void)
{
    pfmr_doors_t s;
    const uint64_t t0 = 1000000;
    PFMR_doors_start(&s, 0xFF, t0);
    CHECK(s.watched == 0x0F && s.done == 0);
    CHECK(!feed(&s, 0xFF, t0 + 2000, t0 + 4000000));            /* all stowed for 4 s */
    /* Door 1 releases at +4.002 s and stays. */
    CHECK(!feed(&s, 0xFE, t0 + 4002000, t0 + 4100000));
    CHECK(s.done == 0x01 && s.t_cut_us[0] == 4002000);
    /* Doors 2-4 release at +5.000 s together. */
    CHECK(feed(&s, 0xF0, t0 + 5000000, t0 + 5010000));
    CHECK(s.done == 0x0F);
    CHECK(s.t_cut_us[1] == 5000000 && s.t_cut_us[2] == 5000000 && s.t_cut_us[3] == 5000000);
}

static void test_doors_confirm_after_ten_ms(void)
{
    pfmr_doors_t s;
    PFMR_doors_start(&s, 0xFF, 0);
    /* Released at 2 ms; at 10 ms only 8 ms have passed: not yet. */
    CHECK(!feed(&s, 0xFE, 2000, 10000));
    CHECK(s.done == 0);
    /* At 12 ms the window of 10 ms is over: confirmed, t_cut = 2 ms. */
    feed(&s, 0xFE, 12000, 12000);
    CHECK(s.done == 0x01 && s.t_cut_us[0] == 2000);
}

static void test_doors_glitch_is_ignored(void)
{
    pfmr_doors_t s;
    PFMR_doors_start(&s, 0xFF, 0);
    /* 6 ms released, then stowed again: no cut. */
    feed(&s, 0xFE, 2000, 6000);
    feed(&s, 0xFF, 8000, 100000);
    CHECK(s.done == 0);
    /* Real release later: t_cut is the start of the stable run, not of the glitch. */
    feed(&s, 0xFE, 102000, 120000);
    CHECK(s.done == 0x01 && s.t_cut_us[0] == 102000);
}

static void test_doors_released_at_start_are_not_watched(void)
{
    pfmr_doors_t s;
    /* Doors 2 and 3 already released (bits 1, 2 low). */
    PFMR_doors_start(&s, 0xF9, 0);
    CHECK(s.watched == 0x09);
    /* Only doors 1 and 4 have to release; doors 2 and 3 bouncing back changes nothing. */
    CHECK(!feed(&s, 0xFF, 2000, 20000));
    CHECK(feed(&s, 0xF0, 22000, 40000));
    CHECK(s.done == 0x09);
    CHECK(s.t_cut_us[1] == 0 && s.t_cut_us[2] == 0);
}

int main(void)
{
    test_burn_start_check();
    test_doors_cut_times_per_door();
    test_doors_confirm_after_ten_ms();
    test_doors_glitch_is_ignored();
    test_doors_released_at_start_are_not_watched();
    test_path_uses_exp();
    test_group_on_check();
    test_names_and_addresses();
    test_parse_group_path_exp();
    test_parse_addr();
    test_parse_byte();
    test_input_decoding();
    test_driven_groups_and_output_values();
    test_raw_write_check();
    printf("%d checks, %d failed\n", g_run, g_fail);
    return g_fail ? 1 : 0;
}
