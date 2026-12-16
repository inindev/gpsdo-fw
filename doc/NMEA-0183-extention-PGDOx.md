# PGDOS NMEA-0183 frame

The GPSDO device sends a `$PGDOS` NMEA-0183 frame to the PC Communication Port about once per second. The frame lets PC software monitor the current GPSDO state, GPS lock status, frequency-control data, and communication error counters.

## Frame format

```text
$PGDOS,<STATE>,<UPTIME>,<NUM_SATS>,<ERR_MEAN>,<ERR_INST>,<PWM>,<COMM_ERRORS>,<PHASE>,<TAU>,<QERR>,<TEMP>*CS\r\n
```

`CS` is the NMEA checksum: an 8-bit XOR of all characters between `$` and `*`, encoded as two uppercase hexadecimal characters.

## Fields

| Field | Size | Description |
| --- | ---: | --- |
| `STATE` | 2 chars | Device and GPS state. |
| `UPTIME` | 8 chars | Device uptime in seconds, encoded as a 32-bit unsigned integer in uppercase hex. |
| `NUM_SATS` | 2 chars | Number of satellites, encoded as an 8-bit unsigned integer in uppercase hex. |
| `ERR_MEAN` | 8 chars | Mean frequency error in ppb/100, encoded as a 32-bit signed integer in uppercase hex. `7FFFFFFF` means unset. |
| `ERR_INST` | 8 chars | Last calculated frequency error in ppb/100, encoded as a 32-bit signed integer in uppercase hex. `7FFFFFFF` means unset. |
| `PWM` | 4 chars | OCXO control PWM value, encoded as a 16-bit unsigned integer in uppercase hex. |
| `COMM_ERRORS` | 6 chars | Three 8-bit communication error counters in uppercase hex. |
| `PHASE` | 8 chars | Sum of the per-second frequency errors since the warm-up ended, in counts of 1/70 MHz (14.29 ns), encoded as a 32-bit signed integer in uppercase hex: the OCXO's phase against the GPS PPS, with an arbitrary zero. Sent with every algorithm. |
| `TAU` | 4 chars | Time constant of the inindev loop in seconds, encoded as a 16-bit unsigned integer in uppercase hex; `0000` while it isn't running (another algorithm, warm-up, calibration, PWM hold). |
| `QERR` | 8 chars | The GPS module's quantization error (qErr) of the PPS behind `PHASE`, in picoseconds, as the module reported it in UBX TIM-TP, encoded as a 32-bit signed integer in uppercase hex. `7FFFFFFF` when there was none: modules other than u-blox, or no TIM-TP since the previous PPS. See [qerr.md](qerr.md). |
| `TEMP` | 4 chars | The MCU's temperature from its internal sensor, in hundredths of a °C, encoded as a 16-bit signed integer in uppercase hex. `8000` when the sensor can't be read. It follows the board's temperature, with some self-heating. Changes are good to a fraction of a degree, but the absolute value is uncalibrated: the sensor's offset varies by up to about ±20 °C from chip to chip. |

Earlier firmware sends the frame without `PHASE` and `TAU`, without `QERR`, and without `TEMP`. A parser should
accept 8 or more fields.

## STATE

`STATE` consists of two characters:

| Character | Meaning |
| --- | --- |
| char 1 | Device state. |
| char 2 | GPS state. |

Device state values:

| Value | Meaning |
| --- | --- |
| `+` | Normal operation. |
| `W` | Warmup. |
| `C` | OCXO calibration running: the PWM is held, the outputs are not disciplined. |
| `F` | Error or fault. Not sent by this firmware. |

GPS state values:

| Value | Meaning |
| --- | --- |
| `+` | GPS lock. |
| `N` | No GPS lock. |
| `F` | Error or fault. Not sent by this firmware. |

## COMM_ERRORS

`COMM_ERRORS` is encoded as three consecutive 8-bit counters:

| Characters | Counter |
| --- | --- |
| 1-2 | Number of invalid GPS frames. `FF` means 255 or more. |
| 3-4 | Number of GPS UART FIFO overflows. `FF` means 255 or more. |
| 5-6 | Number of PC communication UART FIFO overflows. `FF` means 255 or more. |


## PGDOC commands

