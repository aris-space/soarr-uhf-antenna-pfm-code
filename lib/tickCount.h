#ifndef TICK_COUNT_H
#define TICK_COUNT_H

#include <stdint.h>

/* 32-bit microsecond counter, wraps after ~71.6 min. Used as the FreeRTOS run-time stats clock. */
uint32_t TCNT_get_time_us_32(void);

/* 64-bit microsecond counter since boot, does not wrap in practice. Safe from ISRs. */
uint64_t TCNT_get_time_us_64(void);

#endif /*TICK_COUNT_H*/
