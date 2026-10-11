// clang-format off
#ifndef PINS_H
#define PINS_H

/* The only place with pin numbers and polarities of the test PCB.
 * Source: docs/plans/2026-10-11-burn-rig-firmware.md ("Pins"). Change them here only.
 * Include after the Pico SDK headers (PICO_DEFAULT_LED_PIN comes from the board header). */

#include <stdint.h>

#define PINS_NUM_DOORS          (4)
#define PINS_NUM_POSITIONS      (2)     /* 0 = rear, 1 = backup */

/* Burn gate (MOSFET gate) per door and position. Active high: 1 kOhm pull-down on each
 * gate keeps the MOSFET off while the Pico is in reset or unpowered. */
#define PINS_GATE_ON_LEVEL      (1)
#define PINS_GATE_OFF_LEVEL     (0)
static const uint8_t PINS_GATE[PINS_NUM_DOORS][PINS_NUM_POSITIONS] = {
    { 2, 3 },       /* door 1: rear, backup */
    { 4, 5 },       /* door 2 */
    { 6, 7 },       /* door 3 */
    { 8, 9 },       /* door 4 */
};

/* Control switch per door: input with internal pull-up.
 * Stowed = open = high, released = closed = low (falling edge). */
#define PINS_SWITCH_RELEASED_LEVEL  (0)
static const uint8_t PINS_SWITCH[PINS_NUM_DOORS] = { 10, 11, 12, 13 };

/* Status LED: on while any gate is on. */
#define PINS_LED                PICO_DEFAULT_LED_PIN

#endif /*PINS_H*/
// clang-format on
