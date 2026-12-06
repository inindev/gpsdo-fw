#include "main.h"
#include "LCD.h"
#include "eeprom.h"
#include "frequency.h"
#include "fwupdate.h"
#include "gps.h"
#include "menu.h"
#include "int.h"
#include "tim.h"
#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// All times in ms
#define PPS_PULSE_WIDTH         100
// TIM2 counts at 70 MHz / 7000 = 10 kHz
#define TIM2_TICKS_PER_MS       10
#define GPS_FRAME_WAIT_DELAY    10000

// Values read from EEPROM: anything out of range (including the 0xFF.. "unset" pattern) gets the default
static uint32_t ee_value_or_default(uint32_t value, uint32_t min, uint32_t max, uint32_t default_value)
{
    return (value < min || value > max) ? default_value : value;
}

static void set_irq_priorities(void)
{
    // TIM1 (frequency/PPS capture, overflow every 0.94 ms) and TIM2 (PPS output) pre-empt
    // everything else. They share one level so that TIM2 can't interrupt TIM1 bookkeeping
    // (pps_overflows); ties are settled by IRQ number: TIM1_UP, TIM1_CC, then TIM2.
    // USART priorities are set in HAL_UART_MspInit so that UART re-inits keep them.
    HAL_NVIC_SetPriority(TIM1_UP_IRQn, IRQ_PRIORITY_TIMERS, 0);
    HAL_NVIC_SetPriority(TIM1_CC_IRQn, IRQ_PRIORITY_TIMERS, 0);
    HAL_NVIC_SetPriority(TIM2_IRQn, IRQ_PRIORITY_TIMERS, 0);
    HAL_NVIC_SetPriority(DMA1_Channel2_IRQn, IRQ_PRIORITY_OTHERS, 0);
    HAL_NVIC_SetPriority(DMA1_Channel3_IRQn, IRQ_PRIORITY_OTHERS, 0);
    HAL_NVIC_SetPriority(DMA1_Channel7_IRQn, IRQ_PRIORITY_OTHERS, 0);
    HAL_NVIC_SetPriority(EXTI9_5_IRQn, IRQ_PRIORITY_OTHERS, 0);
}

static void pps_output_start(void)
{
    // PPS output pulse ends on a TIM2 CH1 compare interrupt (timing mode, no pin) so that
    // the pulse width doesn't depend on the main loop
    TIM_OC_InitTypeDef sConfigOC = {0};
    sConfigOC.OCMode     = TIM_OCMODE_TIMING;
    sConfigOC.Pulse      = PPS_PULSE_WIDTH * TIM2_TICKS_PER_MS;
    sConfigOC.OCPolarity = TIM_OCPOLARITY_HIGH;
    sConfigOC.OCFastMode = TIM_OCFAST_DISABLE;
    if (HAL_TIM_OC_ConfigChannel(&htim2, &sConfigOC, TIM_CHANNEL_1) != HAL_OK) {
        Error_Handler();
    }
    HAL_TIM_Base_Start_IT(&htim2);
    if (HAL_TIM_OC_Start_IT(&htim2, TIM_CHANNEL_1) != HAL_OK) {
        Error_Handler();
    }
}

