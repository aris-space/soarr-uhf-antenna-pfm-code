#include "platform.h"
#include "pico/stdio.h"
#include "FreeRTOS.h"
#include "task.h"
#include "burn.h"
#include "cli.h"
#include "SEGGER_SYSVIEW.h"

void PL_init(void)
{
    /* Safety first: every gate off before USB and before the scheduler. */
    BURN_init();

    stdio_init_all();
    SEGGER_SYSVIEW_Conf();
    CLI_init();
}

void PL_deinit(void)
{
}

/* FreeRTOS hooks (enabled in lib/FreeRTOSConfig.h): gates off, then halt. */
void vApplicationStackOverflowHook(TaskHandle_t xTask, char *pcTaskName)
{
    (void)xTask;
    (void)pcTaskName;
    BURN_all_off();
    for (;;) {
    }
}

void vApplicationMallocFailedHook(void)
{
    BURN_all_off();
    for (;;) {
    }
}
