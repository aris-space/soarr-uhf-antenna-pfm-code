#include "pfm_burn.h"

#include <stdio.h>
#include <string.h>
#include "pico/stdlib.h"
#include "hardware/gpio.h"
#include "FreeRTOS.h"
#include "task.h"
#include "semphr.h"
#include "pfm_exp.h"
#include "pins.h"
#include "report.h"
#include "tickCount.h"

#define BURN_TASK_STACK_WORDS   (1024)
#define BURN_TASK_PRIORITY      (tskIDLE_PRIORITY + 2)  /* above the CLI task */
#define ROW_MAX                 (256)

_Static_assert(sizeof PINS_GPIO_GROUP / sizeof PINS_GPIO_GROUP[0] == PFMR_NUM_GROUPS,
               "group count: lib/pins.h vs pfm_rules.h");

typedef enum {
    ACT_NONE,
    ACT_GROUP,      /* raw `group ... on` */
    ACT_BURN        /* `burn`, until the burn task has printed its rows */
} act_kind_t;

/* The one group action that is on. Under s_mutex. */
typedef struct {
    act_kind_t  kind;
    int         group;
    pfmr_path_t path;
    uint64_t    t0_us;
    /* burn only */
    int         read_exp;
    uint32_t    run;
    uint8_t     input_at_start;
    rpt_meta_t  meta;           /* the meta this burn consumed */
    bool        aborted;        /* `abort` switched it off; the task prints ABORT rows */
    uint64_t    t_abort_us;
} action_t;

/* Guards s_act, s_meta, s_meta_valid, s_run_count, s_locked and the gate writes that go with
 * them. PFMB_all_off() never takes it (it must work from hooks). Never held across a printf.
 * Lock order: s_mutex, then the bus mutex inside pfm_exp. */
static SemaphoreHandle_t s_mutex;
static action_t s_act;
static rpt_meta_t s_meta;
static bool s_meta_valid;
static uint32_t s_run_count;
static bool s_locked;           /* BUSERR lock */
static TaskHandle_t s_task;

static void lock(void)
{
    (void)xSemaphoreTake(s_mutex, portMAX_DELAY);
}

static void unlock(void)
{
    (void)xSemaphoreGive(s_mutex);
}

static uint32_t ms_since(uint64_t t0_us)
{
    return RPT_ms_from_us(TCNT_get_time_us_64() - t0_us);
}

/* ---- gates ------------------------------------------------------------------- */

void PFMB_all_off(void)
{
    for (int g = 0; g < PFMR_NUM_GROUPS; g++) {
        gpio_put(PINS_GPIO_GROUP[g], PINS_GPIO_OFF_LEVEL);
    }
    gpio_put(PINS_LED, 0);
    PFMX_all_off_unlocked();
}

/* Both groups off on every path, with the bus lock. Returns false if an expander the path
 * `used` drives did not acknowledge (*bad_exp set); the other expander may simply be absent. */
static bool off_everywhere(pfmr_path_t used, bool any_used, int *bad_exp)
{
    bool ok = true;
    for (int g = 0; g < PFMR_NUM_GROUPS; g++) {
        gpio_put(PINS_GPIO_GROUP[g], PINS_GPIO_OFF_LEVEL);
    }
    for (int e = 0; e < PFMR_NUM_EXP; e++) {
        if (PFMX_write(PFMR_exp_addr(e), PFMR_REG_OUTPUT, PFMR_OUTPUT_OFF) != PFMX_OK &&
            any_used && PFMR_path_uses_exp(used, e)) {
            ok = false;
            if (bad_exp != NULL) {
                *bad_exp = e;
            }
        }
    }
    gpio_put(PINS_LED, 0);
    return ok;
}

/* Configure every expander in need[] (true = needed). */
static pfmb_result_t configure(const bool need[PFMR_NUM_EXP], int *bad_exp)
{
    for (int e = 0; e < PFMR_NUM_EXP; e++) {
        if (!need[e]) {
            continue;
        }
        pfmx_result_t r = PFMX_ensure_configured(e);
        if (r != PFMX_OK) {
            *bad_exp = e;
            return r == PFMX_NO_ANSWER ? PFMB_NO_ANSWER : PFMB_NOT_CONFIGURED;
        }
    }
    return PFMB_OK;
}

/* Drive group on over path. Under s_mutex. Returns t0 (right after the last write) or 0 if
 * an expander write failed (then everything is off again, *bad_exp set). */
