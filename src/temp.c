#include "temp.h"
#include "main.h"

// STM32F103 datasheet, temperature sensor (typical values):
//   V25       1.43 V   sensor voltage at 25 °C
//   Avg_Slope 4.3 mV/°C, falling as the temperature rises
//   VREFINT   1.20 V   internal reference, used to measure the sensor without depending on VDD
// The datasheet asks for a sampling time of at least 17.1 µs for both channels.
#define TEMP_V25_UV        1430000
#define TEMP_SLOPE_UV_PER_C   4300
#define TEMP_VREFINT_UV    1200000

#define TEMP_CH_SENSOR  16u
#define TEMP_CH_VREFINT 17u
#define TEMP_SAMPLES    16u
#define TEMP_TIMEOUT    20000u   // polls per conversion, far longer than one conversion

void temp_init(void)
{
    // ADC clock: PCLK2 / 8, at most 8.75 MHz with the 70 MHz system clock (the ADC allows 14 MHz)
    RCC->CFGR = (RCC->CFGR & ~RCC_CFGR_ADCPRE) | RCC_CFGR_ADCPRE_DIV8;
    RCC->APB2ENR |= RCC_APB2ENR_ADC1EN;
    (void)RCC->APB2ENR;

    ADC1->CR1 = 0u;
    // Single conversion, started by software (EXTSEL = SWSTART), sensor and reference on
    ADC1->CR2 = ADC_CR2_TSVREFE | ADC_CR2_EXTTRIG | ADC_CR2_EXTSEL | ADC_CR2_ADON;
    // 239.5 ADC cycles per sample on both channels: 27 µs at 8.75 MHz
    ADC1->SMPR1 = (7u << ADC_SMPR1_SMP16_Pos) | (7u << ADC_SMPR1_SMP17_Pos);
    ADC1->SQR1 = 0u;   // one conversion in the sequence
    HAL_Delay(1);      // ADC power-up, and the sensor's start-up time (10 µs at most)

    ADC1->CR2 |= ADC_CR2_RSTCAL;
    for (uint32_t i = 0; (ADC1->CR2 & ADC_CR2_RSTCAL) && i < TEMP_TIMEOUT; i++) {
    }
    ADC1->CR2 |= ADC_CR2_CAL;
    for (uint32_t i = 0; (ADC1->CR2 & ADC_CR2_CAL) && i < TEMP_TIMEOUT; i++) {
    }
}

// Sum of TEMP_SAMPLES conversions of one channel, or 0 if a conversion doesn't finish
static uint32_t temp_sample(uint32_t channel)
{
    uint32_t sum = 0u;
    ADC1->SQR3 = channel;
    for (uint32_t n = 0; n < TEMP_SAMPLES; n++) {
        ADC1->CR2 |= ADC_CR2_SWSTART;
        uint32_t i = 0;
        while (!(ADC1->SR & ADC_SR_EOC)) {
            if (++i >= TEMP_TIMEOUT) {
                return 0u;
            }
        }
        sum += ADC1->DR & 0x0FFFu;   // reading DR clears EOC
    }
    return sum;
}

int16_t temp_read_centi(void)
{
    if (!(ADC1->CR2 & ADC_CR2_ADON)) {
        return TEMP_UNSET;
    }
    uint32_t sensor  = temp_sample(TEMP_CH_SENSOR);
    uint32_t vrefint = temp_sample(TEMP_CH_VREFINT);
    if (sensor == 0u || vrefint == 0u) {
        return TEMP_UNSET;
    }
    // Sensor voltage from its ratio to the internal reference, in µV
    int32_t v_uv = (int32_t)(((uint64_t)TEMP_VREFINT_UV * sensor) / vrefint);
    int32_t centi = 2500 + ((TEMP_V25_UV - v_uv) * 100) / TEMP_SLOPE_UV_PER_C;
    if (centi <= TEMP_UNSET || centi > INT16_MAX) {
        return TEMP_UNSET;
    }
    return (int16_t)centi;
}
