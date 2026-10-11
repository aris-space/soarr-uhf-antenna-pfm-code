// clang-format off
#ifndef REPORT_H
#define REPORT_H

/* Burn report: the numbers and the CSV line of a finished burn, plus parsing of the
 * values given to `meta`. Pure logic, no SDK, no FreeRTOS, host-tested by tests/host/run.sh.
 *   P_mW = Vres_mV * I_mA / 1000     E_mJ = P_mW * t_cut_ms / 1000 (from the us time)
 * Output format is fixed by CLAUDE.md ("Output format"). */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define RPT_NOTE_MAX    (128)       /* note buffer incl. NUL; a command line is shorter */

/* CSV header, printed once per boot (after the banner of the first USB connection). */
#define RPT_HEADER  "run,door,res,I_mA,Vres_mV,P_mW,t_cut_ms,E_mJ,outcome,note"

/* What `meta` stores for the next burn. */
typedef struct {
    double I_mA;
    double Vres_mV;
    char   note[RPT_NOTE_MAX];
} rpt_meta_t;

typedef enum {
    RPT_CUT,        /* switch released and stayed released */
    RPT_ABORT       /* ended by the user with `abort` */
} rpt_outcome_t;

/* Name of a resistor position as printed in the CSV line and by the CLI: 0 = "rear", any
 * other value = "backup". The only place with these names (parsing them is cli_line.c). */
const char *RPT_pos_name(int pos);

double   RPT_power_mW(double I_mA, double Vres_mV);
double   RPT_energy_mJ(double P_mW, uint64_t t_us);
uint32_t RPT_ms_from_us(uint64_t t_us);     /* rounded to the nearest ms */

/* Write one CSV line (no newline) for a finished burn into buf. door 0..3 (printed 1..4),
 * pos 0 = rear / 1 = backup, t_us = time from t0 to the end in microseconds. The note is
 * written in double quotes as given (sanitising is the caller's job). Returns the length;
 * the result is always NUL-terminated and truncated if buf is too small. */
size_t   RPT_format_line(char *buf, size_t size, uint32_t run, int door, int pos,
                         const rpt_meta_t *meta, uint64_t t_us, rpt_outcome_t outcome);

/* Make a free-text note safe for one CSV field: ',' becomes ';', '"' becomes '\''. Copies
 * src (NULL = empty) into dst, truncated to size-1 characters and always NUL-terminated
 * (size 0 writes nothing). Returns the length written. Used for the `meta` note and the
 * `deploy` note. */
size_t   RPT_sanitise_note(char *dst, size_t size, const char *src);

/* Parse a plain decimal number ("204", "204.5", ".5"). False for anything else (empty,
 * trailing characters, nan, inf); *out is untouched on failure. */
bool     RPT_parse_number(const char *s, double *out);

#endif /*REPORT_H*/
// clang-format on
