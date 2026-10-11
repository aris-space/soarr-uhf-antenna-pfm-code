/* Host-side tests for the CLI line editor and tokeniser (src/cli_line.c).
 * Seams under test: CLIL_feed (byte stream -> lines), CLIL_split (line -> args),
 * CLIL_streq (case-insensitive command match). No SDK, no FreeRTOS.
 * Build and run: tests/host/run.sh */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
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

/* Feed a string, collect up to 8 results as "L:<line>" or "O" separated by '|'. */
static void feed_str(clil_t *l, const char *s, char *out, size_t outsz)
{
    out[0] = 0;
    for (; *s; s++) {
        clil_event_t e = CLIL_feed(l, *s);
        char tmp[CLIL_MAX_LINE + 8];
        if (e == CLIL_LINE) {
            snprintf(tmp, sizeof tmp, "L:%s|", l->buf);
            strncat(out, tmp, outsz - strlen(out) - 1);
        } else if (e == CLIL_TOO_LONG) {
            strncat(out, "O|", outsz - strlen(out) - 1);
        }
    }
}

static void expect_feed(const char *input, const char *expected)
{
    clil_t l;
    char out[2048];
    CLIL_init(&l);
    feed_str(&l, input, out, sizeof out);
    g_run++;
    if (strcmp(out, expected) != 0) {
        g_fail++;
        printf("FAIL feed(\"%s\"): got \"%s\" expected \"%s\"\n", input, out, expected);
    }
}

static void test_terminators(void)
{
    expect_feed("help\n", "L:help|");
    expect_feed("help\r", "L:help|");
    expect_feed("help\r\n", "L:help|");           /* CRLF is ONE line end */
    expect_feed("a\rb\nc\r\n", "L:a|L:b|L:c|");   /* mixed terminators */
    expect_feed("a\n\nb\n", "L:a|L:b|");          /* empty lines ignored */
    expect_feed("a\r\n\r\nb\r\n", "L:a|L:b|");    /* CRLF CRLF: no phantom line */
    expect_feed("\r\n", "");
    expect_feed("help", "");                      /* no terminator, no line */
}

static void test_crlf_split_across_calls(void)
{
    clil_t l;
    CLIL_init(&l);
    CHECK(CLIL_feed(&l, 'a') == CLIL_NONE);
    CHECK(CLIL_feed(&l, '\r') == CLIL_LINE);
    CHECK(strcmp(l.buf, "a") == 0);
    CHECK(CLIL_feed(&l, '\n') == CLIL_NONE);      /* LF arrives later, swallowed */
    CHECK(CLIL_feed(&l, 'b') == CLIL_NONE);
    CHECK(CLIL_feed(&l, '\n') == CLIL_LINE);
    CHECK(strcmp(l.buf, "b") == 0);
}

static void test_backspace(void)
{
    expect_feed("helq\bp\n", "L:help|");           /* BS (0x08) */
    expect_feed("helq\x7f" "p\n", "L:help|");      /* DEL (0x7f) */
    expect_feed("\b\b\bhelp\n", "L:help|");        /* BS on empty line is harmless */
    expect_feed("ab\b\b\n", "");                   /* line erased to empty: ignored */
    expect_feed("abc\b\bX\n", "L:aX|");
}

static void test_no_echo_and_case_kept(void)
{
    /* The editor itself never lowercases; matching is CLIL_streq's job. */
    expect_feed("HeLP\n", "L:HeLP|");
}

