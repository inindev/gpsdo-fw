/*
 * OCXO calibration: measures how much the frequency changes per PWM step (the gain) and the
 * PWM value that gives exactly 10 MHz (the zero point). See doc/ocxo-calibration.md.
 *
 * The PWM is held at seven levels around its current value P0, one step each:
 *   P0, P0+D, P0+2D, P0, P0-D, P0-2D, P0
 * The first CAL_SETTLE_SECONDS of a step are left out; the rest gives the step's mean frequency
 * error from the summed one-second counts, and its uncertainty from the scatter of the
 * CAL_BLOCK_SECONDS block sums. The three P0 steps measure the drift, which is removed before a
 * straight line is fitted to frequency against PWM.
 *
 * Units: frequencies in milli-ppb (mppb) inside, centi-ppb (cppb) in the messages; the gain in
 * ppb x 1e-6 per PWM step (24400 = 0.0244 ppb per step). One 70 MHz cycle per second is
 * 1e9 / 70e6 = 14.29 ppb.
 *
 * The PPS interrupt only accumulates (cal_pps). Everything else runs from the main loop
 * (cal_run), which processes a finished step before the next one starts.
 */

#include "cal.h"
#include "LCD.h"
#include "eeprom.h"
#include "frequency.h"
#include "fwupdate.h"
#include "gps.h"
#include "int.h"
#include "main.h"
#include "menu.h"
#include "pccmd.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CAL_LEVELS              7
#define CAL_STEP_SECONDS        180     // default step length
#define CAL_STEP_SECONDS_MIN    120
#define CAL_STEP_SECONDS_MAX    3600
#define CAL_SETTLE_SECONDS      60      // left out at the start of each step
#define CAL_BLOCK_SECONDS       20      // block length for the uncertainty
#define CAL_DELTA_START         1000
#define CAL_DELTA_MAX           8000
#define CAL_MIN_STEP_MPPB       5000    // step 2 must move the frequency this much, else D doubles
#define CAL_DRIFT_LIMIT_MPPB    1000    // largest spread of the three P0 steps
#define CAL_NOISY_GAIN_PERCENT  3       // a larger gain uncertainty marks the result noisy
#define CAL_GAIN_MIN            1000    // 0.001 ppb per step
#define CAL_GAIN_MAX            500000  // 0.5 ppb per step
#define CAL_PPS_GAP_MS          3000    // a longer gap in the PPS restarts the step
#define CAL_MAX_RESTARTS        5
#define CAL_NO_PPS_ABORT_MS     600000  // no PPS for this long ends the calibration
#define CAL_AUTO_UPTIME         1800    // automatic first calibration: seconds after power-on
#define CAL_AUTO_FIX_SECONDS    600     // and seconds with a continuous fix
#define CAL_ERROR_SHOW_MS       30000
#define CAL_SAVED_SHOW_MS       5000
#define CAL_CONFIRM_MS          10000

// Result check bits, as in the settings and in CALRES
#define CAL_CHECK_NOISY         0x01    // the gain's uncertainty above CAL_NOISY_GAIN_PERCENT
#define CAL_CHECK_BEND          0x02    // gains above and below P0 differ by more than 20%
#define CAL_CHECK_RETRIED       0x04    // the P0 steps disagreed once and the cycle ran again

typedef enum { CAL_IDLE, CAL_RUNNING, CAL_RESULT, CAL_ERROR, CAL_SAVED } cal_state_t;

static const int8_t level_k[CAL_LEVELS] = { 0, 1, 2, 0, -1, -2, 0 };

// Filled by the PPS interrupt
static volatile struct {
    bool     active;
    bool     done;
    uint8_t  restarts;
    uint8_t  sat_min;
    uint8_t  sat_max;
    uint8_t  blocks;
    uint16_t n;             // samples in this step, settling included
    int32_t  block;         // sum of the current block
    int32_t  sum;           // sum of the measured samples
    int64_t  block_sq;      // sum of the squared block sums
    uint32_t last_ms;       // last sample
} acc;

typedef struct {
    int32_t  mean;          // mppb
    uint16_t unc;           // cppb
    uint8_t  sat_min;
    uint8_t  sat_max;
    uint32_t t;             // middle of the measured part, seconds since the start
} cal_level_t;

