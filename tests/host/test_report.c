/* Host-side tests for the burn report (src/report.c): P/E maths, rounding, the CSV line
 * and header, and parsing of the numbers given to `meta`.
 * Seam under test: RPT_power_mW, RPT_energy_mJ, RPT_ms_from_us, RPT_format_line,
 * RPT_HEADER, RPT_parse_number. Expected values are worked by hand from the spec in
 * CLAUDE.md (P_mW = Vres_mV * I_mA / 1000, E_mJ = P_mW * t_cut_ms / 1000 with the time
 * taken from the microsecond value). No SDK, no FreeRTOS. Build and run: tests/host/run.sh */
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "report.h"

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

#define NEAR(a, b) (fabs((a) - (b)) < 1e-6)

static rpt_meta_t meta(double i, double v, const char *note)
{
    rpt_meta_t m;
    memset(&m, 0, sizeof m);
    m.I_mA = i;
    m.Vres_mV = v;
    strncpy(m.note, note, RPT_NOTE_MAX - 1);
    return m;
}

static void test_power_levels_of_the_test_plan(void)
{
    CHECK(NEAR(RPT_power_mW(171, 2100), 359.1));    /* ~0.35 W */
    CHECK(NEAR(RPT_power_mW(204, 2450), 499.8));    /* ~0.5 W  */
    CHECK(NEAR(RPT_power_mW(250, 3000), 750.0));    /* 0.75 W  */
    CHECK(NEAR(RPT_power_mW(250.5, 3000), 751.5));
}

static void test_energy_uses_the_microsecond_time(void)
{
    CHECK(NEAR(RPT_energy_mJ(500.0, 2000000), 1000.0));
    CHECK(NEAR(RPT_energy_mJ(499.8, 12345678), 6170.3698644)); /* 500*12.345678 - 0.2*12.345678 */
    CHECK(NEAR(RPT_energy_mJ(750.0, 0), 0.0));
}

static void test_ms_rounds_to_nearest(void)
{
    CHECK(RPT_ms_from_us(0) == 0);
    CHECK(RPT_ms_from_us(499) == 0);
    CHECK(RPT_ms_from_us(500) == 1);
    CHECK(RPT_ms_from_us(1499) == 1);
    CHECK(RPT_ms_from_us(12345678) == 12346);
}

static void test_header_is_the_spec_header(void)
{
    CHECK(strcmp(RPT_HEADER, "run,door,res,I_mA,Vres_mV,P_mW,t_cut_ms,E_mJ,outcome,note") == 0);
}

static void test_cut_line(void)
{
    char buf[200];
    rpt_meta_t m = meta(204, 2450, "R=12 ohm 21C");
    size_t n = RPT_format_line(buf, sizeof buf, 3, 0, 1, &m, 12345678, RPT_CUT);
    CHECK(strcmp(buf, "3,1,backup,204,2450,499.8,12346,6170.4,CUT,\"R=12 ohm 21C\"") == 0);
    CHECK(n == strlen(buf));
}

static void test_door_is_printed_one_based_and_rear_name(void)
{
    char buf[200];
    rpt_meta_t m = meta(250, 3000, "x");
    RPT_format_line(buf, sizeof buf, 12, 3, 0, &m, 1000000, RPT_CUT);
    CHECK(strcmp(buf, "12,4,rear,250,3000,750.0,1000,750.0,CUT,\"x\"") == 0);
}

static void test_decimal_meta_values_and_empty_note(void)
{
    char buf[200];
    rpt_meta_t m = meta(250.5, 3000, "");
    RPT_format_line(buf, sizeof buf, 1, 1, 0, &m, 2000000, RPT_CUT);
    CHECK(strcmp(buf, "1,2,rear,250.5,3000,751.5,2000,1503.0,CUT,\"\"") == 0);
}

static void test_meta_numbers_print_as_typed_without_trailing_zeros(void)
{
    char buf[200];
    rpt_meta_t m = meta(204.25, 2450.5, "n");
    RPT_format_line(buf, sizeof buf, 1, 0, 0, &m, 1000000, RPT_CUT);
    CHECK(strncmp(buf, "1,1,rear,204.25,2450.5,", 23) == 0);
    m = meta(171.1, 2100, "n");
    RPT_format_line(buf, sizeof buf, 1, 0, 0, &m, 1000000, RPT_CUT);
    CHECK(strncmp(buf, "1,1,rear,171.1,2100,", 20) == 0);
    m = meta(0.5, 100, "n");
    RPT_format_line(buf, sizeof buf, 1, 0, 0, &m, 1000000, RPT_CUT);
    CHECK(strncmp(buf, "1,1,rear,0.5,100,", 17) == 0);
}

static void test_abort_outcome_text(void)
{
    char buf[200];
    rpt_meta_t m = meta(250, 3000, "n");
    RPT_format_line(buf, sizeof buf, 2, 2, 1, &m, 60000000, RPT_ABORT);
    CHECK(strcmp(buf, "2,3,backup,250,3000,750.0,60000,45000.0,ABORT,\"n\"") == 0);
}

static void test_line_has_no_newline_and_never_overflows(void)
{
    char buf[16];
    rpt_meta_t m = meta(204, 2450, "a long note that does not fit");
    size_t n = RPT_format_line(buf, sizeof buf, 1, 0, 0, &m, 1000, RPT_CUT);
    CHECK(strchr(buf, '\n') == NULL);
    CHECK(n < sizeof buf);
    CHECK(strlen(buf) == n);
}

static void test_parse_number(void)
{
    double v = -1;
    CHECK(RPT_parse_number("204", &v) && NEAR(v, 204));
    CHECK(RPT_parse_number("204.5", &v) && NEAR(v, 204.5));
    CHECK(RPT_parse_number(".5", &v) && NEAR(v, 0.5));
    CHECK(RPT_parse_number("0", &v) && NEAR(v, 0));
    v = -1;
    CHECK(!RPT_parse_number("", &v));
    CHECK(!RPT_parse_number("abc", &v));
    CHECK(!RPT_parse_number("12x", &v));
    CHECK(!RPT_parse_number("1,5", &v));
    CHECK(!RPT_parse_number("nan", &v));
    CHECK(!RPT_parse_number("inf", &v));
    CHECK(!RPT_parse_number(NULL, &v));
    CHECK(NEAR(v, -1));                                 /* untouched on failure */
}

int main(void)
{
    test_power_levels_of_the_test_plan();
    test_energy_uses_the_microsecond_time();
    test_ms_rounds_to_nearest();
    test_header_is_the_spec_header();
    test_cut_line();
    test_door_is_printed_one_based_and_rear_name();
    test_decimal_meta_values_and_empty_note();
    test_meta_numbers_print_as_typed_without_trailing_zeros();
    test_abort_outcome_text();
    test_line_has_no_newline_and_never_overflows();
    test_parse_number();
    printf("%d checks, %d failed\n", g_run, g_fail);
    return g_fail ? 1 : 0;
}