The PC software sends `$PGDOC` commands to the PC Communication Port, and the device answers with
`$PGDOU` sentences. Both carry the NMEA checksum. Every answer starts with `\r\n`, so it never
continues a line of the GPS data stream. A command also reaches the GPS module, which ignores it.

| Command | Answer | Effect |
| --- | --- | --- |
| `$PGDOC,FWINFO*6C` | `$PGDOU,INFO,<max>,<flash KB>,<version>,<variant>` | Reports the largest firmware image the device accepts over the port, in bytes (0 when this unit can't be updated this way), the flash size its chip reports in KB, its firmware version (`x.y.z`) and variant (`AutoSave` or `ManualSave`). Firmware before 1.2.1 sends only `max` and `flash KB`; a firmware without serial updates doesn't answer. Each firmware image also carries the text `GPSDO-FW,<version>,<variant>`, so its version can be read from the `.bin` file. |
| `$PGDOC,FWUPD,<size>,<crc>*hh` | `$PGDOU,READY,<block>` or `$PGDOU,ERR,<reason>` | Starts a firmware update: `size` in bytes (decimal), `crc` the CRC-32 of the image (8 hex digits). On a chip that reports 64 KB of flash, the device first tests the flash above that and answers `ERR,NOUPPER` if it can't be used. The data frames that follow are described in `src/fwupdate.c`. The [GPSDO Monitor](../README.md#gpsdo-monitor) page sends updates. |
| `$PGDOC,PWM,<value>*hh` | `$PGDOU,PWM,<value>` | Sets the OCXO control PWM to `value` (0–65535, decimal) and holds it: until the next restart, the correction algorithm leaves the PWM alone and PWM auto-save is skipped. Nothing is written to the settings. Used to measure the OCXO's tuning. Refused while a calibration runs. |

A command with a wrong checksum gets no answer, nor does a value out of range, except in the
[settings](#settings) commands.

### OCXO calibration

[OCXO calibration](./ocxo-calibration.md) describes the procedure. Frequencies are in ppb/100,
gains in ppb × 10⁻⁶ per PWM step (24400 = 0.0244 ppb per step), all decimal.

| Command | Answers | Effect |
| --- | --- | --- |
| `$PGDOC,CAL,INFO*hh` | `CALINFO`; while a calibration runs, a `CALLVL` for each finished step and the current `CALSTEP`; while a result waits, all `CALLVL` and the `CALRES` | Reports the stored calibration and the state of a run |
| `$PGDOC,CAL,START*hh` | `CALSTEP` for the first step, or `CALERR` | Starts a calibration with 180-second steps |
| `$PGDOC,CAL,START,<seconds>*hh` | as above | Starts one with longer steps: 120–3600 seconds, rounded up to a multiple of 20 |
| `$PGDOC,CAL,CANCEL*hh` | `CALERR,CANCELLED` | Stops a running calibration; the PWM goes back to its value before the start |
| `$PGDOC,CAL,SAVE*hh` | `CALINFO`, or `CALERR,NONE` when no result waits | Stores the result and sets the PWM to the new zero point |
| `$PGDOC,CAL,DISCARD*hh` | `CALINFO`, or `CALERR,NONE` | Drops the result |

| Answer | Fields |
| --- | --- |
| `$PGDOU,CALINFO,<gain>,<zero>,<date>,<delta>,<max residual>,<checks>` | Stored calibration: gain, zero point (PWM), GPS date (YYMMDD, UTC), step size Δ, largest residual (ppb/100), check bits |
| `$PGDOU,CALINFO,NONE` | No calibration stored |
| `$PGDOU,CALSTEP,<step>,<steps>,<pwm>,<step seconds>,<seconds left>` | A step starts (1 to 7), or starts again after a PPS gap; seconds left in the whole calibration. A cycle starting again (larger Δ, or drift) starts at step 1. |
| `$PGDOU,CALLVL,<step>,<pwm>,<mean>,<uncertainty>,<min sats>,<max sats>,<time>` | A step has ended: its mean frequency error and uncertainty (ppb/100), the satellite counts while it was measured, and the middle of its measured part in seconds since the start |
| `$PGDOU,CALRES,<gain>,<zero>,<drift>,<max residual>,<checks>,<gain above>,<gain below>,<gain uncertainty>` | The result, waiting to be saved or discarded. `drift`: change between the first and last P0 steps (ppb/100). `gain uncertainty`: one standard deviation, in the gain's unit. |
| `$PGDOU,CALERR,<reason>` | `NOGPS`, `WARMUP`, `DRIFT`, `GAIN`, `RANGE`, `BUSY`, `CANCELLED` or `NONE` (see [Errors](./ocxo-calibration.md#errors)) |

Check bits: 1 = noisy (the gain's uncertainty above 3%), 2 = the gains above and below P0
differ by more than 20%, 4 = the P0 steps disagreed once and the cycle ran again.

### Settings

The front panel's settings, read and changed from the PC. The [GPSDO Monitor](../README.md#gpsdo-monitor)
page's Settings dialog uses these commands. Values are decimal.

| Command | Answers | Effect |
| --- | --- | --- |
| `$PGDOC,GET*hh` | `SET` for each setting, then `SETEND,<auto-save>` | Reports every setting. `auto-save` is 1 for the `AutoSave` firmware, 0 for `ManualSave`. |
| `$PGDOC,SET,<name>,<value>*hh` | `SET,<name>,<value>`, or `SETERR,<name>` | Sets one setting at once, with the value rounded as the front panel does, and answers with the value now in use. `SETERR` when the name is unknown, the value out of range, or the GPS module can't use the baud rate. Not written to flash yet, but any later write of the settings stores it too, including the writes the `AutoSave` firmware makes by itself (for example when the boot screen changes). |
| `$PGDOC,SAVE*hh` | `SAVED`, or `SAVEERR` when writing to flash failed | Writes the settings to flash, in both firmware variants. A new `commbaud` takes effect after this answer, so the answer still comes at the old rate. |

Answers are `$PGDOU,<answer>*hh`.

| Name | Front panel item | Values |
| --- | --- | --- |
| `contrast` | Contrast | 0–100 |
| `boot` | Screen shown at start | 0 Main, 1 Date, 2 Date and time, 3 Trend. The `AutoSave` firmware also sets it to the last of these screens shown. |
| `datefmt` | GPS: Date Format | 0 `dd/mm/yy`, 1 `mm/dd/yy`, 2 `yy/mm/dd`, 3 `dd.mm.yy`, 4 `yy-mm-dd` |
| `utcoff` | GPS: Time Zone offset | Hours added to UTC on the display, −14 to 14 |
| `trendav` | Trend: Auto vertical scale | 0 off, 1 on |
| `trendah` | Trend: Auto horizontal scale | 0 off, 1 on |
| `trendv` | Trend: Vertical scale | ppb/100, 70–100000 |
| `trendh` | Trend: Horizontal scale | Seconds per column: 1, 2, 4, 8, 16, 32 or 64 (others round up to one of these) |
| `gpsbaud` | GPS: GPS BR | 9600, 19200, 38400, 57600, 115200, 230400, 460800 or 921600; the ATGM336H takes up to 115200. The GPS module is told to change too. |
| `gpsmodel` | GPS: Model | 0 ATGM336H, 1 u-blox, 3 Auto; 2, the NEO-M9N in earlier firmware, is taken as 1. Detection at start replaces Auto. |
| `algo` | PPB: Algorithm selection | 3 Eric-H+, 4 inindev. A new algorithm starts with its default factor. |
| `factor` | PPB: Correction factor | inindev: time constant in seconds, 100–4000 (default 300); Eric-H+: 10–600 (default 300) |
| `warmup` | PPB: Warm-up duration | Seconds, 0–1000 |
| `lock` | PPB: PPB Lock Threshold | ppb/100, 0–1000 |
| `pwmsave` | PPB: PWM auto store | 0 off, 1 on |
| `ppssync` | PPS: Sync. | 0 off, 1 on |
| `ppsdelay` | PPS: Delay | Seconds, 1–3600 |
| `ppsthr` | PPS: Threshold | 70 MHz clock cycles (14.29 ns), 100–1000000 |
| `ppsauto` | PPB: PPS auto resync | 0 off, 1 on |
| `commbaud` | GPS: PC BR | As `gpsbaud`, all eight rates |
| `pgdox` | GPS: $PGDOx | 0 off, 1 on: the `$PGDOS` sentence every second. Answers to commands are always sent. |