static volatile cal_state_t state = CAL_IDLE;
static cal_level_t levels[CAL_LEVELS];
static uint16_t    step_seconds;
static uint16_t    delta;
static uint16_t    p0;           // middle level
static uint16_t    p_start;      // PWM before the calibration
static uint8_t     step;
static bool        retried;
static bool        auto_run;
static bool        auto_done;
static uint32_t    start_uptime;
static uint32_t    fix_since;
static const char* err_reason;
static uint8_t     restarts_sent;    // step restarts already reported to the PC

// Result
static int32_t  res_gain;
static int32_t  res_gain_up;
static int32_t  res_gain_down;
static int32_t  res_gain_unc;   // one standard deviation, same unit as the gain
static uint16_t res_zero;
static int16_t  res_drift;      // cppb
static uint16_t res_resid;      // cppb
static uint8_t  res_checks;

// Display and knob
static bool     ui_owned;
static bool     ui_confirm;     // asking "Stop?"
static bool     ui_yes;
static uint16_t ui_encoder;
static uint32_t ui_since;       // when the confirm, error or saved screen appeared
static uint32_t ui_drawn;

bool cal_busy(void) { return state == CAL_RUNNING; }
bool cal_running(void) { return state == CAL_RUNNING; }

void cal_pps(uint32_t frequency)
{
    if (!acc.active || acc.done) {
        return;
    }
    uint32_t now = HAL_GetTick();
    if (acc.n > 0 && now - acc.last_ms > CAL_PPS_GAP_MS) {
        // The PPS stopped: measure this step again from the start
        acc.n        = 0;
        acc.block    = 0;
        acc.sum      = 0;
        acc.block_sq = 0;
        acc.blocks   = 0;
        acc.sat_min  = 0xFF;
        acc.sat_max  = 0;
        acc.restarts++;
    }
    acc.last_ms = now;

    int32_t error = (int32_t)frequency - TARGET_FREQ;
    if (error > 2000 || error < -2000) {
        return;     // a glitch, not the OCXO
    }
    acc.n++;
    if (acc.n <= CAL_SETTLE_SECONDS) {
        return;
    }
    acc.sum   += error;
    acc.block += error;
    if (num_sats < acc.sat_min) acc.sat_min = num_sats;
    if (num_sats > acc.sat_max) acc.sat_max = num_sats;
    if ((acc.n - CAL_SETTLE_SECONDS) % CAL_BLOCK_SECONDS == 0) {
        acc.block_sq += (int64_t)acc.block * acc.block;
        acc.blocks++;
        acc.block = 0;
    }
    if (acc.n >= step_seconds) {
        acc.done = true;
    }
}

static uint16_t level_pwm(uint8_t i)
{
    return (uint16_t)(p0 + level_k[i] * (int32_t)delta);
}

static uint32_t seconds_left(void)
{
    uint32_t n = acc.n;
    return (uint32_t)(CAL_LEVELS - step) * step_seconds - (n < step_seconds ? n : step_seconds);
}

static int64_t div_round(int64_t a, int64_t b)
{
    if (b < 0) {
        a = -a;
        b = -b;
    }
    return (a >= 0 ? a + b / 2 : a - b / 2) / b;
}

static uint32_t isqrt64(uint64_t v)
{
    uint64_t r = 0, bit = (uint64_t)1 << 62;
    while (bit > v) bit >>= 2;
    while (bit) {
        if (v >= r + bit) {
            v -= r + bit;
            r = (r >> 1) + bit;
        } else {
            r >>= 1;
        }
        bit >>= 2;
    }
    return (uint32_t)r;
}

static void send_step(void)
{
    pc_reply("PGDOU,CALSTEP,%u,%u,%u,%u,%lu", step + 1, CAL_LEVELS, level_pwm(step), step_seconds, seconds_left());
}

static void send_level(uint8_t i)
{
    pc_reply("PGDOU,CALLVL,%u,%u,%ld,%u,%u,%u,%lu", i + 1, level_pwm(i), (long)div_round(levels[i].mean, 10),
             levels[i].unc, levels[i].sat_min, levels[i].sat_max, levels[i].t);
}

static void send_result(void)
{
    pc_reply("PGDOU,CALRES,%ld,%u,%d,%u,%u,%ld,%ld,%ld", res_gain, res_zero, res_drift, res_resid, res_checks,
             res_gain_up, res_gain_down, res_gain_unc);
}

static void send_info(void)
{
    if (ee_storage.cal_gain == CAL_GAIN_UNSET) {
        pc_reply("PGDOU,CALINFO,NONE");
    } else {
        pc_reply("PGDOU,CALINFO,%lu,%u,%lu,%u,%u,%u", ee_storage.cal_gain, ee_storage.cal_zero, ee_storage.cal_date,
                 ee_storage.cal_delta, ee_storage.cal_resid, ee_storage.cal_checks);
    }
}

