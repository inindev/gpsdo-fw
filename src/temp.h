#ifndef _TEMP_H_
#define _TEMP_H_

#include <stdint.h>

// The MCU's internal temperature sensor, read through ADC1. It measures the chip, so it follows
// the board's temperature, with some self-heating. Its absolute value is uncalibrated (the
// sensor's offset varies by up to about ±20 °C from chip to chip), but its changes are good to
// a fraction of a degree, which is what matters for following the OCXO's surroundings.

#define TEMP_UNSET INT16_MIN

// Enables and calibrates ADC1 with the temperature sensor and the internal reference. Call once,
// after the clocks are set up.
void temp_init(void);

// The chip's temperature in hundredths of a °C, or TEMP_UNSET if the ADC doesn't answer. Takes
// about 2 ms: call it from the main loop, not from an interrupt.
int16_t temp_read_centi(void);

#endif
