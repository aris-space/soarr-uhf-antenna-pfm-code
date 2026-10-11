#include "burn.h"

#include "pico/stdlib.h"
#include "hardware/gpio.h"
#include "pins.h"

_Static_assert(BURN_NUM_DOORS == PINS_NUM_DOORS, "door count mismatch");
_Static_assert(BURN_NUM_POSITIONS == PINS_NUM_POSITIONS, "position count mismatch");

static void led_update(void)
{
    gpio_put(PINS_LED, BURN_any_gate_on() ? 1 : 0);
}

void BURN_all_off(void)
{
    for (int d = 0; d < PINS_NUM_DOORS; d++) {
        for (int p = 0; p < PINS_NUM_POSITIONS; p++) {
            gpio_put(PINS_GATE[d][p], PINS_GATE_OFF_LEVEL);
        }
    }
    gpio_put(PINS_LED, 0);
}

void BURN_init(void)
{
    /* Level first, then direction: the pin never outputs anything but the off level. */
    for (int d = 0; d < PINS_NUM_DOORS; d++) {
        for (int p = 0; p < PINS_NUM_POSITIONS; p++) {
            uint pin = PINS_GATE[d][p];
            gpio_init(pin);
            gpio_put(pin, PINS_GATE_OFF_LEVEL);
            gpio_set_dir(pin, GPIO_OUT);
        }
    }
    gpio_init(PINS_LED);
    gpio_put(PINS_LED, 0);
    gpio_set_dir(PINS_LED, GPIO_OUT);

    for (int d = 0; d < PINS_NUM_DOORS; d++) {
        uint pin = PINS_SWITCH[d];
        gpio_init(pin);
        gpio_set_dir(pin, GPIO_IN);
        gpio_pull_up(pin);
    }
}

void BURN_gate_set(int door, int pos, bool on)
{
    gpio_put(PINS_GATE[door][pos], on ? PINS_GATE_ON_LEVEL : PINS_GATE_OFF_LEVEL);
    led_update();
}

bool BURN_gate_is_on(int door, int pos)
{
    return gpio_get_out_level(PINS_GATE[door][pos]) == PINS_GATE_ON_LEVEL;
}

bool BURN_any_gate_on(void)
{
    for (int d = 0; d < PINS_NUM_DOORS; d++) {
        for (int p = 0; p < PINS_NUM_POSITIONS; p++) {
            if (BURN_gate_is_on(d, p)) {
                return true;
            }
        }
    }
    return false;
}

bool BURN_switch_released(int door)
{
    return gpio_get(PINS_SWITCH[door]) == PINS_SWITCH_RELEASED_LEVEL;
}

uint32_t BURN_run_count(void)
{
    return 0; /* counting starts with the burn command (next slice) */
}

bool BURN_meta_pending(void)
{
    return false; /* meta command arrives in a later slice */
}
