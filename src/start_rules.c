#include "start_rules.h"

bstart_result_t BSTART_check(const bstart_state_t *s)
{
    if (s->burn_active || s->abort_pending || s->gate_on) {
        return BSTART_BUSY;
    }
    if (!s->meta_valid) {
        return BSTART_NO_META;
    }
    if (s->switch_released) {
        return BSTART_SWITCH_RELEASED;
    }
    return BSTART_OK;
}
