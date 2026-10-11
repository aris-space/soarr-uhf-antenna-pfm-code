#include "cli.h"

#include <stdio.h>
#include "pico/stdlib.h"
#include "pico/stdio_usb.h"
#include "FreeRTOS.h"
#include "task.h"
#include "queue.h"

#include "burn.h"
#include "cli_line.h"
#include "tickCount.h"

/* Input path from the USB serial port to the CLI task.
 *  0 = IRQ callback: stdio_set_chars_available_callback() handler reads the bytes with
 *      getchar_timeout_us(0) in IRQ context and pushes them to a char queue.
 *  1 = wake token fallback: the callback only notifies the task, which reads the bytes.
 * Either way the bytes MUST be drained completely, otherwise the USB endpoint is not
 * re-armed and the host's next write stalls. */
#ifndef CLI_INPUT_WAKE_TOKEN
#define CLI_INPUT_WAKE_TOKEN    (0)
#endif

#define CLI_RX_QUEUE_LEN        (512)
#define CLI_TASK_STACK_WORDS    (1024)
#define CLI_TASK_PRIORITY       (tskIDLE_PRIORITY + 1)
#define CLI_CONNECT_POLL_MS     (250)   /* how often to look for a new USB connection */
#define CLI_MAX_ARGS            (8)

static TaskHandle_t s_task;
#if !CLI_INPUT_WAKE_TOKEN
static QueueHandle_t s_rx_queue;
#endif
static volatile bool s_rx_lost; /* set in IRQ context when a byte could not be queued */

/* ---- input ---------------------------------------------------------------- */

static void rx_callback(void *param)
{
    (void)param;
    BaseType_t woken = pdFALSE;
#if CLI_INPUT_WAKE_TOKEN
    vTaskNotifyGiveFromISR(s_task, &woken);
#else
    int ch;
    /* Drain everything, also when the queue is full (then the byte is lost, flagged). */
    while ((ch = getchar_timeout_us(0)) != PICO_ERROR_TIMEOUT) {
        char c = (char)ch;
        if (xQueueSendFromISR(s_rx_queue, &c, &woken) != pdTRUE) {
            s_rx_lost = true;
        }
    }
#endif
    portYIELD_FROM_ISR(woken);
}

/* Block until a byte arrives or the timeout expires. Returns false on timeout. */
static bool rx_next(char *c, TickType_t timeout)
{
#if CLI_INPUT_WAKE_TOKEN
    int ch = getchar_timeout_us(0);
    if (ch == PICO_ERROR_TIMEOUT) {
        ulTaskNotifyTake(pdTRUE, timeout);
        ch = getchar_timeout_us(0);
        if (ch == PICO_ERROR_TIMEOUT) {
            return false;
        }
    }
    *c = (char)ch;
    return true;
#else
    return xQueueReceive(s_rx_queue, c, timeout) == pdTRUE;
#endif
}

/* ---- commands -------------------------------------------------------------- */

static const char *const k_pos_name[BURN_NUM_POSITIONS] = { "rear", "backup" };

static void cmd_help(void)
{
    printf("# commands (case-insensitive, one per line, reply ends with OK or ERR):\n");
    printf("# help     list commands\n");
    printf("# status   gates, switches, pending meta, run counter\n");
    printf("# gate <door 1-4> <rear|backup> <on|off>   raw gate, no auto-off, no switch watching\n");
    printf("# abort    gate off at once (prints GATE line if a raw gate was on)\n");
    printf("OK\n");
}

