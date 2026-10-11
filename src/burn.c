#include "burn.h"

#include <stdio.h>
#include <string.h>
#include "pico/stdlib.h"
#include "hardware/gpio.h"
#include "hardware/irq.h"
#include "FreeRTOS.h"
#include "task.h"
#include "queue.h"
#include "semphr.h"
#include "debounce.h"
#include "start_rules.h"
#include "pins.h"
#include "tickCount.h"

#define BURN_TASK_STACK_WORDS   (1024)
#define BURN_TASK_PRIORITY      (tskIDLE_PRIORITY + 2)  /* above the CLI task */
#define BURN_EVENT_QUEUE_LEN    (8)
/* Queue slots the switch ISR never fills, so the task-side events always find room: at most
 * one burn's START and ABORT are outstanding (a new burn is refused while an ABORT line is
 * pending, see s_abort_pending). A bouncing switch can therefore not push an ABORT out of the
 * queue. */
#define BURN_EVENT_RESERVE      (2)
#define BURN_IRQ_PRIORITY       (0x40)  /* more urgent than USB (0x80), still FromISR-safe (>= 0x10) */

/* Edge direction of the switch pin that means "released" / "stowed". */
#define SW_EDGE_RELEASED  (PINS_SWITCH_RELEASED_LEVEL == 0 ? GPIO_IRQ_EDGE_FALL : GPIO_IRQ_EDGE_RISE)
#define SW_EDGE_STOWED    (PINS_SWITCH_RELEASED_LEVEL == 0 ? GPIO_IRQ_EDGE_RISE : GPIO_IRQ_EDGE_FALL)

/* Events for the burn task. ISR: RELEASED/STOWED with the edge's timestamp. BURN_start
 * posts START (the run data is then in s_run). BURN_abort posts ABORT. */
typedef enum { EV_START, EV_RELEASED, EV_STOWED, EV_ABORT } burn_ev_type_t;
typedef struct {
    burn_ev_type_t type;
    uint64_t       t_us;
} burn_event_t;

/* One burn: set by BURN_start under s_mutex, copied by the burn task on START. */
typedef struct {
    bool       active;      /* from BURN_start until the cut is confirmed or abort */
    int        door;
    int        pos;
    uint32_t   run;
    uint64_t   t0_us;
    rpt_meta_t meta;        /* the meta this burn consumed */
} burn_run_t;

/* Guards the gate logic state, s_run, s_meta and the gate writes that go with them.
 * BURN_all_off() never takes it (it must work from hooks and ISRs). Never held across a
 * printf. */
static SemaphoreHandle_t s_mutex;
static gatec_t s_gate;          /* the one gate that is on, raw gate or burn: under s_mutex */
static burn_run_t s_run;        /* under s_mutex */
static rpt_meta_t s_meta;       /* pending meta, under s_mutex */
static bool s_meta_valid;       /* under s_mutex */
static uint32_t s_run_count;    /* written under s_mutex */
static uint32_t s_last_finished_run;    /* 0 = none yet; written under s_mutex */
/* `abort` ended a burn and the burn task has not printed its ABORT line yet. The line is
 * built from s_run and from the START/ABORT events in s_events, so BURN_start refuses a new
 * burn (it would overwrite s_run and reset the queue) until the task has printed the line
 * and cleared this. Under s_mutex. */
static bool s_abort_pending;

static QueueHandle_t s_events;
static volatile uint s_irq_pin; /* switch pin armed for the running burn, read by the ISR */

/* The counts live in gate_ctl.h (SDK-free code) and lib/pins.h (the pin tables, sized by
 * them). burn.h and gate_ctl.c use the gate_ctl.h definition, so these two lines make the
 * whole firmware agree with the pin table at compile time. */
_Static_assert(GATEC_NUM_DOORS == PINS_NUM_DOORS, "door count: gate_ctl.h vs lib/pins.h");
_Static_assert(GATEC_NUM_POSITIONS == PINS_NUM_POSITIONS, "position count: gate_ctl.h vs lib/pins.h");
_Static_assert(BURN_EVENT_RESERVE < BURN_EVENT_QUEUE_LEN, "event queue reserve must leave room for edges");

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

/* ---- switch interrupt ------------------------------------------------------ */

static void irq_arm(int door)
{
    s_irq_pin = PINS_SWITCH[door];
    /* Enabling acknowledges stale events first, so only edges from now on are seen. */
    gpio_set_irq_enabled(PINS_SWITCH[door], GPIO_IRQ_EDGE_FALL | GPIO_IRQ_EDGE_RISE, true);
}

