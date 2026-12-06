#ifndef _FWUPDATE_H_
#define _FWUPDATE_H_

#include <stdbool.h>
#include <stdint.h>

// Firmware update over the PC communication port (PA2/PA3), see fwupdate.c

// True while an update is being received: nothing is forwarded between the PC and the
// GPS module, and the updater owns the PC port and the forwarding buffers
bool fwu_active(void);

// Every byte received from the PC goes through here (info query, start command, frames).
// Returns true when the updater used the byte, which then must not be forwarded to the GPS
// module.
bool fwu_comm_rx(uint8_t c);

// Called from the main loop: timeouts and update screen. Returns true while an update is
// being received (the menu must not run then).
bool fwu_run(void);

#endif