static uint64_t gate_on(int group, pfmr_path_t path, int *bad_exp)
{
    if (path == PFMR_PATH_GPIO) {
        gpio_put(PINS_GPIO_GROUP[group], PINS_GPIO_ON_LEVEL);
    } else {
        uint8_t on_val = PFMR_output_for_group(group);
        for (int e = 0; e < PFMR_NUM_EXP; e++) {
            if (PFMR_path_uses_exp(path, e) &&
                PFMX_write(PFMR_exp_addr(e), PFMR_REG_OUTPUT, on_val) != PFMX_OK) {
                (void)off_everywhere(path, false, NULL);
                *bad_exp = e;
                return 0;
            }
        }
    }
    uint64_t t0 = TCNT_get_time_us_64();
    gpio_put(PINS_LED, 1);
    return t0 != 0 ? t0 : 1;
}

bool PFMB_gpio_is_on(int group)
{
    if (group < 0 || group >= PFMR_NUM_GROUPS) {
        return false;
    }
    return gpio_get_out_level(PINS_GPIO_GROUP[group]) == PINS_GPIO_ON_LEVEL;
}

unsigned PFMB_seen_groups(bool answered[PFMR_NUM_EXP], unsigned exp_groups[PFMR_NUM_EXP])
{
    unsigned m = 0;
    for (int g = 0; g < PFMR_NUM_GROUPS; g++) {
        if (PFMB_gpio_is_on(g)) {
            m |= 1u << g;
        }
    }
    for (int e = 0; e < PFMR_NUM_EXP; e++) {
        uint8_t in = 0;
        bool ok = PFMX_read(PFMR_exp_addr(e), PFMR_REG_INPUT, &in) == PFMX_OK;
        unsigned seen = ok ? PFMR_input_groups(in) : 0;
        if (answered != NULL) {
            answered[e] = ok;
        }
        if (exp_groups != NULL) {
            exp_groups[e] = seen;
        }
        m |= seen;
    }
    return m;
}

void PFMB_set_led(bool on)
{
    gpio_put(PINS_LED, on ? 1 : 0);
}

bool PFMB_action_active(void)
{
    lock();
    bool a = s_act.kind != ACT_NONE;
    unlock();
    return a;
}

/* ---- lock -------------------------------------------------------------------- */

bool PFMB_locked(void)
{
    lock();
    bool l = s_locked;
    unlock();
    return l;
}

void PFMB_clear_lock(void)
{
    lock();
    s_locked = false;
    unlock();
}

/* ---- `group` ------------------------------------------------------------------ */

pfmb_result_t PFMB_group_on(int group, pfmr_path_t path, int *bad_exp)
{
    if (group < 0 || group >= PFMR_NUM_GROUPS) {
        return PFMB_BUSY;   /* not reachable from the CLI (parsed before) */
    }
    lock();
    if (s_locked) {
        unlock();
        return PFMB_LOCKED;
    }
    if (s_act.kind != ACT_NONE) {
        unlock();
        return PFMB_BUSY;
    }
    bool need[PFMR_NUM_EXP];
    for (int e = 0; e < PFMR_NUM_EXP; e++) {
        need[e] = PFMR_path_uses_exp(path, e);
    }
    pfmb_result_t r = configure(need, bad_exp);
    if (r != PFMB_OK) {
        unlock();
        return r;
    }
    if (PFMR_check_group_on(false, PFMB_seen_groups(NULL, NULL)) != PFMR_ON_OK) {
        unlock();
        return PFMB_GROUP_SEEN;
    }
    uint64_t t0 = gate_on(group, path, bad_exp);
    if (t0 == 0) {
        unlock();
        return PFMB_NO_ANSWER;
    }
    s_act.kind = ACT_GROUP;
    s_act.group = group;
    s_act.path = path;
    s_act.t0_us = t0;
    unlock();
    return PFMB_OK;
}

pfmb_result_t PFMB_group_off(int group, pfmr_path_t path, uint32_t *elapsed_ms, int *bad_exp)
{
    lock();
    if (s_act.kind == ACT_BURN) {
        unlock();
        return PFMB_BUSY;   /* only `abort` ends a burn */
    }
    bool match = s_act.kind == ACT_GROUP && s_act.group == group && s_act.path == path;
    bool off_ok = off_everywhere(path, match, bad_exp);
    pfmb_result_t r = PFMB_NOT_ON;
    if (match) {
        *elapsed_ms = ms_since(s_act.t0_us);
        s_act.kind = ACT_NONE;
        r = off_ok ? PFMB_OK : PFMB_OFF_UNCONFIRMED;
    }
    unlock();
    return r;
}

bool PFMB_group_active(int *group, pfmr_path_t *path, uint32_t *elapsed_ms)
{
    lock();
    bool a = s_act.kind == ACT_GROUP;
    if (a) {
        if (group != NULL) {
            *group = s_act.group;
        }
        if (path != NULL) {
            *path = s_act.path;
        }
        if (elapsed_ms != NULL) {
            *elapsed_ms = ms_since(s_act.t0_us);
        }
    }
    unlock();
    return a;
}

/* ---- `meta` and `burn` ------------------------------------------------------------ */

