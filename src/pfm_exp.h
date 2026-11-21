// clang-format off
#ifndef PFM_EXP_H
#define PFM_EXP_H

/* TCA6408A access over I2C0 (bus B of the board). Every transfer has a timeout and is retried
 * PFMX_RETRIES times. The normal calls take the bus mutex (CLI task and burn task share the
 * bus); PFMX_all_off_unlocked() does not, for hooks and asserts. */

#include <stdbool.h>
#include <stdint.h>

#define PFMX_RETRIES        (3)         /* after the first try */
#define PFMX_TIMEOUT_US     (2000u)     /* per transfer; one register read is about 0.4 ms */

typedef enum {
    PFMX_OK,
    PFMX_NO_ANSWER,         /* no ACK or timeout, also after the retries */
    PFMX_NOT_CONFIGURED     /* written, but the read-back does not match */
} pfmx_result_t;

/* Set up I2C0 and its pins (internal pull-ups off) and the bus mutex. Call before the
 * scheduler starts. */
void          PFMX_init(void);

/* Read or write one register of the device at a 7-bit address. */
pfmx_result_t PFMX_read(uint8_t addr, uint8_t reg, uint8_t *val);
pfmx_result_t PFMX_write(uint8_t addr, uint8_t reg, uint8_t val);

/* Make sure expander exp (0 = expA, 1 = expB) is configured: if its configuration register
 * is not 0xCF, write output 0xFF, then configuration 0xCF, and read both back. */
pfmx_result_t PFMX_ensure_configured(int exp);

/* Output register 0xFF on both expanders (both groups off). No mutex, no RTOS calls: for
 * boot, hooks and asserts. Errors are ignored (an expander that does not answer is either
 * unpowered, and so off, or not reachable anyway). */
void          PFMX_all_off_unlocked(void);

#endif /*PFM_EXP_H*/
// clang-format on
