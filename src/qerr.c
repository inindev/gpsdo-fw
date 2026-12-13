#include "qerr.h"
#include "cal.h"
#include "inindev.h"
#include "int.h"
#include "main.h"

// A TIM-TP gives the qErr of a PPS and that PPS's GNSS time of week. It usually arrives a few
// hundred milliseconds after the previous PPS, but a busy serial link can delay it past its own
// PPS. So each PPS is numbered, a time of week is tied to one PPS number (the anchor), and every
// TIM-TP is filed under the PPS number its time of week gives, whenever it arrives.
//
// Setting the anchor assumes the TIM-TP describes the next PPS. If it came late, the guess is one
// too high, and the next TIM-TP that comes on time falls two PPS ahead: the anchor is set again.
// No qErr is filed from a TIM-TP that sets the anchor. So pairing is exact once a TIM-TP has
// come on time; a run of late ones right after the anchor is set is the one case it can't tell.

#define QERR_WAIT_MS 500u               // longest wait for a late TIM-TP after its PPS
#define WEEK_MS      604800000u
#define SLOTS        2u                 // filed qErrs, by PPS number modulo SLOTS: this PPS and the next

typedef struct {
    uint32_t pps;                       // PPS number, 0 for none (numbers start at 1)
    int32_t  qerr_ps;                   // QERR_NONE when the module flagged it invalid
} slot_t;

// Shared with the capture interrupt: the main loop changes them with interrupts off
static slot_t   slots[SLOTS];
static uint32_t pps;                    // number of the latest PPS, counting seconds
static uint32_t pps_tick;               // HAL tick of the latest PPS
static bool     have_pps;
static uint32_t anchor_pps;             // a PPS number and its time of week
static uint32_t anchor_tow;
static bool     anchored;
static bool     waiting;                // the latest PPS's loop update waits for its qErr
static int32_t  waiting_error;

static int32_t tow_diff(uint32_t a, uint32_t b)
{
    // a - b in ms, across the end of the GPS week
    int32_t d = (int32_t)(a - b);
    if (d > (int32_t)(WEEK_MS / 2)) {
        d -= (int32_t)WEEK_MS;
    } else if (d <= -(int32_t)(WEEK_MS / 2)) {
        d += (int32_t)WEEK_MS;
    }
    return d;
}

static slot_t* find(uint32_t n)
{
    slot_t* s = &slots[n % SLOTS];
    return n != 0 && s->pps == n ? s : NULL;
}

// TIM-TPs are arriving: the latest one was for this PPS or one of the two before it
static bool tim_tp_flowing(void)
{
    int32_t behind = (int32_t)(pps - anchor_pps);
    return anchored && behind >= -1 && behind <= 2;
}

static void run(int32_t current_error, int32_t qerr_ps)
{
    // The PPS comes early by qErr: late_ps = -qErr (see doc/qerr.md)
    inindev_correction_algo(current_error, qerr_ps == QERR_NONE ? QERR_NONE : -qerr_ps);
}

// A waiting update runs later than its PPS, so it checks again what the capture interrupt checked
// before it asked for the update: the correction may have been stopped meanwhile.
static void run_waiting(int32_t current_error, int32_t qerr_ps)
{
    if (allow_adjustment && !pwm_hold && !cal_busy() && correction_algorithm == CORRECTION_ALGO_ININDEV) {
        run(current_error, qerr_ps);
    }
}

void qerr_pulse(uint32_t tick)
{
    if (waiting) {
        waiting = false;
        run_waiting(waiting_error, QERR_NONE);
    }
    // Missed captures still count: the number follows the seconds elapsed
    pps     += have_pps ? (tick - pps_tick + 500u) / 1000u : 1u;
    pps_tick = tick;
    have_pps = true;

    slot_t* s   = find(pps);
    pps_qerr_ps = s != NULL ? s->qerr_ps : QERR_NONE;
}

void qerr_loop_update(int32_t current_error)
{
    if (find(pps) != NULL || !tim_tp_flowing()) {
        run(current_error, pps_qerr_ps);
    } else {
        waiting_error = current_error;
        waiting       = true;
    }
}

void qerr_tim_tp(uint32_t tow_ms, int32_t qerr_ps, bool qerr_valid)
{
    int32_t qerr = qerr_valid ? qerr_ps : QERR_NONE;

    __disable_irq();
    // The number of the PPS that started this second, counting a capture that was missed
    uint32_t now   = have_pps ? pps + (HAL_GetTick() - pps_tick) / 1000u : pps;
    uint32_t n     = now + 1;
    bool     files = false;
    if (anchored) {
        int32_t d = tow_diff(tow_ms, anchor_tow);
        n = anchor_pps + (uint32_t)(d / 1000);
        // Describes the next PPS, or the one that started this second when it came late
        files = d % 1000 == 0 && (n == now + 1 || (n == now && have_pps));
        if (!files) {
            n = now + 1;
        }
    }
    anchor_pps = n;
    anchor_tow = tow_ms;
    anchored   = true;

    if (files) {
        slot_t* s  = &slots[n % SLOTS];
        s->pps     = n;
        s->qerr_ps = qerr;
        if (n == pps && HAL_GetTick() - pps_tick < QERR_WAIT_MS) {
            pps_qerr_ps = qerr;
            if (waiting) {
                // With interrupts off, so a PPS can't run the loop in the middle of this update
                waiting = false;
                run_waiting(waiting_error, qerr);
            }
        }
    }
    __enable_irq();
}

void qerr_poll(void)
{
    __disable_irq();
    if (waiting && HAL_GetTick() - pps_tick >= QERR_WAIT_MS) {
        waiting = false;
        run_waiting(waiting_error, QERR_NONE);
    }
    __enable_irq();
}

bool qerr_waiting(void)
{
    __disable_irq();
    bool w = have_pps && tim_tp_flowing() && find(pps) == NULL && HAL_GetTick() - pps_tick < QERR_WAIT_MS;
    __enable_irq();
    return w;
}