static void test_overflow(void)
{
    char longline[CLIL_MAX_LINE + 64];
    char expect[CLIL_MAX_LINE + 64];
    clil_t l;
    char out[4096];
    int i;

    /* Longest allowed line: CLIL_MAX_LINE-1 characters. */
    memset(longline, 'x', CLIL_MAX_LINE - 1);
    longline[CLIL_MAX_LINE - 1] = '\n';
    longline[CLIL_MAX_LINE] = 0;
    snprintf(expect, sizeof expect, "L:%.*s|", CLIL_MAX_LINE - 1, longline);
    expect_feed(longline, expect);

    /* One more character: dropped, reported once at the terminator. */
    memset(longline, 'x', CLIL_MAX_LINE);
    longline[CLIL_MAX_LINE] = '\n';
    longline[CLIL_MAX_LINE + 1] = 0;
    expect_feed(longline, "O|");

    /* Much longer, then a good line: only the good line survives. */
    CLIL_init(&l);
    out[0] = 0;
    for (i = 0; i < 1000; i++) {
        CLIL_feed(&l, 'y');
    }
    feed_str(&l, "\r\nhelp\r\n", out, sizeof out);
    g_run++;
    if (strcmp(out, "O|L:help|") != 0) {
        g_fail++;
        printf("FAIL overflow recovery: got \"%s\"\n", out);
    }

    /* Backspace cannot rescue an overflowed line. */
    CLIL_init(&l);
    for (i = 0; i < CLIL_MAX_LINE + 5; i++) {
        CLIL_feed(&l, 'z');
    }
    CLIL_feed(&l, '\b');
    CHECK(CLIL_feed(&l, '\n') == CLIL_TOO_LONG);

    /* Overflow forced from outside (rx queue was full). */
    CLIL_init(&l);
    CLIL_feed(&l, 'h');
    CLIL_force_overflow(&l);
    CLIL_feed(&l, 'e');
    CHECK(CLIL_feed(&l, '\n') == CLIL_TOO_LONG);
    CHECK(CLIL_feed(&l, 'a') == CLIL_NONE);
    CHECK(CLIL_feed(&l, '\n') == CLIL_LINE);
    CHECK(strcmp(l.buf, "a") == 0);

    /* LF directly after the CR of an overflowed line is still swallowed. */
    CLIL_init(&l);
    for (i = 0; i < CLIL_MAX_LINE + 5; i++) {
        CLIL_feed(&l, 'z');
    }
    CHECK(CLIL_feed(&l, '\r') == CLIL_TOO_LONG);
    CHECK(CLIL_feed(&l, '\n') == CLIL_NONE);
}

static void test_control_chars_ignored(void)
{
    expect_feed("he\x1b" "lp\n", "L:help|");
    expect_feed("a\tb\n", "L:a\tb|");               /* tab kept, split handles it */
}

static void test_split(void)
{
    char line[64];
    char *argv[4];
    int n;

    strcpy(line, "gate 1 rear on");
    n = CLIL_split(line, argv, 4);
    CHECK(n == 4);
    CHECK(strcmp(argv[0], "gate") == 0);
    CHECK(strcmp(argv[3], "on") == 0);

    strcpy(line, "   help   ");
    n = CLIL_split(line, argv, 4);
    CHECK(n == 1);
    CHECK(strcmp(argv[0], "help") == 0);

    strcpy(line, "  \t  ");
    CHECK(CLIL_split(line, argv, 4) == 0);

    strcpy(line, "");
    CHECK(CLIL_split(line, argv, 4) == 0);

    /* Last arg slot takes the rest of the line (free-text note), spaces intact. */
    strcpy(line, "meta 204 2450 room temp, 40 %  rh");
    n = CLIL_split(line, argv, 4);
    CHECK(n == 4);
    CHECK(strcmp(argv[2], "2450") == 0);
    CHECK(strcmp(argv[3], "room temp, 40 %  rh") == 0);

    /* Exactly max_args tokens, no remainder. */
    strcpy(line, "a b c d");
    n = CLIL_split(line, argv, 4);
    CHECK(n == 4);
    CHECK(strcmp(argv[3], "d") == 0);

    /* Trailing whitespace is trimmed from the rest. */
    strcpy(line, "a b c d e   ");
    n = CLIL_split(line, argv, 4);
    CHECK(n == 4);
    CHECK(strcmp(argv[3], "d e") == 0);
}

static void test_streq(void)
{
    CHECK(CLIL_streq("help", "HELP"));
    CHECK(CLIL_streq("Status", "sTaTuS"));
    CHECK(!CLIL_streq("help", "helpx"));
    CHECK(!CLIL_streq("helpx", "help"));
    CHECK(!CLIL_streq("", "help"));
    CHECK(CLIL_streq("", ""));
}

int main(void)
{
    test_terminators();
    test_crlf_split_across_calls();
    test_backspace();
    test_no_echo_and_case_kept();
    test_overflow();
    test_control_chars_ignored();
    test_split();
    test_streq();
    printf("%d checks, %d failed\n", g_run, g_fail);
    return g_fail ? 1 : 0;
}
