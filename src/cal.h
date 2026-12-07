#ifndef _CAL_H_
#define _CAL_H_

#include <stdbool.h>
#include <stdint.h>

// OCXO calibration: measures the tuning gain and zero point (see doc/ocxo-calibration.md)

#define CAL_GAIN_UNSET  0xFFFFFFFFu

// True while a calibration holds the PWM: the correction algorithm and PWM auto-save must
// leave the PWM alone
bool cal_busy(void);

// True while a calibration runs (the $PGDOS device state is then 'C')
bool cal_running(void);

// Called from the PPS capture interrupt for every valid one-second sample: frequency is the
// number of 70 MHz cycles counted in the last second
void cal_pps(uint32_t frequency);

// $PGDOC,CAL,<args> from the PC: args is the text after "CAL,"
void cal_command(const char* args);

// Starts a calibration from the front panel menu
void cal_start_from_menu(void);

// Called from the main loop. Returns true while the calibration owns the display and the
// knob (the menu must not run then).
bool cal_run(void);

#endif
