## Alternative firmware for the BH3SAP GPSDO

This is an alternative firmware for the BH3SAP GPSDO sold on various platforms.

![Image of the GPSDO running this firmware](./doc/gpsdo.jpg)

### Firmware Variants

There are two firmware variants:
- `AutoSave` – settings are saved to flash memory automatically.
- `ManualSave` – settings are stored in RAM and are not saved automatically, minimizing MCU flash writes. This variant provides a `Save Settings` menu item that allows the user to store the settings permanently in flash memory.

### Usage

Power on the device with GPS antenna connected. Wait a long while for the PPB to reach close to zero. Once the mean PPB is within the `PPB Lock Threshold` (see [GPSDO Lock](#gpsdo-lock)), the GPSDO is considered locked (padlock icon). The first time the mean PPB reaches zero, the current PWM value is automatically applied to the settings (if `PWM auto store` is `ON`, the default).

This PWM value will then be used on the next boot as a startup value.

The current PWM value can also be manually applied to the settings by going to `PWM` menu and press the encoder twice (a message will be shown after the first press).

Before first use, check the [Troubleshooting section](#troubleshooting), in particular the [OCXO wiring issue](#flickering-screen--impossible-to-get-the-gpsdo-to-lock).

Keep the GPS antenna connected at all times. The [original manual](./doc/gpsdo-documentation.pdf) describes running the device without an antenna after calibration, but the OCXO is sensitive to ambient temperature, vibration and orientation, and without the GPS nothing corrects its drift.

### Menu system

This alternative firmware has a 2 level menu system. Moving from one menu item to another is done by turning the rotary encoder, and entering a given menu (when applicable) is done by pressing the encoder.

Here is the menu tree :
- `Main Screen`: displays the number of detected satellites, the PPB value and the current time read from GPS frame
- `Date Screen`: displays the number of detected satellites, the PPB value and the current date read from GPS frame
- `Date-time Screen`: displays the number of detected satellites, the PPB value and the current time or date (changes every 5 seconds)
- `Trend Menu`: displays the number of detected satellites, the current PPB value and a graphical representation of the PPB trend over time
  - `Trend Main Screen`: same as above, press the encoder to enter navigation mode (scroll trend data over time by rotating the encoder)
  - `Auto vertical scale`: press to set the auto-vertical-scale status (when set to `ON`, vertical scale will be automatically adjusted to match the displayed trend values)
  - `Auto horizontal scale`: press to set the auto-horizontal-scale status (when set to `ON`, horizontal scale will be automatically adjusted to show available data)
  - `Vertical scale`: shows the current vertical scale (value of the max PPB in the graph), if auto-vertical-scale is off, press the encoder to set the vertical scale value
  - `Horizontal scale`: shows the current horizontal scale (number of seconds represented by a point in the trend graph), if auto-horizontal-scale is off, press the encoder to set the horizontal scale value
  - `Exit`: press to exit the Trend sub-menu
- `PPB Menu`: displays current PPB value
  - `Mean value`: the mean PPB value (running average over 128 seconds)
  - `Instant value`: last calculated PPB value
  - `Frequency`: the measured current MCU frequency (based on the number of ticks counted between two GPS PPS pulses, should be around 70 000 000 for 70 MHz)
  - `Error`: the last measured frequency error (in Hz)
  - `Correction`: the last correction applied to PWM value
  - `PWM`: the current PWM value
  - `Calib.`: shows the stored OCXO calibration (gain and zero point); press to run a new one. A GPSDO that has never been calibrated calibrates itself once it has run for 30 minutes and held a GPS fix for 10. See [OCXO calibration](./doc/ocxo-calibration.md).
  - `Warm-up duration`: press to set the warmup duration in seconds (time to wait after boot to let the OCXO warm-up before starting PWM correction; 100 s by default)
  - `Algorithm selection`: press to select the algorithm that adjusts the PWM (see [Frequency correction](./doc/correction-algorithms.md)):
      - `inindev` (default): locks the OCXO's phase to the GPS PPS with a PI loop set from the [OCXO calibration](./doc/ocxo-calibration.md)'s gain
      - `Eric H+`: steers the frequency from its 128-second mean, with overshoot suppression
  - `Correction factor` (`Tau s` with `inindev`): press to adjust how fast the algorithm corrects:
      - For `inindev`, the loop's time constant: 100–4000 seconds, default 300. Longer averages out more GPS noise, shorter follows the OCXO's own wander more closely.
      - For `Eric H+`, 10–600, default 300. Higher values correct more slowly.
  - `Millis`: the gap in milliseconds between GPS PPS reference and MCU calculated PPS (should be 0)
  - `PWM auto store`: press to set the PWM auto-store status (when set to `ON`, PWM value will be applied to the settings the first time PPB mean value reaches 0)
  - `PPS auto resync`: press to set the PPS auto-resync status (when set to `ON`, MCU Controlled PPS output will automatically be resynced to GPS PPS Output the first time PPB mean value reaches 0)
  - `PPB Lock Threshold`: press to set the PPB threshold: the GPSDO is considered locked when the mean PPB value is within ± this value (default 0.50, adjustable in steps of 0.05)
  - `Exit`: press to exit the PPB sub-menu
- `PWM Screen`: the current PWM value, press the encoder twice to apply this value to the settings
- `GPS Menu`: displays the number of detected satellites and the current GPS time
  - `Time`: the current GPS time
  - `Latitude`: the GPS detected latitude (format: ddmm(.)mmmm)
  - `Longitude`: the GPS detected longitude (format: ddmm(.)mmmm)
  - `Latitude decimal`: the GPS detected latitude in decimal format
  - `Longitude decimal`: the GPS detected longitude in decimal format
  - `Locator`: the IARU Locator for the current GPS position
  - `Altitude`: the GPS detected altitude (in meters)
  - `Geoid`: the Geoid-to-ellipsoid separation (in meters)
  - `Sat. #`: the number of satellites
  - `HDOP`: the current Horizontal Dilution Of Precision value
  - `GPS BR`: (__*don't mess with this unless you know what you are doing !*__): sets the GPS UART communication baudrate (for GPSDO equipped with ATGM336H GPS modules, changing this will also send a command to change the GPS module baudrate accordingly *BUT* ATGM336H modules installed in the GPSDO have been reported to have a weak battery and don't retain this setting for a very long time... past this time the module will return to default 9600 bauds, breaking the communication with the bluepill (see [Troubleshooting section](#no-time-on-the-display)))
  - `PC BR`: sets the PC communication port baudrate; this rate should be higher than the GPS module's UART baudrate to prevent communication errors; the default value of 115200 is recommended
  - `$PGDOx`: enables or disables custom [$PGDOx frames](./doc/NMEA-0183-extention-PGDOx.md) (when set to `ON`, the device transmits custom `$PGDOx` frames used by the PC software to monitor device state)
  - `GPS Err`: the total counts of invalid GPS frames and FIFO buffer overflows, in the following format: &lt;Invalid GPS Frames&gt;/&lt;GPS FIFO Overflows&gt;/&lt;PC Comm. Port FIFO Overflows&gt;
  - `Time Zone offset`: sets the number of hours (-14/+14) to shift the displayed time from UTC to match local time
  - `Date Format`: sets the date format (either `dd/mm/yy` (default value), `mm/dd/yy`, `yy/mm/dd`, `dd.mm.yy` or `yy-mm-dd`)
  - `Model`: displays the detected GPS module (for a u-blox module, its own name, such as `NEO-F10T`), press to manually set the GPS module type (`ATGM336H`, `u-blox` or `Auto`)
  - `Frame`: displays the first characters of the last frame received from the GPS module
  - `Exit`: press to exit the GPS sub-menu
- `Uptime Screen` : displays the number of seconds elapsed since last boot
- `GGA Frames Screen`: the number of GGA frames received from the GPS module since last boot
- `Contrast Screen` : press the encoder to change the contrast value by turning the rotary encoder; press again to exit (when editing contrast value, `?` is displayed after contrast)
- `PPS Menu`: This menu is dedicated to the [MCU controlled PPS output](#mcu-controlled-pps-output); it shows the number of times the MCU PPS Output has been synced (top left) and the shift with GPS PPS output in clock cycles (bottom)
  - `Shift`: the shift between MCU PPS output and GPS PPS output in clock cycles
  - `Shift milliseconds`: the shift between MCU PPS output and GPS PPS output in milliseconds
  - `Sync Count`: the number of times the MCU PPS output has been re-synced to the GPS PPS output
  - `Sync.`: press to set the synchronization activation status (when set to `ON` the MCU PPS Output will be resynced if it deviates from the GPS PPS output of more than `threshold` clock cycles during more than `delay` seconds)
  - `Delay`: press to set the MCU PPS output synchronization delay (in seconds)
  - `Threshold`: press to set the MCU PPS output synchronization threshold (in clock cycles)
  - `Force Sync`: press to force the MCU Controlled PPS output to be synched with the GPS PPS output
  - `Exit`: press to exit the PPS sub-menu
- `Save Settings`: press the encoder twice to store the current settings permanently in flash memory. This menu item is available only in the `ManualSave` firmware variant.
- `Version Screen` : shows the firmware version (for example `v1.0.0`) and variant (`AutoSave` or `NoAutoSv`); press the encoder to show the MCU flash size and ID

#### Main screen
![Main Screen](./doc/main-screen.jpg)
The top left corner of the `Main Screen` contains an indicator for PPS pulses. Next to that is the current number of satellites used by the GPS module. To the right of that is the current measured PPB error.
Bottom line is the current UTC time from GPS module.

#### Trend screen
![Trend Screen](./doc/trend-screen.jpg)
The top left corner of the `Trend Screen` contains an indicator for PPS pulses (using default characters from the LCD driver, custom characters being used for graphical trend display).
Next to that is the current number of satellites used by the GPS module. To the right of that is the current measured PPB error.
Bottom line is a graphical representation of the PPB trend over time.

Trend menu gives access to trend navigation, and scale settings:
![Trend Menu](./doc/trend-menu.png)

#### Boot Screen
After boot, the GPSDO with `AutoSave` firmware will automatically display the last used screen among `Main Screen`, `Date Screen`, `Date Time Screen`, and `Trend Screen`.
The `ManualSave` firmware always starts with the `Main Screen`.

#### GPSDO Lock
GPSDO is considered locked when the mean PPB value (running average over 128 seconds) is within ± the `PPB Lock Threshold` setting in `PPB` menu (default 0.50 PPB). The lock is only evaluated once 128 seconds of measurements have been collected after warm-up.

The GPSDO locked status can be monitored with the padlock icon on the main screen:
![GPSDO Lock](./doc/gpsdo-lock.png)

#### PPB Menu
![PPB Menu](./doc/ppb-menu.png)

#### GPS Menu
![GPS Menu](./doc/gps-menu.png)


### Flashing the firmware

To flash this alternative firmware in your GPSDO you will need :
- A [ST-Link V2 dongle](./doc/st-link-v2.png)
- The [STM32CubeProgrammer software](https://www.st.com/en/development-tools/stm32cubeprog.html).

First you need to open it to access the bluepill board inside it.

To do so, you only need to remove the 4 screws at the top left and right sides of the front and back panels of your GPSDO:
![Open Case](./doc/open-case.jpg)

You now have access to the bluepill board, but you need to bend the 4 pins of the programming interface header to the top so that you can plug Dupont wires to that header:
![Bend pins](./doc/st-link-connection.jpg)

You can now launch the [STM32CubeProgrammer software](https://www.st.com/en/development-tools/stm32cubeprog.html) click `Connect`, click `Open File`, select the `gpsdo-x.y.z-AutoSave.bin` or `gpsdo-x.y.z-ManualSave.bin` file (see [Firmware Variants](#firmware-variants)) downloaded in the [Release section](./../../releases) and hit `Download` in STM32CubeProgrammer:
![STM32CubeProgrammer](./doc/stm32-cube-programmer.png)

For video instructions, you can check [Tony Albus's BH3SAP GPSDO review at 7'20''](https://www.youtube.com/watch?v=FxD5QzaOiZ4&t=440s): 
[![Tony Albus's BH3SAP GPSDO review](https://img.youtube.com/vi/FxD5QzaOiZ4/0.jpg)](https://www.youtube.com/watch?v=FxD5QzaOiZ4&t=440s)

#### Programming with pyocd

[pyocd](https://pyocd.io/) works with any CMSIS-DAP probe, as well as ST-Link and J-Link. An inexpensive RP2040 or RP2350 board, such as a Pico or Pico 2, becomes a CMSIS-DAP probe when you load the [Raspberry Pi debugprobe firmware](https://github.com/raspberrypi/debugprobe); the Raspberry Pi Debug Probe runs the same firmware. Install pyocd in a Python virtual environment, together with the STM32F1 device pack:
```
python3 -m venv /path/to/pyocd-venv
/path/to/pyocd-venv/bin/pip install pyocd
/path/to/pyocd-venv/bin/pyocd pack install stm32f103c8
```
If `pyocd list --targets` fails with `Invalid value for hrules`, install `prettytable<3.12` in the same environment.

Wiring: connect the probe's SWCLK, SWDIO and GND to the Bluepill's programming header. On a Pico or Pico 2 running debugprobe, SWCLK is GP2 and SWDIO is GP3. Power the Bluepill from its USB-C port, and don't also connect the probe's 3.3 V output.

##### Set BOOT0 to 1 first

When the Bluepill is powered from USB-C only, the OCXO isn't powered. The firmware has already switched the MCU's clock to the OCXO, so the chip stalls, and the probe reports `No ACK` or `WAIT ACK`. With BOOT0 set to 1, the chip starts the built-in ST bootloader instead. The bootloader runs on the internal oscillator, so SWD works.

The Bluepill has two 3-pin jumpers next to the reset button. **BOOT0 is the jumper farther from the reset button**; the one nearer to it is BOOT1. Leave BOOT1 at 0.

1. Move the BOOT0 jumper to the `1` position.
2. Press reset, or replug USB-C.
3. Back up and flash the firmware (below).
4. Move BOOT0 back to `0` and press reset.

##### Commands

Some units have a clone of the STM32F103. pyocd prints `Not a genuine ST Device!`, and its ST debug sequences fail on these chips, so turn the sequences off. All commands below use these options:
```
OPTS="-t stm32f103c8 -O connect_mode=attach -O pack.debug_sequences.enable=false"
```

Check the flash size in KB (the value is hexadecimal: `0040` = 64 KB, `0080` = 128 KB, `0100` = 256 KB) and the read protection (first byte `a5` = not protected):
```
pyocd cmd $OPTS -c "read16 0x1FFFF7E0" -c "read32 0x1FFFF800 4"
```

Back up the existing firmware. Pass the full flash size in bytes, `0x40000` for 256 KB in this example. Read it twice and compare the two files to make sure the backup is good:
```
pyocd cmd $OPTS -c "savemem 0x08000000 0x40000 factory-flash.bin"
```

Erase the chip and program the firmware:
```
pyocd load $OPTS --erase chip build/MinSizeRel-AutoSave/gpsdo-1.0.0-AutoSave.elf
```
To program a `.bin` file instead, add `--base-address 0x08000000`. Use the same option to restore a backup.

A chip erase also erases the stored settings, the OCXO calibration included: the GPSDO calibrates itself again once it has run for 30 minutes and held a GPS fix for 10.

#### Updating over the serial port

Once a firmware with this feature is installed, later versions can be installed from the [GPSDO Monitor](#gpsdo-monitor) page through the PC Communication Port (`A2`/`A3`), without opening the case:

1. Connect the page to the device, click the gear at the right end of the tab bar, choose `Update firmware…` and pick the new `gpsdo-x.y.z-<variant>.bin` file. The update runs in a window that shades the rest of the page and stays open until the update is finished.
2. Click `Install firmware`. The transfer takes about 10 seconds at 115200 baud; GPS data and `$PGDOx` frames stop meanwhile and the screen shows the progress.
3. When the image is complete and its CRC matches, the GPSDO copies it over the running firmware and restarts. Settings are kept.
4. The page waits for the restarted firmware to answer and checks that it runs the version and variant of the file, then shows `Installed` with the version. If another version answers, it shows `Wrong version`; if no answer comes within 30 seconds, it shows `No answer`: check the unit's `Version` screen.

When you choose a file, the page shows its version and variant, and points out a file older than the installed firmware or of the other variant. Files from before 1.2.1 don't record their version.

This needs a unit with at least 128 KB of flash: the new image is received into the upper half of the flash before it is installed. The `Version` screen shows the size the chip reports. Many chips that report 64 KB (`MCU 64K`) have 128 KB all the same, so on those the GPSDO tests the flash above 64 KB when an update starts. If the test fails, the page says so, nothing is installed and the GPSDO keeps running; use a probe for that unit.

When the page connects it asks the GPSDO, and it enables `Update firmware…` only when the answer says an update is possible. Otherwise the menu item stays greyed out with the reason. Firmware from before the 64 KB test refuses updates on units reporting 64 KB: install the first version that has it with a probe.

Keep the GPSDO powered until the page shows `Installed`. Until the final copy starts, a failed or cancelled transfer changes nothing. If power is lost during the copy itself (a few seconds), no firmware is left to start and the unit has to be programmed with a probe as described above.

The protocol is described at the top of [src/fwupdate.c](./src/fwupdate.c).

### Troubleshooting

#### No time on the display
If the current time is not displayed on the main screen, it most likely is because the UART communication between the bluepill board and the GPS module is broken.

To fix that, go to the GPS menu and set the baudrate to the default 9600 value.

It's generally not a good idea to change the baudrate of the GPS module since ATGM336H modules installed in the GPSDO have been reported to have a weak battery. They don't retain the baudrate setting for more than 10 to 20 minutes. Past this time the module will return to default 9600 bauds and break the communication with the bluepill.

#### Flickering screen / impossible to get the GPSDO to lock
Later versions of the GPSDO come with a different OCXO than the original ISOTEMP model. This new OCXO, a Bowei OX256B-T-LU-V-10M ([series datasheet](./doc/OX25X.pdf); the exact model is not listed in it), has a weaker output signal than the ISOTEMP. This weaker signal is not strong enough to drive the bluepill OSCin input through the onboard quartz like the ISOTEMP does.

It doesn't have to: the OCXO is meant to drive OSCin directly. But every unit reported on the forum has a wiring error below the bluepill board that sends the OCXO output to PIN6 (OSCout) rather than PIN5 (OSCin). Fix it by resoldering the red wire to the other pin of the quartz (on the C13 side), as shown below.

Wrong pin:
![Wrong pin](./doc/gpsdo-wrong-pin.jpg)


Fix:
![Fixed pin](./doc/gpsdo-fix-pin.jpg)

With the ISOTEMP OCXO the wiring error has no visible effect, because its stronger signal still reaches OSCin through the quartz.

Some users also remove the bluepill's own crystal and its two loading capacitors, since the firmware expects an external clock on OSCin and does not use the crystal.

#### Blank screen or no satellites after power-up
Some units only start correctly after pressing the reset button on the bluepill board, sometimes several times. If the screen stays blank, first try switching off for a few seconds and on again; if the time and satellite count still don't appear, press the bluepill reset button.

#### PWM stuck at 65535 and PPB not reaching zero
If the PWM value climbs to its maximum (65535) and the PPB value stays far from zero (several hundred PPB has been reported), the OCXO cannot be tuned to 10 MHz within the available control voltage range. This has been reported with the OX256B OCXO. An [OCXO calibration](./doc/ocxo-calibration.md) reports it as `Out of tuning range`. This firmware drives the PWM output in open-drain mode, which already gives a wider tuning voltage range than earlier firmware versions; if the PWM is still stuck, the OCXO is probably out of its tuning range and users have fixed it by replacing the OCXO. See the [hardware notes](./doc/eevblog-notes.md#pwm-stuck-at-maximum) for details.

#### More hardware issues and modifications
Findings from the [EEVblog forum thread](https://www.eevblog.com/forum/testgear/10mhz-gpsdo-by-bh3sap/) about this GPSDO (partial schematics, output waveform and power supply modifications, GPS module options and other firmware forks) are collected in [doc/eevblog-notes.md](./doc/eevblog-notes.md).

### Hardware Extensions

#### MCU controlled PPS Output
An MCU controlled PPS Output has been added on pin PB1. It will output a 100 ms pulse every second, based on the clock of the Bluepill board.
This output, compared to the PPS output of the original design, is available after boot, even if the GPS module is not yet locked or if the GPS antenna is not connected.

If `Sync` mode is on, the MCU controlled PPS output will be synchronized to the GPS PPS output as soon as the GPS module gets a fix. The deviation between the two PPS outputs will then be monitored and the MCU controlled PPS output will be resynced to the GPS PPS output as soon as it deviates from more than `threshold` clock cycles during more than `delay` seconds.

If the `PPS auto resync` is set to `ON` in the `PPB` menu, the MCU controlled PPS Output will also be automatically resynced to the GPS PPS Output the first time PPB mean value reaches 0.

The dedicated `PPS` menu allows monitoring the deviation between the MCU controlled PPS output and the GPS PPS output and setting the synchronization parameters:
  - The `Shift` entry shows the shift between MCU PPS output and GPS PPS output in clock cycles
  - The `Shift milliseconds` entry shows the shift between MCU PPS output and GPS PPS output in milliseconds
  - The `Sync Count` entry shows the number of times the MCU PPS output has been re-synced to the GPS PPS output
  - The `Sync.` entry sets the synchronization activation status (when set to `ON` the MCU PPS Output will be resynced if it deviates from the GPS PPS output of more than `threshold` clock cycles during more than `delay` seconds)
  - The `Delay` entry sets the MCU PPS output synchronization delay (in seconds)
  - The `Threshold` entry sets the MCU PPS output synchronization threshold (in clock cycles)
  - The `Force Sync` entry can be used to force the MCU Controlled PPS output to be synched with the GPS PPS output

![PPS Out](./doc/pps-output.jpg)

#### GPS UART Passthrough

UART2, on pins PA2 (TX) and PA3 (RX), is the PC Communication Port. It passes data through to and from the GPS module in both directions, so the GPS can be used by a computer or configured with the manufacturer's software. The device also sends its [`$PGDOx` frames](./doc/NMEA-0183-extention-PGDOx.md) and takes its commands on this port.

![GPS Passthrough](./doc/gps-passthrough.jpg)

These two pins and ground can be routed to a header on the back of the device, for a 3.3 V USB-to-serial adapter.

#### GPS Lock and GPSDO Lock Outputs

Pins `PA0` and `PA1` can be used to drive LEDs showing GPS Lock and GPSDO Lock status.

`PA0` will be pulled low while PPS pulses are received from the GPS module (it goes high again if no pulse is received for 1.5 seconds), and `PA1` will be pulled low while the GPSDO is locked (mean PPB value within ± the `PPB Lock Threshold`, see [GPSDO Lock](#gpsdo-lock)).

The bluepill's onboard LED (PC13) also toggles on each GPS PPS pulse.

![GPS Lock and GPSDO Lock outputs](./doc/gps-gpsdo-lock-output.png)

### Theory of operation

The device is built around a [Bluepill board](https://os.mbed.com/users/hudakz/code/STM32F103C8T6_Hello/) with a STM32F103C8T6 MCU (STM32F103CBT6 on some units, often not genuine ST parts). The oscillator is an Isotemp [143-141 OCXO](./doc/OCXO-143-Series.pdf) on earlier units and a Bowei OX256B-T-LU-V-10M ([series datasheet](./doc/OX25X.pdf)) on later ones; both can be trimmed with a DC voltage. The output of the oscillator is buffered by an OPA692 and has an output resistor of 51 Ohms. The GPS differs between models, some have an [ATGM336H](./doc/2501061039_ZHONGKEWEI-ATGM336H-5N31_C90770.pdf) and others a u-blox Neo-6M (perhaps not authentic); both communicate with the Bluepill board through UART3 using the [NMEA protocol](./doc/NMEA_Reference_Manual-Rev2.1-Dec07.pdf). The firmware also has a NEO-M9N setting, which has not been reported as tested. The 1PPS output from the GPS is not buffered, so it has very high output impedance.

* The OCXO output is connected to OSC_IN on the Bluepill board (through a capacitor and a resistor on the main board). The MCU is configured for an external clock (HSE bypass), so the crystal mounted on the Bluepill is not used. On units with the [wiring error](#flickering-screen--impossible-to-get-the-gpsdo-to-lock), the OCXO is connected to OSC_OUT instead, and only reaches OSC_IN through the crystal.
* The PPS is connected to the CH1 input on TIM1.
* The VCO is controlled via PWM from CH2 of TIM1 (PA9, about 1068 Hz: 70 MHz / 65536). The output is open-drain; the main board pulls it up to 5 V (a 560 Ohm pull-up has been reported), and the PWM signal is sent to a couple of low pass filters, giving a DC voltage.

The MCU's PLL multiplies the 10 MHz OCXO clock up to 70 MHz. TIM1 counts this clock and captures its count at each PPS pulse from the GPS module, so the firmware knows how many clock cycles passed in every second: 70,000,000 when the OCXO is exactly on 10 MHz. One cycle of difference is 14.3 ppb.

After the warmup time, the selected algorithm (`Algorithm selection` in the [PPB menu](#ppb-menu)) adjusts the PWM from this error: `inindev` from the phase (the running sum of the per-second errors), `Eric-H+` from the 128-second mean. [Frequency correction](./doc/correction-algorithms.md) explains both, with measurements.

The displayed PPB error is the mean over the last 128 seconds: the clock cycles counted in that time compared with the expected 128 × 70,000,000.

### Building

#### Linux / OSX

Clone the repo, update submodules and do the cmake (Or just download a release). You should not need any other dependencies than arm-none-eabi-gcc and Ninja. Use one of the CMake presets, which select the build type and the firmware variant, for example:

```sh
cmake --preset MinSizeRel-AutoSave -DGPSDO_VERSION=1.0.0
cmake --build --preset MinSizeRel-AutoSave
```

This produces `build/MinSizeRel-AutoSave/gpsdo-1.0.0-AutoSave.bin` (and `.elf`), and `gpsdo-monitor-1.0.0.html` next to it (see [GPSDO Monitor](#gpsdo-monitor)): the same names as the release files. Without a preset, `EEPROM_AUTO_SAVE` must be given on the command line (`-DEEPROM_AUTO_SAVE=1` for `AutoSave`, `0` for `ManualSave`). The bluepill can be flashed in multiple ways, check the documentation for it for information. Included is a openocd configuration for connecting to the device via SWD using a JLink adapter.

#### Windows

Developing / building on Windows can be achieved with Visual Studio Code and MSYS2:
* [Download and install VSCode](https://code.visualstudio.com/download)
* [Download and install MSYS2](https://www.msys2.org/)
* In a MSYS2 shell, run `pacman -S mingw-w64-x86_64-arm-none-eabi-gcc` to install arm-none-eabi-gcc toolchain and `pacman -S mingw-w64-x86_64-ninja` to install Ninja build system
* Add `C:\msys64\mingw64\bin` to your Windows PATH
* Clone the repo, update submodules, and open the project in VSCode
* Install CMake VSCode extension
* Use CMake pane in VSCode to select a preset and build the project (add `-DGPSDO_VERSION=x.y.z` to the extension's `cmake.configureArgs` setting), or use the `cmake --preset` commands above in a command line
* The `.bin` file is generated next to the `.elf` file in `build/<preset>/`

#### Version

The version is not stored in the repository: it is given when configuring the build, with `-DGPSDO_VERSION=x.y.z` (CMake remembers it for that build folder). The build stops if it is missing, not `x.y.z`, or longer than 6 characters, the room the LCD has for it. The build compiles it into the firmware and stamps it into the monitor page, and both output file names carry it, so a firmware and a monitor page built together carry the same version.

#### Releases

Releases are built by the `Release draft` GitHub Actions workflow, started by hand: on GitHub, open `Actions`, choose `Release draft`, click `Run workflow` and enter the version. It builds the `MinSizeRel` firmware variants and the monitor page with that version and creates a draft release `vx.y.z` on the commit it built, with these files:
- `gpsdo-x.y.z-AutoSave.bin` and `gpsdo-x.y.z-ManualSave.bin`
- `gpsdo-monitor-x.y.z.html`

The draft's notes explain which file to use. Download and test the files from the draft, then publish it; GitHub creates the `vx.y.z` tag at that point. Running the workflow again for the same version replaces the draft with one built from the current commit and keeps its notes. The workflow refuses a version that is already published.

### GPSDO Monitor

GPSDO Monitor is a web page that shows the device state from the `$PGDOx` frames (turn `$PGDOx` on in the `GPS` menu), the GNSS receiver's fix, sky plot, signal strength and position, a serial terminal, a firmware updater (see [Updating over the serial port](#updating-over-the-serial-port)), the [OCXO calibration](./doc/ocxo-calibration.md), and a Settings dialog that sets the front panel's settings and saves them in the device. It talks to the device's PC Communication Port (pins `A2`/`A3`, see [GPS passthrough](#gps-uart-passthrough)) through a 3.3v usb-to-serial adapter.

Click a label on the page, such as `PGDOS invalid` or `PDOP / VDOP`, to see what it means; it turns blue when you point at it. Click it again, click elsewhere or press Escape to close the explanation. Some explanations end with **Learn more…**, which opens a longer article in the page, on DOP, NMEA sentences or GNSS heights, with links to its sources.

**`gpsdo-monitor-x.y.z.html` is the only file you need.** It is self-contained: open it in Chrome or Edge (they support Web Serial; Safari and Firefox don't), click `Connect` and pick the adapter's serial port. Get it from the release, or from `build/<preset>/` after a build.

Its version, shown in the page header (for example `v1.0.0`), is the version it was built with. When it connects, the page compares it with the firmware's version and shows a banner when they differ: with an `Update firmware…` button when the firmware is older, or naming the page file to use when the page is older. Firmware before 1.2.1 doesn't report its version; the page then says it runs v1.2.0 or earlier.

The page's sources are in `tools/gpsdo-monitor/`: `index.html`, `styles.css` and the scripts are kept apart for editing, and the build joins them into `gpsdo-monitor-x.y.z.html`. To work on the page without building, open `tools/gpsdo-monitor/index.html` directly or serve the folder with `node serve-local.js`; the header then shows the `@PROJECT_VERSION@` placeholder.

### USB

The bluepill's USB connector is not used. USB needs a 48 MHz clock, which the PLL can't make from the 10 MHz OCXO, and running the PLL from the internal oscillator instead would leave the timers counting at 10 MHz, with coarser measurements and a slower PWM. Connect to the PC Communication Port with a USB-to-serial adapter instead (see [GPS UART Passthrough](#gps-uart-passthrough)).
