/* Host-side tests for the deploy line (src/deploy.c).
 * Seam under test: DEP_format_line (the DEPLOY,<run>,<ok|fail>,<note> line). The note
 * rule (commas -> semicolons, double quotes -> single quotes) is RPT_sanitise_note, shared
 * with the burn note and tested in test_report.c; the deploy-line cases below use it.
 * Expected strings are worked by hand from the spec in
 * CLAUDE.md / issue #6. No SDK, no FreeRTOS. Build and run: tests/host/run.sh */
#include <stdio.h>
#include <string.h>
#include "deploy.h"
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

static void test_ok_and_fail_lines(void)
{
    char buf[200];
    size_t n = DEP_format_line(buf, sizeof buf, 3, true, "door opened fully");
    CHECK(strcmp(buf, "DEPLOY,3,ok,door opened fully") == 0);
    CHECK(n == strlen(buf));
    DEP_format_line(buf, sizeof buf, 12, false, "stuck");
    CHECK(strcmp(buf, "DEPLOY,12,fail,stuck") == 0);
}

static void test_empty_note_keeps_the_last_field(void)
{
    char buf[200];
    DEP_format_line(buf, sizeof buf, 1, true, "");
    CHECK(strcmp(buf, "DEPLOY,1,ok,") == 0);
}

static void test_line_has_no_newline_and_never_overflows(void)
{
    char buf[16];
    size_t n = DEP_format_line(buf, sizeof buf, 1, true, "a long note that does not fit");
    CHECK(strchr(buf, '\n') == NULL);
    CHECK(n < sizeof buf);
    CHECK(strlen(buf) == n);
    CHECK(DEP_format_line(buf, 0, 1, true, "x") == 0);
}

static void test_sanitise_commas_and_quotes(void)
{
    char s[64], out[64];
    strcpy(s, "some, note");
    RPT_sanitise_note(out, sizeof out, s);
    CHECK(strcmp(out, "some; note") == 0);
    strcpy(s, "he said \"ok\", twice");
    RPT_sanitise_note(out, sizeof out, s);
    CHECK(strcmp(out, "he said 'ok'; twice") == 0);
    strcpy(s, "plain note 21C");
    RPT_sanitise_note(out, sizeof out, s);
    CHECK(strcmp(out, "plain note 21C") == 0);
    strcpy(s, "");
    RPT_sanitise_note(out, sizeof out, s);
    CHECK(strcmp(out, "") == 0);
}

int main(void)
{
    test_ok_and_fail_lines();
    test_empty_note_keeps_the_last_field();
    test_line_has_no_newline_and_never_overflows();
    test_sanitise_commas_and_quotes();
    printf("%d checks, %d failed\n", g_run, g_fail);
    return g_fail ? 1 : 0;
}
