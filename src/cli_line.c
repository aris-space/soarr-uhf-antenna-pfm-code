#include "cli_line.h"
#include "gate_ctl.h"

/* The door argument is one digit '1'..'0'+GATEC_NUM_DOORS. */
_Static_assert(GATEC_NUM_DOORS >= 1 && GATEC_NUM_DOORS <= 9, "door argument is a single digit");

static bool is_space(char c)
{
    return c == ' ' || c == '\t';
}

static char lower(char c)
{
    return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
}

void CLIL_init(clil_t *l)
{
    l->len = 0;
    l->overflow = false;
    l->prev_cr = false;
    l->buf[0] = '\0';
}

void CLIL_force_overflow(clil_t *l)
{
    l->overflow = true;
}

clil_event_t CLIL_feed(clil_t *l, char c)
{
    bool after_cr = l->prev_cr;
    l->prev_cr = false;

    if (c == '\n' && after_cr) {
        return CLIL_NONE; /* second half of CRLF */
    }

    if (c == '\r' || c == '\n') {
        l->prev_cr = (c == '\r');
        if (l->overflow) {
            l->overflow = false;
            l->len = 0;
            l->buf[0] = '\0';
            return CLIL_TOO_LONG;
        }
        if (l->len == 0) {
            return CLIL_NONE; /* empty line */
        }
        l->buf[l->len] = '\0';
        l->len = 0; /* next call starts a new line; buf stays valid until then */
        return CLIL_LINE;
    }

    if (l->overflow) {
        return CLIL_NONE; /* discard until the terminator */
    }

    if (c == '\b' || c == 0x7f) {
        if (l->len > 0) {
            l->len--;
        }
        return CLIL_NONE;
    }

    if (c != '\t' && ((unsigned char)c < 0x20)) {
        return CLIL_NONE; /* other control characters */
    }

    if (l->len >= CLIL_MAX_LINE - 1) {
        l->overflow = true;
        l->len = 0;
        return CLIL_NONE;
    }

    l->buf[l->len++] = c;
    return CLIL_NONE;
}

int CLIL_split(char *line, char *argv[], int max_args)
{
    int n = 0;
    char *p = line;

    while (n < max_args) {
        while (is_space(*p)) {
            p++;
        }
        if (*p == '\0') {
            break;
        }
        argv[n++] = p;
        if (n == max_args) {
            /* last slot: keep the rest of the line, trim trailing whitespace */
            char *end = p;
            while (*end != '\0') {
                end++;
            }
            while (end > p && is_space(end[-1])) {
                end--;
            }
            *end = '\0';
            break;
        }
        while (*p != '\0' && !is_space(*p)) {
            p++;
        }
        if (*p != '\0') {
            *p++ = '\0';
        }
    }
    return n;
}

bool CLIL_streq(const char *a, const char *b)
{
    while (*a != '\0' && *b != '\0') {
        if (lower(*a) != lower(*b)) {
            return false;
        }
        a++;
        b++;
    }
    return *a == *b;
}

bool CLIL_parse_channel(const char *door_arg, const char *pos_arg, int *door, int *pos)
{
    if (door_arg == NULL || pos_arg == NULL) {
        return false;
    }
    if (door_arg[0] < '1' || door_arg[0] > '0' + GATEC_NUM_DOORS || door_arg[1] != '\0') {
        return false;
    }
    int p;
    if (CLIL_streq(pos_arg, "rear")) {
        p = 0;
    } else if (CLIL_streq(pos_arg, "backup")) {
        p = 1;
    } else {
        return false;
    }
    *door = door_arg[0] - '1';
    *pos = p;
    return true;
}
