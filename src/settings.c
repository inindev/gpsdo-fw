/*
 * Settings over the PC Communication Port (see doc/NMEA-0183-extention-PGDOx.md)
 *
 *   $PGDOC,GET*hh              every setting: $PGDOU,SET,<name>,<value> for each, then
 *                              $PGDOU,SETEND,<auto-save>
 *   $PGDOC,SET,<name>,<value>*hh
 *                              applies the setting at once and answers $PGDOU,SET,<name>,<value>
 *                              with the value now in use (rounded like the front panel does), or
 *                              $PGDOU,SETERR,<name> when the name is unknown, the value out of
 *                              range, or the GPS module refused the baud rate
 *   $PGDOC,SAVE*hh             writes the settings to flash and answers $PGDOU,SAVED, or
 *                              $PGDOU,SAVEERR
 *
 * A new PC port baud rate takes effect after the $PGDOU,SAVED answer, so the host hears it at
 * the old rate. Values are the ones the front panel shows, in the units of ee_storage.
 */

#include "settings.h"
#include "eeprom.h"
#include "gps.h"
#include "int.h"
#include "menu.h"
#include "pccmd.h"
#include <stdbool.h>
#include <string.h>

typedef enum {
    ST_CONTRAST, ST_BOOT, ST_DATEFMT, ST_UTCOFF, ST_TRENDAV, ST_TRENDAH, ST_TRENDV, ST_TRENDH,
    ST_GPSBAUD, ST_GPSMODEL,
    ST_ALGO, ST_FACTOR, ST_WARMUP, ST_LOCK, ST_PWMSAVE,
    ST_PPSSYNC, ST_PPSDELAY, ST_PPSTHR, ST_PPSAUTO,
    ST_COMMBAUD, ST_PGDOX,
    ST_COUNT
} setting_t;

static const char names[ST_COUNT][9] = {
    "contrast", "boot", "datefmt", "utcoff", "trendav", "trendah", "trendv", "trendh",
    "gpsbaud", "gpsmodel",
    "algo", "factor", "warmup", "lock", "pwmsave",
    "ppssync", "ppsdelay", "ppsthr", "ppsauto",
    "commbaud", "pgdox"
};

#define TREND_MAX_V_SCALE   100000      // 1000 ppb full scale

static uint32_t comm_baud_pending = 0;  // 0: none

static int32_t get(setting_t s)
{
    switch (s) {
        case ST_CONTRAST: return contrast;
        case ST_BOOT:     return ee_storage.boot_menu;
        case ST_DATEFMT:  return gps_date_format;
        case ST_UTCOFF:   return gps_time_offset;
        case ST_TRENDAV:  return trend_auto_v;
        case ST_TRENDAH:  return trend_auto_h;
        case ST_TRENDV:   return (int32_t)trend_v_scale;
        case ST_TRENDH:   return (int32_t)trend_h_scale;
        case ST_GPSBAUD:  return (int32_t)gps_baudrate;
        case ST_GPSMODEL: return gps_model;
        case ST_ALGO:     return correction_algorithm;
        case ST_FACTOR:   return (int32_t)correction_factor;
        case ST_WARMUP:   return (int32_t)warmup_time_seconds;
        case ST_LOCK:     return (int32_t)ppb_lock_threshold;
        case ST_PWMSAVE:  return pwm_auto_save;
        case ST_PPSSYNC:  return pps_sync_on;
        case ST_PPSDELAY: return (int32_t)pps_sync_delay;
        case ST_PPSTHR:   return (int32_t)pps_sync_threshold;
        case ST_PPSAUTO:  return pps_ppm_auto_sync;
        case ST_COMMBAUD: return (int32_t)(comm_baud_pending ? comm_baud_pending : comm_baudrate);
        case ST_PGDOX:    return gps_comm_send_pgdox;
        default:          return 0;
    }
}

static bool in_range(int32_t v, int32_t min, int32_t max) { return v >= min && v <= max; }

static bool valid_baud(int32_t v)
{
    return v > 0 && menu_is_baudrate((uint32_t)v);
}