/* gate <door 1-4> <rear|backup> <on|off> */
static void cmd_gate(int argc, char *argv[])
{
    int d, p;
    bool on;
    if (argc != 4 || !CLIL_parse_channel(argv[1], argv[2], &d, &p) ||
        !(CLIL_streq(argv[3], "on") || CLIL_streq(argv[3], "off"))) {
        printf("ERR usage: gate <door 1-4> <rear|backup> <on|off>\n");
        return;
    }
    on = CLIL_streq(argv[3], "on");

    if (on) {
        gatec_result_t r = BURN_gate_on(d, p);
        if (r == GATEC_OK) {
            printf("OK\n");
        } else {
            printf("ERR a gate is already on, use abort first\n");
        }
    } else {
        uint32_t ms = 0;
        gatec_result_t r = BURN_gate_off(d, p, &ms);
        if (r == GATEC_OK) {
            printf("GATE,%d,%s,off,%lu\n", d + 1, k_pos_name[p], (unsigned long)ms);
            printf("OK\n");
        } else {
            printf("ERR gate %d %s was not on (pin driven off)\n", d + 1, k_pos_name[p]);
        }
    }
}

static void cmd_abort(void)
{
    int d = 0, p = 0;
    uint32_t ms = 0;
    if (BURN_abort(&d, &p, &ms) == GATEC_OK) {
        printf("GATE,%d,%s,off,%lu\n", d + 1, k_pos_name[p], (unsigned long)ms);
        printf("OK\n");
    } else {
        printf("ERR nothing running\n");
    }
}

static void cmd_status(void)
{
    for (int d = 0; d < BURN_NUM_DOORS; d++) {
        printf("#DOOR %d %s=%s %s=%s switch=%s\n", d + 1,
               k_pos_name[0], BURN_gate_is_on(d, 0) ? "on" : "off",
               k_pos_name[1], BURN_gate_is_on(d, 1) ? "on" : "off",
               BURN_switch_released(d) ? "released" : "stowed");
    }
    printf("#META %s\n", BURN_meta_pending() ? "pending" : "none");
    printf("#RUN %lu\n", (unsigned long)BURN_run_count());
    printf("#UPTIME_US %llu\n", (unsigned long long)TCNT_get_time_us_64());
    printf("OK\n");
}

static void execute_line(char *line)
{
    char *argv[CLI_MAX_ARGS];
    int argc = CLIL_split(line, argv, CLI_MAX_ARGS);

    if (argc == 0) {
        return; /* blank line: no reply */
    }
    if (CLIL_streq(argv[0], "help")) {
        cmd_help();
    } else if (CLIL_streq(argv[0], "status")) {
        cmd_status();
    } else if (CLIL_streq(argv[0], "gate")) {
        cmd_gate(argc, argv);
    } else if (CLIL_streq(argv[0], "abort")) {
        cmd_abort();
    } else {
        printf("ERR unknown command, try help\n");
    }
}

/* ---- task ------------------------------------------------------------------ */

static void print_banner(void)
{
    printf("# burn-rig firmware (CLI skeleton), input path: %s\n",
           CLI_INPUT_WAKE_TOKEN ? "wake token" : "IRQ callback");
    printf("# type help\n");
}

static void CLI_task(void *pvParameters)
{
    (void)pvParameters;
    clil_t line;
    bool was_connected = false;

    CLIL_init(&line);

    for (;;) {
        bool connected = stdio_usb_connected();
        if (connected && !was_connected) {
            CLIL_init(&line);
            print_banner();
        }
        was_connected = connected;

        char c;
        if (!rx_next(&c, pdMS_TO_TICKS(CLI_CONNECT_POLL_MS))) {
            continue;
        }
        if (s_rx_lost) {
            s_rx_lost = false;
            CLIL_force_overflow(&line);
        }
        switch (CLIL_feed(&line, c)) {
        case CLIL_LINE:
            execute_line(line.buf);
            break;
        case CLIL_TOO_LONG:
            printf("ERR line too long\n");
            break;
        case CLIL_NONE:
        default:
            break;
        }
    }
}

void CLI_init(void)
{
#if !CLI_INPUT_WAKE_TOKEN
    s_rx_queue = xQueueCreate(CLI_RX_QUEUE_LEN, sizeof(char));
    configASSERT(s_rx_queue != NULL);
#endif
    BaseType_t ok = xTaskCreate(CLI_task, "cli", CLI_TASK_STACK_WORDS, NULL, CLI_TASK_PRIORITY, &s_task);
    configASSERT(ok == pdPASS);
    (void)ok;
    stdio_set_chars_available_callback(rx_callback, NULL);
}
