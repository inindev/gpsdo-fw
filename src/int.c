#include "int.h"
#include "LCD.h"
#include "frequency.h"
#include "tim.h"
#include "menu.h"
#include <stdlib.h>
#include <string.h>

volatile bool     allow_adjustment = false;
volatile uint32_t previous_capture = 0;
volatile uint32_t frequency        = 0;
volatile uint32_t capture          = 0;
volatile uint32_t pps_capture      = 0;
volatile uint32_t num_samples      = 0;
volatile uint32_t timer_overflows  = 0;
volatile uint32_t pps_overflows    = 0;
volatile uint32_t device_uptime    = 0;
volatile uint8_t  first            = 1;
volatile int8_t   contrast         = 0;
volatile bool     pps_sync_on      = false;
volatile uint32_t pps_sync_delay   = DEFAULT_PPS_SYNC_DELAY;
volatile uint32_t pps_sync_threshold = DEFAULT_PPS_SYNC_THRESHOLD;
volatile uint32_t last_pps         = 0;
volatile bool     pps_led_toogle   = false;
volatile bool     blink_toggle     = false;
volatile int32_t  ppb_frequency    = 0;
volatile int32_t  ppb_error        = 0;
volatile int32_t  ppb_correction   = 0;
volatile int32_t  ppb_millis       = 0;
volatile int32_t  pps_error        = 0;
volatile int32_t  pps_millis       = 0;
volatile uint32_t pps_shift_count  = 0;
volatile uint32_t pps_sync_count   = 0;
// Icon to shwow at the top right corner of the screen
volatile uint8_t  current_state_icon = ' ';
volatile bool     refresh_screen   = false;
volatile bool     sync_pps_out     = false;
volatile bool     pps_ppm_auto_sync= false;
volatile bool     pwm_auto_save    = false;
volatile bool     update_trend     = false;
volatile uint8_t  pps_discard_count = 0;

// Lock outputs
volatile bool     gps_lock_status  = false;
bool              ppb_lock_status  = false;

const char spinner[]   = "\1\2\3";
uint8_t    pps_spinner = 0;

// For default PWM value
ocxo_model_type  ocxo_model = OCXO_MODEL_UNKNOWN;
// For correction algorythms
correction_algo_type  correction_algorithm = CORRECTION_ALGO_FREDZO;
uint32_t              correction_factor = 1;
// Warmup time in seconds
uint32_t warmup_time_seconds = 0;

void HAL_TIM_PeriodElapsedCallback(TIM_HandleTypeDef* htim)
{
    if (htim == &htim1) {
        timer_overflows++;
        pps_overflows++;
    } else if (htim == &htim2) {
        // TIM2 is configure for 1 second count
        // Snapshot TIM1 at the PPS output instant (CNT first, then the update flag:
        // a wrap between the two reads then shows up as flag set with a large count)
        uint32_t tim1_count = TIM1->CNT;
        bool tim1_overflow_pending = __HAL_TIM_GET_FLAG(&htim1, TIM_FLAG_UPDATE) != RESET;
        // PPS output signal
        HAL_GPIO_WritePin(PPS_OUTPUT_GPIO_Port, PPS_OUTPUT_Pin, 1);
        pps_capture = tim1_count;
        // A pending TIM1 wrap with a small count happened before the snapshot but will
        // still be counted into pps_overflows when TIM1 is serviced: start at -1 so it
        // cancels out. A large count means the wrap came after the snapshot and counts.
        pps_overflows = (tim1_overflow_pending && tim1_count < 0x8000) ? (uint32_t)-1 : 0;
        // PPS LED1 blink
        HAL_GPIO_WritePin(LED1_GPIO_Port, LED1_Pin, pps_led_toogle);
        pps_led_toogle = !pps_led_toogle;
        // Update uptime
        device_uptime++;

        if(HAL_GetTick() - last_pps > 1500)
        {   // No GPS PPS output, blink 'x' icon
            current_state_icon = blink_toggle ? NO_SAT_ICON_CODE : ' ';
            blink_toggle = !blink_toggle;
            refresh_screen = true;
            if(gps_lock_status)
            {   // GPS lock lost => update status
                gps_lock_status = false;
                HAL_GPIO_WritePin(GPS_LOCK_OUTPUT_GPIO_Port, GPS_LOCK_OUTPUT_Pin, 1);
            }
        }
    }
}

// TIM2 CH1 compare (no pin) fires PPS_PULSE_WIDTH after the TIM2 update
void HAL_TIM_OC_DelayElapsedCallback(TIM_HandleTypeDef* htim)
{
    if (htim == &htim2 && htim->Channel == HAL_TIM_ACTIVE_CHANNEL_1) {
        // End of PPS output pulse
        HAL_GPIO_WritePin(PPS_OUTPUT_GPIO_Port, PPS_OUTPUT_Pin, 0);
    }
}

