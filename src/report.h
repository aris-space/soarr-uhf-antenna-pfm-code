// clang-format off
#ifndef REPORT_H
#define REPORT_H

/* Burn report: the numbers and the CSV rows of a finished burn, plus parsing of the values
 * given to `meta`. Pure logic, no SDK, no FreeRTOS, host-tested by tests/host/run.sh.
 *   P_mW = Vres_mV^2 / R_ohm / 1000     E_mJ = P_mW * t_cut_ms / 1000 (from the us time)
 * Output format is fixed by CLAUDE.md ("Output format"): one row per door. */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define RPT_NOTE_MAX    (128)       /* note buffer incl. NUL; a command line is shorter */

/* CSV header, printed once per boot (after the banner of the first USB connection). */
#define RPT_HEADER  "run,group,path,read,door,R_ohm,Vres_mV,P_mW,t_cut_ms,E_mJ,outcome,note,deploy,deploy_note"

/* Placeholders for the user to overwrite after copying the log. */
#define RPT_DEPLOY_PLACEHOLDER  "<ok|fail>,\"\""

/* What `meta` stores for the next burn: the resistance and the voltage over one resistor,
 * the same for every resistor of the group. */
typedef struct {
    double R_ohm;
    double Vres_mV;
    char   note[RPT_NOTE_MAX];
} rpt_meta_t;

typedef enum {
    RPT_CUT,        /* door released and stayed released */
    RPT_ABORT,      /* ended by the user with `abort` before this door released */
    RPT_SKIP,       /* door already released at t0, not watched */
    RPT_BUSERR      /* I2C failed before this door released */
} rpt_outcome_t;

/* Names of the burn: the strings printed in the row (from pfm_rules). */
typedef struct {
    uint32_t    run;
    const char *group;
    const char *path;
    const char *read;
} rpt_burn_t;

const char *RPT_outcome_name(rpt_outcome_t o);
double      RPT_power_mW(double R_ohm, double Vres_mV);    /* 0 if R_ohm <= 0 */
double      RPT_energy_mJ(double P_mW, uint64_t t_us);
uint32_t    RPT_ms_from_us(uint64_t t_us);                  /* rounded to the nearest ms */

/* Write one CSV row (no newline) for one door (0..3, printed 1..4) of a finished burn.
 * t_us = time from t0 to the door's cut (CUT) or to the end (ABORT, BUSERR); ignored for SKIP,
 * which leaves t_cut_ms and E_mJ empty. The note is written in double quotes as given
 * (sanitising is the caller's job). Returns the length; always NUL-terminated, truncated if
 * buf is too small. */
size_t      RPT_format_row(char *buf, size_t size, const rpt_burn_t *burn, int door,
                           const rpt_meta_t *meta, uint64_t t_us, rpt_outcome_t outcome);

/* Make a free-text note safe for one CSV field: ',' becomes ';', '"' becomes '\''. Copies
 * src (NULL = empty) into dst, truncated to size-1 characters and always NUL-terminated
 * (size 0 writes nothing). Returns the length written. */
size_t      RPT_sanitise_note(char *dst, size_t size, const char *src);

/* Parse a plain decimal number ("18", "4200.5", ".5"). False for anything else (empty,
 * trailing characters, nan, inf); *out is untouched on failure. */
bool        RPT_parse_number(const char *s, double *out);

#endif /*REPORT_H*/
// clang-format on
