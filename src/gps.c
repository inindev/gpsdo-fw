#include "gps.h"
#include "LCD.h"
#include "main.h"
#include "menu.h"
#include "stm32f1xx_hal_uart.h"
#include "usart.h"
#include "eeprom.h"
#include "frequency.h"
#include "fwupdate.h"
#include "cal.h"
#include "temp.h"
#include "qerr.h"
#include "inindev.h"
#include "int.h"
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <inttypes.h>
#include <string.h>
#include <math.h>

#define MAX_GPS_LINE        512
#define GPS_LOCATOR_SIZE    8

char     gps_line[MAX_GPS_LINE];
char     gps_time[9]      = { '\0' };
uint32_t gps_utc_date     = 0;   // YYMMDD from the last RMC sentence, UTC
char     gps_date[9]      = { ' ', ' ', '/', ' ', ' ', '/', ' ', ' ', '\0' };
char     gps_latitude[9]  = { '\0' };
char     gps_longitude[9] = { '\0' };
char     gps_n_s[2]       = { '\0' };
char     gps_e_w[2]       = { '\0' };
double   gps_msl_altitude;
double   gps_geoid_separation;
double   gps_latitude_double  = 0;
double   gps_longitude_double = 0;
char     gps_locator[GPS_LOCATOR_SIZE+1];

char     gps_hdop[9]      = { '\0' };
char     gps_last_frame[9]= { '\0' };
bool     gps_last_frame_changed = false;
uint8_t  num_sats         = 0;
// Last GNS with a satellite count. While GNS keeps coming, its count is used, not GGA's
static uint32_t gns_tick;
#define GNS_HOLD_MS 3000
uint32_t gga_frames       = 0;
size_t   gps_line_len     = 0;
gps_model_type  gps_model       = GPS_MODEL_UNKNOWN;
#define MODULE_NAME_LEN 16
char            gps_module_name[MODULE_NAME_LEN + 1];

gps_model_type gps_model_from_setting(uint32_t value)
{
    switch (value) {
        case GPS_MODEL_ATGM336H: return GPS_MODEL_ATGM336H;
        case GPS_MODEL_UBLOX:
        case 2:                  return GPS_MODEL_UBLOX;     // earlier firmware's NEO-M9N
        default:                 return GPS_MODEL_UNKNOWN;
    }
}
date_format     gps_date_format = DATE_FORMAT_UTC;

// Store last frame receive time
uint32_t last_frame_receive_time = 0;

uint32_t gps_invalid_frames      = 0;
uint32_t gps_fifo_overflow_gps   = 0;
uint32_t gps_fifo_overflow_comm  = 0;

volatile bool gps_comm_send_pgdox = true;
uint32_t gps_last_pgdos_generated_sec = 0;

#define FIFO_BUFFER_SIZE 1024

typedef struct {
    uint8_t buffer[FIFO_BUFFER_SIZE];
    size_t  read;
    size_t  write;
} fifo_buffer_t;

typedef enum { FIFO_WRITE, FIFO_READ } fifo_operation;

static volatile fifo_buffer_t fifo_buffer_gps  = { 0 };
static volatile fifo_buffer_t fifo_buffer_comm = { 0 };

static size_t fifo_next(volatile const fifo_buffer_t* fifo, fifo_operation op)
{
    if (op == FIFO_WRITE) {
        return (fifo->write + 1) % FIFO_BUFFER_SIZE;
    } else {
        return (fifo->read + 1) % FIFO_BUFFER_SIZE;
    }
}

static bool fifo_write(volatile fifo_buffer_t* fifo, const uint8_t c)
{
    size_t next = fifo_next(fifo, FIFO_WRITE);
    if (next == fifo->read) {
        return false;
    }
    fifo->buffer[fifo->write] = c;
    fifo->write               = next;
    return true;
}

static bool fifo_read(volatile fifo_buffer_t* fifo, uint8_t* c)
{
    if (fifo->read == fifo->write) {
        return false;
    }
    *c         = fifo->buffer[fifo->read];
    fifo->read = fifo_next(fifo, FIFO_READ);

    return true;
}

#define GPS_RX_BUFFER_SIZE  64
#define COMM_RX_BUFFER_SIZE 1

volatile uint8_t gps_it_buf[GPS_RX_BUFFER_SIZE];
volatile uint8_t comm_it_buf[COMM_RX_BUFFER_SIZE];

static void gps_start_gps_rx()
{
    // Data is handed over when the line goes idle (end of an NMEA burst) or the buffer is full
    if (HAL_UARTEx_ReceiveToIdle_DMA(&huart3, (uint8_t*)gps_it_buf, GPS_RX_BUFFER_SIZE) != HAL_OK) {
        Error_Handler();
    }
    __HAL_DMA_DISABLE_IT(huart3.hdmarx, DMA_IT_HT);
}

static void gps_start_comm_rx()
{
    // 'comm_it_buf' is only 1 byte long, so DMA overhead is unnecessary
    if (HAL_UART_Receive_IT(&huart2, (uint8_t*)comm_it_buf, COMM_RX_BUFFER_SIZE) != HAL_OK) {
        Error_Handler();
    }
}

// ATGM336H set baudrate commands
static const char * const atgm336h_baudcommands[] = {
    "$PCAS01,1*1D\r\n",     // 9600bps
    "$PCAS01,2*1E\r\n",     // 19200bps
    "$PCAS01,3*1F\r\n",     // 38400bps
    "$PCAS01,4*18\r\n",     // 57600bps
    "$PCAS01,5*19\r\n"      // 115200bps
};

