#include "cli.h"

#include <stdio.h>
#include <string.h>
#include "pico/stdlib.h"
#include "pico/stdio_usb.h"
#include "FreeRTOS.h"
#include "task.h"
#include "queue.h"

#include "cli_line.h"
#include "pfm_burn.h"
#include "pfm_exp.h"
#include "pfm_rules.h"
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
    printf("# status   groups per path, expanders answering, uptime\n");
    printf("# status <expA|expB>   that expander's input register, doors, gates, config\n");
    printf("# i2c <expA|expB|0xNN> read <reg>   raw register read\n");
    printf("# i2c <expA|expB|0xNN> write <reg> <val>   raw register write (never both groups)\n");
    printf("# group <primary|backup> <expA|expB|both|gpio> <on|off>   raw group, no auto-off\n");
    printf("# abort    everything off at once (prints GROUP line if a group was on)\n");
    printf("OK\n");
}

static void cmd_status_all(void)
{
    bool answered[PFMR_NUM_EXP];
    unsigned seen[PFMR_NUM_EXP];
    (void)PFMB_seen_groups(answered, seen);
    for (int g = 0; g < PFMR_NUM_GROUPS; g++) {
        printf("#GROUP %s gpio=%s", PFMR_group_name(g), PFMB_gpio_is_on(g) ? "on" : "off");
        for (int e = 0; e < PFMR_NUM_EXP; e++) {
            printf(" %s=%s", PFMR_exp_name(e),
                   !answered[e] ? "?" : ((seen[e] >> g) & 1u ? "on" : "off"));
        }
        printf("\n");
    }
    for (int e = 0; e < PFMR_NUM_EXP; e++) {
        printf("#EXP %s 0x%02X %s\n", PFMR_exp_name(e), PFMR_exp_addr(e),
               answered[e] ? "answers" : "no answer");
    }
    int ag;
    pfmr_path_t ap;
    uint32_t ams;
    if (PFMB_group_active(&ag, &ap, &ams)) {
        printf("#ACTION group %s %s on_ms=%lu\n", PFMR_group_name(ag), PFMR_path_name(ap),
               (unsigned long)ams);
    } else {
        printf("#ACTION idle\n");
    }
    printf("#UPTIME_US %llu\n", (unsigned long long)TCNT_get_time_us_64());
    printf("OK\n");
}

/* Read-only: shows the expander as it is, also when it is not configured. */
static void cmd_status_exp(int exp)
{
    uint8_t addr = PFMR_exp_addr(exp);
    uint8_t in = 0, cfg = 0, out = 0;
    if (PFMX_read(addr, PFMR_REG_INPUT, &in) != PFMX_OK ||
        PFMX_read(addr, PFMR_REG_CONFIG, &cfg) != PFMX_OK ||
        PFMX_read(addr, PFMR_REG_OUTPUT, &out) != PFMX_OK) {
        printf("ERR %s (0x%02X) not responding\n", PFMR_exp_name(exp), addr);
        return;
    }
    printf("#EXP %s 0x%02X input=0x%02X output=0x%02X config=0x%02X %s\n",
           PFMR_exp_name(exp), addr, in, out, cfg,
           cfg == PFMR_CONFIG_VALUE ? "configured" : "not configured");
    for (int d = 0; d < PFMR_NUM_DOORS; d++) {
        printf("#DOOR %d %s\n", d + 1, PFMR_door_released(in, d) ? "released" : "stowed");
    }
    for (int g = 0; g < PFMR_NUM_GROUPS; g++) {
        printf("#GATE %s %s\n", PFMR_group_name(g), PFMR_input_gate_on(in, g) ? "on" : "off");
    }
    printf("OK\n");
}

/* status [expA|expB] */
static void cmd_status(int argc, char *argv[])
{
    int exp;
    if (argc == 1) {
        cmd_status_all();
    } else if (argc == 2 && PFMR_parse_exp(argv[1], &exp)) {
        cmd_status_exp(exp);
    } else {
        printf("ERR usage: status [expA|expB]\n");
    }
}