void PFMB_meta_set(double R_ohm, double Vres_mV, const char *note)
{
    lock();
    s_meta.R_ohm = R_ohm;
    s_meta.Vres_mV = Vres_mV;
    (void)RPT_sanitise_note(s_meta.note, sizeof s_meta.note, note);
    s_meta_valid = true;
    unlock();
}

bool PFMB_meta_pending(void)
{
    lock();
    bool m = s_meta_valid;
    unlock();
    return m;
}

uint32_t PFMB_run_count(void)
{
    lock();
    uint32_t n = s_run_count;
    unlock();
    return n;
}

static pfmb_result_t from_burn_check(pfmr_burn_t c)
{
    switch (c) {
    case PFMR_BURN_OK:           return PFMB_OK;
    case PFMR_BURN_LOCKED:       return PFMB_LOCKED;
    case PFMR_BURN_BUSY:         return PFMB_BUSY;
    case PFMR_BURN_NO_META:      return PFMB_NO_META;
    case PFMR_BURN_GROUP_SEEN:   return PFMB_GROUP_SEEN;
    case PFMR_BURN_ALL_RELEASED:
    default:                     return PFMB_ALL_RELEASED;
    }
}

pfmb_result_t PFMB_burn_start(int group, pfmr_path_t path, int read_exp, int *bad_exp)
{
    if (group < 0 || group >= PFMR_NUM_GROUPS || read_exp < 0 || read_exp >= PFMR_NUM_EXP) {
        return PFMB_BUSY;   /* not reachable from the CLI (parsed before) */
    }
    lock();
    /* The reasons that need no bus first (a door state that cannot fail them). */
    pfmb_result_t r = from_burn_check(
        PFMR_check_burn_start(s_locked, s_act.kind != ACT_NONE, s_meta_valid, 0, 0x0Fu));
    if (r != PFMB_OK) {
        unlock();
        return r;
    }
    bool need[PFMR_NUM_EXP];
    for (int e = 0; e < PFMR_NUM_EXP; e++) {
        need[e] = PFMR_path_uses_exp(path, e) || e == read_exp;
    }
    r = configure(need, bad_exp);
    if (r != PFMB_OK) {
        unlock();
        return r;
    }
    unsigned seen = PFMB_seen_groups(NULL, NULL);
    uint8_t input = 0;
    if (PFMX_read(PFMR_exp_addr(read_exp), PFMR_REG_INPUT, &input) != PFMX_OK) {
        unlock();
        *bad_exp = read_exp;
        return PFMB_NO_ANSWER;
    }
    r = from_burn_check(PFMR_check_burn_start(false, false, true, seen, input));
    if (r != PFMB_OK) {
        unlock();
        return r;
    }

    uint64_t t0 = gate_on(group, path, bad_exp);
    if (t0 == 0) {
        unlock();
        return PFMB_NO_ANSWER;
    }
    s_act.kind = ACT_BURN;
    s_act.group = group;
    s_act.path = path;
    s_act.t0_us = t0;
    s_act.read_exp = read_exp;
    s_act.run = ++s_run_count;
    s_act.input_at_start = input;
    s_act.meta = s_meta;
    s_act.aborted = false;
    s_act.t_abort_us = 0;
    s_meta_valid = false;
    unlock();
    xTaskNotifyGive(s_task);
    return PFMB_OK;
}

bool PFMB_burn_running(int *group, pfmr_path_t *path, int *read_exp, uint32_t *run,
                       uint32_t *elapsed_ms)
{
    lock();
    bool a = s_act.kind == ACT_BURN;
    if (a) {
        if (group != NULL) {
            *group = s_act.group;
        }
        if (path != NULL) {
            *path = s_act.path;
        }
        if (read_exp != NULL) {
            *read_exp = s_act.read_exp;
        }
        if (run != NULL) {
            *run = s_act.run;
        }
        if (elapsed_ms != NULL) {
            *elapsed_ms = ms_since(s_act.t0_us);
        }
    }
    unlock();
    return a;
}

/* ---- `abort` ------------------------------------------------------------------ */

pfmb_result_t PFMB_abort(int *group, pfmr_path_t *path, uint32_t *elapsed_ms, bool *was_burn,
                         bool *off_ok)
{
    lock();
    act_kind_t kind = s_act.kind;
    bool used = kind != ACT_NONE;
    *off_ok = off_everywhere(s_act.path, used, NULL);
    uint64_t now = TCNT_get_time_us_64();
    *was_burn = kind == ACT_BURN;
    pfmb_result_t r = PFMB_NOT_ON;
    if (kind == ACT_GROUP) {
        *group = s_act.group;
        *path = s_act.path;
        *elapsed_ms = RPT_ms_from_us(now - s_act.t0_us);
        s_act.kind = ACT_NONE;
        r = PFMB_OK;
    } else if (kind == ACT_BURN) {
        if (!s_act.aborted) {       /* a second abort keeps the first time */
            s_act.aborted = true;
            s_act.t_abort_us = now;
        }
        r = PFMB_OK;                /* the burn task prints the rows and ends the action */
    }
    unlock();
    return r;
}

