#ifndef _PCCMD_H_
#define _PCCMD_H_

#include <stdbool.h>
#include <stdint.h>

// $PGDOC commands from the PC Communication Port, other than the firmware update ones
// (see doc/NMEA-0183-extention-PGDOx.md)

// Every byte from the PC goes through here; whole command lines are acted on
void pc_cmd_byte(uint8_t c);

// Sends "\r\n$<body>*hh\r\n" to the PC, body formatted like printf. Blocks until the previous
// transmission to the PC has finished.
void pc_reply(const char* format, ...);

// Parses a decimal number of at most max_digits digits that ends the string. Returns false
// when s isn't one.
bool pc_parse_uint(const char* s, uint32_t* value, uint8_t max_digits);

#endif
