// clang-format off
#ifndef CLI_LINE_H
#define CLI_LINE_H

/* Pure CLI text handling, no SDK and no FreeRTOS, so it can be unit-tested on the
 * host (tests/host/run.sh). The CLI task feeds received bytes one at a time. */

#include <stdbool.h>
#include <stddef.h>

/* Line buffer size including the terminating NUL: the longest accepted line has
 * CLIL_MAX_LINE-1 characters. */
#define CLIL_MAX_LINE   (128)

typedef enum {
    CLIL_NONE,      /* byte consumed, no line complete yet */
    CLIL_LINE,      /* a non-empty line is complete: l->buf holds it, NUL-terminated */
    CLIL_TOO_LONG   /* a line was dropped because it was too long */
} clil_event_t;

typedef struct {
    char   buf[CLIL_MAX_LINE];
    size_t len;
    bool   overflow;    /* current line is being discarded until its terminator */
    bool   prev_cr;     /* previous byte was CR, so an LF right after it is swallowed */
} clil_t;

void         CLIL_init(clil_t *l);

/* Feed one received byte. CR, LF and CRLF end a line, BS (0x08) and DEL (0x7f) delete
 * the last character, other control characters are ignored, empty lines are ignored.
 * The buffer content of a CLIL_LINE result stays valid until the next call. */
clil_event_t CLIL_feed(clil_t *l, char c);

/* Mark the current line as lost (e.g. the receive queue overflowed). It is dropped and
 * reported as CLIL_TOO_LONG at its terminator. */
void         CLIL_force_overflow(clil_t *l);

/* Split a line in place at whitespace. At most max_args pointers are stored; the last
 * one takes the rest of the line (inner spaces kept, trailing whitespace trimmed), so a
 * free-text note stays in one piece. Returns the number of arguments (0 for a blank line). */
int          CLIL_split(char *line, char *argv[], int max_args);

/* Case-insensitive (ASCII) string equality, for matching commands. */
bool         CLIL_streq(const char *a, const char *b);

/* Parse a channel from the two arguments "<door 1-4> <rear|backup>" (position
 * case-insensitive). On success stores door 0..3 and position 0 (rear) / 1 (backup) and
 * returns true; anything else returns false and leaves the outputs untouched. */
bool         CLIL_parse_channel(const char *door_arg, const char *pos_arg, int *door, int *pos);

#endif /*CLI_LINE_H*/
// clang-format on