// Applies a setting and copies it to ee_storage (not yet written to flash). False when the
// value can't be used; nothing changes then.
static bool set(setting_t s, int32_t v)
{
    switch (s) {
        case ST_CONTRAST:
            if (!in_range(v, 0, 100)) return false;
            contrast = (int8_t)v;
            update_contrast();
            ee_storage.contrast = (uint8_t)v;
            return true;
        case ST_BOOT:       // takes effect at the next start
            if (!in_range(v, 0, 3)) return false;
            ee_storage.boot_menu = (uint8_t)v;
            return true;
        case ST_DATEFMT:
            if (!in_range(v, DATE_FORMAT_UTC, DATE_FORMAT_ISO_DASH)) return false;
            gps_date_format = (date_format)v;
            ee_storage.gps_date_format = (uint8_t)v;
            return true;
        case ST_UTCOFF:
            if (!in_range(v, MIN_TIME_OFFSET, MAX_TIME_OFFSET)) return false;
            gps_time_offset = (int8_t)v;
            ee_storage.gps_time_offset = (uint32_t)(v - MIN_TIME_OFFSET);
            return true;
        case ST_TRENDAV:
            if (!in_range(v, 0, 1)) return false;
            trend_auto_v = v;
            ee_storage.trend_auto_v = (uint8_t)v;
            return true;
        case ST_TRENDAH:
            if (!in_range(v, 0, 1)) return false;
            trend_auto_h = v;
            ee_storage.trend_auto_h = (uint8_t)v;
            return true;
        case ST_TRENDV:
            if (!in_range(v, TREND_MIN_V_SCALE, TREND_MAX_V_SCALE)) return false;
            trend_v_scale = menu_round_v_scale((uint32_t)v);
            ee_storage.trend_v_scale = trend_v_scale;
            return true;
        case ST_TRENDH:
            if (!in_range(v, 1, TREND_MAX_H_SCALE)) return false;
            trend_h_scale = menu_round_h_scale((uint32_t)v);
            ee_storage.trend_h_scale = trend_h_scale;
            return true;
        case ST_GPSBAUD:
            if (!valid_baud(v) || !menu_apply_gps_baudrate((uint32_t)v)) return false;
            ee_storage.gps_baudrate = (uint32_t)v;
            return true;
        case ST_GPSMODEL:
            if (!in_range(v, GPS_MODEL_ATGM336H, GPS_MODEL_UNKNOWN)) return false;
            gps_model = gps_model_from_setting((uint32_t)v);
            ee_storage.gps_model = (uint8_t)gps_model;
            return true;
        case ST_ALGO:       // a new algorithm starts with its default factor, as on the front panel
            if (v != CORRECTION_ALGO_ERIC_H_PLUS && v != CORRECTION_ALGO_ININDEV) return false;
            if ((correction_algo_type)v != correction_algorithm) {
                correction_factor    = get_default_correction_factor((correction_algo_type)v);
                correction_algorithm = (correction_algo_type)v;
                menu_set_correction_algorithm(correction_algorithm);
                ee_storage.correction_algorithm = (uint8_t)v;
                ee_storage.correction_factor    = correction_factor;
            }
            return true;
        case ST_FACTOR:
            if (v < 0 || increment_correction_factor_value(correction_algorithm, (uint32_t)v, 0) != (uint32_t)v) return false;
            correction_factor = (uint32_t)v;
            ee_storage.correction_factor = (uint32_t)v;
            return true;
        case ST_WARMUP:
            if (!in_range(v, 0, 1000)) return false;
            warmup_time_seconds = (uint32_t)v;
            ee_storage.warmup_time_seconds = (uint32_t)v;
            return true;
        case ST_LOCK:
            if (!in_range(v, 0, MAX_PPB_LOCK_THRESHOLD)) return false;
            ppb_lock_threshold = (uint32_t)v;
            ee_storage.ppb_lock_threshold = (uint32_t)v;
            return true;
        case ST_PWMSAVE:
            if (!in_range(v, 0, 1)) return false;
            pwm_auto_save = v;
            ee_storage.pwm_auto_save = (uint8_t)v;
            return true;
        case ST_PPSSYNC:
            if (!in_range(v, 0, 1)) return false;
            pps_sync_on = v;
            ee_storage.pps_sync_on = (uint8_t)v;
            return true;
        case ST_PPSDELAY:
            if (!in_range(v, MIN_PPS_SYNC_DELAY, MAX_PPS_SYNC_DELAY)) return false;
            pps_sync_delay = (uint32_t)v;
            ee_storage.pps_sync_delay = (uint32_t)v;
            return true;
        case ST_PPSTHR:
            if (!in_range(v, MIN_PPS_SYNC_THRESHOLD, MAX_PPS_SYNC_THRESHOLD)) return false;
            pps_sync_threshold = (uint32_t)v;
            ee_storage.pps_sync_threshold = (uint32_t)v;
            return true;
        case ST_PPSAUTO:
            if (!in_range(v, 0, 1)) return false;
            pps_ppm_auto_sync = v;
            ee_storage.pps_ppm_auto_sync = (uint8_t)v;
            return true;
        case ST_COMMBAUD:   // applied after the SAVE answer
            if (!valid_baud(v)) return false;
            comm_baud_pending = (uint32_t)v == comm_baudrate ? 0 : (uint32_t)v;
            ee_storage.comm_baudrate = (uint32_t)v;
            return true;
        case ST_PGDOX:
            if (!in_range(v, 0, 1)) return false;
            gps_comm_send_pgdox = v;
            ee_storage.gps_comm_send_pgdox = (uint8_t)v;
            return true;
        default:
            return false;
    }
}

// "-" or "" then at most 7 digits, ending the string
static bool parse_int(const char* s, int32_t* value)
{
    bool     negative = *s == '-';
    uint32_t u;
    if (!pc_parse_uint(s + negative, &u, 7)) {
        return false;
    }
    *value = negative ? -(int32_t)u : (int32_t)u;
    return true;
}

static void send_value(setting_t s)
{
    pc_reply("PGDOU,SET,%s,%ld", names[s], get(s));
}

void settings_get(void)
{
    for (setting_t s = 0; s < ST_COUNT; s++) {
        send_value(s);
    }
    pc_reply("PGDOU,SETEND,%d", EEPROM_AUTO_SAVE);
}

// args: "<name>,<value>"
void settings_set(char* args)
{
    char* comma = strchr(args, ',');
    if (comma == NULL) {
        return;
    }
    *comma = '\0';
    setting_t s = 0;
    while (s < ST_COUNT && strcmp(args, names[s]) != 0) {
        s++;
    }
    if (s == ST_COUNT) {
        pc_reply("PGDOU,SETERR,%.8s", args);
        return;
    }
    int32_t value;
    if (!parse_int(comma + 1, &value) || !set(s, value)) {
        pc_reply("PGDOU,SETERR,%s", names[s]);
        return;
    }
    send_value(s);
    menu_settings_changed();
}

void settings_save(void)
{
    pc_reply(save_config() ? "PGDOU,SAVED" : "PGDOU,SAVEERR");
    if (comm_baud_pending) {
        // gps_reconfigure_comm_uart waits for the answer to leave first
        menu_set_comm_baudrate(comm_baud_pending);
        comm_baud_pending = 0;
    }
}