static int32_t compute_square_adjustment(int32_t error, uint32_t factor, uint32_t factor_increment)
{
    int32_t result = ((float)(abs(error) * error))*((factor/10)+factor_increment);
    // Prevent from returning 0
    if(result == 0) result = ((error>=0) ? 1 : -1);
    // Limit adjustment to reasonable values
    if(result > 1000) result = 1000;
    if(result < -1000) result = -1000;
    return result;
}

static void apply_adjustment(int32_t adjustment)
{
    int32_t current = (int32_t)TIM1->CCR2;
    int32_t target  = current + adjustment;

    if (target > 0xFFFF) {
        TIM1->CCR2 = 0xFFFF;
    } else if (target < 0) {
        TIM1->CCR2 = 0;
    } else {
        TIM1->CCR2 = target;
    }
}

void dankar_correction_algo(int32_t current_error)
{
    if (current_error != 0) {
        // Use error^2 to adjust PWM for larger errors, but preserve sign.
        // Make even smaller adjustments close to 0.
        // This is all just guesses and should be investigated more fully.
        int32_t adjustment = 0;

        if (abs(current_error) > 10) {
            adjustment = compute_square_adjustment(current_error,correction_factor,1);
        } else if (abs(current_error) > 2) {
            adjustment = compute_square_adjustment(current_error,correction_factor,0);
        } else {
            adjustment = current_error;
        }
        // Apply it
        apply_adjustment(-adjustment);
        ppb_correction = -adjustment;
    }
    else {
        ppb_correction = 0;
    }
}

void fredzo_correction_algo(int32_t current_error)
{
    if (current_error != 0) {
        int32_t adjustment = 0;
        if (abs(current_error) >= 16) {
            adjustment = compute_square_adjustment(current_error,correction_factor,2);
        } else if (abs(current_error) >= 8) {
            adjustment = compute_square_adjustment(current_error,correction_factor,1);
        } else if (abs(current_error) >= 2) {
            adjustment = compute_square_adjustment(current_error,correction_factor,0);
        } else {
            adjustment = current_error;
        }
        // Apply it
        apply_adjustment(-adjustment);
        ppb_correction = -adjustment;
    }
    else {
        ppb_correction = 0;
    }
}

void eric_h_correction_algo(bool overshootSuppression, int32_t current_error)
{
    const float  ema_a      = 0.33f;
    static float ema_err_hz = 0.0f;

    int32_t current_ppb = frequency_get_ppb();
    int32_t adjustment = 0;

    if (current_ppb != PPB_UNSET_VALUE)
    {
        ema_err_hz = overshootSuppression
            ? ema_a * current_error + ((1 - ema_a) * ema_err_hz)
            : 0.0f;

        if (abs(current_ppb) > 0)
        {
            const int factor = correction_factor;
            int interval = 1;

            // Calculate adjustment.
            adjustment = -current_ppb / factor;
            if (adjustment == 0)
            {
                // Adjustment is less than 1 per interval.
                adjustment = current_ppb > 0 ? -1 : 1;
                interval = factor / (abs(current_ppb) % factor);
            }

            if (overshootSuppression &&
                (ema_err_hz == 0 || ((ema_err_hz > 0) != (current_ppb > 0))))
            {
                adjustment = 0;
            }

            // Apply adjustment.
            if (device_uptime % interval == 0)
            {
                apply_adjustment(adjustment);
            }
            else
            {
                adjustment = 0;
            }
        }
    }
    ppb_correction = adjustment;
}