static void gps_sendcommand(const char* cmd, size_t len)
{
    while (huart3.gState != HAL_UART_STATE_READY);
    HAL_UART_Transmit_DMA(&huart3, (const uint8_t*)cmd, len);
    // Wait for transfer completed
    while (huart3.gState != HAL_UART_STATE_READY);
}

// ATGM336H output settings, sent at every start: the module's own start-up settings can't be
// relied on (modules seen sending only GGA, RMC and binary TIM-TP). The settings are not
// saved in the module ($PCAS00 is never sent). Checked on an ATGM336H (IC=AT6558-5N-31):
// both commands answer as noted, sent back to back. See doc/AT6558-protocol-en.pdf.
// NMEA: GGA, GSA, GSV, RMC, ZDA and TXT on; GLL and VTG off. No reply; the output changes.
static const char atgm336h_nmea_command[] = "$PCAS03,1,0,1,1,1,0,1,1*02\r\n";
// CASIC CFG-MSG (class 0x06, id 0x01): TIM-TP (class 0x02, id 0x00) rate 0, i.e. off.
// The module answers ACK-ACK (class 0x05, id 0x01), or ACK-NACK (id 0x00) for a bad frame.
// The binary frame is sent without a line break, ahead of the next NMEA sentence.
// Checksum: (id << 24) + (class << 16) + length + the payload as 32-bit words;
// the frames the module sends show this order, while the PDF swaps class and id.
static const uint8_t atgm336h_tim_tp_off_command[] = {
    0xBA, 0xCE,             // header
    0x04, 0x00,             // payload length
    0x06, 0x01,             // class, id: CFG-MSG
    0x02, 0x00, 0x00, 0x00, // clsID, msgID: TIM-TP; rate 0
    0x06, 0x00, 0x06, 0x01  // checksum 0x01060006
};

// Asks the module for its model: an ATGM336H answers "$GPTXT,01,01,02,HW=ATGM336H,...".
// Needed when only the MCU restarts (reset, firmware update): the module then sends no banner.
static const char atgm336h_model_query[] = "$PCAS06,1*1A\r\n";

// u-blox modules: turn on UBX TIM-TP, which carries the quantization error (qErr) of the next
// PPS (see doc/qerr.md). Set in the module's RAM only, so gps_ubx_keepalive() sends it again
// whenever TIM-TP stops, for instance after the module restarted.
// CFG-MSG (0x06 0x01), 3-byte form: TIM-TP (0x0D 0x01) once per solution on this port.
// u-blox 6, 7 and 8; the M9 accepts it too.
static const uint8_t ubx_tim_tp_on_command[] = {
    0xB5, 0x62, 0x06, 0x01, 0x03, 0x00, 0x0D, 0x01, 0x01, 0x19, 0x69
};
// CFG-VALSET (0x06 0x8A) to RAM: CFG-MSGOUT-UBX_TIM_TP_UART1 (0x2091017E) = 1. For u-blox 9 and
// 10, which may not take CFG-MSG; older modules answer ACK-NAK.
static const uint8_t ubx_tim_tp_on_valset[] = {
    0xB5, 0x62, 0x06, 0x8A, 0x09, 0x00, 0x00, 0x01, 0x00, 0x00, 0x7E, 0x01, 0x91, 0x20, 0x01, 0xCB, 0x9F
};

// u-blox modules: turn on NMEA GNS, sent with TIM-TP. Its satellite count goes up to 99, while
// GGA's stops at 12. In separate frames from TIM-TP, so that a module that refuses GNS (the
// u-blox 6 has none) still turns TIM-TP on.
// CFG-MSG, 3-byte form: NMEA GNS (0xF0 0x0D) once per solution on this port. u-blox 7 and 8.
static const uint8_t ubx_gns_on_command[] = {
    0xB5, 0x62, 0x06, 0x01, 0x03, 0x00, 0xF0, 0x0D, 0x01, 0x08, 0x2A
};
// CFG-VALSET to RAM: CFG-MSGOUT-NMEA_ID_GNS_UART1 (0x209100B6) = 1. u-blox 9 and 10.
static const uint8_t ubx_gns_on_valset[] = {
    0xB5, 0x62, 0x06, 0x8A, 0x09, 0x00, 0x00, 0x01, 0x00, 0x00, 0xB6, 0x00, 0x91, 0x20, 0x01, 0x02, 0xB3
};

// UBX MON-VER poll (0x0A 0x04, no payload). Every u-blox module answers it, with its software
// and hardware versions and, from the u-blox 8 on, extension strings such as "MOD=NEO-F10T".
// An answer marks the module as a u-blox, and gives its name (gps_ubx_frame()). Sent with the
// ATGM336H query while the model is unknown, and once to a u-blox module to learn its name.
static const uint8_t ubx_mon_ver_poll[] = { 0xB5, 0x62, 0x0A, 0x04, 0x00, 0x00, 0x0E, 0x34 };

static bool gps_is_ublox(void)
{
    return gps_model == GPS_MODEL_UBLOX;
}

// A model found by detection: keep it in the settings, then set the module up
static void gps_set_detected_model(gps_model_type model)
{
    gps_model = model;
    if (ee_storage.gps_model != gps_model) {
        ee_storage.gps_model = gps_model;
        on_config_changed();
    }
    gps_configure_module();
}

static void gps_send_model_queries(void)
{
    gps_sendcommand(atgm336h_model_query, sizeof(atgm336h_model_query) - 1);
    gps_sendcommand((const char*)ubx_mon_ver_poll, sizeof(ubx_mon_ver_poll));
}

