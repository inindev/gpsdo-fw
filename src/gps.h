#ifndef _GPS_H_
#define _GPS_H_

#include <stdint.h>
#include <stdbool.h>

#define GPS_DEFAULT_BAUDRATE    9600
#define COMM_DEFAULT_BAUDRATE   115200

extern char     gps_time[];
extern char     gps_date[];
extern uint32_t gps_utc_date;   // YYMMDD, UTC
extern char     gps_latitude[];
extern char     gps_longitude[];
extern char     gps_n_s[];
extern char     gps_e_w[];
extern double   gps_latitude_double;
extern double   gps_longitude_double;
extern char     gps_locator[];
extern double   gps_msl_altitude;
extern double   gps_geoid_separation;
extern char     gps_hdop[];
extern char     gps_last_frame[];
extern bool     gps_last_frame_changed;
extern uint8_t  num_sats;
extern uint32_t gga_frames;
// GPS module models
// Saved in the settings, so the values are fixed. 2, which earlier firmware used for the
// NEO-M9N, is read as GPS_MODEL_UBLOX. GPS_MODEL_UNKNOWN is Auto.
typedef enum { GPS_MODEL_ATGM336H = 0, GPS_MODEL_UBLOX = 1, GPS_MODEL_UNKNOWN = 3 } gps_model_type;
gps_model_type gps_model_from_setting(uint32_t value);
extern gps_model_type   gps_model;
// The u-blox module's name, from its UBX-MON-VER answer ("NEO-F10T", "u-blox 7"); empty until known
extern char     gps_module_name[];
// Possible date formats
typedef enum { DATE_FORMAT_UTC = 0, DATE_FORMAT_US, DATE_FORMAT_ISO, DATE_FORMAT_UTC_DOT, DATE_FORMAT_ISO_DASH} date_format;
extern date_format      gps_date_format;
extern int8_t   gps_time_offset;
extern int8_t   gps_day_offset;
// Last tiem a frame was received
extern uint32_t last_frame_receive_time;
extern uint32_t gps_invalid_frames;
extern uint32_t gps_fifo_overflow_gps;
extern uint32_t gps_fifo_overflow_comm;

extern volatile bool gps_comm_send_pgdox;

// Buffers of the forwarding between the PC port and the GPS module. Nothing is forwarded
// during a firmware update, so the updater reuses them (RAM is nearly full).
#define GPS_FORWARD_BUFFER_SIZE 1024
extern uint8_t gps_send_buf[GPS_FORWARD_BUFFER_SIZE];   // to the PC (huart2), 4-byte aligned
extern uint8_t comm_send_buf[GPS_FORWARD_BUFFER_SIZE];  // to the GPS module (huart3)

void gps_start_it();
void gps_read();

void gps_configure_module(void);

// Called by the PPS capture interrupt: the GPS module's quantization error (qErr) of this PPS,
// in picoseconds, from the UBX TIM-TP received since the previous PPS (u-blox modules only).
// False when there is none. Each value is given out once.
bool gps_take_qerr(uint32_t previous_pps_tick, uint32_t now_tick, int32_t* value);
int  gps_change_module_baudrate(uint32_t baudrate);
void gps_reconfigure_gps_uart(uint32_t baudrate);
void gps_reconfigure_comm_uart(uint32_t baudrate);

#endif
