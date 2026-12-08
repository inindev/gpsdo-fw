# OCXO calibration

The GPSDO steers its OCXO with a PWM output. Calibration measures two properties of your unit
and stores them in its settings:

- **Gain:** how much the frequency changes for one PWM step, in ppb per step
- **Zero point:** the PWM value at which the OCXO runs at exactly 10 MHz

The GPSDO starts from the zero point after a restart, and the gain describes how strongly a PWM
change moves the frequency. Both depend on the OCXO, which differs between models and between units
of the same model, and on the PWM circuit of the board. So every unit is calibrated, and no OCXO
model needs to be selected.

A calibration takes about 21 minutes.

## When to calibrate

- **First use:** the GPSDO calibrates itself once the conditions below are met for the first
  time. It saves the result if every check passes.
- **After a hardware change:** a new OCXO, or a change to the PWM output or its filter.
- **When the results suggest it:** if the GPSDO Monitor page reports a noisy or drifting
  calibration, run it again as its advice says.
- **Occasionally:** the zero point moves slowly as the crystal ages. A calibration every few
  months keeps the starting point close.

## Before you start

- **Let the oven settle.** Run the GPSDO for at least 30 minutes after power-on. The `Warmup`
  time only covers the first part of the warmup: the OCXO keeps drifting after it.
- **Give the GPS antenna a clear view of the sky.** The OCXO is measured against the GPS PPS,
  and the PPS is steadier with more satellites. Aim for 7 or more, and wait 10 minutes after the
  fix. The calibration doesn't start without a fix.
- **Expect the outputs to be off frequency.** While it runs, the GPSDO doesn't discipline the
  OCXO: the 10 MHz and PPS outputs are off by up to about 50 ppb. Don't use them as a reference
  during a calibration.

## Running a calibration

### From the GPSDO Monitor page