static void gps_ubx_messages_on(void)
{
    gps_sendcommand((const char*)ubx_tim_tp_on_command, sizeof(ubx_tim_tp_on_command));
    gps_sendcommand((const char*)ubx_tim_tp_on_valset, sizeof(ubx_tim_tp_on_valset));
    gps_sendcommand((const char*)ubx_gns_on_command, sizeof(ubx_gns_on_command));
    gps_sendcommand((const char*)ubx_gns_on_valset, sizeof(ubx_gns_on_valset));
}

void gps_configure_module(void)
{
    if (gps_model == GPS_MODEL_UNKNOWN) {
        // The answers are handled in gps_parse() and gps_ubx_frame(), which configure the module
        gps_send_model_queries();
        return;
    }
    if (gps_is_ublox()) {
        gps_ubx_messages_on();
        if (gps_module_name[0] == '\0') {
            gps_sendcommand((const char*)ubx_mon_ver_poll, sizeof(ubx_mon_ver_poll));
        }
        return;
    }
    if (gps_model != GPS_MODEL_ATGM336H) {
        return;
    }
    gps_sendcommand((const char*)atgm336h_tim_tp_off_command, sizeof(atgm336h_tim_tp_off_command));
    gps_sendcommand(atgm336h_nmea_command, sizeof(atgm336h_nmea_command) - 1);
}

int gps_change_module_baudrate(uint32_t baudrate)
{
    const char* command = NULL;
    switch(gps_model)
    {
        case GPS_MODEL_ATGM336H:
            switch (baudrate) {
                case 9600:
                    command = atgm336h_baudcommands[0];
                    break;
                case 19200:
                    command = atgm336h_baudcommands[1];
                    break;
                case 38400:
                    command = atgm336h_baudcommands[2];
                    break;
                case 57600:
                    command = atgm336h_baudcommands[3];
                    break;
                case 115200:
                    command = atgm336h_baudcommands[4];
                    break;
                default:
                    return -1;  // error
            }
            break;
        case GPS_MODEL_UBLOX:
            // TODO: CFG-PRT (u-blox 6 to 8) or CFG-VALSET CFG-UART1-BAUDRATE (9 and 10)
        case GPS_MODEL_UNKNOWN:
            break;
    }

    size_t len;
    if (command != NULL) {
        len = strlen(command);
        gps_sendcommand(command, len);
        // Wait for the GPS module to process the baud rate change command
        // and allow the physical RX/TX lines to stabilize (critical for STM32 clones)
        HAL_Delay(30);
    }

    return 0;
}

static void gps_reconfigure_uart(UART_HandleTypeDef *huart, uint32_t baudrate)
{
    // Wait for HAL to finish transmission
    while (huart->gState != HAL_UART_STATE_READY);

    // Wait for the hardware transmitter to physically send the last bit
    while (__HAL_UART_GET_FLAG(huart, UART_FLAG_TC) == RESET);

    // De-initialize UART
    HAL_UART_DeInit(huart);

    // Configure new baud rate
    huart->Init.BaudRate     = baudrate;
    huart->Init.WordLength   = UART_WORDLENGTH_8B;
    huart->Init.StopBits     = UART_STOPBITS_1;
    huart->Init.Parity       = UART_PARITY_NONE;
    huart->Init.Mode         = UART_MODE_TX_RX;
    huart->Init.HwFlowCtl    = UART_HWCONTROL_NONE;
    huart->Init.OverSampling = UART_OVERSAMPLING_16;
    if (HAL_UART_Init(huart) != HAL_OK) {
      Error_Handler();
    }
}

void gps_reconfigure_gps_uart(uint32_t baudrate)
{
    gps_reconfigure_uart(&huart3, baudrate);
    gps_start_gps_rx();
}

void gps_reconfigure_comm_uart(uint32_t baudrate)
{
    gps_reconfigure_uart(&huart2, baudrate);
    gps_start_comm_rx();
}

void HAL_UARTEx_RxEventCallback(UART_HandleTypeDef* huart, uint16_t Size)
{
    if (huart == &huart3) {
        // Half transfer interrupt is disabled after start; should one still get through,
        // reception goes on and its bytes come again with the final event
        if (HAL_UARTEx_GetRxEventType(huart) == HAL_UART_RXEVENT_HT) {
            return;
        }
        for (size_t i = 0; i < Size; i++) {
            if (!fifo_write(&fifo_buffer_gps, gps_it_buf[i])) {
                ++gps_fifo_overflow_gps;
            }
        }
        gps_start_gps_rx();
    }
}

void HAL_UART_RxCpltCallback(UART_HandleTypeDef* huart)
{
    if (huart == &huart2) {
        for (size_t i = 0; i < COMM_RX_BUFFER_SIZE; i++) {
            if (!fifo_write(&fifo_buffer_comm, comm_it_buf[i])) {
                ++gps_fifo_overflow_comm;
            }
        }
        gps_start_comm_rx();
    }
}

void HAL_UART_ErrorCallback(UART_HandleTypeDef* huart)
{
    // For blocking errors (any error in DMA mode, overrun in IT mode) HAL has already
    // ended the reception and set RxState to READY, so it has to be restarted here.
    // Non-blocking errors in IT mode leave the reception running: don't start it twice.
    if (huart->RxState != HAL_UART_STATE_READY) {
        return;
    }
    if (huart == &huart3) {
        // SR then DR read clears any error flag left (PE/FE/NE/ORE)
        __HAL_UART_CLEAR_PEFLAG(huart);
        gps_start_gps_rx();
    } else if (huart == &huart2) {
        __HAL_UART_CLEAR_PEFLAG(huart);
        gps_start_comm_rx();
    }
}

void gps_start_it()
{
    gps_start_gps_rx();
    gps_start_comm_rx();
}

