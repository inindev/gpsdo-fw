#ifndef _QERR_H_
#define _QERR_H_

#include <stdbool.h>
#include <stdint.h>

// Pairs each GPS PPS with the qErr the module reports for it in UBX TIM-TP, by the pulse's GNSS
// time of week, and holds the inindev loop's update for that PPS until its qErr arrives. See
// doc/qerr.md.

// Capture interrupt, at every PPS, before anything else uses the qErr: numbers this PPS. A loop
// update still waiting from the previous PPS runs first, without its qErr.
void qerr_pulse(uint32_t tick);

// Capture interrupt: the loop update of this PPS. Runs at once when the PPS's qErr is known, or
// when no TIM-TP comes from the module; otherwise it waits for the qErr, at most QERR_WAIT_MS.
void qerr_loop_update(int32_t current_error);

// Main loop: a TIM-TP from the module. tow_ms: the GNSS time of week of the PPS it describes.
void qerr_tim_tp(uint32_t tow_ms, int32_t qerr_ps, bool qerr_valid);

// Main loop: runs a waiting loop update whose qErr didn't arrive in time
void qerr_poll(void);

// True while the latest PPS's qErr may still arrive: $PGDOS waits, so it reports the qErr the
// loop used
bool qerr_waiting(void);

#endif