static void irq_disarm(int door)
{
    gpio_set_irq_enabled(PINS_SWITCH[door], GPIO_IRQ_EDGE_FALL | GPIO_IRQ_EDGE_RISE, false);
}

static void irq_post(burn_ev_type_t type, uint64_t t_us, BaseType_t *woken)
{
    burn_event_t ev = { type, t_us };
    /* Edges stop at the reserve limit (a bouncing switch flooding the queue) and are dropped;
     * the debounce then works with the edges it has. The reserved slots stay free for the
     * START/ABORT events from the CLI task. */
    if (uxQueueMessagesWaitingFromISR(s_events) < BURN_EVENT_QUEUE_LEN - BURN_EVENT_RESERVE) {
        (void)xQueueSendFromISR(s_events, &ev, woken);
    }
}

/* GPIO interrupt on the active door's switch pin, both edges. The timestamp is the very
 * first thing taken. The mask may hold both edge bits if two edges were latched before
 * this ran; the pin level says which one came last. */
static void switch_irq(uint gpio, uint32_t mask)
{
    uint64_t t = TCNT_get_time_us_64();
    BaseType_t woken = pdFALSE;

    if (gpio == s_irq_pin) {
        bool rel = (mask & SW_EDGE_RELEASED) != 0;
        bool stw = (mask & SW_EDGE_STOWED) != 0;
        if (rel && stw) {
            bool now_released = (gpio_get(gpio) == PINS_SWITCH_RELEASED_LEVEL);
            irq_post(now_released ? EV_STOWED : EV_RELEASED, t, &woken);
            irq_post(now_released ? EV_RELEASED : EV_STOWED, t, &woken);
        } else if (rel) {
            irq_post(EV_RELEASED, t, &woken);
        } else if (stw) {
            irq_post(EV_STOWED, t, &woken);
        }
    }
    portYIELD_FROM_ISR(woken);
}

/* ---- burn task ------------------------------------------------------------- */

/* Record that burn `run` has finished and its CSV line is printed (CUT here, ABORT from
 * the abort path). Feeds BURN_last_finished_run() for `deploy`. */
static void burn_mark_finished(uint32_t run)
{
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    s_last_finished_run = run;
    xSemaphoreGive(s_mutex);
}

/* A cut is confirmed: gate off first, then everything else. t_cut_us is the timestamp of
 * the first release edge. */
static bool burn_finish_cut(const burn_run_t *run, uint64_t t_cut_us)
{
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (!s_run.active || s_run.run != run->run) {
        xSemaphoreGive(s_mutex);        /* abort won the race: its EV_ABORT prints the line */
        return false;
    }
    BURN_gate_set(run->door, run->pos, false);      /* gate off before any print */
    irq_disarm(run->door);
    uint32_t unused_ms;
    (void)GATEC_off(&s_gate, run->door, run->pos, t_cut_us, &unused_ms);
    s_run.active = false;
    xSemaphoreGive(s_mutex);

    uint64_t t_us = t_cut_us >= run->t0_us ? t_cut_us - run->t0_us : 0;
    char line[RPT_NOTE_MAX + 96];
    RPT_format_line(line, sizeof line, run->run, run->door, run->pos, &run->meta, t_us, RPT_CUT);
    printf("%s\n", line);
    burn_mark_finished(run->run);       /* after the print: `deploy` then always has a line to refer to */
    return true;
}

/* The user aborted: BURN_abort (CLI task) already drove the gate off, so only the line is
 * left. t_abort_us is the abort's timestamp, taken right after the gates went off. */
static void burn_print_abort(const burn_run_t *run, uint64_t t_abort_us)
{
    uint64_t t_us = t_abort_us >= run->t0_us ? t_abort_us - run->t0_us : 0;
    char line[RPT_NOTE_MAX + 96];
    RPT_format_line(line, sizeof line, run->run, run->door, run->pos, &run->meta, t_us, RPT_ABORT);
    printf("%s\n", line);
    burn_mark_finished(run->run);
}

/* The ABORT line has been printed (or there was none to print): allow the next burn. */
static void burn_abort_done(void)
{
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    s_abort_pending = false;
    xSemaphoreGive(s_mutex);
}

