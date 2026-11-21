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
#include "report.h"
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
    printf("# status   groups per path, expanders, action, meta, run counter, BUSERR lock\n");
    printf("# status <expA|expB>   that expander's input register, doors, gates, config\n");
    printf("# i2c <expA|expB|0xNN> read <reg>   raw register read\n");
    printf("# i2c <expA|expB|0xNN> write <reg> <val>   raw register write (never both groups)\n");
    printf("# meta <R_ohm> <Vres_mV> [note...]   tags the next burn (consumed by one burn)\n");
    printf("# group <primary|backup> <expA|expB|both|gpio> <on|off>   raw group, no auto-off\n");
    printf("# burn <primary|backup> <expA|expB|both|gpio> [read <expA|expB>]   timed burn, 4 CSV rows\n");
    printf("# abort    everything off at once (GROUP line for a group, ABORT rows for a burn)\n");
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
    int ag, ar;
    pfmr_path_t ap;
    uint32_t ams, arun;
    if (PFMB_group_active(&ag, &ap, &ams)) {
        printf("#ACTION group %s %s on_ms=%lu\n", PFMR_group_name(ag), PFMR_path_name(ap),
               (unsigned long)ams);
    } else if (PFMB_burn_running(&ag, &ap, &ar, &arun, &ams)) {
        printf("#ACTION burn run=%lu %s %s read=%s on_ms=%lu\n", (unsigned long)arun,
               PFMR_group_name(ag), PFMR_path_name(ap), PFMR_exp_name(ar), (unsigned long)ams);
    } else {
        printf("#ACTION idle\n");
    }
    printf("#META %s\n", PFMB_meta_pending() ? "pending" : "none");
    printf("#RUN %lu\n", (unsigned long)PFMB_run_count());
    if (PFMB_locked() && answered[0] && answered[1]) {
        PFMB_clear_lock();
        printf("#LOCK cleared (both expanders answer)\n");
    } else {
        printf("#LOCK %s\n", PFMB_locked() ? "BUSERR (both expanders must answer)" : "none");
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

    /* Polarity of an expander: not while a group or burn is on (it would invert the doors). */
    if (exp >= 0 && reg == PFMR_REG_POLARITY &&
        PFMR_check_raw_write(reg, val, 0, 0, 0, PFMB_action_active()) != PFMR_RAW_OK) {
        printf("ERR a group or burn is on, use abort first\n");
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

/* meta <R_ohm> <Vres_mV> [note...]; argv[3] is the whole note (see execute_line). */
static void cmd_meta(int argc, char *argv[])
{
    double r_ohm, v_mV;
    if (argc < 3 || !RPT_parse_number(argv[1], &r_ohm) || !RPT_parse_number(argv[2], &v_mV) ||
        r_ohm <= 0.0 || v_mV < 0.0) {
        printf("ERR usage: meta <R_ohm > 0> <Vres_mV >= 0> [note...]\n");
        return;
    }
    PFMB_meta_set(r_ohm, v_mV, argc >= 4 ? argv[3] : "");
    printf("OK\n");
}

/* burn <primary|backup> <expA|expB|both|gpio> [read <expA|expB>]: returns at once, the 4 CSV
 * rows come when the burn ends. */
static void cmd_burn(int argc, char *argv[])
{
    int g, read_exp;
    pfmr_path_t p;
    bool ok = (argc == 3 || argc == 5) && PFMR_parse_group(argv[1], &g) &&
              PFMR_parse_path(argv[2], &p);
    if (ok) {
        read_exp = p == PFMR_PATH_EXPB ? 1 : 0;     /* expB reads expB; expA, both, gpio read expA */
        if (argc == 5) {
            ok = CLIL_streq(argv[3], "read") && PFMR_parse_exp(argv[4], &read_exp);
        }
    }
    if (!ok) {
        printf("ERR usage: burn <primary|backup> <expA|expB|both|gpio> [read <expA|expB>]\n");
        return;
    }
    int bad = 0;
    switch (PFMB_burn_start(g, p, read_exp, &bad)) {
    case PFMB_OK:
        printf("OK\n");
        break;
    case PFMB_NO_META:
        printf("ERR no meta, give meta <R_ohm> <Vres_mV> first\n");
        break;
    case PFMB_ALL_RELEASED:
        printf("ERR all doors read released on %s, nothing to burn\n", PFMR_exp_name(read_exp));
        break;
    case PFMB_GROUP_SEEN:
        printf("ERR a group already reads on, see status, use abort\n");
        break;
    case PFMB_LOCKED:
        printf("ERR BUSERR lock, run status (both expanders must answer)\n");
        break;
    case PFMB_NOT_CONFIGURED:
        printf("ERR %s not configured (read-back does not match)\n", PFMR_exp_name(bad));
        break;
    case PFMB_NO_ANSWER:
        printf("ERR %s not responding, nothing on\n", PFMR_exp_name(bad));
        break;
    case PFMB_BUSY:
    default:
        printf("ERR a group or burn is on, use abort first\n");
        break;
    }
}

static void cmd_abort(void)
{
    int g = 0;
    pfmr_path_t p = PFMR_PATH_GPIO;
    uint32_t ms = 0;
    bool was_burn = false, off_ok = true;
    if (PFMB_abort(&g, &p, &ms, &was_burn, &off_ok) == PFMB_OK && !was_burn) {
        /* a burn is reported by its ABORT rows instead, printed by the burn task */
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
    char orig[CLIL_MAX_LINE];
    memcpy(orig, line, sizeof orig);        /* split below is destructive */
    int argc = CLIL_split(line, argv, CLI_MAX_ARGS);

    if (argc == 0) {
        return; /* blank line: no reply */
    }
    if (PFMB_locked() && !CLIL_streq(argv[0], "help") && !CLIL_streq(argv[0], "status") &&
        !CLIL_streq(argv[0], "abort")) {
        printf("ERR BUSERR lock, run status (both expanders must answer)\n");
        return;
    }
    if (CLIL_streq(argv[0], "meta")) {
        /* The last argument must be the whole free-text note, inner spaces kept. */
        argc = CLIL_split(orig, argv, 4);
        cmd_meta(argc, argv);
        return;
    }
    if (CLIL_streq(argv[0], "help")) {
        cmd_help();
    } else if (CLIL_streq(argv[0], "status")) {
        cmd_status(argc, argv);
    } else if (CLIL_streq(argv[0], "i2c")) {
        cmd_i2c(argc, argv);
    } else if (CLIL_streq(argv[0], "group")) {
        cmd_group(argc, argv);
    } else if (CLIL_streq(argv[0], "burn")) {
        cmd_burn(argc, argv);
    } else if (CLIL_streq(argv[0], "abort")) {
        cmd_abort();
    } else {
        printf("ERR unknown command, try help\n");
    }
}

/* ---- task ------------------------------------------------------------------ */

/* The banner comes with every USB connection. The CSV header comes only with the first one
 * after a boot, so a log that spans several connections has a single header and can be
 * pasted into a spreadsheet as is. */
static void print_banner(bool with_header)
{
    printf("# PFM release-board firmware, input path: %s\n",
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
