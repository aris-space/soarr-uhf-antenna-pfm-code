/* Host-side tests for the burn report (src/report.c): P/E maths, rounding, the CSV rows
 * and header, and parsing of the numbers given to `meta`.
 * Seam under test: RPT_power_mW, RPT_energy_mJ, RPT_ms_from_us, RPT_format_row,
 * RPT_HEADER, RPT_outcome_name, RPT_sanitise_note, RPT_parse_number. Expected values are
 * worked by hand from CLAUDE.md (P_mW = Vres_mV^2 / R_ohm / 1000, E_mJ = P_mW * t_cut_ms /
 * 1000 with the time taken from the microsecond value). No SDK, no FreeRTOS.
 * Build and run: tests/host/run.sh */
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

static rpt_meta_t meta(double r, double v, const char *note)
{
    rpt_meta_t m;
    memset(&m, 0, sizeof m);
    m.R_ohm = r;
    m.Vres_mV = v;
    strncpy(m.note, note, RPT_NOTE_MAX - 1);
    return m;
}

static const rpt_burn_t k_burn = { 7, "primary", "both", "expA" };

static void test_power_from_resistance_and_voltage(void)
{
    CHECK(NEAR(RPT_power_mW(18, 4200), 980.0));     /* primary resistor at 4.2 V */
    CHECK(NEAR(RPT_power_mW(15, 4200), 1176.0));    /* back-up resistor at 4.2 V */
    CHECK(NEAR(RPT_power_mW(12, 2450), 500.2083333333));
    CHECK(NEAR(RPT_power_mW(0, 4200), 0.0));        /* no division by zero */
    CHECK(NEAR(RPT_power_mW(-1, 4200), 0.0));
}