static void burn_task(void *pvParameters)
{
    (void)pvParameters;
    debo_t deb;
    burn_run_t cur;
    bool running = false;
    bool have_cur = false;      /* cur is a burn whose line is not printed yet */

    DEBO_init(&deb);
    memset(&cur, 0, sizeof cur);

    for (;;) {
        TickType_t wait = portMAX_DELAY;
        if (running) {
            uint64_t rem = DEBO_remaining_us(&deb, TCNT_get_time_us_64());
            if (rem != DEBO_IDLE) {
                wait = pdMS_TO_TICKS((rem + 999u) / 1000u);
            }
        }

        burn_event_t ev;
        uint64_t t_cut = 0;
        bool confirmed = false;

        if (xQueueReceive(s_events, &ev, wait) == pdTRUE) {
            switch (ev.type) {
            case EV_START:
                xSemaphoreTake(s_mutex, portMAX_DELAY);
                cur = s_run;
                xSemaphoreGive(s_mutex);
                running = cur.active;
                have_cur = true;
                DEBO_init(&deb);
                /* A release before the switch IRQ was armed (BURN_start reads the switch for
                 * its refusal rule, then arms) leaves no edge. The IRQ is armed and t0 taken
                 * by now, so look at the pin once more: still released = the cut happened
                 * before the burn could see it, count it from here (t_cut >= t0). A release
                 * after the arm is also queued as an edge behind this START, which the
                 * debounce takes as a repeat. */
                if (running && BURN_switch_released(cur.door)) {
                    (void)DEBO_edge(&deb, true, TCNT_get_time_us_64(), &t_cut);
                }
                break;
            case EV_RELEASED:
            case EV_STOWED:
                if (running) {
                    confirmed = DEBO_edge(&deb, ev.type == EV_RELEASED, ev.t_us, &t_cut) == DEBO_CONFIRMED;
                }
                break;
            case EV_ABORT:
                if (have_cur) {
                    burn_print_abort(&cur, ev.t_us);
                    have_cur = false;
                }
                burn_abort_done();      /* the line is out: a new burn may start */
                running = false;
                DEBO_init(&deb);
                break;
            }
        } else if (running) {
            confirmed = DEBO_poll(&deb, TCNT_get_time_us_64(), &t_cut) == DEBO_CONFIRMED;
        }

        if (confirmed) {
            running = false;
            if (burn_finish_cut(&cur, t_cut)) {
                have_cur = false;
            }
        }
    }
}

/* ---- init and gates --------------------------------------------------------- */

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

    GATEC_init(&s_gate);
    memset(&s_run, 0, sizeof s_run);
    s_meta_valid = false;
    s_abort_pending = false;
    s_mutex = xSemaphoreCreateMutex();
    configASSERT(s_mutex != NULL);
    s_events = xQueueCreate(BURN_EVENT_QUEUE_LEN, sizeof(burn_event_t));
    configASSERT(s_events != NULL);

    /* No switch pin is armed until a burn starts; the callback is shared by all pins. */
    gpio_set_irq_callback(switch_irq);
    irq_set_priority(IO_IRQ_BANK0, BURN_IRQ_PRIORITY);
    irq_set_enabled(IO_IRQ_BANK0, true);

    BaseType_t ok = xTaskCreate(burn_task, "burn", BURN_TASK_STACK_WORDS, NULL, BURN_TASK_PRIORITY, NULL);
    configASSERT(ok == pdPASS);
    (void)ok;
}

void BURN_gate_set(int door, int pos, bool on)
{
    gpio_put(PINS_GATE[door][pos], on ? PINS_GATE_ON_LEVEL : PINS_GATE_OFF_LEVEL);
    led_update();
}

gatec_result_t BURN_gate_on(int door, int pos)
{
    if (door < 0 || door >= PINS_NUM_DOORS || pos < 0 || pos >= PINS_NUM_POSITIONS) {
        return GATEC_BAD_CHANNEL;
    }
    gatec_result_t r;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_run.active || GATEC_is_on(&s_gate) || BURN_any_gate_on()) {
        r = GATEC_BUSY;
    } else {
        /* Nothing between the gate write and t0 (CLAUDE.md "Timing"): the LED update reads
         * all eight gate pins back, so it comes after. */
        gpio_put(PINS_GATE[door][pos], PINS_GATE_ON_LEVEL);
        uint64_t t0_us = TCNT_get_time_us_64();
        led_update();
        r = GATEC_on(&s_gate, door, pos, t0_us);
    }
    xSemaphoreGive(s_mutex);
    return r;
}

gatec_result_t BURN_gate_off(int door, int pos, uint32_t *elapsed_ms)
{
    if (door < 0 || door >= PINS_NUM_DOORS || pos < 0 || pos >= PINS_NUM_POSITIONS) {
        return GATEC_BAD_CHANNEL;
    }
    gatec_result_t r;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_run.active) {
        r = GATEC_BUSY;                 /* a burn runs: only abort ends it */
    } else {
        BURN_gate_set(door, pos, false);    /* off first, whatever the logic state says */
        r = GATEC_off(&s_gate, door, pos, TCNT_get_time_us_64(), elapsed_ms);
    }
    xSemaphoreGive(s_mutex);
    return r;
}