// Decimal number as NMEA sends it ([-]digits[.digits]). Replaces atof, whose strtod pulls in
// the C library's stdio, locale and malloc and costs about 700 bytes of RAM.
static double gps_parse_decimal(const char* s)
{
    double value = 0, scale = 1;
    bool   negative = (*s == '-');
    if (*s == '-' || *s == '+') {
        s++;
    }
    for (; *s >= '0' && *s <= '9'; s++) {
        value = value * 10 + (*s - '0');
    }
    if (*s == '.') {
        for (s++; *s >= '0' && *s <= '9'; s++) {
            value = value * 10 + (*s - '0');
            scale *= 10;
        }
    }
    return (negative ? -value : value) / scale;
}

static double gps_parse_coordinate(char* nmea_string, char* coord_string, size_t size)
{
    double result = 0;
    char* dot_substring = nmea_string != NULL ? strstr(nmea_string, ".") : NULL;
    if(dot_substring != NULL)
    {
        uint8_t i = 0;
        uint8_t j = 0;
        bool lead = true;
        while(nmea_string[i] != 0 && j < (size-1))
        {
            if(nmea_string[i] != '.' && (nmea_string[i] != '0'||!lead))
            {
                coord_string[j] = nmea_string[i];
                j++;
                lead = false;
            }
            i++;
        }
        coord_string[j] = 0;
        // Parse value and convert to decimal
        int dot_position = dot_substring - nmea_string;
        int len = strlen(nmea_string);
        if(dot_position >= 2 && dot_position <= 5 && len < 16)
        {
            char gps_buffer[16];
            int buff_len = len-(dot_position-2);
            strncpy(gps_buffer, nmea_string+(dot_position-2),buff_len);
            gps_buffer[buff_len] = 0; // Terminate string
            double mins = gps_parse_decimal(gps_buffer);
            buff_len = dot_position-2;
            strncpy(gps_buffer, nmea_string, buff_len);
            gps_buffer[buff_len] = 0; // Terminate string
            int deg = atoi(gps_buffer);
            result = deg + mins/60;
        }
    }
    return result;
}

static char gps_letterize(int x) {
    return (char) x + 65;
}

static void gps_compute_locator(double lat, double lon) {
    double LON_F[]={20,2.0,0.083333,0.008333};
    double LAT_F[]={10,1.0,0.0416665,0.004166};
    int i;
    lon += 180;
    lat += 90;

    for (i = 0; i < GPS_LOCATOR_SIZE/2; i++){
        if (i % 2 == 1) {
            gps_locator[i*2] = (char) (lon/LON_F[i] + '0');
            gps_locator[i*2+1] = (char) (lat/LAT_F[i] + '0');
        } else {
            gps_locator[i*2] = gps_letterize((int) (lon/LON_F[i]));
            gps_locator[i*2+1] = gps_letterize((int) (lat/LAT_F[i]));
        }
        lon = fmod(lon, LON_F[i]);
        lat = fmod(lat, LAT_F[i]);
    }
    gps_locator[i*2]=0;
}

static bool change_time(char* time_source, char* time_dest, int correction, int max_value)
{
    bool overlap = false;
    int value = (10*(time_source[0]-'0')) + (time_source[1]-'0') + correction;
    if(value > max_value)
    {
        value = 0;
        overlap = true;
    }
    time_dest[0] = (char)((value/10)+'0');
    time_dest[1] = (char)((value%10)+'0');
    return overlap;
}