static void step_begin(uint8_t i)
{
    step       = i;
    TIM1->CCR2 = level_pwm(i);
    __disable_irq();
    acc.n        = 0;
    acc.block    = 0;
    acc.sum      = 0;
    acc.block_sq = 0;
    acc.blocks   = 0;
    acc.sat_min  = 0xFF;
    acc.sat_max  = 0;
    acc.last_ms  = HAL_GetTick();
    acc.done     = false;
    acc.active   = true;
    __enable_irq();
    send_step();
}

static void cycle_begin(void)
{
    uint32_t span = 2u * delta;
    p0 = p_start < span ? span : (p_start > 0xFFFF - span ? 0xFFFF - span : p_start);
    step_begin(0);
}

static void stop_measuring(void)
{
    acc.active = false;
    TIM1->CCR2 = p_start;
}

static void fail(const char* reason)
{
    if (state == CAL_RUNNING) {
        stop_measuring();
    }
    err_reason = reason;
    state      = CAL_ERROR;
    ui_since   = HAL_GetTick();
    pc_reply("PGDOU,CALERR,%s", reason);
}

static void save(void)
{
    ee_storage.cal_gain   = (uint32_t)res_gain;
    ee_storage.cal_zero   = res_zero;
    ee_storage.cal_delta  = delta;
    ee_storage.cal_resid  = res_resid;
    ee_storage.cal_checks = res_checks;
    ee_storage.cal_date   = gps_utc_date;
    ee_storage.pwm        = res_zero;
    TIM1->CCR2            = res_zero;
    save_config();
}

static bool start(uint16_t seconds, bool automatic)
{
    if (state == CAL_RUNNING || state == CAL_RESULT) {
        pc_reply("PGDOU,CALERR,BUSY");
        return false;
    }
    if (!frequency_adjustment_allowed()) {
        fail("WARMUP");
        return false;
    }
    if (!gps_lock_status) {
        fail("NOGPS");
        return false;
    }
    step_seconds = seconds;
    delta        = CAL_DELTA_START;
    p_start      = (uint16_t)TIM1->CCR2;
    retried      = false;
    auto_run     = automatic;
    start_uptime = device_uptime;
    acc.restarts  = 0;
    restarts_sent = 0;
    state         = CAL_RUNNING;
    ui_confirm   = false;
    cycle_begin();
    return true;
}

void cal_start_from_menu(void)
{
    start(CAL_STEP_SECONDS, false);
}

