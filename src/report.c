#include "report.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

const char *RPT_outcome_name(rpt_outcome_t o)
{
    switch (o) {
    case RPT_CUT:    return "CUT";
    case RPT_ABORT:  return "ABORT";
    case RPT_SKIP:   return "SKIP";
    case RPT_BUSERR:
    default:         return "BUSERR";
    }
}

double RPT_power_mW(double R_ohm, double Vres_mV)
{
    if (R_ohm <= 0.0) {
        return 0.0;
    }
    return Vres_mV * Vres_mV / R_ohm / 1000.0;     /* mV^2 / Ohm = uW */
}

double RPT_energy_mJ(double P_mW, uint64_t t_us)
{
    return P_mW * ((double)t_us / 1000000.0);   /* mW * s = mJ */
}

uint32_t RPT_ms_from_us(uint64_t t_us)
{
    return (uint32_t)((t_us + 500u) / 1000u);
}

/* A number as typed: up to 4 decimals, trailing zeros and a bare '.' removed ("18", "4200.5").
 * Not %g: the SDK's printf pads %g with zeros ("18.0000"). */
static void fmt_typed(char *out, size_t size, double v)
{
    snprintf(out, size, "%.4f", v);
    char *end = out + strlen(out);
    if (strchr(out, '.') != NULL) {
        while (end > out && end[-1] == '0') {
            *--end = '\0';
        }
        if (end > out && end[-1] == '.') {
            *--end = '\0';
        }
    }
}

size_t RPT_format_row(char *buf, size_t size, const rpt_burn_t *burn, int door,
                      const rpt_meta_t *meta, uint64_t t_us, rpt_outcome_t outcome)
{
    if (size == 0) {
        return 0;
    }
    char r_txt[24], v_txt[24], t_txt[16] = "", e_txt[24] = "";
    fmt_typed(r_txt, sizeof r_txt, meta->R_ohm);
    fmt_typed(v_txt, sizeof v_txt, meta->Vres_mV);
    double p = RPT_power_mW(meta->R_ohm, meta->Vres_mV);
    if (outcome != RPT_SKIP) {
        snprintf(t_txt, sizeof t_txt, "%lu", (unsigned long)RPT_ms_from_us(t_us));
        snprintf(e_txt, sizeof e_txt, "%.1f", RPT_energy_mJ(p, t_us));
    }
    int n = snprintf(buf, size, "%lu,%s,%s,%s,%d,%s,%s,%.1f,%s,%s,%s,\"%s\",%s",
                     (unsigned long)burn->run, burn->group, burn->path, burn->read, door + 1,
                     r_txt, v_txt, p, t_txt, e_txt, RPT_outcome_name(outcome), meta->note,
                     RPT_DEPLOY_PLACEHOLDER);
    if (n < 0) {
        buf[0] = '\0';
        return 0;
    }
    return (size_t)n < size ? (size_t)n : size - 1;
}

size_t RPT_sanitise_note(char *dst, size_t size, const char *src)
{
    if (size == 0) {
        return 0;
    }
    size_t n = 0;
    for (; src != NULL && src[n] != '\0' && n < size - 1; n++) {
        char c = src[n];
        dst[n] = c == ',' ? ';' : (c == '"' ? '\'' : c);
    }
    dst[n] = '\0';
    return n;
}

bool RPT_parse_number(const char *s, double *out)
{
    if (s == NULL || *s == '\0') {
        return false;
    }
    char *end = NULL;
    double v = strtod(s, &end);
    if (end == s || *end != '\0' || !isfinite(v)) {
        return false;
    }
    *out = v;
    return true;
}
