/*
 * Firmware update over the PC communication port (PA2/PA3)
 *
 * The new image is received into the upper half of the flash while the firmware keeps
 * running. Once it is complete and its CRC matches, a short routine run from RAM erases the
 * running firmware, copies the new image over it and restarts the MCU. The last 2 KB of the
 * flash, where the settings live, are never touched, so settings survive an update.
 *
 * The upper half must be free, which needs at least 128 KB of flash. Chips whose flash size
 * register reports 64 KB (STM32F103C8) usually have 128 KB all the same: on those the space
 * above 64 KB is tested when an update starts, and the update is refused if it doesn't work.
 * If power is lost during the final copy (a few seconds) no firmware is left to start: the
 * unit then has to be programmed again with a debug probe.
 *
 * Protocol (the host is the GPSDO Monitor page):
 *
 *   host:   $PGDOC,FWINFO*6C\r\n
 *   device: $PGDOU,INFO,<max>,<flash KB>,<version>,<variant>*hh
 *           max is the largest image accepted in bytes, 0 when this unit can't be updated
 *           this way. flash KB is the size the chip reports: when it is 64 and max isn't 0,
 *           the start command tests the flash above 64 KB first. version is x.y.z and variant AutoSave or ManualSave; firmware before
 *           1.2.1 sends only max and flash KB. A firmware without this feature doesn't answer.
 *           Like the start command, the query may also reach the GPS module, which ignores it.
 *
 *   Every image carries "GPSDO-FW,<version>,<variant>" (fwu_id below), so the host can read
 *   the version of a .bin file before installing it.
 *
 *   host:   $PGDOC,FWUPD,<size>,<crc>*hh\r\n
 *           size of the image in bytes (decimal) and CRC-32 of the whole image (8 hex digits).
 *           Before the device answers, the line may also reach the GPS module, which ignores it.
 *   device: stops forwarding GPS data and $PGDOx frames to the PC and data from the PC to the
 *           GPS module, erases the staging area and answers
 *             $PGDOU,READY,<block>*hh       largest data block accepted, in bytes
 *           or $PGDOU,ERR,<reason>*hh        and stays in normal operation
 *           (NOUPPER: the chip reports 64 KB and the flash above that failed the test)
 *   host:   data frames in order, each one sent only after the answer to the previous one:
 *             0x7E 'D' offset(u32 LE) length(u16 LE) data crc(u32 LE)
 *           crc is the CRC-32 of everything after 0x7E up to the end of the data. A frame
 *           sent again because its answer was lost is acknowledged without being written again.
 *   device: $PGDOU,ACK,<offset>*hh  or  $PGDOU,NAK,<expected offset>,<reason>*hh
 *   host:   0x7E 'C' 0(u32) 0(u16) crc    to install, or
 *           0x7E 'X' 0(u32) 0(u16) crc    to cancel
 *   device: $PGDOU,DONE*hh, then installs the image and restarts,
 *           or $PGDOU,ERR,<reason>*hh / $PGDOU,ABORTED*hh and goes back to normal operation
 *
 * Every answer starts with \r\n so that it never continues a line of the GPS data stream.
 * Without a valid frame for FWU_IDLE_TIMEOUT_MS the device goes back to normal operation.
 * The CRC-32 is the usual one (zlib, Ethernet: reflected polynomial 0xEDB88320).
 */

#include "fwupdate.h"
#include "LCD.h"
#include "gps.h"
#include "int.h"
#include "main.h"
#include "pccmd.h"
#include "usart.h"
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#define FWU_FRAME_SYNC          0x7E
#define FWU_FRAME_HEADER_SIZE   8       // sync, type, offset (4), length (2)
#define FWU_FRAME_CRC_SIZE      4
#define FWU_BLOCK_MAX           512
#define FWU_IDLE_TIMEOUT_MS     15000   // no valid frame for this long: give up
#define FWU_FRAME_GAP_MS        500     // a frame is sent in one go: a gap this long drops it
#define FWU_SETTINGS_RESERVED   2048    // last 2 KB of the flash: settings, never written here
#define FWU_ERASE_STEP          1024    // smallest flash page size of the STM32F1 family
#define FWU_TEST_OFFSET         (62 * 1024)     // page used by fwu_test_upper_flash, in each half
#define FWU_TEST_WORDS          16
#define FWU_SRAM_END            (SRAM_BASE + 0x10000)  // generous bound for the initial SP

