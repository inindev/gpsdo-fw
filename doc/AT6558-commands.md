# AT6558 (ATGM336H) GPS module: commands and output

This note covers how to read the GPSDO's GPS module (an ATGM336H built on the AT6558 chip)
and how to set what it sends. The firmware code that uses it is `gps_configure_module()` in
[src/gps.c](../src/gps.c).

Every command and field listed here was tested on an ATGM336H on a USB serial adapter:
banner `SW=URANUS5,V5.3.0.0`, `IC=AT6558-5N-31-...`. Anything not tested is listed at the
end as not tested. The vendor's [AT6558-protocol-en.pdf](AT6558-protocol-en.pdf) is wrong in
places (the checksum, the TIM-TP time reference), so test any part of it before relying on it.

## Serial link

- 9600 baud, 8N1, after a factory start.
- The module sends two protocols on the same line: NMEA text, and binary CASIC frames. A
  CASIC frame has no line break after it, so the next NMEA sentence follows it on the same
  "line". A parser has to start each sentence at `$`.

## Start-up banner

After power-up and after any `$PCAS10` restart, the module sends a banner as `$GPTXT` lines,
whatever the TXT rate is set to:

```
$GPTXT,01,01,02,MA=CASIC*27
$GPTXT,01,01,02,HW=ATGM336H,<serial number>*hh
$GPTXT,01,01,02,IC=AT6558-5N-31-<chip id>*hh
$GPTXT,01,01,02,SW=URANUS5,V5.3.0.0*1D
$GPTXT,01,01,02,TB=2020-04-28,13:43:10*40
$GPTXT,01,01,02,MO=GB*77
$GPTXT,01,01,02,BS=SOC_BootLoader,V6.2.0.2*34
$GPTXT,01,01,02,FI=<id>*hh
```

The firmware treats a `$GPTXT` containing `AT6558` as the sign of an ATGM336H that has just
started.

## Settings at start

- **Factory settings** (after `$PCAS10,3`): GGA, GLL, GSA, GSV, RMC, VTG, ZDA and TXT once per
  fix. TIM-TP is off. 9600 baud. GPS and BeiDou (`MO=GB`).
- **As received:** two modules (one in a GPSDO, one loose) started up sending only GGA, RMC
  and one binary TIM-TP frame per second. That isn't the factory setting, so someone had
  changed it and saved it in the module. The settings a module starts with can't be relied
  on, so the firmware sets the output at every start.
- **Restarts:** all of `$PCAS10,0`, `1` and `2` keep the current output settings, TIM-TP
  included (tested at 9600 baud only). The run time in TIM-TP starts again from 0, and the
  banner is sent.

## NMEA commands ($PCAS)

Form: `$PCASnn,fields*CS\r\n`. `CS` is the XOR of every character between `$` and `*`, written
as two hex digits in upper case. The module never replies to a `$PCAS` command, so check
the output, or use the CASIC queries below.

| Command | What it does (as tested) |
|---|---|
| `$PCAS03,nGGA,nGLL,nGSA,nGSV,nRMC,nVTG,nZDA,nTXT*CS` | Choose the NMEA output. Each field is how often the sentence is sent: every n fixes, 0 = off. An empty field leaves that sentence unchanged, e.g. `$PCAS03,,,,,,,0,*32` turns off only ZDA. nTXT controls the periodic `ANTENNA OK` lines, not the banner. |
| `$PCAS01,br*CS` | Baud rate: 0=4800, 1=9600, 2=19200, 3=38400, 4=57600, 5=115200. It takes effect at once with no restart. CFG-PRT reads the new rate back. |
| `$PCAS02,ms*CS` | Fix interval in ms. `500` gives fixes at .000 and .500, and CFG-RATE reads back 500. `1000` returns to 1 Hz. |
| `$PCAS04,mode*CS` | Constellations: 1=GPS, 2=BeiDou, 3=GPS+BeiDou, 4=GLONASS, 5=GPS+GLONASS, 6=BeiDou+GLONASS, 7=all three. `$PCAS06,2` reads back `MO=G`, `B`, `GB`, `R`, `GR`, `BR`, `GBR`. Mode 1 gives only `$GP` GSA/GSV; mode 3 gives `$GP` and `$BD`. No restart. |
| `$PCAS06,n*CS` | Product information, sent as a `$GPTXT`: 0 = `SW=` firmware, 1 = `HW=` model and serial number, 2 = `MO=` constellations, 3 = `CI=` customer number, 5 = `BS=` bootloader |
| `$PCAS10,n*CS` | Restart: 0 = hot, 1 = warm, 2 = cold, 3 = factory. Each sends the banner. 0 to 2 keep the settings; 3 returns them to the factory settings. |

