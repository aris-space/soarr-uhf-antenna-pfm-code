#include "platform.h"
#include "pico/stdio.h"
#include "FreeRTOS.h"
#include "task.h"
#include "pfm_burn.h"
#include "cli.h"
#include "SEGGER_SYSVIEW.h"

void PL_init(void)
{
    /* Safety first: GPIO lines low and both expanders off before USB and the scheduler. */
    PFMB_init();

    stdio_init_all();
    SEGGER_SYSVIEW_Conf();
    CLI_init();
}

void PL_deinit(void)
{
}

/* FreeRTOS hooks (enabled in lib/FreeRTOSConfig.h): everything off, then halt. */
void vApplicationStackOverflowHook(TaskHandle_t xTask, char *pcTaskName)
{
    (void)xTask;
    (void)pcTaskName;
    PFMB_all_off();
    for (;;) {
    }
}

void vApplicationMallocFailedHook(void)
{
    PFMB_all_off();
    for (;;) {
    }
}