// A frame must fit in the borrowed receive buffer
#if FWU_FRAME_HEADER_SIZE + FWU_BLOCK_MAX + FWU_FRAME_CRC_SIZE > GPS_FORWARD_BUFFER_SIZE
#error "Firmware update frame larger than the forwarding buffer"
#endif

static const char fwu_command[] = "$PGDOC,FWUPD,";
static const char fwu_info_query[] = "$PGDOC,FWINFO*6C";    // checksum included

// Version and variant, sent in the INFO answer. The GPSDO Monitor finds this string in a .bin
// file to read its version before installing it.
#if EEPROM_AUTO_SAVE
#define FWU_VARIANT "AutoSave"
#else
#define FWU_VARIANT "ManualSave"
#endif
#define FWU_ID_PREFIX "GPSDO-FW,"
static const char fwu_id[] = FWU_ID_PREFIX FIRMWARE_VERSION "," FWU_VARIANT;

// RAM is nearly full: keep this state small
static bool     receiving      = false;
static uint32_t staging_base   = 0;    // where the image is received
static uint32_t image_size     = 0;    // also filled in while the start command is parsed
static uint32_t image_crc      = 0;    // same
static uint32_t received       = 0;    // bytes written to the staging area
static uint32_t last_frame_ms  = 0;    // last valid frame
static uint32_t last_byte_ms   = 0;    // last byte of a frame
static uint16_t frame_len      = 0;    // bytes of the current frame received so far
static uint8_t  shown_percent  = 0xFF;

// Start command parser: it sees every byte from the PC in normal operation and keeps no line
typedef enum { CMD_PREFIX, CMD_SIZE, CMD_CRC, CMD_SUM_HIGH, CMD_SUM_LOW, CMD_END } cmd_state_t;
static uint8_t  cmd_state      = CMD_PREFIX;
static uint8_t  cmd_pos        = 0;    // prefix: characters matched; size/crc: digits read
static uint8_t  cmd_xor        = 0;    // NMEA checksum of the characters so far
static uint8_t  cmd_sum        = 0;    // checksum given in the line
static uint8_t  info_pos       = 0;    // characters of the info query matched

// Frame buffer while receiving: the PC to GPS forwarding buffer, unused then
#define frame_buf comm_send_buf

// The copy routine is copied to RAM before it runs (see the .fwu_installer section in the
// linker script)
extern uint8_t _sfwu_installer[];
extern uint8_t _efwu_installer[];

static uint32_t crc32_update(uint32_t crc, const uint8_t* data, uint32_t len)
{
    crc = ~crc;
    while (len--) {
        crc ^= *data++;
        for (int k = 0; k < 8; k++) {
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
        }
    }
    return ~crc;
}

