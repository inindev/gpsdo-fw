#ifndef _EEPROM_H_
#define _EEPROM_H_

#include "ee.h"
#include <stdint.h>

typedef struct
{
    uint16_t pwm;
    uint8_t  contrast;
    /* Reading boolean from EEPROM results in unpredictable behavior so we use a char and cast it to a boolean */
    uint8_t  pps_sync_on;
    uint32_t pps_sync_delay;
    uint32_t pps_sync_threshold;
    uint8_t  pps_ppm_auto_sync;
    uint8_t  pwm_auto_save;
    uint8_t  trend_auto_h;
    uint8_t  trend_auto_v;
    uint32_t trend_v_scale;
    uint32_t trend_h_scale;
    uint8_t  boot_menu;
    uint32_t gps_baudrate;
    uint32_t gps_time_offset;
    uint8_t  gps_date_format;
    uint8_t  gps_model;
    uint32_t ppb_lock_threshold;
    uint8_t  ocxo_model;            // unused since the OCXO calibration: kept so older settings load
    uint8_t  correction_algorithm;
    uint32_t correction_factor;
    uint32_t warmup_time_seconds;
    uint32_t comm_baudrate;
    uint8_t  gps_comm_send_pgdox;
    // OCXO calibration (cal.c); all 0xFF when there is none
    uint8_t  cal_checks;
    uint16_t cal_zero;
    uint16_t cal_delta;
    uint16_t cal_resid;             // largest residual, ppb/100
    uint32_t cal_gain;              // ppb x 1e-6 per PWM step
    uint32_t cal_date;              // YYMMDD, UTC
} ee_storage_t;

extern ee_storage_t ee_storage;

#endif