// This gets run each time PPS goes high
void HAL_TIM_IC_CaptureCallback(TIM_HandleTypeDef* htim)
{
    if (htim == &htim1 && htim->Channel == HAL_TIM_ACTIVE_CHANNEL_1) {

        capture = HAL_TIM_ReadCapturedValue(htim, TIM_CHANNEL_1);

        // HAL handles CC1 before the update event. A pending TIM1 wrap with a small
        // captured value happened before the capture, so it belongs to this period.
        // The flag is left set: if the update bit is already in HAL's cached itflag it is
        // counted later in this same handler call, otherwise the TIM1_UP vector runs next
        // (it wins ties against TIM2). Either way timer_overflows goes from -1 back to 0.
        uint32_t early_overflow = (__HAL_TIM_GET_FLAG(htim, TIM_FLAG_UPDATE) != RESET && capture < 0x8000) ? 1 : 0;

        // Samples spanning a flash write are wrong (TIM1 overflows are lost while the CPU is stalled)
        bool discard = false;
        if (pps_discard_count > 0) {
            pps_discard_count--;
            discard = true;
        }

        uint32_t current_tick = HAL_GetTick();
        // Ignore first capture and do a sanity check on elapsed time since previous PPS
        if (!first && !discard && current_tick - last_pps < 1300) {
            // See if we need to resync MCU PPS Out
            pps_error = (capture - pps_capture + /*(TIM1->ARR + 1)*/ 65536 * (pps_overflows + early_overflow)) - TARGET_FREQ /*HAL_RCC_GetHCLKFreq()*/;
            if(pps_sync_on && (sync_pps_out ||(abs(pps_error) >= pps_sync_threshold)))
            {
                pps_shift_count++;
                if(sync_pps_out || (pps_shift_count > pps_sync_delay))
                {   // Force sync by reseting TIM2
                    TIM2->CNT = TIM2->ARR;
                    pps_sync_count++;
                    pps_shift_count = 0;
                    sync_pps_out = false;
                }
            }
            else
            {   // Reset shift count if we are below threshold
                pps_shift_count = 0;
            }

            // Frequency detection for VCO adjustment
            frequency = capture - previous_capture + /*(TIM1->ARR + 1)*/ 65536 * (timer_overflows + early_overflow);

            int32_t current_error = frequency_get_error();

            if (allow_adjustment) 
            {   // No correction during warmup

                // Choose from 4 correction algorithms :
                // - Dankar (original code from Dankar + added correction factor defaulted to values that match the original code)
                // - Fredzo (same logic as dankar's algo, but with faster correction when frequency error is >= 2)
                // - Eric-H (algo based on ppm value rather than frequency error (uses 128s rolling average rather than instant values))
                // - Eric-H+ (Eric-H algorithm modified for control loop overshoot suppression)
                switch(correction_algorithm)
                {
                    case CORRECTION_ALGO_DANKAR:
                        dankar_correction_algo(current_error);
                        break;
                    case CORRECTION_ALGO_ERIC_H:
                        eric_h_correction_algo(false, current_error);
                        break;
                    case CORRECTION_ALGO_ERIC_H_PLUS:
                        eric_h_correction_algo(true, current_error);
                        break;
                    default:
                    case CORRECTION_ALGO_FREDZO:
                        fredzo_correction_algo(current_error);
                        break;
                }
            }

            // Save values for ppb and pps display
            ppb_frequency = frequency;
            ppb_error = current_error;
            ppb_millis = current_tick - last_pps - 1000;
            pps_millis = (pps_error/7); // Clock is 70 MHz and we want the value in 10s of microseconds so 10 0000 000 / 70 000 000 = 1/7

            if (allow_adjustment) 
            {   // Also remove warmup samples from circular buffer
                circbuf_add(&circular_buffer, current_error);
                if (num_samples < CIRCULAR_BUFFER_LEN)
                    num_samples++;
            }
        }

        previous_capture = capture;
        timer_overflows  = 0 - early_overflow;
        first            = 0;

        // Update last PPS time
        last_pps         = current_tick;
        // Update state icon
        current_state_icon = spinner[pps_spinner];
        pps_spinner   = (pps_spinner + 1) % strlen(spinner);
        refresh_screen = true;
        update_trend = allow_adjustment;
        if(!gps_lock_status)
        {   // Update GPS lock status
            gps_lock_status = true;
            HAL_GPIO_WritePin(GPS_LOCK_OUTPUT_GPIO_Port, GPS_LOCK_OUTPUT_Pin, 0);
        }
    }
}

void update_contrast()
{
    uint32_t pwm_value = 0xFFFF - (contrast * 0xFFFF / 100);
    TIM1->CCR3 = pwm_value;
}

uint32_t get_default_correction_factor(correction_algo_type algo)
{
    switch(algo)
    {
        case CORRECTION_ALGO_DANKAR:
            return 10;
            break;
        case CORRECTION_ALGO_ERIC_H:
        case CORRECTION_ALGO_ERIC_H_PLUS:
            return 300;
            break;
        default:
        case CORRECTION_ALGO_FREDZO:
            return 10;
            break;
    }
}

uint32_t increment_correction_factor_value(correction_algo_type algo, uint32_t value, int increment)
{
    uint32_t minVal;
    uint32_t maxVal;
    uint32_t incFactor;
    switch(algo)
    {
        case CORRECTION_ALGO_DANKAR:
            minVal = 1;
            maxVal = 60;
            incFactor = 1;
            break;
        case CORRECTION_ALGO_ERIC_H:
        case CORRECTION_ALGO_ERIC_H_PLUS:
            minVal = 10;
            maxVal = 600;
            incFactor = 10;
            break;
        default:
        case CORRECTION_ALGO_FREDZO:
            minVal = 1;
            maxVal = 60;
            incFactor = 1;
            break;
    }
    uint32_t new_factor = value + (incFactor*increment);
    if(new_factor < minVal)
    {
        new_factor = minVal;
    }
    else if(new_factor > maxVal)
    {
        new_factor = maxVal;
    }
    return new_factor;
}

uint32_t get_default_warmup_time(ocxo_model_type model)
{
    switch(model)
    {
        case OCXO_MODEL_OX256B:
            return 100;
            break;
        default:
        case OCXO_MODEL_ISOTEMP:
            return 70;
            break;
    }
}
