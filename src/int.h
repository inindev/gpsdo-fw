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
extern volatile uint32_t frequency;
extern volatile uint32_t num_samples;
extern volatile uint32_t device_uptime;
extern volatile uint32_t last_pps_out;
extern volatile bool     pps_out_up;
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
extern          bool     ppb_lock_status;

// For correction algorithms
// OCXO models
typedef enum { OCXO_MODEL_ISOTEMP, OCXO_MODEL_OX256B, OCXO_MODEL_UNKNOWN } ocxo_model_type;
extern ocxo_model_type ocxo_model;
// Correction algorithms
typedef enum { CORRECTION_ALGO_DANKAR, CORRECTION_ALGO_FREDZO, CORRECTION_ALGO_ERIC_H, CORRECTION_ALGO_ERIC_H_PLUS } correction_algo_type;
extern correction_algo_type correction_algorithm;
extern uint32_t correction_factor;
extern uint32_t warmup_time_seconds;

void update_contrast();

uint32_t get_default_correction_factor(correction_algo_type algo);

uint32_t increment_correction_factor_value(correction_algo_type algo, uint32_t value, int increment);

uint32_t get_default_warmup_time(ocxo_model_type model);

#endif