// The step that just ended: store its level, then go on
static void level_done(void)
{
    __disable_irq();
    int32_t  sum      = acc.sum;
    int64_t  block_sq = acc.block_sq;
    uint8_t  blocks   = acc.blocks;
    uint8_t  sat_min  = acc.sat_min;
    uint8_t  sat_max  = acc.sat_max;
    acc.active = false;
    __enable_irq();

    uint32_t     measured = step_seconds - CAL_SETTLE_SECONDS;
    cal_level_t* l        = &levels[step];
    // mppb = counts * 1e12 / (70e6 * seconds)
    l->mean    = (int32_t)div_round((int64_t)sum * 100000, 7 * (int64_t)measured);
    l->sat_min = sat_min;
    l->sat_max = sat_max;
    l->t       = device_uptime - start_uptime - measured / 2;
    // Standard error of the mean from the scatter of the block sums. The block means are
    // b * 100000 / (7 * 20) mppb; se^2 = (n * sum(b^2) - sum(b)^2) / (n^2 (n - 1)).
    l->unc = 0xFFFF;
    if (blocks >= 2) {
        int64_t num = (int64_t)blocks * block_sq - (int64_t)sum * sum;
        if (num < 0) num = 0;
        if (num > 1000000000000LL) num = 1000000000000LL;    // far beyond the noisy limit anyway
        uint64_t se_mppb_sq = (uint64_t)num * 510204u / ((uint64_t)blocks * blocks * (blocks - 1));  // (100000/140)^2
        uint32_t unc        = (isqrt64(se_mppb_sq) + 5) / 10;
        l->unc              = unc > 0xFFFF ? 0xFFFF : (uint16_t)unc;
    }
    send_level(step);

    if (step == 1 && labs(levels[1].mean - levels[0].mean) < CAL_MIN_STEP_MPPB) {
        // Too small a change to measure well: double the step size and start again
        if (2u * delta > CAL_DELTA_MAX) {
            fail("GAIN");
            return;
        }
        delta *= 2;
        cycle_begin();
        return;
    }
    if (step < CAL_LEVELS - 1) {
        step_begin(step + 1);
        return;
    }

    // All levels measured. The three P0 steps must agree.
    int32_t b0 = levels[0].mean, b3 = levels[3].mean, b6 = levels[6].mean;
    int32_t bmax = b0 > b3 ? (b0 > b6 ? b0 : b6) : (b3 > b6 ? b3 : b6);
    int32_t bmin = b0 < b3 ? (b0 < b6 ? b0 : b6) : (b3 < b6 ? b3 : b6);
    // Noise alone also spreads them: only a spread well beyond the steps' uncertainty is drift
    uint32_t umax  = levels[0].unc > levels[3].unc ? levels[0].unc : levels[3].unc;
    umax           = umax > levels[6].unc ? umax : levels[6].unc;
    int32_t  limit = CAL_DRIFT_LIMIT_MPPB;
    if ((int32_t)(umax * 10 * 4) > limit) limit = (int32_t)(umax * 10 * 4);    // ~3 sigma of a difference
    if (bmax - bmin > limit) {
        if (!retried) {
            retried = true;
            cycle_begin();
        } else {
            fail("DRIFT");
        }
        return;
    }

    // Drift: least-squares line through the P0 steps, removed from every level so that each one
    // reads as if measured at the last step (the zero point then fits the OCXO as it is now).
    // With T = 3t - (t0 + t3 + t6): slope = 3 * sum(T y) / sum(T^2), and the correction at level
    // i is slope * (t_i - t6) = sum(T y) * (T_i - T_6) / sum(T^2).
    int64_t st = (int64_t)levels[0].t + levels[3].t + levels[6].t;
    int64_t dn = 0, dd = 0;
    static const uint8_t base[3] = { 0, 3, 6 };
    for (int j = 0; j < 3; j++) {
        int64_t T = 3 * (int64_t)levels[base[j]].t - st;
        dn += T * levels[base[j]].mean;
        dd += T * T;
    }
    int64_t y[CAL_LEVELS];
    for (int i = 0; i < CAL_LEVELS; i++) {
        int64_t dT = 3 * ((int64_t)levels[i].t - levels[6].t);
        y[i]       = levels[i].mean - (dd ? div_round(dn * dT, dd) : 0);
    }
    int64_t y0 = div_round(y[0] + y[3] + y[6], 3);     // frequency at P0, drift removed

    // Straight line y = a + K x with x = PWM - P0
    int64_t sx = 0, sy = 0, sxx = 0, sxy = 0;
    for (int i = 0; i < CAL_LEVELS; i++) {
        int64_t x = level_k[i] * (int64_t)delta;
        sx += x;
        sy += y[i];
        sxx += x * x;
        sxy += x * y[i];
    }
    const int64_t n  = CAL_LEVELS;
    int64_t       kn = n * sxy - sx * sy;      // K = kn / kd mppb per step
    int64_t       kd = n * sxx - sx * sx;
    int64_t       an = sy * kd - kn * sx;      // a = an / (n kd) mppb
    res_gain         = (int32_t)div_round(kn * 1000, kd);
    if (kn <= 0 || res_gain < CAL_GAIN_MIN || res_gain > CAL_GAIN_MAX) {
        fail("GAIN");
        return;
    }
    // Zero point: P0 - f(P0) / K, from the frequency measured at P0 rather than the fitted
    // line, so that a bend in the tuning curve doesn't move it
    int64_t zero = (int64_t)p0 - div_round(y0 * kd, kn);
    if (zero < 0 || zero > 0xFFFF) {
        fail("RANGE");
        return;
    }
    res_zero = (uint16_t)zero;

    int64_t max_resid = 0;
    for (int i = 0; i < CAL_LEVELS; i++) {
        int64_t x = level_k[i] * (int64_t)delta;
        int64_t r = div_round(n * kd * y[i] - an - n * kn * x, n * kd);
        if (llabs(r) > max_resid) max_resid = llabs(r);
    }
    max_resid = (max_resid + 5) / 10;
    res_resid = max_resid > 0xFFFF ? 0xFFFF : (uint16_t)max_resid;

    res_gain_up    = (int32_t)div_round((y[2] - y0) * 1000, 2 * (int64_t)delta);
    res_gain_down  = (int32_t)div_round((y0 - y[5]) * 1000, 2 * (int64_t)delta);
    res_drift      = (int16_t)div_round(levels[6].mean - levels[0].mean, 10);

    // Gain uncertainty from the levels' uncertainties: sqrt(sum((x - xm)^2 s_i^2)) / sum((x - xm)^2).
    // Once per calibration, so floating point is fine here.
    double xm = (double)sx / n, sw = 0;
    for (int i = 0; i < CAL_LEVELS; i++) {
        double dx = level_k[i] * (double)delta - xm;
        double si = levels[i].unc * 10.0;      // mppb
        sw += dx * dx * si * si;
    }
    double gain_unc = sqrt(sw) / ((double)kd / n) * 1000.0;
    res_gain_unc    = gain_unc > 1e9 ? 1000000000 : (int32_t)(gain_unc + 0.5);

    res_checks = retried ? CAL_CHECK_RETRIED : 0;
    if (100.0 * gain_unc > CAL_NOISY_GAIN_PERCENT * (double)res_gain) res_checks |= CAL_CHECK_NOISY;
    if (5 * labs(res_gain_up - res_gain_down) > res_gain) res_checks |= CAL_CHECK_BEND;

    stop_measuring();
    state = CAL_RESULT;
    send_result();

    if (auto_run) {
        // Nobody to ask: keep a clean result, or a noisy one when nothing is stored
        if (!(res_checks & CAL_CHECK_NOISY) || ee_storage.cal_gain == CAL_GAIN_UNSET) {
            save();
            send_info();
            state    = CAL_SAVED;
            ui_since = HAL_GetTick();
        } else {
            state = CAL_IDLE;
        }
    }
}