static void test_energy_uses_the_microsecond_time(void)
{
    CHECK(NEAR(RPT_energy_mJ(500.0, 2000000), 1000.0));
    CHECK(NEAR(RPT_energy_mJ(980.0, 5123000), 5020.54));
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

static void test_outcome_names(void)
{
    CHECK(strcmp(RPT_outcome_name(RPT_CUT), "CUT") == 0);
    CHECK(strcmp(RPT_outcome_name(RPT_ABORT), "ABORT") == 0);
    CHECK(strcmp(RPT_outcome_name(RPT_SKIP), "SKIP") == 0);
    CHECK(strcmp(RPT_outcome_name(RPT_BUSERR), "BUSERR") == 0);
}

static void test_header_is_the_spec_header(void)
{
    CHECK(strcmp(RPT_HEADER, "run,group,path,read,door,R_ohm,Vres_mV,P_mW,t_cut_ms,E_mJ,"
                             "outcome,note,deploy,deploy_note") == 0);
}

static void test_cut_row(void)
{
    char buf[200];
    rpt_meta_t m = meta(18, 4200, "room 22 C");
    size_t n = RPT_format_row(buf, sizeof buf, &k_burn, 0, &m, 5123000, RPT_CUT);
    CHECK(strcmp(buf, "7,primary,both,expA,1,18,4200,980.0,5123,5020.5,CUT,\"room 22 C\",<ok|fail>,\"\"") == 0);
    CHECK(n == strlen(buf));
}

static void test_skip_row_has_empty_time_and_energy(void)
{
    char buf[200];
    rpt_meta_t m = meta(18, 4200, "room 22 C");
    RPT_format_row(buf, sizeof buf, &k_burn, 2, &m, 999999, RPT_SKIP);
    CHECK(strcmp(buf, "7,primary,both,expA,3,18,4200,980.0,,,SKIP,\"room 22 C\",<ok|fail>,\"\"") == 0);
}

static void test_abort_and_buserr_rows(void)
{
    char buf[200];
    const rpt_burn_t b = { 2, "backup", "gpio", "expB" };
    rpt_meta_t m = meta(15, 4200, "n");
    RPT_format_row(buf, sizeof buf, &b, 3, &m, 60000000, RPT_ABORT);
    CHECK(strcmp(buf, "2,backup,gpio,expB,4,15,4200,1176.0,60000,70560.0,ABORT,\"n\",<ok|fail>,\"\"") == 0);
    RPT_format_row(buf, sizeof buf, &b, 1, &m, 1000000, RPT_BUSERR);
    CHECK(strcmp(buf, "2,backup,gpio,expB,2,15,4200,1176.0,1000,1176.0,BUSERR,\"n\",<ok|fail>,\"\"") == 0);
}

static void test_meta_numbers_print_as_typed_without_trailing_zeros(void)
{
    char buf[200];
    rpt_meta_t m = meta(18.5, 4200.25, "n");
    RPT_format_row(buf, sizeof buf, &k_burn, 0, &m, 1000000, RPT_CUT);
    CHECK(strncmp(buf, "7,primary,both,expA,1,18.5,4200.25,953.6,", 41) == 0);
    m = meta(0.5, 100, "");
    RPT_format_row(buf, sizeof buf, &k_burn, 0, &m, 1000000, RPT_CUT);
    CHECK(strncmp(buf, "7,primary,both,expA,1,0.5,100,20.0,1000,20.0,CUT,\"\",", 51) == 0);
}

static void test_row_has_no_newline_and_never_overflows(void)
{
    char buf[16];
    rpt_meta_t m = meta(18, 4200, "a long note that does not fit");
    size_t n = RPT_format_row(buf, sizeof buf, &k_burn, 0, &m, 1000, RPT_CUT);
    CHECK(strchr(buf, '\n') == NULL);
    CHECK(n < sizeof buf);
    CHECK(strlen(buf) == n);
}

static void test_parse_number(void)
{
    double v = -1;
    CHECK(RPT_parse_number("18", &v) && NEAR(v, 18));
    CHECK(RPT_parse_number("4200.5", &v) && NEAR(v, 4200.5));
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

static void test_sanitise_note(void)
{
    char out[RPT_NOTE_MAX];
    size_t n;
    n = RPT_sanitise_note(out, sizeof out, "R=18 ohm, 21C, \"dry\"");
    CHECK(strcmp(out, "R=18 ohm; 21C; 'dry'") == 0);
    CHECK(n == strlen(out));
    n = RPT_sanitise_note(out, sizeof out, "plain note");
    CHECK(strcmp(out, "plain note") == 0 && n == 10);
    n = RPT_sanitise_note(out, sizeof out, ",,\"\"");
    CHECK(strcmp(out, ";;''") == 0 && n == 4);
    n = RPT_sanitise_note(out, sizeof out, "");
    CHECK(out[0] == '\0' && n == 0);
    n = RPT_sanitise_note(out, sizeof out, NULL);
    CHECK(out[0] == '\0' && n == 0);
    RPT_sanitise_note(out, sizeof out, "it's a; b  c");
    CHECK(strcmp(out, "it's a; b  c") == 0);
}

static void test_sanitise_note_truncates_and_terminates(void)
{
    char out[8];
    size_t n = RPT_sanitise_note(out, sizeof out, "abc,def,ghi,jkl");
    CHECK(n == 7 && strcmp(out, "abc;def") == 0);
    char guard[4] = { 'x', 'x', 'x', 'x' };
    n = RPT_sanitise_note(guard, 1, "abc");           /* room for the NUL only */
    CHECK(n == 0 && guard[0] == '\0' && guard[1] == 'x');
    guard[0] = 'x';
    CHECK(RPT_sanitise_note(guard, 0, "abc") == 0 && guard[0] == 'x');  /* size 0: nothing written */
}

static void test_sanitised_note_keeps_the_row_to_fourteen_fields(void)
{
    char note[RPT_NOTE_MAX], buf[300];
    RPT_sanitise_note(note, sizeof note, "a,b,\"c\",d");
    rpt_meta_t m = meta(18, 4200, note);
    RPT_format_row(buf, sizeof buf, &k_burn, 0, &m, 1000000, RPT_CUT);
    int commas = 0, quotes = 0;
    for (const char *c = buf; *c; c++) {
        commas += *c == ',';
        quotes += *c == '"';
    }
    CHECK(commas == 13);        /* 14 fields, so no comma from the note */
    CHECK(quotes == 4);         /* note and the empty deploy_note */
    CHECK(strstr(buf, ",\"a;b;'c';d\",") != NULL);
}

int main(void)
{
    test_power_from_resistance_and_voltage();
    test_energy_uses_the_microsecond_time();
    test_ms_rounds_to_nearest();
    test_outcome_names();
    test_header_is_the_spec_header();
    test_cut_row();
    test_skip_row_has_empty_time_and_energy();
    test_abort_and_buserr_rows();
    test_meta_numbers_print_as_typed_without_trailing_zeros();
    test_row_has_no_newline_and_never_overflows();
    test_parse_number();
    test_sanitise_note();
    test_sanitise_note_truncates_and_terminates();
    test_sanitised_note_keeps_the_row_to_fourteen_fields();
    printf("%d checks, %d failed\n", g_run, g_fail);
    return g_fail ? 1 : 0;
}