static uint32_t read_u32(const uint8_t* p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static bool flash_is_blank(uint32_t address, uint32_t size)
{
    const volatile uint32_t* p = (const volatile uint32_t*)address;
    for (uint32_t i = 0; i < size / 4; i++) {
        if (p[i] != 0xFFFFFFFFu) {
            return false;
        }
    }
    return true;
}

// Erases [start, start + size). Steps are 1 KB and only pages holding data are erased: on
// chips with 2 KB pages, erasing the first half clears the second one too, which then reads
// blank and is skipped. This way the page size doesn't have to be known.
static bool fwu_erase(uint32_t start, uint32_t size)
{
    for (uint32_t address = start; address < start + size; address += FWU_ERASE_STEP) {
        if (flash_is_blank(address, FWU_ERASE_STEP)) {
            continue;
        }
        FLASH_EraseInitTypeDef erase = {
            .TypeErase   = FLASH_TYPEERASE_PAGES,
            .Banks       = FLASH_BANK_1,
            .PageAddress = address,
            .NbPages     = 1,
        };
        uint32_t page_error = 0;
        // Flash operations stall the CPU and TIM1 overflows are lost: drop the PPS samples
        // around them, which also keeps the control loop from acting on wrong values
        pps_discard_count = 2;
        if (HAL_FLASHEx_Erase(&erase, &page_error) != HAL_OK || !flash_is_blank(address, FWU_ERASE_STEP)) {
            return false;
        }
    }
    return true;
}

static bool fwu_program(uint32_t address, const uint8_t* data, uint32_t len)
{
    pps_discard_count = 2;
    for (uint32_t i = 0; i < len; i += 2) {
        // An odd last byte is padded with the erased value
        uint16_t halfword = data[i] | ((i + 1 < len ? data[i + 1] : 0xFF) << 8);
        if (HAL_FLASH_Program(FLASH_TYPEPROGRAM_HALFWORD, address + i, halfword) != HAL_OK) {
            return false;
        }
    }
    return memcmp((const void*)address, data, len) == 0;
}

static void fwu_show(const char* top, const char* bottom)
{
    LCD_Clear();
    LCD_Puts(0, 0, (char*)top);
    LCD_Puts(0, 1, (char*)bottom);
}

static void fwu_stop(void)
{
    HAL_FLASH_Lock();
    receiving     = false;
    frame_len     = 0;
    cmd_state     = CMD_PREFIX;
    cmd_pos       = 0;
    shown_percent = 0xFF;
    pps_discard_count = 2;
    // Back to the menu
    LCD_Clear();
    refresh_screen = true;
}

// Copies the image over the running firmware and restarts. Runs from RAM with interrupts
// off: it may only use its arguments, registers and relative branches (no calls, no globals),
// so that a copy of it runs anywhere. Check the disassembly after changing it.
__attribute__((section(".fwu_installer"), used, noinline, noreturn))
static void fwu_installer(uint32_t source, uint32_t size)
{
    // Erase, same blank check as fwu_erase
    for (uint32_t offset = 0; offset < size; offset += FWU_ERASE_STEP) {
        const volatile uint32_t* p = (const volatile uint32_t*)(FLASH_BASE + offset);
        uint32_t i = 0;
        while (i < FWU_ERASE_STEP / 4 && p[i] == 0xFFFFFFFFu) {
            i++;
        }
        if (i < FWU_ERASE_STEP / 4) {
            while (FLASH->SR & FLASH_SR_BSY)
                ;
            FLASH->CR |= FLASH_CR_PER;
            FLASH->AR = FLASH_BASE + offset;
            FLASH->CR |= FLASH_CR_STRT;
            while (FLASH->SR & FLASH_SR_BSY)
                ;
            FLASH->CR &= ~FLASH_CR_PER;
        }
    }
    // Program
    for (uint32_t offset = 0; offset < size; offset += 2) {
        FLASH->CR |= FLASH_CR_PG;
        *(volatile uint16_t*)(FLASH_BASE + offset) = *(const volatile uint16_t*)(source + offset);
        while (FLASH->SR & FLASH_SR_BSY)
            ;
        FLASH->CR &= ~FLASH_CR_PG;
    }
    FLASH->CR |= FLASH_CR_LOCK;
    // Restart (NVIC_SystemReset may not be inlined, and calls are not allowed here)
    __DSB();
    SCB->AIRCR = (0x5FAUL << SCB_AIRCR_VECTKEY_Pos) | (SCB->AIRCR & SCB_AIRCR_PRIGROUP_Msk) | SCB_AIRCR_SYSRESETREQ_Msk;
    __DSB();
    for (;;)
        ;
}

static void fwu_install(void)
{
    fwu_show("Install", "Keep pwr");
    // Let the DONE answer leave completely
    while (huart2.gState != HAL_UART_STATE_READY)
        ;
    while (__HAL_UART_GET_FLAG(&huart2, UART_FLAG_TC) == RESET)
        ;

    // The flash is still unlocked from receiving
    __disable_irq();
    // The routine goes into the PC-bound forwarding buffer (4-byte aligned like its section,
    // so that its PC-relative constant loads still line up)
    uint32_t routine_size = (uint32_t)(_efwu_installer - _sfwu_installer);
    if (routine_size > GPS_FORWARD_BUFFER_SIZE) {
        NVIC_SystemReset();
    }
    memcpy(gps_send_buf, _sfwu_installer, routine_size);
    __DSB();
    __ISB();
    void (*routine)(uint32_t, uint32_t) = (void (*)(uint32_t, uint32_t))((uint32_t)gps_send_buf | 1u);
    routine(staging_base, (image_size + 1u) & ~1u);
}

// The first two words of an image are the initial stack pointer and the reset handler
static bool fwu_image_looks_valid(void)
{
    const uint32_t* vectors = (const uint32_t*)staging_base;
    uint32_t sp    = vectors[0];
    uint32_t reset = vectors[1];
    return sp > SRAM_BASE && sp <= FWU_SRAM_END && (sp & 3u) == 0
        && (reset & 1u) == 1u
        && (reset & ~1u) >= FLASH_BASE + 8u && (reset & ~1u) < FLASH_BASE + image_size;
}

// Flash size reported by the chip
static uint32_t fwu_flash_kb(void)
{
    return *(const volatile uint16_t*)FLASHSIZE_BASE;
}

// True when the address can be read. Reading where there is no memory is a bus error, which
// would normally end in the hard fault handler: it is only recorded here.
static bool fwu_readable(uint32_t address)
{
    const uint32_t errors = SCB_CFSR_PRECISERR_Msk | SCB_CFSR_IMPRECISERR_Msk | SCB_CFSR_BFARVALID_Msk;
    uint32_t faultmask = __get_FAULTMASK();
    __set_FAULTMASK(1);
    uint32_t ccr = SCB->CCR;
    SCB->CCR  = ccr | SCB_CCR_BFHFNMIGN_Msk;
    SCB->CFSR = errors;     // written ones clear
    __DSB();
    (void)*(const volatile uint32_t*)address;
    __DSB();
    bool readable = (SCB->CFSR & errors) == 0;
    SCB->CFSR = errors;
    SCB->CCR  = ccr;
    __DSB();
    __set_FAULTMASK(faultmask);
    return readable;
}

// Flash size used for updates: chips reporting 64 KB count as 128 KB when there is something
// to read above 64 KB. Whether it can be written is only tested when an update starts.
static uint32_t fwu_usable_flash_kb(void)
{
    uint32_t flash_kb = fwu_flash_kb();
    if (flash_kb == 64 && fwu_readable(FLASH_BASE + 64 * 1024) && fwu_readable(FLASH_BASE + 128 * 1024 - 4)) {
        return 128;
    }
    return flash_kb;
}

// Tests the flash above 64 KB on a chip that doesn't report it. It must hold data, and it must
// not be the lower 64 KB showing up again: erasing it would then erase the running firmware.
// The test page is therefore one whose counterpart in the lower half is unused (the linker
// script keeps the firmware below it, and the settings are in the page after it). The test
// writes the complement of that counterpart, which always changes it if both are the same.
// The flash must be unlocked.
static bool fwu_test_upper_flash(void)
{
    const volatile uint32_t* lower = (const volatile uint32_t*)(FLASH_BASE + FWU_TEST_OFFSET);
    uint32_t upper = FLASH_BASE + 64 * 1024 + FWU_TEST_OFFSET;
    uint32_t before[FWU_TEST_WORDS];
    uint32_t pattern[FWU_TEST_WORDS];
    for (int i = 0; i < FWU_TEST_WORDS; i++) {
        before[i]  = lower[i];
        pattern[i] = ~before[i];
    }
    if (!fwu_erase(upper, FWU_ERASE_STEP) || !fwu_program(upper, (const uint8_t*)pattern, sizeof(pattern))) {
        return false;
    }
    for (int i = 0; i < FWU_TEST_WORDS; i++) {
        if (lower[i] != before[i]) {
            return false;
        }
    }
    return fwu_erase(upper, FWU_ERASE_STEP);
}

// Largest image that can be received, 0 when the flash is too small for an update.
// Lower half: firmware; upper half without its last 2 KB: staging. On a chip reporting 64 KB
// the settings are in the last page of the lower half, which this size leaves alone too.
static uint32_t fwu_max_image_size(void)
{
    uint32_t flash_kb = fwu_usable_flash_kb();
    if (flash_kb < 128 || flash_kb > 1024) {
        return 0;
    }
    return flash_kb * 1024u / 2u - FWU_SETTINGS_RESERVED;
}

// image_size and image_crc come from the start command
static void fwu_start(void)
{
    uint32_t max = fwu_max_image_size();
    if (max == 0) {
        pc_reply("PGDOU,ERR,NOSPACE");
        return;
    }
    uint32_t staging = FLASH_BASE + fwu_usable_flash_kb() * 1024u / 2u;
    if (image_size < 8 || image_size > max) {
        pc_reply("PGDOU,ERR,SIZE");
        return;
    }

    // Take over the port: the PC to GPS forwarding buffer becomes the frame buffer
    while (huart3.gState != HAL_UART_STATE_READY)
        ;
    receiving     = true;
    staging_base  = staging;
    received      = 0;
    frame_len     = 0;
    shown_percent = 0xFF;
    fwu_show("FW updat", "Erasing");

    HAL_FLASH_Unlock();
    if (fwu_flash_kb() == 64 && !fwu_test_upper_flash()) {
        pc_reply("PGDOU,ERR,NOUPPER");
        fwu_stop();
        return;
    }
    uint32_t erase_size = (image_size + FWU_ERASE_STEP - 1) & ~(uint32_t)(FWU_ERASE_STEP - 1);
    if (!fwu_erase(staging_base, erase_size)) {
        pc_reply("PGDOU,ERR,FLASH");
        fwu_stop();
        return;
    }
    last_frame_ms = HAL_GetTick();
    pc_reply("PGDOU,READY,%d", FWU_BLOCK_MAX);
}

// Value of a hex digit, or -1
static int hex_value(uint8_t c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

// Info query parser: the query has no arguments, so the whole line is compared
static void fwu_info_byte(uint8_t c)
{
    if (c == '$') {
        info_pos = 1;
        return;
    }
    if (info_pos == 0) {
        return;
    }
    if (info_pos == sizeof(fwu_info_query) - 1) {
        if (c == '\r' || c == '\n') {
            pc_reply("PGDOU,INFO,%lu,%lu,%s", fwu_max_image_size(), fwu_flash_kb(),
                     fwu_id + sizeof(FWU_ID_PREFIX) - 1);
        }
        info_pos = 0;
        return;
    }
    info_pos = (c == (uint8_t)fwu_info_query[info_pos]) ? info_pos + 1 : 0;
}

// Start command parser: "$PGDOC,FWUPD,<size>,<crc>*hh" then \r or \n. Any unexpected
// character drops the line; a '$' always starts a new one.
static void fwu_cmd_byte(uint8_t c)
{
    if (c == '$') {
        cmd_state = CMD_PREFIX;
        cmd_pos   = 1;
        cmd_xor   = 0;
        return;
    }
    if (cmd_pos == 0 && cmd_state == CMD_PREFIX) {
        return;     // not in a line that started like the command
    }
    int digit;
    switch (cmd_state) {
        case CMD_PREFIX:
            if (c != (uint8_t)fwu_command[cmd_pos]) {
                break;
            }
            cmd_xor ^= c;
            if (++cmd_pos == sizeof(fwu_command) - 1) {
                cmd_state  = CMD_SIZE;
                cmd_pos    = 0;
                image_size = 0;
            }
            return;
        case CMD_SIZE:
            cmd_xor ^= c;
            if (c == ',' && cmd_pos > 0) {
                cmd_state = CMD_CRC;
                cmd_pos   = 0;
                image_crc = 0;
                return;
            }
            if (c >= '0' && c <= '9' && cmd_pos < 7) {
                image_size = image_size * 10 + (c - '0');
                cmd_pos++;
                return;
            }
            break;
        case CMD_CRC:
            if (c == '*' && cmd_pos > 0) {
                cmd_state = CMD_SUM_HIGH;
                return;
            }
            digit = hex_value(c);
            if (digit >= 0 && cmd_pos < 8) {
                cmd_xor  ^= c;
                image_crc = (image_crc << 4) | (uint32_t)digit;
                cmd_pos++;
                return;
            }
            break;
        case CMD_SUM_HIGH:
        case CMD_SUM_LOW:
            digit = hex_value(c);
            if (digit >= 0) {
                cmd_sum   = (uint8_t)((cmd_state == CMD_SUM_HIGH ? 0 : cmd_sum << 4) | digit);
                cmd_state = cmd_state == CMD_SUM_HIGH ? CMD_SUM_LOW : CMD_END;
                return;
            }
            break;
        case CMD_END:
            if ((c == '\r' || c == '\n') && cmd_sum == cmd_xor) {
                cmd_state = CMD_PREFIX;
                cmd_pos   = 0;
                fwu_start();
                return;
            }
            break;
    }
    // Not the command
    cmd_state = CMD_PREFIX;
    cmd_pos   = 0;
}

static void fwu_frame(uint16_t len)
{
    const uint8_t* body = frame_buf + 1;    // type, offset, length, data
    if (crc32_update(0, body, FWU_FRAME_HEADER_SIZE - 1 + len) != read_u32(frame_buf + FWU_FRAME_HEADER_SIZE + len)) {
        pc_reply("PGDOU,NAK,%lu,CRC", received);
        return;
    }
    last_frame_ms = HAL_GetTick();

    uint8_t        type   = frame_buf[1];
    uint32_t       offset = read_u32(frame_buf + 2);
    const uint8_t* data   = frame_buf + FWU_FRAME_HEADER_SIZE;

    switch (type) {
        case 'D':
            if (len > 0 && offset + len == received
                && memcmp((const void*)(staging_base + offset), data, len) == 0) {
                // The last block again because our answer was lost: already written
                pc_reply("PGDOU,ACK,%lu", offset);
            } else if (offset != received) {
                pc_reply("PGDOU,NAK,%lu,SEQ", received);
            } else if (len == 0 || offset + len > image_size || ((len & 1u) && offset + len != image_size)) {
                pc_reply("PGDOU,NAK,%lu,LEN", received);
            } else if (!fwu_program(staging_base + offset, data, len)) {
                // Written flash can't be written again without erasing: start over
                pc_reply("PGDOU,ERR,FLASH");
                fwu_stop();
            } else {
                received += len;
                pc_reply("PGDOU,ACK,%lu", offset);
            }
            break;
        case 'C':
            if (received != image_size) {
                pc_reply("PGDOU,ERR,SIZE");
                fwu_stop();
            } else if (crc32_update(0, (const uint8_t*)staging_base, image_size) != image_crc) {
                pc_reply("PGDOU,ERR,CRC");
                fwu_stop();
            } else if (!fwu_image_looks_valid()) {
                pc_reply("PGDOU,ERR,IMAGE");
                fwu_stop();
            } else {
                pc_reply("PGDOU,DONE");
                fwu_install();
            }
            break;
        case 'X':
            pc_reply("PGDOU,ABORTED");
            fwu_stop();
            break;
        default:
            pc_reply("PGDOU,NAK,%lu,TYPE", received);
            break;
    }
}

static void fwu_frame_byte(uint8_t c)
{
    if (frame_len == 0 && c != FWU_FRAME_SYNC) {
        return;     // between frames: skip until a frame starts
    }
    frame_buf[frame_len++] = c;
    last_byte_ms = HAL_GetTick();
    if (frame_len < FWU_FRAME_HEADER_SIZE) {
        return;
    }
    uint16_t len = frame_buf[6] | (frame_buf[7] << 8);
    if (len > FWU_BLOCK_MAX) {
        frame_len = 0;
        pc_reply("PGDOU,NAK,%lu,LEN", received);
        return;
    }
    if (frame_len == FWU_FRAME_HEADER_SIZE + len + FWU_FRAME_CRC_SIZE) {
        frame_len = 0;
        fwu_frame(len);
    }
}

bool fwu_active(void)
{
    return receiving;
}

bool fwu_comm_rx(uint8_t c)
{
    if (receiving) {
        fwu_frame_byte(c);
        return true;
    }

    // Normal operation: everything is forwarded to the GPS module, the bytes are only
    // watched for the info query and the start command
    fwu_info_byte(c);
    fwu_cmd_byte(c);
    pc_cmd_byte(c);
    return false;
}

bool fwu_run(void)
{
    if (!receiving) {
        return false;
    }
    uint32_t now = HAL_GetTick();
    if (frame_len > 0 && now - last_byte_ms > FWU_FRAME_GAP_MS) {
        frame_len = 0;      // incomplete frame: the host sends it again
    }
    if (now - last_frame_ms > FWU_IDLE_TIMEOUT_MS) {
        pc_reply("PGDOU,ERR,TIMEOUT");
        fwu_stop();
        return false;
    }
    uint8_t percent = (uint8_t)(received * 100u / image_size);   // image_size < 512 KB: no overflow
    if (percent != shown_percent) {
        shown_percent = percent;
        char text[9];
        snprintf(text, sizeof(text), "%3u%%", percent);
        fwu_show("FW updat", text);
    }
    return true;
}
