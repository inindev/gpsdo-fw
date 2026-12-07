/*
 * $PGDOC commands from the PC Communication Port (see doc/NMEA-0183-extention-PGDOx.md)
 *
 *   $PGDOC,PWM,<value>*hh     set and hold the OCXO control PWM until the next restart
 *   $PGDOC,CAL,<args>*hh      OCXO calibration, see cal.c
 *   $PGDOC,GET*hh, $PGDOC,SET,<name>,<value>*hh, $PGDOC,SAVE*hh
 *                             settings, see settings.c
 *
 * The firmware update commands ($PGDOC,FWINFO and $PGDOC,FWUPD) are parsed in fwupdate.c.
 * A line with a wrong checksum, too long, or with an unknown command is ignored.
 */

#include "pccmd.h"
#include "cal.h"
#include "settings.h"
#include "gps.h"
#include "int.h"
#include "main.h"
#include "usart.h"
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#define PC_LINE_MAX 32      // longest command: "$PGDOC,SET,commbaud,921600*hh" (29)

static char    pc_line[PC_LINE_MAX];
static uint8_t pc_len = PC_LINE_MAX;     // PC_LINE_MAX: not in a $PGDOC line

void pc_reply(const char* format, ...)
{
    char body[72];
    va_list args;
    va_start(args, format);
    int len = vsnprintf(body, sizeof(body), format, args);
    va_end(args);
    if (len < 0 || (size_t)len >= sizeof(body)) {
        return;
    }

    uint8_t checksum = 0;
    for (int i = 0; i < len; i++) {
        checksum ^= (uint8_t)body[i];
    }

    // The PC-bound forwarding buffer may still be in use by the previous transmission
    while (huart2.gState != HAL_UART_STATE_READY)
        ;
    int out_len = snprintf((char*)gps_send_buf, GPS_FORWARD_BUFFER_SIZE, "\r\n$%s*%02X\r\n", body, checksum);
    if (out_len > 0) {
        HAL_UART_Transmit_DMA(&huart2, gps_send_buf, out_len);
    }
}

static int hex_digit(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

// Parses a decimal number of at most max_digits digits that ends the string. Returns false
// when s isn't one.
bool pc_parse_uint(const char* s, uint32_t* value, uint8_t max_digits)
{
    uint32_t v = 0;
    uint8_t  n = 0;
    for (; *s >= '0' && *s <= '9' && n < max_digits; s++, n++) {
        v = v * 10 + (uint32_t)(*s - '0');
    }
    if (n == 0 || *s != '\0') {
        return false;
    }
    *value = v;
    return true;
}

// payload: the text between '$' and '*', checksum already verified
static void pc_command(char* payload)
{
    static const char pwm_prefix[] = "PGDOC,PWM,";
    static const char cal_prefix[] = "PGDOC,CAL,";
    static const char set_prefix[] = "PGDOC,SET,";
    uint32_t value;

    if (strncmp(payload, pwm_prefix, sizeof(pwm_prefix) - 1) == 0) {
        if (pc_parse_uint(payload + sizeof(pwm_prefix) - 1, &value, 5) && value <= 0xFFFF && !cal_busy()) {
            pwm_hold   = true;
            TIM1->CCR2 = value;
            pc_reply("PGDOU,PWM,%lu", value);
        }
    } else if (strncmp(payload, cal_prefix, sizeof(cal_prefix) - 1) == 0) {
        cal_command(payload + sizeof(cal_prefix) - 1);
    } else if (strncmp(payload, set_prefix, sizeof(set_prefix) - 1) == 0) {
        settings_set(payload + sizeof(set_prefix) - 1);
    } else if (strcmp(payload, "PGDOC,GET") == 0) {
        settings_get();
    } else if (strcmp(payload, "PGDOC,SAVE") == 0) {
        settings_save();
    }
}

void pc_cmd_byte(uint8_t c)
{
    if (c == '$') {
        pc_len = 0;
    }
    if (c == '\r' || c == '\n') {
        // At least "$PGDOC,X*hh"
        if (pc_len >= 11 && pc_len < PC_LINE_MAX && pc_line[pc_len - 3] == '*') {
            int high = hex_digit(pc_line[pc_len - 2]);
            int low  = hex_digit(pc_line[pc_len - 1]);
            uint8_t xor = 0;
            for (uint8_t i = 1; i < pc_len - 3; i++) {
                xor ^= (uint8_t)pc_line[i];
            }
            if (high >= 0 && low >= 0 && (uint8_t)(high << 4 | low) == xor) {
                pc_line[pc_len - 3] = '\0';
                pc_command(pc_line + 1);
            }
        }
        pc_len = PC_LINE_MAX;   // wait for the next '$'
        return;
    }
    if (pc_len >= PC_LINE_MAX - 1) {
        pc_len = PC_LINE_MAX;   // too long, or not in a line: ignore until the next '$'
        return;
    }
    if (pc_len < 7 && c != (uint8_t)"$PGDOC,"[pc_len]) {
        pc_len = PC_LINE_MAX;   // not a $PGDOC line
        return;
    }
    pc_line[pc_len++] = (char)c;
}
