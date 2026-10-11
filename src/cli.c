#include "cli.h"

#include <stdio.h>
#include <string.h>
#include "pico/stdlib.h"
#include "pico/stdio_usb.h"
#include "FreeRTOS.h"
#include "task.h"
#include "queue.h"

#include "burn.h"
#include "cli_line.h"
#include "deploy.h"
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

static void cmd_help(void)
{
    printf("# commands (case-insensitive, one per line, reply ends with OK or ERR):\n");
    printf("# help     list commands\n");
    printf("# status   gates, switches, pending meta, run counter\n");
    printf("# meta <I_mA> <Vres_mV> [note...]   tags the next burn (consumed by one burn)\n");
    printf("# burn <door 1-4> <rear|backup>   gate on until the switch releases, then one CSV line\n");
    printf("# gate <door 1-4> <rear|backup> <on|off>   raw gate, no auto-off, no switch watching\n");
    printf("# deploy <ok|fail> [note...]   log whether the antenna deployed after the last finished burn\n");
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
            printf("GATE,%d,%s,off,%lu\n", d + 1, RPT_pos_name(p), (unsigned long)ms);
            printf("OK\n");
        } else if (r == GATEC_BUSY) {
            printf("ERR a burn is running, use abort\n");
        } else {
            printf("ERR gate %d %s was not on (pin driven off)\n", d + 1, RPT_pos_name(p));
        }
    }
}

/* meta <I_mA> <Vres_mV> [note...]; argv[3] is the whole note (see execute_line). */
static void cmd_meta(int argc, char *argv[])
{
    double i_mA, v_mV;
    if (argc < 3 || !RPT_parse_number(argv[1], &i_mA) || !RPT_parse_number(argv[2], &v_mV)) {
        printf("ERR usage: meta <I_mA> <Vres_mV> [note...]\n");
        return;
    }
    BURN_meta_set(i_mA, v_mV, argc >= 4 ? argv[3] : "");
    printf("OK\n");
}

/* deploy <ok|fail> [note...]; argv[2] is the whole note (see execute_line). Logs against the
 * last finished burn; may be repeated, each call adds a line. */
static void cmd_deploy(int argc, char *argv[])
{
    bool ok;
    if (argc >= 2 && CLIL_streq(argv[1], "ok")) {
        ok = true;
    } else if (argc >= 2 && CLIL_streq(argv[1], "fail")) {
        ok = false;
    } else {
        printf("ERR usage: deploy <ok|fail> [note...]\n");
        return;
    }
    uint32_t run = BURN_last_finished_run();
    if (run == 0) {
        printf("ERR no burn has finished yet\n");
        return;
    }
    char note[CLIL_MAX_LINE];
    (void)RPT_sanitise_note(note, sizeof note, argc >= 3 ? argv[2] : "");
    char line[CLIL_MAX_LINE + 32];
    DEP_format_line(line, sizeof line, run, ok, note);
    printf("%s\n", line);
    printf("OK\n");
}

/* burn <door 1-4> <rear|backup>: returns at once, the CSV line comes when the burn ends. */
static void cmd_burn(int argc, char *argv[])
{
    int d, p;
    if (argc != 3 || !CLIL_parse_channel(argv[1], argv[2], &d, &p)) {
        printf("ERR usage: burn <door 1-4> <rear|backup>\n");
        return;
    }
    switch (BURN_start(d, p)) {
    case BURN_START_OK:
        printf("OK\n");
        break;
    case BURN_START_NO_META:
        printf("ERR no meta, give meta <I_mA> <Vres_mV> first\n");
        break;
    case BURN_START_SWITCH_RELEASED:
        printf("ERR door %d switch already reads released, nothing to burn\n", d + 1);
        break;
    case BURN_START_BUSY:
    default:
        printf("ERR a gate is on or a burn is running, use abort first\n");
        break;
    }
}

static void cmd_abort(void)
{
    int d = 0, p = 0;
    uint32_t ms = 0;
    bool was_burn = false;
    if (BURN_abort(&d, &p, &ms, &was_burn) == GATEC_OK) {
        if (!was_burn) {        /* a burn is reported by its ABORT CSV line instead */
            printf("GATE,%d,%s,off,%lu\n", d + 1, RPT_pos_name(p), (unsigned long)ms);
        }
        printf("OK\n");
    } else {
        printf("ERR nothing running\n");
    }
}

static void cmd_status(void)
{
    for (int d = 0; d < BURN_NUM_DOORS; d++) {
        printf("#DOOR %d %s=%s %s=%s switch=%s\n", d + 1,
               RPT_pos_name(0), BURN_gate_is_on(d, 0) ? "on" : "off",
               RPT_pos_name(1), BURN_gate_is_on(d, 1) ? "on" : "off",
               BURN_switch_released(d) ? "released" : "stowed");
    }
    int bd = 0, bp = 0;
    if (BURN_running(&bd, &bp)) {
        printf("#BURN running door=%d res=%s\n", bd + 1, RPT_pos_name(bp));
    } else {
        printf("#BURN idle\n");
    }
    printf("#META %s\n", BURN_meta_pending() ? "pending" : "none");
    printf("#RUN %lu\n", (unsigned long)BURN_run_count());
    printf("#UPTIME_US %llu\n", (unsigned long long)TCNT_get_time_us_64());
    printf("OK\n");
}

static void execute_line(char *line)
{
    char *argv[CLI_MAX_ARGS];
    char orig[CLIL_MAX_LINE];
    memcpy(orig, line, sizeof orig);        /* split below is destructive */
    int argc = CLIL_split(line, argv, CLI_MAX_ARGS);

    if (argc == 0) {
        return; /* blank line: no reply */
    }
    if (CLIL_streq(argv[0], "meta")) {
        /* The last argument must be the whole free-text note, inner spaces kept. */
        argc = CLIL_split(orig, argv, 4);
        cmd_meta(argc, argv);
        return;
    }
    if (CLIL_streq(argv[0], "deploy")) {
        argc = CLIL_split(orig, argv, 3);   /* same for the deploy note */
        cmd_deploy(argc, argv);
        return;
    }
    if (CLIL_streq(argv[0], "help")) {
        cmd_help();
    } else if (CLIL_streq(argv[0], "status")) {
        cmd_status();
    } else if (CLIL_streq(argv[0], "burn")) {
        cmd_burn(argc, argv);
    } else if (CLIL_streq(argv[0], "gate")) {
        cmd_gate(argc, argv);
    } else if (CLIL_streq(argv[0], "abort")) {
        cmd_abort();
    } else {
        printf("ERR unknown command, try help\n");
    }
}

/* ---- task ------------------------------------------------------------------ */

/* The banner comes with every USB connection. The CSV header comes only with the first one
 * after a boot (plan: "prints the # banner and the CSV header once"), so a log that spans
 * several connections has a single header and can be pasted into a spreadsheet as is. */
static void print_banner(bool with_header)
{
    printf("# burn-rig firmware, input path: %s\n",
           CLI_INPUT_WAKE_TOKEN ? "wake token" : "IRQ callback");
    printf("# type help\n");
    if (with_header) {
        printf("%s\n", RPT_HEADER);
    }
}

static void CLI_task(void *pvParameters)
{
    (void)pvParameters;
    clil_t line;
    bool was_connected = false;
    bool header_printed = false;    /* once per boot */

    CLIL_init(&line);

    for (;;) {
        bool connected = stdio_usb_connected();
        if (connected && !was_connected) {
            CLIL_init(&line);
            print_banner(!header_printed);
            header_printed = true;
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
