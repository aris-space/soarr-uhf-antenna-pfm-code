#include "pfm_burn.h"

#include "pico/stdlib.h"
#include "hardware/gpio.h"
#include "FreeRTOS.h"
#include "semphr.h"
#include "pfm_exp.h"
#include "pins.h"
#include "tickCount.h"

_Static_assert(sizeof PINS_GPIO_GROUP / sizeof PINS_GPIO_GROUP[0] == PFMR_NUM_GROUPS,
               "group count: lib/pins.h vs pfm_rules.h");

typedef enum {
    ACT_NONE,
    ACT_GROUP       /* raw `group ... on` */
} act_kind_t;

/* The one group action that is on. Under s_mutex. */
typedef struct {
    act_kind_t  kind;
    int         group;
    pfmr_path_t path;
    uint64_t    t0_us;
} action_t;

/* Guards s_act and the gate writes that go with it. PFMB_all_off() never takes it (it must
 * work from hooks). Never held across a printf. */
static SemaphoreHandle_t s_mutex;
static action_t s_act;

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
    return (uint32_t)((TCNT_get_time_us_64() - t0_us + 500u) / 1000u);
}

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

    s_act.kind = ACT_NONE;
    s_mutex = xSemaphoreCreateMutex();
    configASSERT(s_mutex != NULL);
}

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

pfmb_result_t PFMB_group_on(int group, pfmr_path_t path, int *bad_exp)
{
    if (group < 0 || group >= PFMR_NUM_GROUPS) {
        return PFMB_BUSY;   /* not reachable from the CLI (parsed before) */
    }
    lock();
    if (s_act.kind != ACT_NONE) {
        unlock();
        return PFMB_BUSY;
    }
    for (int e = 0; e < PFMR_NUM_EXP; e++) {
        if (!PFMR_path_uses_exp(path, e)) {
            continue;
        }
        pfmx_result_t r = PFMX_ensure_configured(e);
        if (r != PFMX_OK) {
            unlock();
            *bad_exp = e;
            return r == PFMX_NO_ANSWER ? PFMB_NO_ANSWER : PFMB_NOT_CONFIGURED;
        }
    }
    if (PFMR_check_group_on(false, PFMB_seen_groups(NULL, NULL)) != PFMR_ON_OK) {
        unlock();
        return PFMB_GROUP_SEEN;
    }

    /* Gate write(s), then t0 at once. */
    if (path == PFMR_PATH_GPIO) {
        gpio_put(PINS_GPIO_GROUP[group], PINS_GPIO_ON_LEVEL);
    } else {
        uint8_t on_val = PFMR_output_for_group(group);
        for (int e = 0; e < PFMR_NUM_EXP; e++) {
            if (PFMR_path_uses_exp(path, e) &&
                PFMX_write(PFMR_exp_addr(e), PFMR_REG_OUTPUT, on_val) != PFMX_OK) {
                (void)off_everywhere(path, false, NULL);
                unlock();
                *bad_exp = e;
                return PFMB_NO_ANSWER;
            }
        }
    }
    uint64_t t0 = TCNT_get_time_us_64();

    s_act.kind = ACT_GROUP;
    s_act.group = group;
    s_act.path = path;
    s_act.t0_us = t0;
    gpio_put(PINS_LED, 1);
    unlock();
    return PFMB_OK;
}

pfmb_result_t PFMB_group_off(int group, pfmr_path_t path, uint32_t *elapsed_ms, int *bad_exp)
{
    lock();
    if (s_act.kind != ACT_NONE && s_act.kind != ACT_GROUP) {
        unlock();
        return PFMB_BUSY;   /* a burn: only `abort` ends it */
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

pfmb_result_t PFMB_abort(int *group, pfmr_path_t *path, uint32_t *elapsed_ms, bool *off_ok)
{
    lock();
    bool was_group = s_act.kind == ACT_GROUP;
    *off_ok = off_everywhere(s_act.path, was_group, NULL);
    pfmb_result_t r = PFMB_NOT_ON;
    if (was_group) {
        *group = s_act.group;
        *path = s_act.path;
        *elapsed_ms = ms_since(s_act.t0_us);
        r = PFMB_OK;
    }
    s_act.kind = ACT_NONE;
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
