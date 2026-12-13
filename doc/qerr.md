## GNSS quantization error (qErr)

A GPS module works out very precisely when each second falls, but it can only start its PPS pulse
on a tick of its own internal clock. The second almost always falls between two ticks, so each
pulse comes out early or late by part of a tick: up to ±10 ns on a u-blox 6 or 7 (48 MHz, a
20.8 ns tick), and ±7.8 ns on a NEO-F10T (a 15.6 ns tick). The module knows this error before the
pulse goes out, and a timing-capable u-blox module reports it in UBX TIM-TP as the quantization
error, qErr. As the module's clock drifts against GPS time, the error steps steadily from one
second to the next and wraps around: a sawtooth.

The GPSDO measures each PPS with its 70 MHz counter. Without qErr, the sawtooth is part of what it
measures. With qErr, the firmware removes it from the phase that the inindev loop steers on.

## Which modules

qErr is used with any u-blox module, from the u-blox 6 on, that sends TIM-TP: the GPS model
setting `u-blox`. Nothing changes with an ATGM336H, which doesn't report it.

With the setting at `Auto`, the firmware finds the module type by itself and saves it:

- **ATGM336H:** from its start-up banner, or its answer to `$PCAS06,1`.
- **u-blox:** from its start-up banner (`HW UBX`), which it sends only when it powers up, or its
  answer to UBX-MON-VER, which the firmware sends with the ATGM336H query. Asking works when only
  the GPSDO restarts, for instance after a firmware update. While the type is unknown, both
  queries are repeated every 10 s, six times.

The GPS model screen then shows the u-blox module's own name: the `MOD=` string of its MON-VER
answer from the u-blox 8 on (such as `NEO-F10T` or `LEA-M8T-0`), or `u-blox 6` or `u-blox 7`
from the hardware version.

## How the firmware uses it

- **Turning qErr on.** For a u-blox module, the firmware turns on TIM-TP in the module's RAM, with
  both UBX-CFG-MSG and UBX-CFG-VALSET; a module answers ACK-NAK to the one it doesn't take. If
  TIM-TP stops for 10 s, for instance after the module restarted, both are sent again. Nothing is
  saved in the module.
- **Pairing a qErr with its pulse.** TIM-TP describes the next pulse and gives that pulse's GNSS
  time of week. It usually arrives a few hundred milliseconds after the previous pulse, but on a
  busy serial link it can come after its own pulse. So the firmware ([`qerr.c`](../src/qerr.c))
  numbers every pulse it captures, counting any it missed from the time between captures, and ties
  one time of week to one pulse number, assuming that TIM-TP came before its pulse. Each later
  TIM-TP is filed under the pulse its time of week gives, whenever it arrives. A TIM-TP that falls
  anywhere but the current or next pulse means the tie was wrong, and it is made again; no qErr is
  filed from the TIM-TP that makes it. The one case this can't catch is a run of late TIM-TPs
  starting right when the tie is made: those pulses get the previous pulse's qErr until a TIM-TP
  comes on time.
- **A late qErr.** When a pulse's qErr hasn't arrived by the time of the pulse, the loop's update
  for that pulse waits for it, up to 500 ms, and then runs without it. `$PGDOS` waits with it, so it
  reports the qErr the loop used. A TIM-TP that the module marks as having no valid qErr counts as
  arrived, with none.
- **The correction.** The phase is the running sum of the per-second count errors, so only the
  current pulse's error is left in it. The loop removes this pulse's qErr, less the one at the
  phase origin, so the phase doesn't jump when the loop starts or doubles its time constant. In a
  second without a qErr, the loop uses the phase as measured.
- **The sign.** The pulse comes early by qErr, so the firmware adds it. The u-blox documents don't
  say which way it goes; it was established by measurement, and verified on the GT-U7 (u-blox 7),
  the LEA-M8T (u-blox 8) and the NEO-F10T. It is fixed in the firmware, not a setting.
- **Logging.** `$PGDOS` carries the raw qErr of each pulse
  ([NMEA-0183-extention-PGDOx.md](NMEA-0183-extention-PGDOx.md)), and
  [`pgdos_log.py`](../tools/pgdos-log/pgdos_log.py) writes it to the `qerr_ps` column.

## What it changes

The correction lowers the noise of the measured phase from one second to about a minute: on the
modules above, ADEV × τ at 1 s fell from 13–14 ns to 7–9 ns. Over longer times the
loop's averaging already removes most of the sawtooth, and the receiver's own wander around true
time, which qErr doesn't describe, sets the stability. There the receiver and its configuration
(time mode, more satellite systems, two frequency bands) matter more than the correction.

## Verifying the sign on another module

A module whose pulse were late by qErr would be made worse by the correction, so check a module
of a kind not listed above before relying on it:

1. Set the GPS model to `Auto`, or to the module's model, and the GPS baud rate to the module's.
2. Log for half an hour with `pgdos_log.py`, and check that the `qerr_ps` column fills in.
3. Take the rows with `dev` and `gps` both `+` and `gap` 0. Fit a straight line of each second's
   count error (`err_ticks` × 14.29, in ns) against the change in `qerr_ps` from the previous row
   (÷ 1000, in ns).
   - **Slope near −1:** the pulse is early by qErr, as the firmware assumes. Fitting against the
     change one row earlier or later gives a positive slope, up to about +1 when the qErr swings
     high and low on alternate seconds; that is expected.
   - **Slope near +1:** the pulse is late by qErr, and the correction makes this module worse.
     There is no setting to turn the correction off, so don't use this module with this firmware.
   - **Slope near 0:** the qErr isn't paired with the right pulse. Fitting against the change in
     qErr one row earlier or later then gives a slope near −1.

Sources:
- [u-blox, "GPS-based Timing Considerations with u-blox 6 GPS receivers" (application note GPS.G6-X-11007)](https://content.u-blox.com/sites/default/files/products/documents/Timing_AppNote_(GPS.G6-X-11007).pdf)
- [u-blox 7 protocol specification (GPS.G7-SW-12001)](https://content.u-blox.com/sites/default/files/products/documents/u-blox7-V14_ReceiverDescriptionProtocolSpec_(GPS.G7-SW-12001)_Public.pdf)
- [u-blox F10 TIM 3.01 interface description (UBX-23003447)](https://content.u-blox.com/sites/default/files/documents/u-blox-F10-TIM-3.01_InterfaceDescription_UBX-23003447.pdf)
- [time-nuts: "GPSDO control loops and correcting quantization error"](https://febo.com/pipermail/time-nuts/2012-September/070084.html)