1. Connect the page to the GPSDO (see [GPSDO Monitor](../README.md#gpsdo-monitor)).
2. Open the tools (gear) menu and choose **Calibrate OCXO…**. The dialog shows the stored
   calibration.
3. Click **Start**. The progress bar, the step (for example 3 of 7), the PWM level and the time
   left show how far it has got. **Cancel** stops it and keeps the stored calibration.
4. When it ends, compare the new values with the stored ones and read the advice under the
   results.
5. Click **Save** to store the new calibration, or **Discard** to keep the old one. The result stays
   on show, marked Saved or Discarded, and compared with the calibration stored before. After
   Discard, click **Start** to run again. After Save, close the dialog and open it again first.

A page opened while a calibration runs picks it up and shows its progress.

### From the front panel

1. In the `PPB` menu, turn to `Calib.?`. It shows the stored gain (`K.02440` for 0.0244 ppb per
   step) and zero point (`Z 36430`) in turn, or `None`.
2. Press, turn the knob to `Start? Y` and press again.
3. While it runs, the display shows `CAL 3/7` and the time left, or `No GPS` while the PPS is
   missing. To stop it, press, turn to `Stop? Y` and press.
4. At the end it shows the new gain, the new zero point and the quality (`Good`, `Noisy` or
   `Bend`) in turn. Turn the knob to `Save? Y` or `Save? N`, and press.

An error shows `CAL ERR` and its reason (see [Errors](#errors)) until you press or 30 seconds
pass. An automatic calibration shows `CAL OK` / `Saved` when it has saved its result.

## Reading the results

### Live chart

During the run the page plots the frequency error every second as light dots. Each step's mean
is a bold line, with a shaded band showing its uncertainty, which narrows as the step goes on.
The strips below show the PWM level and the number of satellites on the same time axis. The
first minute of each step is shaded: the OCXO is settling then, and that minute isn't used.

A sudden jump or a wide scatter in the dots is the GPS PPS, not the OCXO. A slow slope across
the steps at the same PWM level is the OCXO still drifting.

### Linearity chart

At the end the page plots the frequency against the PWM:

- **Points:** the seven steps at their five PWM levels, with error bars. The three steps at the
  starting PWM are drawn side by side. Amber points have an error bar over 1 ppb.
- **Fitted line:** its slope is the gain. The shaded band around it shows how well the gain is
  known: the narrower, the better.
- **Dashed line:** the stored calibration, for comparison.
- **Residual strip:** how far each point sits from the line, magnified, with its error bar,
  against a shaded zero band.

**A residual shows a real bend only when it lies clearly outside the zero band.** Points inside
the band mean the tuning is straight as far as this calibration can tell. The number of
satellites changes the size of the error bars, not the curve: a calibration with few satellites
measures the same OCXO, less precisely. This matters most for the linearity: a bend of a few
percent and the noise of a weak PPS are about the same size.

### Results

A table shows the stored and the new gain and zero point, with the change between them, and the
new values' uncertainty, for example `0.02447 ± 0.00008`. It also shows the drift during the run
and the largest residual of both calibrations. The advice below the table says whether the result
is good, noisy or drifting.

## Getting a better result

The page picks its advice from what the calibration measured:

| What the calibration showed | What it means | What to do |
| --- | --- | --- |
| Noisy (gain uncertain by over 3%), few satellites | The PPS was noisy: the GPS time solution is weak with few satellites or soon after a fix | Give the antenna more sky (outdoors or on a roof rather than at a window), wait 10–15 minutes after the fix and run again |
| Noisy (gain uncertain by over 3%), many satellites | The PPS wanders: reflections near the antenna, or the receiver's own noise | Move the antenna away from walls and metal, then run again with longer steps (the page offers this) |
| The steps at the starting PWM disagree | The OCXO is still drifting: the oven hasn't settled, or the room temperature is changing | Wait longer after power-on, keep the unit out of drafts and sun, and run again |
| Residuals outside the zero band | The tuning curve bends here | Nothing to fix. The OCXO is probably near the end of its tuning range. |
| Gain or zero point far from the stored values | Something changed: a different OCXO, a change to the board, or aging | Check the hardware. If the change is expected, save the new values. |
| Everything within limits | A good calibration | Save it |

## Errors

| Message | Cause | What to do |
| --- | --- | --- |
| No GPS | No PPS, or the PPS stopped for too long during a step | Check the antenna and its view of the sky |
| Warm-up | The calibration was started during the `Warmup` time | Wait until it has ended, and better 30 minutes after power-on |
| Still drifting | The steps at the starting PWM differed by more than 1 ppb and more than their noise explains, twice | Wait longer after power-on and run again |
| Gain out of range | The frequency moved the wrong way or by an implausible amount | Check the PWM output, its filter and the OCXO's tuning input |
| Out of tuning range | The zero point lies outside 0–65535: the OCXO can't reach 10 MHz | The OCXO is out of its tuning range; see [PWM stuck at maximum](./eevblog-notes.md#pwm-stuck-at-maximum) |

The stored calibration is kept after every error.

## How it works

### Measuring frequency

TIM1 counts the 70 MHz system clock, which comes from the OCXO, and captures the count at each
GPS PPS edge. An OCXO at exactly 10 MHz gives 70,000,000 counts per second, and one count is
14.3 ns, or 14.3 ppb over one second. The counts of a step are summed, so the error of the
step's mean is about the PPS jitter at its two ends divided by its length: about 0.2 ppb for two
minutes with a good PPS. The GPS PPS is the only reference: anything else in the GPSDO the
OCXO could be timed with comes from the OCXO itself.

### The steps

Starting from the current PWM P0, with a step size Δ of 1000:

| Step | PWM | Duration |
| --- | --- | --- |
| 1 | P0 | 3 min |
| 2 | P0 + Δ | 3 min |
| 3 | P0 + 2Δ | 3 min |
| 4 | P0 | 3 min |
| 5 | P0 − Δ | 3 min |
| 6 | P0 − 2Δ | 3 min |
| 7 | P0 | 3 min |

The first minute of each step is left out; the OCXO settles within it. The other two minutes
give the step's mean frequency and its uncertainty, from the scatter of its 20-second means.

- If step 2 moves the frequency by less than 5 ppb, Δ is doubled and the calibration starts
  again.
- If a level would fall outside 0–65535, the levels are moved inward.
- If the PPS is lost, the step starts again once it is back.

### The results

- **Drift:** a straight line through the three P0 steps. It is removed from every step, referred
  to the last one, so the zero point describes the OCXO as it is at the end of the calibration.
- **Gain:** the slope of a straight line fitted to frequency against PWM over the five levels.
- **Zero point:** `P0 − f0 / gain`, where f0 is the mean of the three P0 steps. It is taken
  from the measured frequency at P0 rather than from the fitted line, so a bend in the tuning
  curve doesn't move it.
- **Linearity:** each level's distance from the fitted line, and the gains above and below P0.

### The checks

| Check | Limit | Result |
| --- | --- | --- |
| Steps at P0 disagree | more than 1 ppb, and more than about 3 times their uncertainty | runs once more, then *still drifting* |
| Uncertainty of the gain | more than 3% | marked *noisy*: the gain is usable, the linearity can't be judged |
| Gains above and below P0 | differ by more than 20% | warning |
| Gain | wrong sign or implausible size | *gain out of range* |
| Zero point | outside 0–65535 | *out of tuning range* |

The automatic first calibration saves a noisy result only when no calibration is stored, and
runs again later.

### What is stored

- the gain, as an integer in ppb × 10⁻⁶ per PWM step (24400 for 0.0244)
- the zero point, also the starting PWM after a restart
- the GPS date of the calibration

A GPSDO that has never been calibrated starts at PWM 32000.

### Example

One unit measured 0.0244 ppb per PWM step, with a zero point of about 36430. The gains above and
below the zero point agreed within 1%, and the frequency settled within 40 seconds of each PWM
change. Your unit's values will differ.

## Limitations

- **The gain check is generous.** Its limits come from a small number of units, so a faulty unit
  can still pass it. Compare the result with the example above.
- **One gain is used across the whole PWM range.** The calibration measures the gain within ±2Δ
  of the operating point, where the correction works. Far from it the gain can differ, and the
  linearity chart shows only the measured span.
- **Only the inindev algorithm uses the gain.** It sets its loop gains from it
  ([Frequency correction](correction-algorithms.md)); Eric-H+ doesn't use it. The zero point is
  used as the starting PWM whatever the algorithm.
- **Temperature and supply voltage are not tracked.** The calibration is valid for the conditions
  it ran in. A large change in room temperature or in the 5 V supply changes the gain and zero
  point slightly.

## Holding the PWM by hand

The PWM can be set and held from the PC Communication Port, to measure an OCXO outside the
calibration:

```text
host:   $PGDOC,PWM,<value>*hh\r\n
device: $PGDOU,PWM,<value>*hh
```

`value` is 0–65535 and `hh` is the NMEA checksum. Until the next restart the correction leaves
the PWM alone and PWM auto-save is skipped. Nothing is written to the settings, so a restart
returns to normal operation.

With the PWM held, the `$PGDOS` frames ([format](./NMEA-0183-extention-PGDOx.md)) still report
the frequency error every second (`ERR_INST`, in ppb/100) and its 128-second mean (`ERR_MEAN`).
Average `ERR_INST` over each setting, leaving out the first minute.

## Protocol

The calibration is controlled through the PC Communication Port:

```text
host:   $PGDOC,CAL,INFO*hh                        stored calibration
        $PGDOC,CAL,START*hh                       start
        $PGDOC,CAL,START,<step seconds>*hh        start with longer steps
        $PGDOC,CAL,CANCEL*hh
        $PGDOC,CAL,SAVE*hh                        save the finished calibration
        $PGDOC,CAL,DISCARD*hh
device: $PGDOU,CALINFO,<gain>,<zero>,<date>,<delta>,<max residual>,<checks>*hh
        $PGDOU,CALINFO,NONE*hh
        $PGDOU,CALSTEP,<step>,<steps>,<pwm>,<step seconds>,<seconds left>*hh
        $PGDOU,CALLVL,<step>,<pwm>,<mean>,<uncertainty>,<min sats>,<max sats>,<time>*hh
        $PGDOU,CALRES,<gain>,<zero>,<drift>,<max residual>,<checks>,<gain above>,<gain below>,<gain uncertainty>*hh
        $PGDOU,CALERR,<reason>*hh
```

The fields are in [NMEA-0183-extention-PGDOx.md](./NMEA-0183-extention-PGDOx.md#pgdoc-commands).
While a calibration runs, the device state in `$PGDOS` is `C`.