// Maybe use X-CUBE-GNSS here?
static void gps_parse(char* line)
{
    if (strstr(line, "GGA") == line+3) 
    {
        char* pch = strsep(&line, ",");

        pch = strsep(&line, ","); // Time

        if (pch != NULL && strlen(pch) >= 6)
        {
            // GPSDO screen is updated once every second, when receiving the PPS signal
            // BUT, the GGA frame is received a fraction of second AFTER the PPS pulse
            // To achieve accurate time display, we will add one second to the received time
            // to compensate this delay

            // Let's start with seconds value, to propagate overlap to minutes and hours if needed
            bool overlap = change_time(pch+4,gps_time+6,1,59);
            if(overlap)
            {   // Need to propagate overlap to minutes
                overlap = change_time(pch+2,gps_time+3,1,59);
            }
            else
            {
                gps_time[3] = pch[2];
                gps_time[4] = pch[3];
            }

            if (gps_time_offset == 0 && !overlap) 
            {   // Leave hour unchanged
              gps_time[0] = pch[0];
              gps_time[1] = pch[1];
            } 
            else 
            {   // Need to fix hour
                char p0 = pch[0] - '0';
                char p1 = pch[1] - '0';
                int hour = p0 * 10 + p1;
                int relative_hour = (hour + (int)gps_time_offset);
                if(overlap)
                {   // Propagate second / minute overlap
                    relative_hour+=1;
                }
                if(relative_hour >= 24)
                {
                    hour = relative_hour - 24;
                    gps_day_offset = 1;
                }
                else if(relative_hour < 0)
                {
                    hour = relative_hour + 24;
                    gps_day_offset = -1;
                }
                else
                {
                    hour = relative_hour;
                    gps_day_offset = 0;
                }
                gps_time[0] = (char)((hour / 10) + '0');
                gps_time[1] = (char)((hour % 10) + '0');
            }

            // Add separators
            gps_time[2] = ':';
            gps_time[5] = ':';
            // Terminate time string
            gps_time[8] = '\0';

            pch = strsep(&line, ","); // Latitude
            gps_latitude_double = gps_parse_coordinate(pch,gps_latitude,sizeof(gps_latitude));
            pch = strsep(&line, ","); // N/S
            if(pch!=NULL && strlen(pch)<sizeof(gps_n_s))
            {
                strcpy(gps_n_s,pch);
                if(gps_n_s[0] == 'S')
                    gps_latitude_double*=-1;
            }
            pch = strsep(&line, ","); // Longitude
            gps_longitude_double = gps_parse_coordinate(pch,gps_longitude,sizeof(gps_longitude));
            pch = strsep(&line, ","); // E/W
            if(pch!=NULL && strlen(pch)<sizeof(gps_e_w))
            {
                strcpy(gps_e_w,pch);
                if(gps_e_w[0] == 'W')
                    gps_longitude_double*=-1;
            }
            gps_compute_locator(gps_latitude_double,gps_longitude_double);
            strsep(&line, ","); // Fix

            pch = strsep(&line, ","); // Num sats used, at most 12 in GGA
            if (gns_tick == 0 || HAL_GetTick() - gns_tick > GNS_HOLD_MS) {
                num_sats = pch != NULL ? atoi(pch) : 0;
            }

            pch = strsep(&line, ","); // HDOP
            if(pch!=NULL && strlen(pch)<sizeof(gps_hdop))
            {
                strcpy(gps_hdop,pch);
            }

            pch = strsep(&line, ","); // MSL Elevation
            gps_msl_altitude = pch != NULL ? gps_parse_decimal(pch) : 0.0;
            strsep(&line, ","); // Unit
            pch = strsep(&line, ","); // Geoid Separation
            gps_geoid_separation = pch != NULL ? gps_parse_decimal(pch) : 0.0;
            // strsep(&line, ","); // Unit

            gga_frames++;
        }
    } 
    else if (strstr(line, "GNS") == line+3)
    {
        // $xxGNS,time,lat,NS,lon,EW,posMode,numSV,...: the satellites used, up to 99
        char* pch = NULL;
        int field = 0;
        for (; field <= 7 && line != NULL; field++) {
            pch = strsep(&line, ",");
        }
        if (field == 8 && pch != NULL && *pch != '\0') {
            num_sats = atoi(pch);
            gns_tick = HAL_GetTick();
            if (gns_tick == 0) {
                gns_tick = 1;
            }
        }
    }
    else if (strstr(line, "RMC") == line+3) 
    {
        char* pch = strsep(&line, ",");

        pch = strsep(&line, ","); // Time
        pch = strsep(&line, ","); // Alert
        pch = strsep(&line, ","); // Latitude
        pch = strsep(&line, ","); // N/S
        pch = strsep(&line, ","); // Longitude
        pch = strsep(&line, ","); // E/W
        pch = strsep(&line, ","); // Speed
        pch = strsep(&line, ","); // Orientation
        pch = strsep(&line, ","); // Date

        if(pch!=NULL && strlen(pch)>=6)
        {   // Ignore empty dates
            gps_utc_date = (uint32_t)((pch[4] - '0') * 100000 + (pch[5] - '0') * 10000 + (pch[2] - '0') * 1000
                                      + (pch[3] - '0') * 100 + (pch[0] - '0') * 10 + (pch[1] - '0'));
            char day0;
            char day1;
            char month0;
            char month1;
            char year0;
            char year1;
            if (gps_time_offset == 0) {
                day0 = pch[0];
                day1 = pch[1];
                month0 = pch[2];
                month1 = pch[3];
                year0 = pch[4];
                year1 = pch[5];
            } else {
                char d0 = pch[0] - '0';
                char d1 = pch[1] - '0';
                char m0 = pch[2] - '0';
                char m1 = pch[3] - '0';
                char y0 = pch[4] - '0';
                char y1 = pch[5] - '0';
                int day   = d0 * 10 + d1;
                int month = m0 * 10 + m1;
                int year  = y0 * 10 + y1;
                day += gps_day_offset;
                // Quick and dirty poor man's Gregorian calendar handling
                bool is_leap_year = ((year % 4) == 0);
                if((day > (is_leap_year ? 29 : 28)) && month == 2)
                {   // Case of February
                    day = 1;
                    month = 3;
                }
                else if(day > 31 && month == 12)
                {   // Need to change year
                    day = 1;
                    month = 1;
                    year += 1;
                }
                else if( (day > 30 && (month == 4 || month == 6 || month == 9 || month == 11)) ||
                         (day > 31))
                {   // Case of other months with 30 or 31 days
                    day = 1;
                    month++;
                }
                else if(day < 1)
                {
                    if(month == 1)
                    {   // Need to change year
                        day = 31;
                        month = 12;
                        year--;
                    }
                    else if(month == 3)
                    {   // Case of february
                        day = is_leap_year ? 29 : 28;
                        month--;
                    }
                    else if(month == 2 || month == 4 || month == 6 ||month == 8 || month == 9 || month == 11)
                    {   // Months after a 31 day month
                        day = 31;
                        month--;
                    }
                    else
                    {   // Months after a 30 day month
                        day = 30;
                        month--;
                    }
                }
                day0   = (char)((day   / 10) + '0');
                day1   = (char)((day   % 10) + '0');
                month0 = (char)((month / 10) + '0');
                month1 = (char)((month % 10) + '0');
                year0  = (char)((year  / 10) + '0');
                year1  = (char)((year  % 10) + '0');
            }
            switch(gps_date_format)
            {
                case DATE_FORMAT_UTC:
                case DATE_FORMAT_UTC_DOT:
                default:
                    gps_date[0] = day0;
                    gps_date[1] = day1;
                    gps_date[3] = month0;
                    gps_date[4] = month1;
                    gps_date[6] = year0;
                    gps_date[7] = year1;
                    break;
                case DATE_FORMAT_US:
                    gps_date[0] = month0;
                    gps_date[1] = month1;
                    gps_date[3] = day0;
                    gps_date[4] = day1;
                    gps_date[6] = year0;
                    gps_date[7] = year1;
                    break;
                case DATE_FORMAT_ISO:
                case DATE_FORMAT_ISO_DASH:
                    gps_date[0] = year0;
                    gps_date[1] = year1;
                    gps_date[3] = month0;
                    gps_date[4] = month1;
                    gps_date[6] = day0;
                    gps_date[7] = day1;
                    break;
            }
            switch(gps_date_format)
            {
                default:
                    gps_date[2] = '/';
                    gps_date[5] = '/';
                    break;
                case DATE_FORMAT_UTC_DOT:
                    gps_date[2] = '.';
                    gps_date[5] = '.';
                    break;
                case DATE_FORMAT_ISO_DASH:
                    gps_date[2] = '-';
                    gps_date[5] = '-';
                    break;
            }
            gps_date[8] = '\0';
        }
    }
    else if (strstr(line, "TXT") == line+3 && (strstr(line, "AT6558") || strstr(line, "HW=ATGM336H")))
    {
        // ATGM336H start-up banner ("IC=AT6558-5N-..." or "AT6558F-5N"), or its answer to the
        // model query: the module has just started, or its model was unknown, so set its output
        if (gps_model == GPS_MODEL_UNKNOWN) {
            gps_model = GPS_MODEL_ATGM336H;
            if (ee_storage.gps_model != gps_model) {
                ee_storage.gps_model = gps_model;
                on_config_changed();
            }
        }
        gps_configure_module();
    }
    else if ((gps_model == GPS_MODEL_UNKNOWN) && strstr(line, "TXT") == line+3)
    {
        // u-blox start-up banner, such as "HW UBX-G70xx 00070000" or "HW UBX 9 00190000"
        if(strstr(line, "HW UBX"))
        {
            gps_set_detected_model(GPS_MODEL_UBLOX);
        }
    }
}