/* ---- burn task ------------------------------------------------------------------ */

static void print_rows(const action_t *a, const pfmr_doors_t *doors, rpt_outcome_t end,
                       uint64_t t_end_us)
{
    const rpt_burn_t names = { a->run, PFMR_group_name(a->group), PFMR_path_name(a->path),
                               PFMR_exp_name(a->read_exp) };
    char row[ROW_MAX];
    for (int d = 0; d < PFMR_NUM_DOORS; d++) {
        unsigned bit = 1u << d;
        rpt_outcome_t o;
        uint64_t t;
        if ((doors->watched & bit) == 0) {
            o = RPT_SKIP;
            t = 0;
        } else if ((doors->done & bit) != 0) {
            o = RPT_CUT;
            t = doors->t_cut_us[d];
        } else {
            o = end;
            t = t_end_us >= a->t0_us ? t_end_us - a->t0_us : 0;
        }
        (void)RPT_format_row(row, sizeof row, &names, d, &a->meta, t, o);
        printf("%s\n", row);
    }
}

static void burn_task(void *pvParameters)
{
    (void)pvParameters;
    for (;;) {
        (void)ulTaskNotifyTake(pdTRUE, portMAX_DELAY);

        action_t a;
        lock();
        a = s_act;
        unlock();
        if (a.kind != ACT_BURN) {
            continue;
        }
        pfmr_doors_t doors;
        PFMR_doors_start(&doors, a.input_at_start, a.t0_us);
        uint8_t addr = PFMR_exp_addr(a.read_exp);

        rpt_outcome_t end = RPT_CUT;
        uint64_t t_end = 0;
        TickType_t wake = xTaskGetTickCount();
        for (;;) {
            vTaskDelayUntil(&wake, pdMS_TO_TICKS(PFMB_POLL_MS));

            lock();
            bool aborted = s_act.aborted;
            t_end = s_act.t_abort_us;
            unlock();
            if (aborted) {
                end = RPT_ABORT;    /* gates already off (PFMB_abort) */
                break;
            }

            uint64_t t = TCNT_get_time_us_64();
            uint8_t in = 0;
            bool read_ok = PFMX_read(addr, PFMR_REG_INPUT, &in) == PFMX_OK;
            bool all_done = read_ok && PFMR_doors_poll(&doors, in, t);
            if (read_ok && !all_done) {
                continue;
            }

            /* The burn ends: gates off first, unless abort was faster. */
            lock();
            if (s_act.aborted) {
                end = RPT_ABORT;
                t_end = s_act.t_abort_us;
            } else {
                (void)off_everywhere(a.path, false, NULL);
                if (read_ok) {
                    end = RPT_CUT;
                } else {
                    end = RPT_BUSERR;
                    t_end = TCNT_get_time_us_64();
                    s_locked = true;
                }
            }
            unlock();
            break;
        }

        if (end == RPT_BUSERR) {
            printf("# BUSERR %s did not answer: everything off, run status before the next command\n",
                   PFMR_exp_name(a.read_exp));
        }
        print_rows(&a, &doors, end, t_end);

        lock();
        s_act.kind = ACT_NONE;
        s_act.aborted = false;
        unlock();
    }
}

/* ---- init ---------------------------------------------------------------------- */

void PFMB_init(void)
{
    /* Level before direction, so the line never drives high. Pull-down only: an internal
     * pull-up would partly turn the group on (CLAUDE.md, "Hardware"). */
    for (int g = 0; g < PFMR_NUM_GROUPS; g++) {
        uint pin = PINS_GPIO_GROUP[g];
        gpio_init(pin);
        gpio_set_pulls(pin, false, true);
        gpio_put(pin, PINS_GPIO_OFF_LEVEL);
        gpio_set_dir(pin, GPIO_OUT);
    }
    gpio_init(PINS_LED);
    gpio_put(PINS_LED, 0);
    gpio_set_dir(PINS_LED, GPIO_OUT);

    PFMX_init();
    PFMX_all_off_unlocked();    /* registers are at their defaults after power-up anyway */

    memset(&s_act, 0, sizeof s_act);
    s_act.kind = ACT_NONE;
    s_mutex = xSemaphoreCreateMutex();
    configASSERT(s_mutex != NULL);
    BaseType_t ok = xTaskCreate(burn_task, "burn", BURN_TASK_STACK_WORDS, NULL,
                                BURN_TASK_PRIORITY, &s_task);
    configASSERT(ok == pdPASS);
    (void)ok;
}
