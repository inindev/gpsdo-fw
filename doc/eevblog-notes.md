# BH3SAP GPSDO: notes from the EEVblog thread

These notes collect hardware findings, known problems and modifications from the EEVblog forum thread
[10MHz GPSDO by "BH3SAP"](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/), which is where most
work on this device and its firmware has been discussed. The thread was reviewed up to reply #948
(November 2026).

Everything here was reported by forum members, and units differ. Links like [#511](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg5988883/#msg5988883) go to the post in
question. Each modification is at your own risk: check your own unit before changing anything.

- [Hardware](#hardware)
- [Partial schematics](#partial-schematics)
- [Known problems](#known-problems)
- [Things to try](#things-to-try)
- [Firmware versions and forks](#firmware-versions-and-forks)
- [Not yet reported](#not-yet-reported)
- [Datasheets](#datasheets)

## Hardware

No complete schematic has been published, official or reverse engineered [#445](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg5976871/#msg5976871) [#478](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg5984261/#msg5984261).

| Part | What has been reported |
|---|---|
| Main PCB | Green board marked "Ver:1.20 Made By BH3SAP 2023.9.9" [#545](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg5997259/#msg5997259); a purple board with date code 240705 has also been reported [#35](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg5641179/#msg5641179). |
| MCU | Bluepill board with an STM32F103C8T6 or STM32F103CBT6, often not a genuine ST part [#843](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg6202413/#msg6202413) [#876](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg6248035/#msg6248035). |
| OCXO, earlier units | Isotemp 143-141, a custom part with no public datasheet; the closest published sheets are for the 143 series [#476](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg5984027/#msg5984027). |
| OCXO, later units | Bowei OX256B-T-LU-V-10M. Salvaged from used equipment, SC-cut crystal [#902](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg6267982/#msg6267982) [#905](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg6269496/#msg6269496). The exact model is not in Bowei's series datasheet [#424](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg5970009/#msg5970009) [#903](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg6268936/#msg6268936). |
| GPS module | ATGM336H-5N-31 or u-blox NEO-6M (authenticity uncertain) [#6](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg5603443/#msg5603443). |
| Output buffer | U5, a TI OPA692 video amplifier, driving the 10 MHz BNC [#511](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg5988883/#msg5988883). |
| Display | 8x2 character LCD (0802) with an HD44780 controller in 4-bit mode [#75](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg5797597/#msg5797597). |
| Power | 12 V input (center positive) and a 7805 regulator for 5 V [original post](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg5598659/#msg5598659) [#293](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg5897836/#msg5897836). |

## Partial schematics

**10 MHz output stage** [#511](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg5988883/#msg5988883): redrawn from mawyatt's hand-drawn schematic, which he matched to the PCB
designators. Values come from later replies; "?" marks values nobody has reported.

![BH3SAP 10 MHz output stage](bh3sap-output-stage.svg)

mawyatt's notes on this stage (in red above): the input swing exceeds U5's input range, the output saturates,
and U5's supply decoupling is poor [#469](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg5983687/#msg5983687) [#477](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg5984211/#msg5984211) [#511](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg5988883/#msg5988883). The 10 kΩ R5/R6 bias pair lets the bias point sag
below VCC/2 [#639](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg6008311/#msg6008311). U5's gain-setting resistors are inside the OPA692; with C9 from pin 2 to ground the gain
is 2× for the 10 MHz signal and 1× at DC [#511](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg5988883/#msg5988883) [#598](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg6000431/#msg6000431). For fixes, see [Things to try](#things-to-try).

**Proposed replacement buffer** [#562](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg5998219/#msg5998219): mawyatt also sketched a discrete buffer to replace U5. An amplitude
pot feeds a diode-biased complementary emitter follower (2N3904 and 2N3906). Nobody in the thread reports
building it.

![Proposed discrete buffer for the 10 MHz output](bh3sap-buffer-proposal.svg)

**OCXO clock to the MCU** [#545](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg5997259/#msg5997259) [#547](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg5997277/#msg5997277): OCXO output → C10 (DC block) → R4 (1.5 kΩ, marked "1501") → wire to
the Bluepill crystal pad. The [README](../README.md#flickering-screen--impossible-to-get-the-gpsdo-to-lock)
covers the wiring error at this wire.

**OCXO tuning voltage** [#862](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg6210531/#msg6210531) [#863](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg6219923/#msg6219923): PA9 PWM (about 1068 Hz) → two-pole RC low-pass filter (R3/C13 and
R2/C12) → OCXO control input. One user measured about 2.58 V at the control input when locked [#862](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg6210531/#msg6210531). EU1
reports that the board is designed for an open-drain PWM output with a 560 Ω pull-up to 5 V [#838](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg6191267/#msg6191267)
[#863](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg6219923/#msg6219923). This firmware drives PA9 open-drain (`GPIO_MODE_AF_OD` in
[tim.c](../lib/stm32/Core/Src/tim.c), since v0.1.17). fredzo's v0.1.16 and earlier drive it push-pull at
3.3 V, which limits the tuning voltage range; see [PWM stuck at maximum](#pwm-stuck-at-maximum).

**LCD contrast** [#70](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg5759515/#msg5759515): LCD pin 3 (V0) is driven from PA10 through an R8/C17 RC filter.

## Known problems

### OCXO wired to the wrong MCU pin
The OCXO wire under the Bluepill goes to OSC_OUT (pin 6) instead of OSC_IN (pin 5) on every unit reported so
far. Units with the ISOTEMP OCXO usually work anyway; units with the OX256B show a flickering screen, no GPS
communication and no lock until it is moved [#328](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg5965113/#msg5965113) [#469](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg5983687/#msg5983687) [#651](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg6011831/#msg6011831). The fix is in the
[README](../README.md#flickering-screen--impossible-to-get-the-gpsdo-to-lock).

### Unit does not start until the Bluepill reset button is pressed
Blank screen, or no satellites and no time, after power-up; pressing the Bluepill reset button, sometimes
several times, gets it going [#160](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg5844681/#msg5844681) [#430](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg5971773/#msg5971773) [#469](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg5983687/#msg5983687) [#586](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg5999845/#msg5999845). Fixes for a boot loop were included in v0.1.15
[#651](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg6011831/#msg6011831). thewraith2008 found that some replacement Bluepill clones would not run the original firmware at
all [#843](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg6202413/#msg6202413).

### PWM stuck at maximum
The PWM value climbs to 65535 and the PPB stays far from zero (about -600 PPB reported), so the OCXO cannot
be pulled to 10 MHz within the available tuning voltage [#445](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg5976871/#msg5976871) [#823](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg6175137/#msg6175137) [#926](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg6323532/#msg6323532). Reported with the OX256B.
Things that have helped:

- Replacing the OCXO: one user fitted a CTI OSC5A2B02 and the PWM dropped from about 59000 to 26953 [#939](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg6332064/#msg6332064).
  Others recommend the ISOTEMP [#931](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg6323888/#msg6323888). EU1 warns that used OSC5A2B02s often fail because of a tantalum
  capacitor inside the oven [#864](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg6219927/#msg6219927).
- An open-drain PWM output, which extends the tuning range to about 0-4.2 V with the OX256B [#863](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg6219923/#msg6219923). This
  firmware has it since v0.1.17; it helps units that were stuck on fredzo's v0.1.16 or earlier.
- On one unit the problem later went away without a hardware change [#832](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg6176077/#msg6176077).

### GPS communication lost after a baud rate change
The ATGM336H keeps its baud rate only in battery-backed RAM, and its backup cell is weak. Measured at 1.6 V
on one module [#619](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg6001585/#msg6001585); replacing the module fixed it [#658](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg6012303/#msg6012303). After a few minutes without power, the module
returns to 9600 baud while the firmware keeps the new rate [#521](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg5995449/#msg5995449) [#655](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg6011971/#msg6011971). Leave the baud rate at 9600.

EU1 replaced the module's original rechargeable cell with a non-rechargeable CR2032, because the module
charges the cell straight from 3.3 V through a diode, far above the current such cells should take, and
estimates about 3.5 years of backup from a CR2032 [#878](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg6252877/#msg6252877).

### Date shown a day ahead on the 31st with a time zone offset
With a non-zero time zone offset, the date shows the 1st of the next month on the 31st [#833](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg6177173/#msg6177173) [#834](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg6177185/#msg6177185). This is
a bug in the date calculation of fredzo's v0.1.16 and earlier: the `day > 30` case applies to every month. It is
fixed in this firmware.

### Errors on the GPS UART passthrough
NMEA sentences forwarded on PA2/PA3 are corrupted in bursts, even though the GPS module's own output is clean
[#870](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg6240257/#msg6240257) [#879](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg6253873/#msg6253873) [#890](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg6260740/#msg6260740). Fixed in this firmware by larger buffers and DMA transmission (v0.1.19 to v0.1.21);
thewraith2008 saw no errors after 17 hours on v0.1.21 [#897](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg6265448/#msg6265448).

### Fake or used parts
Several replacement GPS modules sold as NEO-6M and NEO-M8N turned out to be fake or not working [#906](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg6270878/#msg6270878)
[#914](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg6273182/#msg6273182) [#925](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg6283338/#msg6283338). The OX256B OCXOs are salvaged, not new [#902](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg6267982/#msg6267982).

## Things to try

Listed roughly from least to most invasive. "Result" is what the poster reported.

| Change | Why | Result | Source |
|---|---|---|---|
| Move the OCXO wire to OSC_IN | Correct the factory wiring error | Required for the OX256B | [README](../README.md#flickering-screen--impossible-to-get-the-gpsdo-to-lock), [#651](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg6011831/#msg6011831) |
| Remove the Bluepill's 8 MHz crystal and its two capacitors | The crystal is unused; frees the OSC_IN pad for the OCXO wire | Done by several users without problems | [#328](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg5965113/#msg5965113) [#860](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg6209883/#msg6209883) |
| Set `OCXO model` in the `PPB` menu (earlier firmware) | Sets warm-up time and starting PWM for your oscillator | Needed for a sensible start-up. This firmware has no such setting: it [calibrates the OCXO](ocxo-calibration.md) instead | [#651](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg6011831/#msg6011831) [#782](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg6095477/#msg6095477) |
| Keep the GPS baud rate at 9600 | Avoids losing GPS communication after power-off | See [above](#gps-communication-lost-after-a-baud-rate-change) | [#655](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg6011971/#msg6011971) |
| Add 0.01-0.1 µF from U5 pin 8 (VCC) to ground | U5 has no local supply decoupling | Less supply noise on the output | [#469](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg5983687/#msg5983687) [#477](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg5984211/#msg5984211) [#511](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg5988883/#msg5988883) |
| Remove C9 | Drops U5's AC gain from 2x to 1x so it saturates less | Done on several units | [#511](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg5988883/#msg5988883) [#636](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg6007603/#msg6007603) |
| Re-bias U5: R5 and R6 to about 1 kΩ, plus a series resistor after C11 | Keeps the input centred within U5's range | Cleaner waveform; values depend on the OCXO's output level | [#511](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg5988883/#msg5988883) [#639](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg6008311/#msg6008311) |
| Separate 9 V or 10 V regulator for U5 (remove L2, regulator from the 12 V input to the L2 pad) | More headroom for U5 | Much cleaner waveform with the OX256B; the ISOTEMP needed different values | [#598](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg6000431/#msg6000431) [#627](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg6001823/#msg6001823) [#665](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg6019515/#msg6019515) |
| Replace U5 with a discrete emitter-follower buffer ([drawing](#partial-schematics)) | Avoids the OPA692's saturation; the pot sets the level for any OCXO | Proposal only; not reported as built | [#562](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg5998219/#msg5998219) |
| Quieter 5 V supply: buck pre-regulator plus a MIC2940A-5 LDO in place of the 7805 | Lower noise and dissipation | Good long-term results reported | [#293](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg5897836/#msg5897836) [#400](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg5968137/#msg5968137) |
| Check the 7805 | One unit had a bad regulator | Replaced with a genuine ST7805CV plus 1 µF input and 0.1 µF output capacitors; that alone did not fix the stuck PWM on that unit | [#928](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg6323808/#msg6323808) [#939](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg6332064/#msg6332064) |
| Replace the OCXO | OCXO out of tuning range, or poor stability | ISOTEMP recommended; CTI OSC5A2B02 worked for one user | [#931](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg6323888/#msg6323888) [#939](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg6332064/#msg6332064) |
| Replace the ATGM336H backup cell, or the module | Weak cell loses GPS settings | See [above](#gps-communication-lost-after-a-baud-rate-change) | [#658](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg6012303/#msg6012303) [#878](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg6252877/#msg6252877) |
| Different GPS module | Better reception or timing | NEO-M8N works with the `NEO-M9N` setting; Trimble Resolution SMT needs switching to NMEA with Trimble GPS Studio first; timing modules' PPS sawtooth affects the control loop | [#782](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg6095477/#msg6095477) [#792](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg6099469/#msg6099469) [#812](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg6152567/#msg6152567) [#915](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg6275320/#msg6275320) |
| Buffer the rear 1PPS output | The GPS PPS goes straight to the connector | daddygo designed a 50 Ω driver | [#6](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg5603443/#msg5603443) [#495](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg5987751/#msg5987751) [#588](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg6000035/#msg6000035) |
| LEDs on PA0 and PA1 | GPS lock and GPSDO lock indicators | Circuit posted by fredo_ | [#221](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg5852403/#msg5852403) |
| Insulate the OCXO | Reduce temperature and draught effects | Tried; no measurements posted | [#886](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg6259578/#msg6259578) |
| Turn off the LCD backlight | Backlight cannot be dimmed by firmware | Remove the J3 solder blob on the LCD board; optional trimpot for brightness | [#948](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg6398925/#msg6398925) |

The unit is sensitive to orientation: tilting it shifted the frequency by about 30 mHz, recovering over 2 to 3
minutes [#35](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg5641179/#msg5641179).

## Firmware versions and forks

| Firmware | Notes |
|---|---|
| Original BH3SAP firmware | Binary posted in [#74](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg5797509/#msg5797509); another user's dump differs [#843](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg6202413/#msg6202413). |
| [dankar/gpsdo-fw](https://github.com/dankar/gpsdo-fw) | The first alternative firmware [#36](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg5643153/#msg5643153). |
| [fredzo/gpsdo-fw](https://github.com/fredzo/gpsdo-fw) | fredo_'s firmware, up to v0.1.16 (August 2025) [#664](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg6013985/#msg6013985). fredo_ has asked for pull requests [#839](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg6191377/#msg6191377). |
| [ESS-1/gpsdo-fw](https://github.com/ESS-1/gpsdo-fw) | EU1's fork of fredzo's firmware and the base of this repository, v0.1.17 to v0.1.22 (February to July 2026): open-drain PWM, `AutoSave` and `NoAutoSave` variants, NMEA validation and error counters, larger UART buffers and DMA, separate baud rates for the GPS and PC ports, custom `$PGDOx` frames, the `Eric-H+` algorithm, the date fix, and a fix for losing GPS communication after a baud rate change (see its release notes). |
| [aleiei/gpsdo-fw](https://github.com/aleiei/gpsdo-fw) | Another fork of fredzo's firmware, v0.1.17 (April 2026) [#872](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg6247547/#msg6247547). One user reported the LCD going blank with it [#874](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg6247817/#msg6247817). |

## Not yet reported

- The open-drain PWM with a 5 V pull-up has not been confirmed on every board version. It matters for the tuning range
  [#838](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg6191267/#msg6191267) [#862](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg6210531/#msg6210531).
- The tuning range (ppm per volt) and output level of the OX256B and OSC5A2B02 have not been measured. EU1 asked for
  measurements [#868](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg6238353/#msg6238353).
- The NEO-M9N setting has not been reported as tested with a genuine NEO-M9N [#901](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg6266062/#msg6266062).
- The values of R5, R6 and C11 that give a clean output with the ISOTEMP OCXO have not been reported [#665](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/msg6019515/#msg6019515).

## Datasheets

In this repository:

- [Isotemp OCXO 143 series](OCXO-143-Series.pdf) and [OCXO 143-3](ocxo143-3.pdf)
- [Bowei OX25x/OXM25 series](OX25X.pdf) (covers the OX256B family; the exact model is not listed)
- [ATGM336H](2501061039_ZHONGKEWEI-ATGM336H-5N31_C90770.pdf) and the [AT6558 protocol manual](AT6558-protocol-en.pdf) for its GNSS chip
- [$PGDOx NMEA extension](NMEA-0183-extention-PGDOx.md) used by this firmware
- [NMEA reference manual](NMEA_Reference_Manual-Rev2.1-Dec07.pdf)
- [Original user manual](gpsdo-documentation.pdf)

Elsewhere:

- [TI OPA692](https://www.ti.com/product/OPA692) (output buffer U5)
- [STM32F103C8](https://www.st.com/en/microcontrollers-microprocessors/stm32f103c8.html)