gatec_result_t BURN_abort(int *door, int *pos, uint32_t *elapsed_ms, bool *was_burn)
{
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    BURN_all_off();                     /* every gate off first, then bookkeeping */
    uint64_t t_abort_us = TCNT_get_time_us_64();
    gatec_result_t r = GATEC_abort(&s_gate, t_abort_us, door, pos, elapsed_ms);
    bool burn = s_run.active;
    if (burn) {
        /* A running burn ends here: the gate is already off, the burn task only prints the
         * ABORT line (s_run keeps door/pos/t0/meta). The ISR leaves BURN_EVENT_RESERVE slots
         * free, so this send finds room; the reset below is a last resort that should never
         * run (it would also drop an ABORT or START still waiting in the queue). */
        irq_disarm(s_run.door);
        s_run.active = false;
        s_abort_pending = true;         /* cleared by the burn task once the line is printed */
        burn_event_t ev = { EV_ABORT, t_abort_us };
        if (xQueueSend(s_events, &ev, 0) != pdTRUE) {
            xQueueReset(s_events);
            (void)xQueueSend(s_events, &ev, 0);
        }
    }
    xSemaphoreGive(s_mutex);
    if (was_burn) {
        *was_burn = burn;
    }
    return r;
}

/* ---- meta and burn ---------------------------------------------------------- */

void BURN_meta_set(double I_mA, double Vres_mV, const char *note)
{
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    s_meta.I_mA = I_mA;
    s_meta.Vres_mV = Vres_mV;
    (void)RPT_sanitise_note(s_meta.note, sizeof s_meta.note, note);
    s_meta_valid = true;
    xSemaphoreGive(s_mutex);
}

burn_start_t BURN_start(int door, int pos)
{
    if (door < 0 || door >= PINS_NUM_DOORS || pos < 0 || pos >= PINS_NUM_POSITIONS) {
        return BURN_START_BAD_CHANNEL;
    }
    burn_start_t r = BURN_START_OK;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    const bstart_state_t st = {
        .burn_active     = s_run.active,
        .abort_pending   = s_abort_pending,
        .gate_on         = GATEC_is_on(&s_gate) || BURN_any_gate_on(),
        .meta_valid      = s_meta_valid,
        .switch_released = BURN_switch_released(door),
    };
    bstart_result_t rule = BSTART_check(&st);
    if (rule == BSTART_BUSY) {
        r = BURN_START_BUSY;
    } else if (rule == BSTART_NO_META) {
        r = BURN_START_NO_META;
    } else if (rule == BSTART_SWITCH_RELEASED) {
        r = BURN_START_SWITCH_RELEASED;
    } else {
        /* All refusal rules passed: from here on the meta is consumed and the run counted. */
        s_run.door = door;
        s_run.pos = pos;
        s_run.meta = s_meta;
        s_meta_valid = false;           /* consumed by this burn */
        s_run_count++;
        s_run.run = s_run_count;
        s_run.active = true;

        /* Everything that can be done before the gate goes on is done now: START is
         * queued first, so the burn task sees it before any edge. It blocks on s_mutex
         * until we are done.
         * Dropping what is left in the queue is safe here: s_abort_pending is false, so no
         * ABORT (and, as the previous START was handled before its burn could end, no START)
         * is waiting in it; only stale edges of the previous burn are. */
        xQueueReset(s_events);
        burn_event_t ev = { EV_START, 0 };
        (void)xQueueSend(s_events, &ev, 0);
        irq_arm(door);

        gpio_put(PINS_GATE[door][pos], PINS_GATE_ON_LEVEL);
        s_run.t0_us = TCNT_get_time_us_64();            /* t0 right after the write */
        led_update();
        (void)GATEC_on(&s_gate, door, pos, s_run.t0_us);
    }
    xSemaphoreGive(s_mutex);
    return r;
}

bool BURN_running(int *door, int *pos)
{
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    bool active = s_run.active;
    if (active) {
        if (door) {
            *door = s_run.door;
        }
        if (pos) {
            *pos = s_run.pos;
        }
    }
    xSemaphoreGive(s_mutex);
    return active;
}

/* ---- status helpers --------------------------------------------------------- */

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
    return s_run_count;
}

uint32_t BURN_last_finished_run(void)
{
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    uint32_t r = s_last_finished_run;
    xSemaphoreGive(s_mutex);
    return r;
}

bool BURN_meta_pending(void)
{
    return s_meta_valid;
}
