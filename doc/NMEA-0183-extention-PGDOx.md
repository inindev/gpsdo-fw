# PGDOS NMEA-0183 frame

The GPSDO device sends a `$PGDOS` NMEA-0183 frame to the PC Communication Port about once per second. The frame lets PC software monitor the current GPSDO state, GPS lock status, frequency-control data, and communication error counters.

## Frame format

```text
$PGDOS,<STATE>,<UPTIME>,<NUM_SATS>,<ERR_MEAN>,<ERR_INST>,<PWM>,<COMM_ERRORS>*CS\r\n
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
| `F` | Error or fault. |

GPS state values:

| Value | Meaning |
| --- | --- |
| `+` | GPS lock. |
| `N` | No GPS lock. |
| `F` | Error or fault. |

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
| `$PGDOC,FWINFO*6C` | `$PGDOU,INFO,<max>,<flash KB>` | Reports the largest firmware image the device accepts over the port, in bytes (0 when this unit can't be updated this way), and its flash size in KB. A firmware without serial updates doesn't answer. |
| `$PGDOC,FWUPD,<size>,<crc>*hh` | `$PGDOU,READY,<block>` or `$PGDOU,ERR,<reason>` | Starts a firmware update: `size` in bytes (decimal), `crc` the CRC-32 of the image (8 hex digits). The data frames that follow are described in `src/fwupdate.c`. The [GPSDO Monitor](../README.md#gpsdo-monitor) page sends updates. |
| `$PGDOC,PWM,<value>*hh` | `$PGDOU,PWM,<value>` | Sets the OCXO control PWM to `value` (0–65535, decimal) and holds it: until the next restart, the correction algorithm leaves the PWM alone and PWM auto-save is skipped. Nothing is written to the settings. Used to measure the OCXO's tuning. Refused while a calibration runs. |

A command with a wrong checksum or a value out of range gets no answer.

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