void cal_command(const char* args)
{
    uint32_t value;
    if (strcmp(args, "INFO") == 0) {
        send_info();
        if (state == CAL_RUNNING) {
            for (uint8_t i = 0; i < step; i++) send_level(i);
            send_step();
        } else if (state == CAL_RESULT) {
            for (uint8_t i = 0; i < CAL_LEVELS; i++) send_level(i);
            send_result();
        }
    } else if (strcmp(args, "START") == 0) {
        start(CAL_STEP_SECONDS, false);
    } else if (strncmp(args, "START,", 6) == 0 && pc_parse_uint(args + 6, &value, 4)
               && value >= CAL_STEP_SECONDS_MIN && value <= CAL_STEP_SECONDS_MAX) {
        // Whole blocks only
        start((uint16_t)((value + CAL_BLOCK_SECONDS - 1) / CAL_BLOCK_SECONDS * CAL_BLOCK_SECONDS), false);
    } else if (strcmp(args, "CANCEL") == 0) {
        if (state == CAL_RUNNING) {
            stop_measuring();
            state = CAL_IDLE;
            pc_reply("PGDOU,CALERR,CANCELLED");
        }
    } else if (strcmp(args, "SAVE") == 0 || strcmp(args, "DISCARD") == 0) {
        if (state != CAL_RESULT) {
            pc_reply("PGDOU,CALERR,NONE");
            return;
        }
        if (args[0] == 'S') {
            save();
        }
        state = CAL_IDLE;
        send_info();
    }
}

// Front panel ------------------------------------------------------------------------------

static int encoder_step(void)
{
    uint16_t value = TIM3->CNT / 2;
    if (value == ui_encoder) {
        return 0;
    }
    int inc = value < ui_encoder ? -1 : +1;
    if (value == 32767 && ui_encoder == 0) inc = -1;
    if (value == 0 && ui_encoder == 32767) inc = +1;
    ui_encoder = value;
    return inc;
}

static void draw(const char* line0, const char* line1)
{
    char buf[9];
    snprintf(buf, sizeof(buf), "%-8.8s", line0);
    LCD_Puts(0, 0, buf);
    snprintf(buf, sizeof(buf), "%-8.8s", line1);
    LCD_Puts(0, 1, buf);
}

static const char* reason_text(void)
{
    if (strcmp(err_reason, "NOGPS") == 0) return "No GPS";
    if (strcmp(err_reason, "WARMUP") == 0) return "Warm-up";
    if (strcmp(err_reason, "DRIFT") == 0) return "Drift";
    if (strcmp(err_reason, "GAIN") == 0) return "Gain";
    if (strcmp(err_reason, "RANGE") == 0) return "Range";
    return err_reason;
}