/* i2c <expA|expB|0xNN> read <reg> | i2c <expA|expB|0xNN> write <reg> <val> */
static void cmd_i2c(int argc, char *argv[])
{
    uint8_t addr, reg, val;
    int exp;
    bool is_read = argc == 4 && CLIL_streq(argv[2], "read");
    bool is_write = argc == 5 && CLIL_streq(argv[2], "write");
    if (!(is_read || is_write) || !PFMR_parse_addr(argv[1], &addr, &exp) ||
        !PFMR_parse_byte(argv[3], &reg) || (is_write && !PFMR_parse_byte(argv[4], &val))) {
        printf("ERR usage: i2c <expA|expB|0xNN> read <reg> | write <reg> <val>\n");
        return;
    }

    if (is_read) {
        if (PFMX_read(addr, reg, &val) != PFMX_OK) {
            printf("ERR 0x%02X not responding\n", addr);
            return;
        }
        printf("#I2C 0x%02X 0x%02X 0x%02X\n", addr, reg, val);
        printf("OK\n");
        return;
    }

    /* Writes to the gate registers of an expander: never both groups, counting every path. */
    unsigned after = 0;
    if (exp >= 0 && (reg == PFMR_REG_OUTPUT || reg == PFMR_REG_CONFIG)) {
        uint8_t cur_out, cur_cfg;
        if (PFMX_read(addr, PFMR_REG_OUTPUT, &cur_out) != PFMX_OK ||
            PFMX_read(addr, PFMR_REG_CONFIG, &cur_cfg) != PFMX_OK) {
            printf("ERR %s not responding\n", PFMR_exp_name(exp));
            return;
        }
        /* Everything except this expander; one that does not answer counts as off. */
        unsigned per_exp[PFMR_NUM_EXP];
        (void)PFMB_seen_groups(NULL, per_exp);
        unsigned other = per_exp[1 - exp];
        for (int g = 0; g < PFMR_NUM_GROUPS; g++) {
            if (PFMB_gpio_is_on(g)) {
                other |= 1u << g;
            }
        }
        switch (PFMR_check_raw_write(reg, val, cur_out, cur_cfg, other, PFMB_action_active())) {
        case PFMR_RAW_OK:
            break;
        case PFMR_RAW_BUSY:
            printf("ERR a group or burn is on, use abort first\n");
            return;
        case PFMR_RAW_BOTH_GROUPS:
        default:
            printf("ERR refused: both groups would be on\n");
            return;
        }
        after = PFMR_driven_groups(reg == PFMR_REG_OUTPUT ? val : cur_out,
                                   reg == PFMR_REG_CONFIG ? val : cur_cfg) | other;
    }
    if (PFMX_write(addr, reg, val) != PFMX_OK) {
        printf("ERR 0x%02X not responding\n", addr);
        return;
    }
    if (exp >= 0 && (reg == PFMR_REG_OUTPUT || reg == PFMR_REG_CONFIG)) {
        PFMB_set_led(after != 0);
    }
    printf("OK\n");
}

static void print_off_warning(void)
{
    printf("# WARN an off write was not acknowledged: check status, power-cycle the board if a group stays on\n");
}

/* group <primary|backup> <expA|expB|both|gpio> <on|off> */
static void cmd_group(int argc, char *argv[])
{
    int g;
    pfmr_path_t p;
    if (argc != 4 || !PFMR_parse_group(argv[1], &g) || !PFMR_parse_path(argv[2], &p) ||
        !(CLIL_streq(argv[3], "on") || CLIL_streq(argv[3], "off"))) {
        printf("ERR usage: group <primary|backup> <expA|expB|both|gpio> <on|off>\n");
        return;
    }
    int bad = 0;
    if (CLIL_streq(argv[3], "on")) {
        switch (PFMB_group_on(g, p, &bad)) {
        case PFMB_OK:
            printf("OK\n");
            break;
        case PFMB_BUSY:
            printf("ERR a group or burn is on, use abort first\n");
            break;
        case PFMB_GROUP_SEEN:
            printf("ERR a group already reads on, see status, use abort\n");
            break;
        case PFMB_NOT_CONFIGURED:
            printf("ERR %s not configured (read-back does not match)\n", PFMR_exp_name(bad));
            break;
        case PFMB_NO_ANSWER:
        default:
            printf("ERR %s not responding, nothing on\n", PFMR_exp_name(bad));
            break;
        }
        return;
    }
    uint32_t ms = 0;
    pfmb_result_t r = PFMB_group_off(g, p, &ms, &bad);
    switch (r) {
    case PFMB_OK:
    case PFMB_OFF_UNCONFIRMED:
        printf("GROUP,%s,%s,off,%lu\n", PFMR_group_name(g), PFMR_path_name(p), (unsigned long)ms);
        if (r == PFMB_OFF_UNCONFIRMED) {
            print_off_warning();
        }
        break;
    case PFMB_BUSY:
        printf("ERR a burn is running, use abort\n");
        return;
    case PFMB_NOT_ON:
    default:
        printf("ERR group %s %s was not on (everything driven off)\n", PFMR_group_name(g),
               PFMR_path_name(p));
        return;
    }
    printf("OK\n");
}

static void cmd_abort(void)
{
    int g = 0;
    pfmr_path_t p = PFMR_PATH_GPIO;
    uint32_t ms = 0;
    bool off_ok = true;
    if (PFMB_abort(&g, &p, &ms, &off_ok) == PFMB_OK) {
        printf("GROUP,%s,%s,off,%lu\n", PFMR_group_name(g), PFMR_path_name(p), (unsigned long)ms);
    }
    if (!off_ok) {
        print_off_warning();
    }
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
        cmd_status(argc, argv);
    } else if (CLIL_streq(argv[0], "i2c")) {
        cmd_i2c(argc, argv);
    } else if (CLIL_streq(argv[0], "group")) {
        cmd_group(argc, argv);
    } else if (CLIL_streq(argv[0], "abort")) {
        cmd_abort();
    } else {
        printf("ERR unknown command, try help\n");
    }
}

/* ---- task ------------------------------------------------------------------ */

/* The banner comes with every USB connection. (The CSV header, printed once per boot, comes
 * with the burn in slice 3.) */
static void print_banner(void)
{
    printf("# PFM release-board firmware, input path: %s\n",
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
