// clang-format off
#ifndef PFM_RULES_H
#define PFM_RULES_H

/* Pure rules for the PFM release board (no SDK, no FreeRTOS, host-tested by tests/host/run.sh):
 * names and argument parsing, TCA6408A register decoding, and the "never both groups" check
 * for raw register writes. Board facts: CLAUDE.md ("Hardware"). */

#include <stdbool.h>
#include <stdint.h>
#include "debounce.h"

#define PFMR_NUM_DOORS      (4)
#define PFMR_NUM_GROUPS     (2)     /* 0 = primary, 1 = backup */
#define PFMR_NUM_EXP        (2)     /* 0 = expA, 1 = expB */

/* Group masks: bit 0 = primary, bit 1 = backup. */
#define PFMR_MASK_PRIMARY   (1u << 0)
#define PFMR_MASK_BACKUP    (1u << 1)
#define PFMR_MASK_BOTH      (PFMR_MASK_PRIMARY | PFMR_MASK_BACKUP)

/* TCA6408A */
#define PFMR_ADDR_EXPA      (0x20u)
#define PFMR_ADDR_EXPB      (0x21u)
#define PFMR_REG_INPUT      (0x00u)
#define PFMR_REG_OUTPUT     (0x01u)
#define PFMR_REG_POLARITY   (0x02u)
#define PFMR_REG_CONFIG     (0x03u)
#define PFMR_CONFIG_VALUE   (0xCFu)     /* P4, P5 outputs, the rest inputs */
#define PFMR_OUTPUT_OFF     (0xFFu)     /* both groups off */

typedef enum {
    PFMR_PATH_EXPA,
    PFMR_PATH_EXPB,
    PFMR_PATH_BOTH,     /* expA and expB together */
    PFMR_PATH_GPIO
} pfmr_path_t;

/* ---- names (the only place with them) ------------------------------------- */
const char *PFMR_group_name(int group);         /* "primary" / "backup" */
const char *PFMR_path_name(pfmr_path_t path);   /* "expA" / "expB" / "both" / "gpio" */
const char *PFMR_exp_name(int exp);             /* "expA" / "expB" */
uint8_t     PFMR_exp_addr(int exp);             /* 0x20 / 0x21 */

/* ---- parsing (case-insensitive; outputs untouched on failure) -------------- */
bool PFMR_parse_group(const char *s, int *group);
bool PFMR_parse_path(const char *s, pfmr_path_t *path);
bool PFMR_parse_exp(const char *s, int *exp);
/* "expA", "expB" or a 7-bit address "0x08".."0x77" (hex only). *exp = 0/1 if it is one of
 * the two expanders' addresses, else -1. */
bool PFMR_parse_addr(const char *s, uint8_t *addr, int *exp);
/* A register number or value: "0x00".."0xFF" or decimal "0".."255". */
bool PFMR_parse_byte(const char *s, uint8_t *val);

/* ---- register decoding ----------------------------------------------------- */
/* Input register: door 0..3 released (bit = 0). */
bool     PFMR_door_released(uint8_t input, int door);
/* Input register: the group's gate pin of this expander reads low, i.e. it pulls the gate on. */
bool     PFMR_input_gate_on(uint8_t input, int group);
/* Mask of the groups the input register shows as on (bits 4-5 low). */
unsigned PFMR_input_groups(uint8_t input);
/* Mask of the groups an expander drives on with these output and configuration registers:
 * a gate is on when its pin is an output (config bit 0) and the output bit is 0. */
unsigned PFMR_driven_groups(uint8_t output, uint8_t config);
/* Output register value that turns this one group on (0xEF / 0xDF). */
uint8_t  PFMR_output_for_group(int group);

/* ---- paths ------------------------------------------------------------------ */
/* True if the path drives the group through expander exp (expA: exp 0, expB: exp 1, both: both). */
bool PFMR_path_uses_exp(pfmr_path_t path, int exp);

/* ---- group on check (`group ... on`, and `burn` from slice 3) ---------------- */
typedef enum {
    PFMR_ON_OK,
    PFMR_ON_BUSY,           /* a `group` or `burn` is on */
    PFMR_ON_GROUP_SEEN      /* a group is already on over some path (e.g. left on by a raw write) */
} pfmr_on_t;

/* May a group be turned on? seen_groups: groups seen on over every path (GPIO lines, input
 * bits 4-5 of every expander that answers). Any group seen on refuses, also the same group:
 * only one group action at a time, and never both groups. */
pfmr_on_t PFMR_check_group_on(bool action_active, unsigned seen_groups);

/* ---- burn start check -------------------------------------------------------- */
typedef enum {
    PFMR_BURN_OK,
    PFMR_BURN_LOCKED,       /* a BUSERR lock is set: `status` first */
    PFMR_BURN_BUSY,         /* a `group` or `burn` is on */
    PFMR_BURN_NO_META,
    PFMR_BURN_GROUP_SEEN,   /* a group is already on over some path */
    PFMR_BURN_ALL_RELEASED  /* no door is stowed: nothing to time */
} pfmr_burn_t;

/* May a burn start? input = the polled expander's input register just before. If several
 * reasons apply, the first of the order above is reported. */
pfmr_burn_t PFMR_check_burn_start(bool locked, bool action_active, bool meta_valid,
                                  unsigned seen_groups, uint8_t input);

/* ---- door tracking during a burn ---------------------------------------------- */
/* Per door: a release counts once it reads released for DEBO_WINDOW_US (10 ms); shorter
 * glitches are ignored; t_cut = time of the first poll that saw it released. Doors released
 * at t0 are not watched. Fed with the polled input register. */

typedef struct {
    uint64_t t0_us;
    unsigned watched;               /* doors stowed at t0 (bit n = door n) */
    unsigned done;                  /* watched doors confirmed released */
    unsigned released_now;          /* last polled state of the watched doors */
    debo_t   debo[PFMR_NUM_DOORS];
    uint64_t t_cut_us[PFMR_NUM_DOORS];  /* from t0, valid for doors in done */
} pfmr_doors_t;

/* Start tracking with the input register read before the gate went on. */
void PFMR_doors_start(pfmr_doors_t *s, uint8_t input_at_start, uint64_t t0_us);
/* Feed one poll (input register, time of the poll). True once every watched door is done. */
bool PFMR_doors_poll(pfmr_doors_t *s, uint8_t input, uint64_t t_us);
/* True once every watched door is done. */
bool PFMR_doors_all_done(const pfmr_doors_t *s);

/* ---- raw register write check ---------------------------------------------- */
typedef enum {
    PFMR_RAW_OK,
    PFMR_RAW_BOTH_GROUPS,   /* would turn on both groups, counting the other paths */
    PFMR_RAW_BUSY           /* a gate or polarity register write while a group or burn is on */
} pfmr_raw_t;

/* May a raw write of val to reg of one expander go out?
 *   cur_output, cur_config: that expander's registers read just before (only used for
 *                 0x01/0x03).
 *   other_groups: groups seen on over the other paths (GPIO lines, the other expander's
 *                 input bits 4-5).
 *   action_active: a `group` or `burn` is on.
 * Output (0x01) and configuration (0x03): never both groups; while an action is active every
 * write is refused, also one that would only turn a gate off (that is `abort`'s job).
 * Polarity (0x02): refused while an action is active (it would invert the door readback of a
 * burn). Any other register is always OK. */
pfmr_raw_t PFMR_check_raw_write(uint8_t reg, uint8_t val, uint8_t cur_output, uint8_t cur_config,
                                unsigned other_groups, bool action_active);

#endif /*PFM_RULES_H*/
// clang-format on
