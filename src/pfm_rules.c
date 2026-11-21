#include "pfm_rules.h"

#include "cli_line.h"

/* Gate pins of the expander: P4 = primary, P5 = backup. */
#define GATE_BIT(group)     ((group) ? 5u : 4u)

const char *PFMR_group_name(int group)
{
    return group ? "backup" : "primary";
}

const char *PFMR_path_name(pfmr_path_t path)
{
    switch (path) {
    case PFMR_PATH_EXPA: return "expA";
    case PFMR_PATH_EXPB: return "expB";
    case PFMR_PATH_BOTH: return "both";
    case PFMR_PATH_GPIO:
    default:             return "gpio";
    }
}

const char *PFMR_exp_name(int exp)
{
    return exp ? "expB" : "expA";
}

uint8_t PFMR_exp_addr(int exp)
{
    return exp ? PFMR_ADDR_EXPB : PFMR_ADDR_EXPA;
}

bool PFMR_parse_group(const char *s, int *group)
{
    if (s == NULL) {
        return false;
    }
    if (CLIL_streq(s, "primary")) {
        *group = 0;
        return true;
    }
    if (CLIL_streq(s, "backup")) {
        *group = 1;
        return true;
    }
    return false;
}

bool PFMR_parse_path(const char *s, pfmr_path_t *path)
{
    static const pfmr_path_t all[] = { PFMR_PATH_EXPA, PFMR_PATH_EXPB, PFMR_PATH_BOTH, PFMR_PATH_GPIO };
    if (s == NULL) {
        return false;
    }
    for (unsigned i = 0; i < sizeof all / sizeof all[0]; i++) {
        if (CLIL_streq(s, PFMR_path_name(all[i]))) {
            *path = all[i];
            return true;
        }
    }
    return false;
}

bool PFMR_parse_exp(const char *s, int *exp)
{
    if (s == NULL) {
        return false;
    }
    for (int e = 0; e < PFMR_NUM_EXP; e++) {
        if (CLIL_streq(s, PFMR_exp_name(e))) {
            *exp = e;
            return true;
        }
    }
    return false;
}

static int hex_digit(char c)
{
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'F') {
        return c - 'A' + 10;
    }
    return -1;
}

/* "0x" followed by 1 or 2 hex digits. */
static bool parse_hex_byte(const char *s, unsigned *out)
{
    if (s[0] != '0' || (s[1] != 'x' && s[1] != 'X') || s[2] == '\0') {
        return false;
    }
    unsigned v = 0;
    int n = 0;
    for (const char *p = s + 2; *p != '\0'; p++, n++) {
        int d = hex_digit(*p);
        if (d < 0 || n >= 2) {
            return false;
        }
        v = v * 16u + (unsigned)d;
    }
    *out = v;
    return true;
}

bool PFMR_parse_addr(const char *s, uint8_t *addr, int *exp)
{
    if (s == NULL) {
        return false;
    }
    int e;
    if (PFMR_parse_exp(s, &e)) {
        *addr = PFMR_exp_addr(e);
        *exp = e;
        return true;
    }
    unsigned v;
    if (!parse_hex_byte(s, &v) || v < 0x08u || v > 0x77u) {     /* outside the reserved ranges */
        return false;
    }
    *addr = (uint8_t)v;
    *exp = v == PFMR_ADDR_EXPA ? 0 : (v == PFMR_ADDR_EXPB ? 1 : -1);
    return true;
}

bool PFMR_parse_byte(const char *s, uint8_t *val)
{
    if (s == NULL || s[0] == '\0') {
        return false;
    }
    unsigned v;
    if (parse_hex_byte(s, &v)) {
        *val = (uint8_t)v;
        return true;
    }
    v = 0;
    int n = 0;
    for (const char *p = s; *p != '\0'; p++, n++) {
        if (*p < '0' || *p > '9' || n >= 3) {
            return false;
        }
        v = v * 10u + (unsigned)(*p - '0');
    }
    if (v > 255u) {
        return false;
    }
    *val = (uint8_t)v;
    return true;
}

bool PFMR_door_released(uint8_t input, int door)
{
    return (input & (1u << door)) == 0;
}

bool PFMR_input_gate_on(uint8_t input, int group)
{
    return (input & (1u << GATE_BIT(group))) == 0;
}

unsigned PFMR_input_groups(uint8_t input)
{
    unsigned m = 0;
    for (int g = 0; g < PFMR_NUM_GROUPS; g++) {
        if (PFMR_input_gate_on(input, g)) {
            m |= 1u << g;
        }
    }
    return m;
}