static bool gps_is_valid(const char* line)
{
    // Check the basic structure
    if (line == NULL || line[0] != '$') {
        return false;
    }

    const char *ptr = line + 1; // Skip the '$' sign
    unsigned char calculated_checksum = 0;

    // XOR all characters until '*' is found
    while (*ptr != '*' && *ptr != '\0') {
        calculated_checksum ^= (unsigned char)*ptr;
        ++ptr;
    }

    // If we reached the end of the string without finding '*'
    if (*ptr == '\0') {
        return false;
    }

    // Read the expected checksum from the string (after '*')
    ++ptr; // Skip the '*' sign

    // Convert hex string to a numeric value
    unsigned long received_checksum = strtoul(ptr, NULL, 16);

    // Compare the calculated checksum with the received one
    return (unsigned char)received_checksum == calculated_checksum;
}

static void gps_process(char* line)
{
    // Store last received frame for debug purpose (before gps_parse() splits the line)
    if(strlen(line)>(sizeof(gps_last_frame)+3))
    {
        strncpy(gps_last_frame,line+3,sizeof(gps_last_frame)-1);
        gps_last_frame_changed = true;
    }

    // Validate and parse the frame
    if (gps_is_valid(line)) {
        gps_parse(line);
    } else {
        ++gps_invalid_frames;
    }

    // Get reception time
    last_frame_receive_time = HAL_GetTick();
}

// UBX frames from a u-blox module: B5 62, class, id, length (2 bytes, little-endian), payload,
// CK_A, CK_B. They come between the NMEA sentences; only TIM-TP is read, the rest is skipped.
// Every byte is still forwarded to the PC port.
#define UBX_MAX_LENGTH  1024            // longer: a false start, resync on the next B5 62
#define UBX_TIM_TP_LEN  16
#define UBX_MON_VER_HW  30              // MON-VER: the hardware version, 10 bytes
#define UBX_MON_VER_EXT 40              // MON-VER: extension strings start here, 30 bytes each
#define UBX_MON_VER_STR 30
enum { UBX_IDLE, UBX_SYNC2, UBX_CLASS, UBX_ID, UBX_LEN1, UBX_LEN2, UBX_PAYLOAD, UBX_CK_A, UBX_CK_B };

static struct {
    uint8_t  state;
    uint8_t  cls, id, ck_a, ck_b;
    uint16_t len, n;
    uint8_t  payload[UBX_TIM_TP_LEN];
    char     ext[UBX_MON_VER_STR];      // MON-VER: the hardware version or extension string being received
    char     name[MODULE_NAME_LEN + 1]; // MON-VER: the module's name, used once the checksum is good
} ubx;

static uint32_t tim_tp_tick;            // last TIM-TP, for gps_ubx_keepalive()