static bool ui_run(uint32_t now)
{
    if (state == CAL_IDLE) {
        if (ui_owned) {
            ui_owned = false;
            menu_resume();
        }
        return false;
    }
    if (!ui_owned) {
        ui_owned   = true;
        ui_encoder = TIM3->CNT / 2;
        ui_yes     = true;
        ui_drawn   = 0;
        LCD_Clear();
    }
    int  inc   = encoder_step();
    bool click = rotary_get_click();
    char line0[12], line1[12];

    switch (state) {
        case CAL_RUNNING:
            if (ui_confirm) {
                if (inc) ui_yes = !ui_yes;
                if (click) {
                    ui_confirm = false;
                    if (ui_yes) {
                        stop_measuring();
                        state = CAL_IDLE;
                        pc_reply("PGDOU,CALERR,CANCELLED");
                        return true;
                    }
                } else if (now - ui_since > CAL_CONFIRM_MS) {
                    ui_confirm = false;
                }
            } else if (click) {
                ui_confirm = true;
                ui_yes     = false;
                ui_since   = now;
            }
            snprintf(line0, sizeof(line0), "CAL %u/%u", step + 1, CAL_LEVELS);
            if (ui_confirm) {
                snprintf(line1, sizeof(line1), "Stop? %c", ui_yes ? 'Y' : 'N');
            } else if (now - acc.last_ms > CAL_PPS_GAP_MS) {
                snprintf(line1, sizeof(line1), "No GPS");
            } else {
                uint32_t left = seconds_left();
                snprintf(line1, sizeof(line1), "%3lu:%02lu", left / 60, left % 60);
            }
            break;
        case CAL_RESULT:
            if (inc) ui_yes = !ui_yes;
            if (click) {
                if (ui_yes) save();
                state = CAL_IDLE;
                send_info();
                return true;
            }
            switch ((now / 2000) % 3) {
                case 0:
                    snprintf(line0, sizeof(line0), "K.%05lu", (unsigned long)res_gain / 10);
                    break;
                case 1:
                    snprintf(line0, sizeof(line0), "Z %u", res_zero);
                    break;
                default:
                    snprintf(line0, sizeof(line0), "%s", (res_checks & CAL_CHECK_NOISY) ? "Noisy" : (res_checks & CAL_CHECK_BEND) ? "Bend" : "Good");
                    break;
            }
            snprintf(line1, sizeof(line1), "Save? %c", ui_yes ? 'Y' : 'N');
            break;
        case CAL_ERROR:
            if (click || now - ui_since > CAL_ERROR_SHOW_MS) {
                state = CAL_IDLE;
                return true;
            }
            snprintf(line0, sizeof(line0), "CAL ERR");
            snprintf(line1, sizeof(line1), "%s", reason_text());
            break;
        case CAL_SAVED:
        default:
            if (click || now - ui_since > CAL_SAVED_SHOW_MS) {
                state = CAL_IDLE;
                return true;
            }
            snprintf(line0, sizeof(line0), "CAL OK");
            snprintf(line1, sizeof(line1), "Saved");
            break;
    }
    if (now - ui_drawn >= 250 || inc || click) {
        ui_drawn = now;
        draw(line0, line1);
    }
    return true;
}

bool cal_run(void)
{
    uint32_t now = HAL_GetTick();

    if (state == CAL_IDLE && !auto_done) {
        // Automatic calibration, once per power-on, when none (or only a noisy one) is stored
        if (gps_lock_status) {
            if (fix_since == 0) fix_since = device_uptime;
        } else {
            fix_since = 0;
        }
        bool needed = ee_storage.cal_gain == CAL_GAIN_UNSET || (ee_storage.cal_checks & CAL_CHECK_NOISY);
        if (needed && frequency_adjustment_allowed() && !pwm_hold && !fwu_active() && device_uptime >= CAL_AUTO_UPTIME
            && fix_since != 0 && device_uptime - fix_since >= CAL_AUTO_FIX_SECONDS) {
            auto_done = true;
            start(CAL_STEP_SECONDS, true);
        }
    }

    if (state == CAL_RUNNING) {
        if (acc.restarts > CAL_MAX_RESTARTS || now - acc.last_ms > CAL_NO_PPS_ABORT_MS) {
            fail("NOGPS");
        } else if (acc.done) {
            level_done();
        } else if (acc.restarts != restarts_sent) {
            restarts_sent = acc.restarts;
            send_step();    // the step started again after a PPS gap: new time left
        }
    }

    return ui_run(now);
}
