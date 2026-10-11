#include "report.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

const char *RPT_pos_name(int pos)
{
    return pos ? "backup" : "rear";
}

double RPT_power_mW(double I_mA, double Vres_mV)
{
    return Vres_mV * I_mA / 1000.0;
}

double RPT_energy_mJ(double P_mW, uint64_t t_us)
{
    return P_mW * ((double)t_us / 1000000.0);   /* mW * s = mJ */
}

uint32_t RPT_ms_from_us(uint64_t t_us)
{
    return (uint32_t)((t_us + 500u) / 1000u);
}

/* A number as typed: up to 4 decimals, trailing zeros and a bare '.' removed ("204", "2450.5").
 * Not %g: the SDK's printf pads %g with zeros ("204.000"). */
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

size_t RPT_format_line(char *buf, size_t size, uint32_t run, int door, int pos,
                       const rpt_meta_t *meta, uint64_t t_us, rpt_outcome_t outcome)
{
    if (size == 0) {
        return 0;
    }
    char i_txt[24], v_txt[24];
    fmt_typed(i_txt, sizeof i_txt, meta->I_mA);
    fmt_typed(v_txt, sizeof v_txt, meta->Vres_mV);
    double p = RPT_power_mW(meta->I_mA, meta->Vres_mV);
    double e = RPT_energy_mJ(p, t_us);
    int n = snprintf(buf, size, "%lu,%d,%s,%s,%s,%.1f,%lu,%.1f,%s,\"%s\"",
                     (unsigned long)run, door + 1, RPT_pos_name(pos),
                     i_txt, v_txt, p,
                     (unsigned long)RPT_ms_from_us(t_us), e,
                     outcome == RPT_CUT ? "CUT" : "ABORT", meta->note);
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