void gpsdo(void)
{
    set_irq_priorities();
    pps_output_start();

    EE_Init(&ee_storage, sizeof(ee_storage_t));
    EE_Read();
    // Read OCXO model first since we'll use it to choose PWM starting point
    if (ee_storage.ocxo_model == 0xff) {
        ee_storage.ocxo_model = OCXO_MODEL_UNKNOWN;
    }
    ocxo_model = ee_storage.ocxo_model;
    uint16_t startingPwm;
    if (ee_storage.pwm == 0xffff) {
        // Pwm not initialized choose starting point based on OCXO model
        switch(ocxo_model)
        {
            case OCXO_MODEL_OX256B:
                startingPwm = 38000; // about 2.5V - several of the OX256B units I have show zero error at this control voltage
                break;
            case OCXO_MODEL_ISOTEMP:
            case OCXO_MODEL_UNKNOWN:
            default:
                startingPwm = 32000; // about 2V - typical center value of OCXO control voltage
                break;
        }
    }
    else {
        // Use value stored in eeprom as a starting point
        startingPwm = ee_storage.pwm;
    }
    TIM1->CCR2 = startingPwm;
    if (ee_storage.contrast > 100) {
        ee_storage.contrast = 80;
    }
    contrast = ee_storage.contrast;
    update_contrast();
    if (ee_storage.pps_sync_on == 0xff) {
        ee_storage.pps_sync_on = true;
    }
    pps_sync_on = ee_storage.pps_sync_on;
    ee_storage.pps_sync_delay = ee_value_or_default(ee_storage.pps_sync_delay, MIN_PPS_SYNC_DELAY, MAX_PPS_SYNC_DELAY, DEFAULT_PPS_SYNC_DELAY);
    pps_sync_delay = ee_storage.pps_sync_delay;
    ee_storage.pps_sync_threshold = ee_value_or_default(ee_storage.pps_sync_threshold, MIN_PPS_SYNC_THRESHOLD, MAX_PPS_SYNC_THRESHOLD, DEFAULT_PPS_SYNC_THRESHOLD);
    pps_sync_threshold = ee_storage.pps_sync_threshold;
    if (ee_storage.pps_ppm_auto_sync == 0xff) {
        ee_storage.pps_ppm_auto_sync = true;
    }
    pps_ppm_auto_sync = ee_storage.pps_ppm_auto_sync;
    if (ee_storage.pwm_auto_save == 0xff) {
        ee_storage.pwm_auto_save = true;
    }
    pwm_auto_save = ee_storage.pwm_auto_save;

    if (ee_storage.trend_auto_v == 0xff) {
        ee_storage.trend_auto_v = true;
    }
    trend_auto_v = ee_storage.trend_auto_v;
    if (ee_storage.trend_auto_h == 0xff) {
        ee_storage.trend_auto_h = true;
    }
    trend_auto_h = ee_storage.trend_auto_h;
    if (ee_storage.trend_v_scale == 0xffffffff || ee_storage.trend_v_scale < TREND_MIN_V_SCALE) {
        ee_storage.trend_v_scale = TREND_MIN_V_SCALE;
    }
    trend_v_scale = ee_storage.trend_v_scale;
    // Horizontal scale must be a power of 2 between 1 and TREND_MAX_H_SCALE
    ee_storage.trend_h_scale = ee_value_or_default(ee_storage.trend_h_scale, 1, TREND_MAX_H_SCALE, 1);
    if ((ee_storage.trend_h_scale & (ee_storage.trend_h_scale - 1)) != 0) {
        ee_storage.trend_h_scale = 1;
    }
    trend_h_scale = ee_storage.trend_h_scale;
    // Boot menu
    if (ee_storage.boot_menu == 0xff) {
        ee_storage.boot_menu = 0; // Default to main screen
    }
    menu_set_current_menu(ee_storage.boot_menu);
    // Check for custom gps baudrate
    if (ee_storage.gps_baudrate == 0xffffffff) {
        ee_storage.gps_baudrate = GPS_DEFAULT_BAUDRATE;
    }
    // Stored with a -MIN_TIME_OFFSET bias
    ee_storage.gps_time_offset = ee_value_or_default(ee_storage.gps_time_offset, 0, MAX_TIME_OFFSET - MIN_TIME_OFFSET, -MIN_TIME_OFFSET);
    gps_time_offset = ee_storage.gps_time_offset+MIN_TIME_OFFSET;
    if (ee_storage.gps_date_format == 0xff) {
        ee_storage.gps_date_format = DATE_FORMAT_UTC;
    }
    gps_date_format = ee_storage.gps_date_format;
    if (ee_storage.gps_model == 0xff) {
        ee_storage.gps_model = GPS_MODEL_UNKNOWN;
    }
    gps_model = ee_storage.gps_model;
    // PPB lock threshold (*100)
    ee_storage.ppb_lock_threshold = ee_value_or_default(ee_storage.ppb_lock_threshold, 0, MAX_PPB_LOCK_THRESHOLD, DEFAULT_PPB_LOCK_THRESHOLD);
    ppb_lock_threshold = ee_storage.ppb_lock_threshold;
    // Correction algorithm
    if (ee_storage.correction_algorithm == 0xff) {
        ee_storage.correction_algorithm = CORRECTION_ALGO_ERIC_H_PLUS;
    }
    correction_algorithm = ee_storage.correction_algorithm;
    // Correction factor
    if (ee_storage.correction_factor == 0xffffffff) {
        ee_storage.correction_factor = get_default_correction_factor(correction_algorithm);
    }
    // An increment of 0 only clamps the value to the bounds of the active algorithm
    ee_storage.correction_factor = increment_correction_factor_value(correction_algorithm, ee_storage.correction_factor, 0);
    correction_factor = ee_storage.correction_factor;
    // Warmup time
    ee_storage.warmup_time_seconds = ee_value_or_default(ee_storage.warmup_time_seconds, 0, 1000, get_default_warmup_time(ocxo_model));
    warmup_time_seconds = ee_storage.warmup_time_seconds;
    // PC communication port baud rate
    if (ee_storage.comm_baudrate == 0xffffffff) {
        ee_storage.comm_baudrate = COMM_DEFAULT_BAUDRATE;
    }
    // Custom $PGDOx NMEA frames sending option
    if (ee_storage.gps_comm_send_pgdox == 0xff) {
        ee_storage.gps_comm_send_pgdox = true;
    }
    gps_comm_send_pgdox = ee_storage.gps_comm_send_pgdox;

    gps_start_it();

    menu_set_gps_baudrate(ee_storage.gps_baudrate);
    gps_configure_module();
    menu_set_comm_baudrate(ee_storage.comm_baudrate);
    menu_set_correction_algorithm(correction_algorithm);

    LCD_Init();

    lcd_create_chars();
    init_trend_values();

    // warmup();

    LCD_Clear();

    HAL_Delay(100);
    frequency_start();

    HAL_TIM_Base_Start(&htim3);
    HAL_TIM_Encoder_Start(&htim3, TIM_CHANNEL_ALL);

    bool vco_adjust_allowed = false;

    while (1) {
        uint32_t now = HAL_GetTick();
        if (!vco_adjust_allowed && (now >= (warmup_time_seconds*1000)))
        {   // Start adjusting the VCO after some time
            frequency_allow_adjustment(true);
            vco_adjust_allowed = true;
        }
        if((now - last_frame_receive_time) > GPS_FRAME_WAIT_DELAY)
        {   // We've not been receiving a frame from GPS for too long, try and restart UART
            gps_reconfigure_gps_uart(gps_baudrate);
            last_frame_receive_time = now;
        }
        
        gps_read();
        if (!fwu_run()) {   // a firmware update has the screen while it runs
            menu_run();
        }
    }
}