The `$PCAS03` command the firmware sends:

```
$PCAS03,1,0,1,1,1,0,1,1*02      GGA, GSA, GSV, RMC, ZDA, TXT on; GLL, VTG off
```

What uses each sentence:
- The firmware reads GGA (time, satellites, position, altitude) and RMC.
- The monitor's GNSS tab reads GGA, GSA, GSV, RMC, ZDA and TXT. Its antenna status comes from
  `ANTENNA ...` in TXT.

### Output load

Talkers differ between module firmware versions. A module with `TB=2020-04-28` sends
`$GPGSA` and `$BDGSA`; one with `TB=2020-03-26` sends `$GNGSA` (twice per fix) instead. Both
send `$GPGSV` and `$BDGSV`.

With the firmware's sentences, a fix, and GPS+BeiDou, the output is about 630 bytes/s, roughly
66% of what 9600 baud can carry. More satellites or constellations mean more GSV sentences.

If the output is more than the baud rate can carry, the module doesn't slow down. It loses
data:
- At 2 Hz with this sentence set at 9600, the module sent spliced sentences, out of order and
  with timestamps running backwards.
- In one test at 4800 with this sentence set, the module restarted (the banner appeared and
  the run time reset) and lost its fix. A second test at 4800, with less output while it had
  no fix, did not restart it. The cause is not confirmed.

Keep the output well under the line rate.

## Binary commands (CASIC)

### Frame

```
0xBA 0xCE | len (U2 LE) | class (U1) | id (U1) | payload (len bytes) | checksum (U4 LE)
```

`len` counts only the payload, which is a multiple of 4 bytes. The checksum:

```
ck = (id << 24) + (class << 16) + len
for each 32-bit little-endian word w of the payload: ck += w   (mod 2^32)
```

**The PDF has this wrong.** It gives `(class << 24) + (id << 16)`. Every frame received from
the module, and every command the module accepted, uses the order above.

A query is the same class and id with an empty payload (`len` = 0). The module answers a query
with the data frame(s), then ACK-ACK.

### Messages

| Message | Class, ID | Payload |
|---|---|---|
| ACK-ACK, from the module | 0x05, 0x01 | class, id of the command, 2 bytes of 0. Sent for every query and every setting accepted. |
| ACK-NACK, from the module | 0x05, 0x00 | as for ACK-ACK. Sent for a cut-off CFG-MSG frame. |
| CFG-PRT (serial ports) | 0x06, 0x00 | query only tested. One 8-byte frame per port: portID U1, protoMask U1, mode U2, baud U4. Port 0 is the module's serial pins: its baud follows `$PCAS01`. Port 1 always read 115200. |
| CFG-MSG (message rates) | 0x06, 0x01 | clsID U1, msgID U1, rate U2. Rate 0 = off, n = every n fixes, 0xFFFF = send once now. A query returns one frame per message. |
| CFG-TP (pulse settings) | 0x06, 0x03 | query only tested. See below. |
| CFG-RATE (fix interval) | 0x06, 0x04 | query only tested: interval U2 in ms, then 2 reserved bytes |
| TIM-TP (timing for the next pulse), from the module | 0x02, 0x00 | 24 bytes, see below |

### Message IDs for CFG-MSG

Each of these was turned on or off with CFG-MSG and the change seen in the output:

| clsID, msgID | Message |
|---|---|
| 0x4E, 0x00 | GGA |
| 0x4E, 0x01 | GLL |
| 0x4E, 0x02 | GSA |
| 0x4E, 0x03 | GSV |
| 0x4E, 0x04 | RMC |
| 0x4E, 0x05 | VTG |
| 0x4E, 0x08 | ZDA |
| 0x4E, 0x11 | TXT (the `ANTENNA` lines) |
| 0x02, 0x00 | TIM-TP (binary) |

The CFG-MSG query also lists 0x4E 0x06, 0x07, 0x12, 0x13, 0x15, 0x16, 0x17, and binary
classes 0x01 (NAV), 0x03, 0x07, 0x08, 0x0B. All of these are 0 in the factory settings and
none were tested.

### CFG-TP payload (factory value)

`40 42 0F 00  A0 86 01 00  03  00  01  05  00 00 00 00`

| Offset | Type | Field | Factory value |
|---|---|---|---|
| 0 | U4 | Pulse interval, µs | 1000000 |
| 4 | U4 | Pulse width, µs | 100000 |
| 8 | U1 | Enable (PDF: 3 = pulse only while the fix is good) | 3 |
| 9 | U1 | Polarity (PDF: 0 = rising edge) | 0 |
| 10 | U1 | Time reference (PDF: 1 = satellite time) | 1 |
| 11 | U1 | Time source (PDF: 5 = GPS first) | 5 |
| 12 | R4 | User delay, s | 0.0 |

