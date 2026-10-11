#include "deploy.h"

#include <stdio.h>

size_t DEP_format_line(char *buf, size_t size, uint32_t run, bool ok, const char *note)
{
    if (size == 0) {
        return 0;
    }
    int n = snprintf(buf, size, "DEPLOY,%lu,%s,%s", (unsigned long)run, ok ? "ok" : "fail",
                     note ? note : "");
    if (n < 0) {
        buf[0] = '\0';
        return 0;
    }
    return (size_t)n < size ? (size_t)n : size - 1;
}

void DEP_sanitise_note(char *note)
{
    for (; *note != '\0'; note++) {
        if (*note == ',') {
            *note = ';';
        } else if (*note == '"') {
            *note = '\'';
        }
    }
}