unsigned PFMR_driven_groups(uint8_t output, uint8_t config)
{
    unsigned m = 0;
    for (int g = 0; g < PFMR_NUM_GROUPS; g++) {
        unsigned bit = 1u << GATE_BIT(g);
        if ((config & bit) == 0 && (output & bit) == 0) {
            m |= 1u << g;
        }
    }
    return m;
}

uint8_t PFMR_output_for_group(int group)
{
    return (uint8_t)(PFMR_OUTPUT_OFF & ~(1u << GATE_BIT(group)));
}

bool PFMR_path_uses_exp(pfmr_path_t path, int exp)
{
    switch (path) {
    case PFMR_PATH_EXPA: return exp == 0;
    case PFMR_PATH_EXPB: return exp == 1;
    case PFMR_PATH_BOTH: return exp == 0 || exp == 1;
    case PFMR_PATH_GPIO:
    default:             return false;
    }
}

pfmr_on_t PFMR_check_group_on(bool action_active, unsigned seen_groups)
{
    if (action_active) {
        return PFMR_ON_BUSY;
    }
    return (seen_groups & PFMR_MASK_BOTH) != 0 ? PFMR_ON_GROUP_SEEN : PFMR_ON_OK;
}

pfmr_burn_t PFMR_check_burn_start(bool locked, bool action_active, bool meta_valid,
                                  unsigned seen_groups, uint8_t input)
{
    if (locked) {
        return PFMR_BURN_LOCKED;
    }
    if (action_active) {
        return PFMR_BURN_BUSY;
    }
    if (!meta_valid) {
        return PFMR_BURN_NO_META;
    }
    if ((seen_groups & PFMR_MASK_BOTH) != 0) {
        return PFMR_BURN_GROUP_SEEN;
    }
    if ((input & 0x0Fu) == 0) {
        return PFMR_BURN_ALL_RELEASED;
    }
    return PFMR_BURN_OK;
}

void PFMR_doors_start(pfmr_doors_t *s, uint8_t input_at_start, uint64_t t0_us)
{
    s->t0_us = t0_us;
    s->watched = input_at_start & 0x0Fu;    /* stowed = 1 */
    s->done = 0;
    s->released_now = 0;
    for (int d = 0; d < PFMR_NUM_DOORS; d++) {
        DEBO_init(&s->debo[d]);
        s->t_cut_us[d] = 0;
    }
}

bool PFMR_doors_poll(pfmr_doors_t *s, uint8_t input, uint64_t t_us)
{
    for (int d = 0; d < PFMR_NUM_DOORS; d++) {
        unsigned bit = 1u << d;
        if ((s->watched & bit) == 0 || (s->done & bit) != 0) {
            continue;
        }
        bool rel = PFMR_door_released(input, d);
        uint64_t t_cut = 0;
        bool confirmed = false;
        if (rel != ((s->released_now & bit) != 0)) {
            confirmed = DEBO_edge(&s->debo[d], rel, t_us, &t_cut) == DEBO_CONFIRMED;
            s->released_now = rel ? (s->released_now | bit) : (s->released_now & ~bit);
        }
        if (!confirmed) {
            confirmed = DEBO_poll(&s->debo[d], t_us, &t_cut) == DEBO_CONFIRMED;
        }
        if (confirmed) {
            s->done |= bit;
            s->t_cut_us[d] = t_cut >= s->t0_us ? t_cut - s->t0_us : 0;
        }
    }
    return PFMR_doors_all_done(s);
}

bool PFMR_doors_all_done(const pfmr_doors_t *s)
{
    return s->done == s->watched;
}

pfmr_raw_t PFMR_check_raw_write(uint8_t reg, uint8_t val, uint8_t cur_output, uint8_t cur_config,
                                unsigned other_groups, bool action_active)
{
    if (reg == PFMR_REG_POLARITY) {     /* would change the door readback of a running burn */
        return action_active ? PFMR_RAW_BUSY : PFMR_RAW_OK;
    }
    if (reg != PFMR_REG_OUTPUT && reg != PFMR_REG_CONFIG) {
        return PFMR_RAW_OK;
    }
    if (action_active) {
        return PFMR_RAW_BUSY;
    }
    uint8_t out = reg == PFMR_REG_OUTPUT ? val : cur_output;
    uint8_t cfg = reg == PFMR_REG_CONFIG ? val : cur_config;
    unsigned on = PFMR_driven_groups(out, cfg) | other_groups;
    return (on & PFMR_MASK_BOTH) == PFMR_MASK_BOTH ? PFMR_RAW_BOTH_GROUPS : PFMR_RAW_OK;
}
