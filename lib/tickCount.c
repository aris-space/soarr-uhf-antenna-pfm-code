#include <stdint.h>
#include "tickCount.h"
#include "hardware/timer.h"

uint32_t TCNT_get_time_us_32(void)
{
    return time_us_32();
}

uint64_t TCNT_get_time_us_64(void)
{
    return time_us_64();
}
