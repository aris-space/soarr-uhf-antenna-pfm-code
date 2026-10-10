#include "application.h"
#include "platform.h"
#include "FreeRTOS.h"
#include "task.h"

void APP_run(void)
{
    PL_init();

    vTaskStartScheduler();

    PL_deinit();
}