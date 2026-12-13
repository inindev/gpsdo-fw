#ifndef _INT_H_
#define _INT_H_

#include <stdbool.h>
#include <stdint.h>

// PPS output sync settings (threshold in TIM1 ticks, delay in seconds)
#define DEFAULT_PPS_SYNC_DELAY      10
#define MIN_PPS_SYNC_DELAY          1
#define MAX_PPS_SYNC_DELAY          3600
#define DEFAULT_PPS_SYNC_THRESHOLD  30000
#define MIN_PPS_SYNC_THRESHOLD      100
#define MAX_PPS_SYNC_THRESHOLD      1000000
#define PPS_SYNC_THRESHOLD_STEP     100

extern volatile bool     allow_adjustment;
extern volatile bool     pwm_hold;          // PWM set over the PC port: no correction
extern volatile uint32_t frequency;
extern volatile uint32_t num_samples;
extern volatile uint32_t device_uptime;
extern volatile int8_t   contrast;
extern volatile bool     pps_sync_on;
extern volatile uint32_t pps_sync_delay;
extern volatile uint32_t pps_sync_threshold;
extern volatile int32_t  ppb_frequency;
extern volatile int32_t  ppb_error;
extern volatile int32_t  ppb_correction;
extern volatile int32_t  ppb_millis;
extern volatile int32_t  pps_error;
extern volatile int32_t  pps_millis;
extern volatile uint32_t pps_sync_count;
extern volatile uint8_t  current_state_icon;
extern volatile bool     refresh_screen;
extern volatile bool     sync_pps_out;
extern volatile bool     pps_ppm_auto_sync;
extern volatile bool     pwm_auto_save;
extern volatile bool     update_trend;
extern volatile uint8_t  pps_discard_count;
extern volatile bool     gps_lock_status;
// Sum of the per-second count errors since the warm-up ended: the OCXO's phase against the GPS
// PPS in counts of 1/70 MHz, with an arbitrary origin ($PGDOS PHASE)
extern volatile int32_t  phase_counts;
extern          bool     ppb_lock_status;

// GPS PPS quantization error (qErr) correction, see doc/qerr.md. A u-blox module reports the qErr
// of each PPS in UBX TIM-TP; the inindev loop removes it from the measured phase.
#define QERR_NONE 0x7FFFFFFF            // no qErr for this PPS
// qErr of the last captured PPS as the module reported it, in ps, or QERR_NONE ($PGDOS QERR)
extern volatile int32_t pps_qerr_ps;

// For correction algorithms
// Seconds after power-on before the correction starts
#define DEFAULT_WARMUP_SECONDS 100
// PWM until one is saved (by a calibration, PWM auto-save or the PWM screen)
#define DEFAULT_START_PWM      32000
// Correction algorithms
// The values are stored in the settings and used by $PGDOC,SET,algo; 0-2 were Dankar, Fredzo
// and Eric-H, which are gone (a stored 0-2 starts as inindev)
typedef enum { CORRECTION_ALGO_ERIC_H_PLUS = 3, CORRECTION_ALGO_ININDEV = 4 } correction_algo_type;
extern correction_algo_type correction_algorithm;
extern uint32_t correction_factor;
extern uint32_t warmup_time_seconds;

void update_contrast();

uint32_t get_default_correction_factor(correction_algo_type algo);

uint32_t increment_correction_factor_value(correction_algo_type algo, uint32_t value, int increment);

uint32_t get_default_warmup_time();

#endif
