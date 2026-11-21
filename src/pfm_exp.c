#include "pfm_exp.h"

#include "pico/stdlib.h"
#include "hardware/gpio.h"
#include "hardware/i2c.h"
#include "FreeRTOS.h"
#include "task.h"
#include "semphr.h"
#include "pfm_rules.h"
#include "pins.h"

#define BUS     I2C_INSTANCE(PINS_I2C_INDEX)

/* Recursive: PFMX_ensure_configured holds it across its reads and writes. */
static SemaphoreHandle_t s_bus_mutex;

/* Before the scheduler runs there is only one caller, and taking a mutex is not allowed. */
static bool use_mutex(void)
{
    return s_bus_mutex != NULL && xTaskGetSchedulerState() == taskSCHEDULER_RUNNING;
}

static void bus_lock(void)
{
    if (use_mutex()) {
        (void)xSemaphoreTakeRecursive(s_bus_mutex, portMAX_DELAY);
    }
}

static void bus_unlock(void)
{
    if (use_mutex()) {
        (void)xSemaphoreGiveRecursive(s_bus_mutex);
    }
}

/* One try each, no lock. */
static bool try_read(uint8_t addr, uint8_t reg, uint8_t *val)
{
    if (i2c_write_timeout_us(BUS, addr, &reg, 1, true, PFMX_TIMEOUT_US) != 1) {
        return false;
    }
    return i2c_read_timeout_us(BUS, addr, val, 1, false, PFMX_TIMEOUT_US) == 1;
}

static bool try_write(uint8_t addr, uint8_t reg, uint8_t val)
{
    uint8_t buf[2] = { reg, val };
    return i2c_write_timeout_us(BUS, addr, buf, 2, false, PFMX_TIMEOUT_US) == 2;
}

void PFMX_init(void)
{
    i2c_init(BUS, PINS_I2C_BAUD_HZ);
    gpio_set_function(PINS_I2C_SDA, GPIO_FUNC_I2C);
    gpio_set_function(PINS_I2C_SCL, GPIO_FUNC_I2C);
    gpio_disable_pulls(PINS_I2C_SDA);   /* the harness has the pull-ups */
    gpio_disable_pulls(PINS_I2C_SCL);
    s_bus_mutex = xSemaphoreCreateRecursiveMutex();
    configASSERT(s_bus_mutex != NULL);
}

pfmx_result_t PFMX_read(uint8_t addr, uint8_t reg, uint8_t *val)
{
    bool ok = false;
    bus_lock();
    for (int i = 0; i <= PFMX_RETRIES && !ok; i++) {
        ok = try_read(addr, reg, val);
    }
    bus_unlock();
    return ok ? PFMX_OK : PFMX_NO_ANSWER;
}

pfmx_result_t PFMX_write(uint8_t addr, uint8_t reg, uint8_t val)
{
    bool ok = false;
    bus_lock();
    for (int i = 0; i <= PFMX_RETRIES && !ok; i++) {
        ok = try_write(addr, reg, val);
    }
    bus_unlock();
    return ok ? PFMX_OK : PFMX_NO_ANSWER;
}

pfmx_result_t PFMX_ensure_configured(int exp)
{
    uint8_t addr = PFMR_exp_addr(exp);
    uint8_t cfg = 0, out = 0;
    pfmx_result_t r;

    bus_lock();
    r = PFMX_read(addr, PFMR_REG_CONFIG, &cfg);
    if (r == PFMX_OK && cfg != PFMR_CONFIG_VALUE) {
        /* Output first: the pins become outputs already at the off level (no glitch). */
        r = PFMX_write(addr, PFMR_REG_OUTPUT, PFMR_OUTPUT_OFF);
        if (r == PFMX_OK) {
            r = PFMX_write(addr, PFMR_REG_CONFIG, PFMR_CONFIG_VALUE);
        }
        if (r == PFMX_OK) {
            r = PFMX_read(addr, PFMR_REG_OUTPUT, &out);
        }
        if (r == PFMX_OK) {
            r = PFMX_read(addr, PFMR_REG_CONFIG, &cfg);
        }
        if (r == PFMX_OK && (out != PFMR_OUTPUT_OFF || cfg != PFMR_CONFIG_VALUE)) {
            r = PFMX_NOT_CONFIGURED;
        }
    }
    bus_unlock();
    return r;
}

void PFMX_all_off_unlocked(void)
{
    for (int e = 0; e < PFMR_NUM_EXP; e++) {
        (void)try_write(PFMR_exp_addr(e), PFMR_REG_OUTPUT, PFMR_OUTPUT_OFF);
    }
}
