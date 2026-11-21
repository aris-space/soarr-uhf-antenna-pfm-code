// clang-format off
#ifndef PINS_H
#define PINS_H

/* The only place with pin numbers and polarities of the PFM release board wiring.
 * Source: CLAUDE.md ("Hardware") and docs/plans/2026-11-21-pfm-firmware.md. Change them here only.
 * Include after the Pico SDK headers (PICO_DEFAULT_LED_PIN comes from the board header). */

#include <stdint.h>

/* I2C to bus B of the board (connector pins 4 SDA, 5 SCL). Pull-ups 4.7 kOhm to 3V3 are on
 * the harness; the internal pull-ups stay off. */
#define PINS_I2C_INDEX          (0)         /* i2c0 */
#define PINS_I2C_SDA            (16)
#define PINS_I2C_SCL            (17)
#define PINS_I2C_BAUD_HZ        (100000u)

/* GPIO back-up path, one line per group (connector pins 7 primary, 8 back-up).
 * High = group on. Driven low first thing at boot. NEVER enable an internal pull-up on these:
 * against the board's 10 kOhm pull-down it would partly turn the group on. */
#define PINS_GPIO_ON_LEVEL      (1)
#define PINS_GPIO_OFF_LEVEL     (0)
static const uint8_t PINS_GPIO_GROUP[2] = {
    18,     /* primary group */
    19,     /* back-up group */
};

/* Status LED: on while any group is on. */
#define PINS_LED                PICO_DEFAULT_LED_PIN

#endif /*PINS_H*/
// clang-format on
