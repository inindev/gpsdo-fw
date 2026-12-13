/*
 * inindev: a proportional-integral phase-locked loop (see doc/correction-algorithms.md)
 *
 * The phase is the running sum of the per-second count errors of the 70 MHz counter against the
 * GPS PPS, in counts of 1/70 MHz. The counts telescope, so the sum is the OCXO's phase against
 * the GPS PPS, with an arbitrary fixed origin. A u-blox module reports how far each PPS is off
 * its ideal time (the quantization error qErr, a sawtooth of about +-10 ns, see doc/qerr.md):
 * when it does, that is removed from the phase. The telescoping leaves only the current PPS's
 * error in the sum, so x is corrected by this PPS's qErr less the one at the phase origin.
 * Each second:
 *
 *     x   = phase in seconds
 *     I  <- I - Ki * x                 integrator, in PWM steps
 *     PWM = I - Kp * x
 *     Kp  = 2 zeta / (K tau)           Ki = 1 / (K tau^2)
 *
 * K is the OCXO's tuning gain (fractional frequency per PWM step) from the stored calibration,
 * zeta the damping (0.7) and tau the time constant in seconds. The loop starts at tau = 100 s and
 * doubles it, up to the correction factor setting, each time it has run 3 tau with the phase
 * within 100 ns. Each doubling folds the proportional term into the integrator and restarts the
 * phase at zero, so the PWM doesn't jump.
 *
 * Runs in the PPS capture interrupt. Double precision: the integrator moves by a few
 * ten-thousandths of a step per second, below a float's resolution at PWM values near 36000.
 */

#include "inindev.h"
#include "cal.h"
#include "eeprom.h"
#include "int.h"
#include "tim.h"
#include <stdbool.h>
#include <stdlib.h>

#define COUNTS_PER_SECOND   70000000.0
#define ZETA                0.7
#define TAU_START           100u        // seconds
#define SETTLE_TAUS         3u          // time at a tau before doubling it
#define SETTLED_COUNTS      7           // |phase| under 100 ns to double tau
#define TYPICAL_GAIN        24400u      // ppb x 1e-6 per PWM step, used without a calibration
#define PWM_MAX             65535.0

static int32_t  x_counts;               // phase since the last (re)start, in counts
static int32_t  late_origin_ps;         // qErr correction at the phase origin, ps
static bool     late_origin_set;        // false until a qErr is known since the origin
static double   integrator;             // PWM steps
static double   remainder;              // rounding left over from the last PWM written
static uint32_t tau;                    // seconds, 0 while the loop isn't running
static uint32_t settle;                 // seconds at this tau
static uint32_t last_uptime;            // device_uptime of the last sample

static double gain_per_step(void)
{
    uint32_t g = ee_storage.cal_gain == CAL_GAIN_UNSET ? TYPICAL_GAIN : ee_storage.cal_gain;
    return (double)g * 1e-15;           // ppb x 1e-6 -> fractional frequency
}

void inindev_stop(void)
{
    tau = 0;
}

uint32_t inindev_tau(void)
{
    return tau;
}

static void start(void)
{
    x_counts    = 0;
    late_origin_set = false;
    integrator  = (double)TIM1->CCR2;
    remainder   = 0;
    tau         = TAU_START;
    settle      = 0;
    last_uptime = device_uptime;
}

void inindev_correction_algo(int32_t current_error, int32_t late_ps)
{
    if (tau == 0) {
        start();
    } else if (device_uptime - last_uptime > 3) {
        // No PPS for a while: the PWM was held meanwhile (holdover). Restart the phase, and the
        // gear shifting too after a gap longer than tau.
        uint32_t gap = device_uptime - last_uptime;
        x_counts = 0;
        late_origin_set = false;
        settle   = 0;
        if (gap > tau) {
            tau = TAU_START;
        }
    }
    last_uptime = device_uptime;

    uint32_t target = correction_factor;
    if (tau > target) {
        tau = target;                   // the setting was lowered
    }

    x_counts += current_error;
    double x  = (double)x_counts / COUNTS_PER_SECOND;
    if (late_ps != QERR_NONE) {
        if (!late_origin_set) {
            late_origin_ps  = late_ps;  // first qErr since the origin: no step in the phase
            late_origin_set = true;
        }
        x -= (double)(late_ps - late_origin_ps) * 1e-12;
    }
    double k  = gain_per_step();
    double kp = 2.0 * ZETA / (k * (double)tau);
    double ki = 1.0 / (k * (double)tau * (double)tau);

    double integrator_before = integrator;
    integrator -= ki * x;
    double u = integrator - kp * x;

    // Anti-windup: at an end of the PWM range, the integrator doesn't move further that way
    if ((u > PWM_MAX && integrator > integrator_before) || (u < 0 && integrator < integrator_before)) {
        integrator = integrator_before;
        u          = integrator - kp * x;
    }
    if (u > PWM_MAX) u = PWM_MAX;
    if (u < 0) u = 0;

    // Write the PWM with the rounding remainder carried to the next second
    double  wanted = u + remainder;
    int32_t pwm    = (int32_t)(wanted + 0.5);
    if (pwm > (int32_t)PWM_MAX) pwm = (int32_t)PWM_MAX;
    if (pwm < 0) pwm = 0;
    remainder = wanted - (double)pwm;
    ppb_correction = pwm - (int32_t)TIM1->CCR2;
    TIM1->CCR2     = (uint32_t)pwm;

    // Gear shift
    settle++;
    if (tau < target && settle >= SETTLE_TAUS * tau && (x < 0 ? -x : x) * COUNTS_PER_SECOND < SETTLED_COUNTS) {
        integrator -= kp * x;           // fold the P term in: the PWM stays where it is
        x_counts    = 0;                // the corrected phase restarts at zero
        late_origin_ps  = late_ps;
        late_origin_set = late_ps != QERR_NONE;
        tau         = tau * 2 > target ? target : tau * 2;
        settle      = 0;
    }
}
