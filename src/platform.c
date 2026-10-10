#include "platform.h"
#include "pico/stdio.h"
#include "test.h"
#include "SEGGER_SYSVIEW.h"

void PL_init(void)
{
#if TEST_TASK
    stdio_init_all();
    TEST_init();

#endif
    SEGGER_SYSVIEW_Conf();
}

void PL_deinit(void)
{
#if TEST_TASK
    void TEST_deinit(void);
#endif
}