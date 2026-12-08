#ifndef _ININDEV_H_
#define _ININDEV_H_

#include <stdint.h>

// inindev: a PI phase-locked loop, see inindev.c and doc/correction-algorithms.md

// Called each second with the per-second count error while the loop runs. The first call after
// inindev_stop() (re)starts it from the current PWM.
void inindev_correction_algo(int32_t current_error);

// The loop isn't running (warm-up, calibration, PWM hold, another algorithm)
void inindev_stop(void);

// The loop's current time constant in seconds, 0 while it isn't running
uint32_t inindev_tau(void);

#endif
