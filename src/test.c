#include "test.h"

#include <stdio.h>
#include "pico/stdlib.h"
#include "FreeRTOS.h"
#include "task.h"

// Periodic diagnostics task: prints current core once per second.
static void TEST_task(void* pvParameters)
{
    (void)pvParameters; // unused parameter

    for (;;)
    {
        // Report the core currently executing this task.
        printf("My test task is running on core %d!\n", get_core_num());
        // Run once per second.
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
    // Do not let a task procedure return
    vTaskDelete(NULL);
}

// LED heartbeat task: toggles the default board LED every 500 ms.
static void TEST_task_blink(void* pvParameters)
{
    (void)pvParameters; // unused parameter

    // Configure the default LED GPIO pin for output.
    gpio_init(PICO_DEFAULT_LED_PIN);
    gpio_set_dir(PICO_DEFAULT_LED_PIN, GPIO_OUT);

    for (;;)
    {
        // Blink at 1 Hz with 50% duty cycle.
        gpio_put(PICO_DEFAULT_LED_PIN, 1);
        vTaskDelay(pdMS_TO_TICKS(500));
        gpio_put(PICO_DEFAULT_LED_PIN, 0);
        vTaskDelay(pdMS_TO_TICKS(500));
    }
    // Do not let a task procedure return
    vTaskDelete(NULL);
}

// Create all test tasks used by this module.
void TEST_init(void)
{
#if configUSE_CORE_AFFINITY
    // Create a logger task pinned to core 0 (affinity mask bit 0).
    if (xTaskCreateAffinitySet(TEST_task, "test_task_0", 600 / sizeof(StackType_t), (void*)NULL,
                               tskIDLE_PRIORITY + 2, (1U << 0), (TaskHandle_t*)NULL) != pdPASS)
    {
        // Fatal startup failure: halt here.
        for (;;)
        {
        }
    }
    // Create a second logger task pinned to core 1 (affinity mask bit 1).
    if (xTaskCreateAffinitySet(TEST_task, "test_task_1", 600 / sizeof(StackType_t), (void*)NULL,
                               tskIDLE_PRIORITY + 2, (1U << 1), (TaskHandle_t*)NULL) != pdPASS)
    {
        // Fatal startup failure: halt here.
        for (;;)
        {
        }
    }
#else
    if (xTaskCreate(TEST_task, "test_task_1", 600 / sizeof(StackType_t), (void*)NULL,
                    tskIDLE_PRIORITY + 2, (TaskHandle_t*)NULL) != pdPASS)
    {
        // Fatal startup failure: halt here.
        for (;;)
        {
        }
    }
#endif
    // Create LED blink task.
    if (xTaskCreate(TEST_task_blink, "test_task_blink", 600 / sizeof(StackType_t), (void*)NULL,
                    tskIDLE_PRIORITY + 2, (TaskHandle_t*)NULL) != pdPASS)
    {
        // Fatal startup failure: halt here.
        for (;;)
        {
        }
    }
}

// Reserved for future test-module cleanup.
void TEST_deinit(void)
{
}