The field meanings in brackets come from the PDF. The values were read back, but changing
them was not tested.

### TIM-TP payload

| Offset | Type | Field | Seen |
|---|---|---|---|
| 0 | U4 | Run time since the last start, ms | goes up 1000 a second; back to 0 after a restart |
| 4 | R4 | Quantization error of the next pulse (PDF) | always 0.0 |
| 8 | R8 | GPS time of week of the next pulse, s | matches UTC + 18 s leap seconds |
| 16 | U2 | GPS week | 2448 in December 2026 |
| 18 | U1 | Time reference (PDF: 0 = UTC, 1 = satellite) | 0x10: matches neither |
| 19 | U1 | UTC validity (PDF: 2 = expired, 3 = valid) | 2, then 3 later in the same run |
| 20 | U4 | Reserved (PDF) | not zero: `07 01 00 00`, `02 01 00 00` |

### Frames the firmware sends

Turn TIM-TP off (CFG-MSG 0x02 0x00, rate 0). The module answers ACK-ACK `06 01 00 00`:

```
BA CE 04 00 06 01 02 00 00 00 06 00 06 01
```

Turn TIM-TP on again (rate 1):

```
BA CE 04 00 06 01 02 00 01 00 06 00 07 01
```

Both work when sent back to back with the `$PCAS03` line, as the firmware sends them.

Building any frame in Python:

```python
import struct

def casic(cls, mid, payload=b''):
    ck = (mid << 24) + (cls << 16) + len(payload)
    if payload:
        ck += sum(struct.unpack('<%dI' % (len(payload) // 4), payload))
    return (b'\xba\xce' + struct.pack('<HBB', len(payload), cls, mid)
            + payload + struct.pack('<I', ck & 0xFFFFFFFF))

def cfg_msg(cls, mid, rate):
    return casic(0x06, 0x01, struct.pack('<BBH', cls, mid, rate))

assert cfg_msg(0x02, 0x00, 0).hex() == 'bace040006010200000006000601'
assert casic(0x06, 0x04).hex() == 'bace0000060400000604'   # CFG-RATE query
```

## How the firmware uses this

- At start, after the baud rate is set, `gps_configure_module()` sends the CFG-MSG frame that
  turns TIM-TP off and then the `$PCAS03` line, back to back. It does this only when the module
  is known to be an ATGM336H.
- When a banner line containing `AT6558` arrives, the module has just started, so the firmware
  sends both again. This covers a module that was still starting up when the firmware first
  sent them.
- When the model is unknown at start, the firmware sends `$PCAS06,1`. An ATGM336H answers
  `HW=ATGM336H,...`, which the firmware handles like the banner: it saves the model and sends
  the settings. This matters when only the MCU restarts (reset button, firmware update over
  the serial port): the module keeps power and sends no banner.
- The GPS line parser starts each sentence at `$`, so any binary data in front of a sentence is
  dropped. Bytes are still passed to the PC port unchanged.
- The firmware never saves settings in the module.

## Testing against a module on a USB serial adapter

Python's standard library is enough: `os`, `termios` and `select` open the port raw at the
module's baud rate, write bytes and read for a few seconds. Then:

1. Split what you received into CASIC frames (from `BA CE`, `10 + len` bytes long) and NMEA
   lines (from `$` to the line break).
2. Check every CASIC checksum with the formula above.
3. Count the NMEA sentence types per second.
4. Send a command, then capture again and compare.
5. To tell whether the module restarted, read the run time: CFG-MSG with TIM-TP at rate
   0xFFFF sends one TIM-TP frame.

Send `$PCAS` commands with `\r\n` at the end. Send binary frames exactly as built, with nothing
after them. Give the module a moment after one command before sending a query: a CFG-RATE
query sent straight after `$PCAS02` got no answer.

The adapter used for testing sometimes delivered nothing for a few seconds after its baud rate
was changed to 4800. If a capture is empty, try again before concluding that the module is
silent.

## Not tested

- `$PCAS00` (save the settings in the module's flash), CFG-CFG (0x06 0x05), and whether the
  settings survive a power cycle.
- Changing CFG-PRT, CFG-TP or CFG-RATE with the binary commands. Only queries were tested.
- CFG-RST (0x06 0x02), `$PCAS05` (NMEA version), `$PCAS20` (firmware upgrade), and the
  messages in the "not tested" part of the CFG-MSG list.
