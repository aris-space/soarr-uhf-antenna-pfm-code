// clang-format off
#ifndef DEPLOY_H
#define DEPLOY_H

/* Deploy line: the user's record of whether the antenna deployed after the last finished
 * burn. Pure formatting, no SDK, no FreeRTOS, host-tested by tests/host/run.sh.
 * Line format is fixed by CLAUDE.md: DEPLOY,<run>,<ok|fail>,<note> */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Write one DEPLOY line (no newline) into buf. The note must already be sanitised
 * (DEP_sanitise_note). Returns the length; the result is always NUL-terminated and
 * truncated if buf is too small. */
size_t DEP_format_line(char *buf, size_t size, uint32_t run, bool ok, const char *note);

/* Make a free-text note safe for the CSV-style log, in place: ',' -> ';', '"' -> '\''. */
void   DEP_sanitise_note(char *note);

#endif /*DEPLOY_H*/
// clang-format on