static uint32_t ubx_u32(const uint8_t* p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static void gps_ubx_frame(void)
{
    if (ubx.cls == 0x0A && ubx.id == 0x04) {
        // MON-VER, checksum good: the module is a u-blox. A model set by hand is left alone.
        strcpy(gps_module_name, ubx.name);
        if (gps_model == GPS_MODEL_UNKNOWN) {
            gps_set_detected_model(GPS_MODEL_UBLOX);
        }
        return;
    }
    if (ubx.cls != 0x0D || ubx.id != 0x01 || ubx.len != UBX_TIM_TP_LEN) {
        return;
    }
    tim_tp_tick = HAL_GetTick();
    // towMS of the PPS it describes; flags bit 4, qErrInvalid (u-blox 8 and later; 0 before)
    qerr_tim_tp(ubx_u32(&ubx.payload[0]), (int32_t)ubx_u32(&ubx.payload[8]), !(ubx.payload[14] & 0x10));
}

// MON-VER payload byte ubx.n. The name is "MOD=" from the extension strings (u-blox 8 on);
// the u-blox 6 and 7 have none, and are named from their hardware version.
static void gps_ubx_mon_ver_byte(uint8_t c)
{
    uint16_t i;
    if (ubx.n >= UBX_MON_VER_EXT) {
        i = (ubx.n - UBX_MON_VER_EXT) % UBX_MON_VER_STR;
    } else if (ubx.n >= UBX_MON_VER_HW) {
        i = ubx.n - UBX_MON_VER_HW;
    } else {
        return;
    }
    ubx.ext[i] = (char)c;
    if (ubx.n == UBX_MON_VER_EXT - 1) {
        ubx.ext[i] = '\0';         // the hardware version: 8 digits, zero-padded
        if (strcmp(ubx.ext, "00040007") == 0) strcpy(ubx.name, "u-blox 6");
        if (strcmp(ubx.ext, "00070000") == 0) strcpy(ubx.name, "u-blox 7");
    } else if (ubx.n >= UBX_MON_VER_EXT && i == UBX_MON_VER_STR - 1) {
        ubx.ext[i] = '\0';         // zero-padded in the frame; the last byte is never text
        if (strncmp(ubx.ext, "MOD=", 4) == 0) {
            strncpy(ubx.name, ubx.ext + 4, MODULE_NAME_LEN);
            ubx.name[MODULE_NAME_LEN] = '\0';
        }
    }
}

// Returns true when c belongs to a UBX frame (so it isn't part of an NMEA sentence)
static bool gps_ubx_byte(uint8_t c)
{
    switch (ubx.state) {
        case UBX_IDLE:
            if (c != 0xB5) return false;
            ubx.state = UBX_SYNC2;
            return true;
        case UBX_SYNC2:
            if (c != 0x62) {
                ubx.state = UBX_IDLE;
                return false;
            }
            ubx.ck_a = ubx.ck_b = 0;
            ubx.state = UBX_CLASS;
            return true;
        case UBX_CK_A:
            ubx.state = c == ubx.ck_a ? UBX_CK_B : UBX_IDLE;
            return true;
        case UBX_CK_B:
            if (c == ubx.ck_b) {
                gps_ubx_frame();
            }
            ubx.state = UBX_IDLE;
            return true;
        default:
            break;
    }
    ubx.ck_a += c;
    ubx.ck_b += ubx.ck_a;
    switch (ubx.state) {
        case UBX_CLASS: ubx.cls = c;  ubx.state = UBX_ID;   break;
        case UBX_ID:    ubx.id  = c;  ubx.state = UBX_LEN1; break;
        case UBX_LEN1:  ubx.len = c;  ubx.state = UBX_LEN2; break;
        case UBX_LEN2:
            ubx.len  |= (uint16_t)c << 8;
            ubx.n     = 0;
            strcpy(ubx.name, "u-blox");
            ubx.state = ubx.len > UBX_MAX_LENGTH ? UBX_IDLE : ubx.len ? UBX_PAYLOAD : UBX_CK_A;
            break;
        case UBX_PAYLOAD:
            if (ubx.n < UBX_TIM_TP_LEN) {
                ubx.payload[ubx.n] = c;
            }
            if (ubx.cls == 0x0A && ubx.id == 0x04) {
                gps_ubx_mon_ver_byte(c);
            }
            if (++ubx.n == ubx.len) {
                ubx.state = UBX_CK_A;
            }
            break;
    }
    return true;
}

// TIM-TP missing for 10 s from a u-blox module: turn it and GNS on again. Covers a module that was
// still starting when the GPSDO configured it, or that restarted since. Before its first fix
// a module may send no TIM-TP, and gets the command every 10 s meanwhile.
#define TIM_TP_RETRY_MS 10000
// With the model or the u-blox module's name unknown, the queries are sent again every 10 s,
// this many times
#define MODEL_QUERY_TRIES 6
static void gps_ubx_keepalive(void)
{
    static uint32_t sent_tick;
    static uint8_t  queries_left = MODEL_QUERY_TRIES;
    uint32_t now = HAL_GetTick();
    // Model or name still unknown: ask again, in case the module was still starting the first time
    bool unknown = gps_model == GPS_MODEL_UNKNOWN || (gps_is_ublox() && gps_module_name[0] == '\0');
    if (unknown && queries_left && !fwu_active() && now - sent_tick >= TIM_TP_RETRY_MS) {
        sent_tick = now;
        queries_left--;
        if (gps_model == GPS_MODEL_UNKNOWN) {
            gps_send_model_queries();
        } else {
            gps_sendcommand((const char*)ubx_mon_ver_poll, sizeof(ubx_mon_ver_poll));
        }
        return;
    }
    if (!gps_is_ublox() || fwu_active() || now - tim_tp_tick < TIM_TP_RETRY_MS || now - sent_tick < TIM_TP_RETRY_MS) {
        return;
    }
    sent_tick = now;
    gps_ubx_messages_on();
}

static char gps_hex_digit(uint8_t value)
{
    static const char digits[] = "0123456789ABCDEF";
    return digits[value & 0x0Fu];
}

static uint8_t gps_sat_u8(uint32_t value)
{
    return (value > 0xFFu) ? 0xFFu : (uint8_t)value;
}

static bool gps_add_pgdos_frame(uint8_t *buffer, size_t buffer_size, size_t *bytes_written)
{
    if (bytes_written != NULL) {
        *bytes_written = 0u;
    }

    if (buffer == NULL || buffer_size == 0u) {
        return false;
    }

    char device_state = cal_running() ? 'C' : frequency_adjustment_allowed() ? '+' : 'W';
    char gps_state    = gps_lock_status ? '+' : 'N';

    // The phase and the qErr of the same PPS: both change in the capture interrupt
    __disable_irq();
    int32_t phase = phase_counts;
    int32_t qerr  = pps_qerr_ps;
    __enable_irq();

    int16_t temp = temp_read_centi();

    // Format $PGDOS frame
    int payload_len = snprintf(
        (char *)buffer,
        buffer_size,
        "$PGDOS,%c%c,%08"PRIX32",%02X,%08"PRIX32",%08"PRIX32",%04"PRIX16",%02X%02X%02X,%08"PRIX32",%04"PRIX32",%08"PRIX32",%04"PRIX16,
        device_state,
        gps_state,
        device_uptime,
        num_sats,
        (uint32_t)frequency_get_ppb(),
        (uint32_t)frequency_get_inst_ppb(),
        (uint16_t)TIM1->CCR2,
        gps_sat_u8(gps_invalid_frames),
        gps_sat_u8(gps_fifo_overflow_gps),
        gps_sat_u8(gps_fifo_overflow_comm),
        (uint32_t)phase,
        inindev_tau(),
        (uint32_t)qerr,
        (uint16_t)temp);

    if (payload_len < 0 || (size_t)payload_len >= buffer_size) {
        return false;
    }

    // Calculate checksum
    uint8_t checksum = 0u;
    for (size_t i = 1u; i < (size_t)payload_len; i++) {
        checksum ^= buffer[i];
    }

    size_t pos = (size_t)payload_len;
    if (pos + 5u > buffer_size) {
        return false;
    }

    buffer[pos++] = '*';
    buffer[pos++] = (uint8_t)gps_hex_digit(checksum >> 4);
    buffer[pos++] = (uint8_t)gps_hex_digit(checksum);
    buffer[pos++] = '\r';
    buffer[pos++] = '\n';

    if (bytes_written != NULL) {
        *bytes_written = pos;
    }

    return true;
}

static void gps_run_pgdos(uint8_t* buf, size_t* buf_offset, size_t buf_size)
{
    // Waits for this PPS's qErr, so the frame reports the one the loop used
    if (gps_comm_send_pgdox && (gps_last_pgdos_generated_sec != device_uptime) && !qerr_waiting()) {
        size_t bytes_written = 0;
        if (gps_add_pgdos_frame(buf + (*buf_offset), buf_size - (*buf_offset), &bytes_written)) {
            (*buf_offset) += bytes_written;
            gps_last_pgdos_generated_sec = device_uptime;
        }
    }
}

#define SEND_BUFFER_SIZE FIFO_BUFFER_SIZE
static uint8_t send_buf[SEND_BUFFER_SIZE];
// Aligned: the firmware updater runs its copy routine from this buffer
__attribute__((aligned(4))) uint8_t gps_send_buf[GPS_FORWARD_BUFFER_SIZE];
uint8_t comm_send_buf[GPS_FORWARD_BUFFER_SIZE];
_Static_assert(SEND_BUFFER_SIZE == GPS_FORWARD_BUFFER_SIZE, "forwarding buffer sizes differ");

void gps_read()
{
    size_t send_size = 0;
    uint8_t c;

    while (send_size < SEND_BUFFER_SIZE && fifo_read(&fifo_buffer_gps, &c)) {
        if (gps_ubx_byte(c)) {
            send_buf[send_size++] = c;
            continue;
        }
        // A sentence starts at '$': drop anything before it, such as a binary
        // CASIC frame that the module sends without a line break
        if (c == '$') {
            gps_line_len = 0;
        }
        gps_line[gps_line_len++] = c;
        send_buf[send_size++]    = c;
        if (c == '\n' && gps_line_len < MAX_GPS_LINE) {
            gps_line[gps_line_len] = '\0';
            gps_process(gps_line);
            gps_line_len = 0;

            // Try injecting a $PGDOS frame into the GPS data stream
            gps_run_pgdos(send_buf, &send_size, SEND_BUFFER_SIZE);

            continue;
        }
        if (gps_line_len >= MAX_GPS_LINE) {
            // Drop the over-long line but keep forwarding the data
            gps_line_len = 0;
        }
    }

    gps_ubx_keepalive();
    qerr_poll();

    // If no data is received from the GPS module, insert a new $PGDOS frame
    if (send_size == 0 && gps_line_len == 0) {
        gps_run_pgdos(send_buf, &send_size, SEND_BUFFER_SIZE);
    }

    // During a firmware update the PC port only carries the update
    if (send_size && !fwu_active()) {
        while (huart2.gState != HAL_UART_STATE_READY)
            ;
        memcpy(gps_send_buf, send_buf, send_size);
        HAL_UART_Transmit_DMA(&huart2, gps_send_buf, send_size);
    }

    send_size = 0;
    while (send_size < SEND_BUFFER_SIZE && fifo_read(&fifo_buffer_comm, &c)) {
        if (fwu_comm_rx(c)) {
            continue;   // taken by the firmware updater
        }
        send_buf[send_size++] = c;
    }

    // An update may have started in the loop above: comm_send_buf is its frame buffer then
    if (send_size && !fwu_active()) {
        while (huart3.gState != HAL_UART_STATE_READY)
            ;
        memcpy(comm_send_buf, send_buf, send_size);
        HAL_UART_Transmit_DMA(&huart3, comm_send_buf, send_size);
    }
}
