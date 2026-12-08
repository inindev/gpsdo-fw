# Frequency correction: inindev and Eric-H+

After the warm-up, the GPSDO steers its OCXO to the GPS by adjusting the PWM that sets the OCXO's
control voltage. Two algorithms do this:

- **inindev** (the default) locks the OCXO's **phase** to the GPS PPS with a
  proportional-integral (PI) loop. Its response is set in seconds, from the OCXO's measured tuning
  gain.
- **Eric-H+** steers the OCXO's **frequency** from its 128-second mean.

Choose one with `Algorithm selection` in the [PPB menu](../README.md#ppb-menu) or in the GPSDO
Monitor's Settings dialog. Changing the algorithm sets its default factor. A unit that had
Dankar, Fredzo or Eric-H selected, which earlier firmware offered, starts with inindev.

| | inindev | Eric-H+ |
| --- | --- | --- |
| Steers | phase | frequency |
| Factor setting | time constant τ, 100–4000 s, default 300 s | 10–600, default 300; higher is slower |
| Uses the calibrated gain | yes (0.0244 ppb per step until a calibration is stored) | no |
| Phase over 5 hours, measured at the defaults | held within an 86 ns band | drifted 243 ns |
| Stability at 1024 s, measured at the defaults | 2.1 × 10⁻¹¹ | 2.9 × 10⁻¹¹ |

## Why inindev is the default

The same unit ran each algorithm at its default setting with the GPS locked. The tables compare
the first 18,117 seconds (5.03 hours) of each run:

- **inindev**, τ = 300 s: 2026-12-08, 6.8 to 11.8 hours after power-on.
- **Eric-H+**, factor 300: 2026-12-06, 11.3 to 16.3 hours after power-on.

The unit was calibrated at 0.02447 ppb per PWM step. The GPS was locked with 11–19 satellites
throughout, and no seconds were missed.

| | inindev | Eric-H+ |
| --- | --- | --- |
| Phase band over the run | **86 ns** | 257 ns |
| Phase, end minus start | **14 ns** | 243 ns |
| Spread of the 10-minute phase means | **18 ns** | 114 ns |
| Mean frequency over the run | **0.0008 ppb** | 0.013 ppb |
| Largest hourly mean frequency | **0.008 ppb** | 0.036 ppb |
| PWM range | 36421–36439 | 36406–36436 |
| PWM moved in | 73% of seconds, up to 6 steps | 1% of seconds, 1 step |

Allan deviation, computed from the phase, with ADEV × τ in brackets. ADEV × τ is the timing error
that remains after averaging over τ: a level ADEV × τ means the GPS noise is still averaging away,
a rising one means something else has taken over.

| Averaging time | inindev | Eric-H+ | Independent spans |
| --- | --- | --- | --- |
| 1 s | 1.22 × 10⁻⁸ (12.2 ns) | 1.17 × 10⁻⁸ (11.7 ns) | 9058 |
| 16 s | 7.6 × 10⁻¹⁰ (12.1 ns) | 7.2 × 10⁻¹⁰ (11.4 ns) | 566 |
| 64 s | 2.7 × 10⁻¹⁰ (17.3 ns) | 2.5 × 10⁻¹⁰ (16.2 ns) | 141 |
| 256 s | **8.4 × 10⁻¹¹ (21.4 ns)** | 9.1 × 10⁻¹¹ (23.3 ns) | 35 |
| 512 s | **4.2 × 10⁻¹¹ (21.3 ns)** | 4.8 × 10⁻¹¹ (24.3 ns) | 17 |
| 1024 s | **2.1 × 10⁻¹¹ (21.6 ns)** | 2.9 × 10⁻¹¹ (29.3 ns) | 8 |
| 2048 s | **9.8 × 10⁻¹² (20.0 ns)** | 1.6 × 10⁻¹¹ (32.4 ns) | 4 |
| 4096 s | **5.0 × 10⁻¹² (20.5 ns)** | 1.1 × 10⁻¹¹ (45.1 ns) | 2 |

Figures resting on fewer than about 10 independent spans are rough.

**What the measurements show:**

- **Up to a minute, the two are the same.** The error there is the counter's cycle and the GPS
  receiver's PPS jitter, which no loop can remove. inindev is about 5% noisier: its
  proportional term moves the PWM by a step or two in response to each second's noise. A step
  or two of 0.024 ppb for a second adds about 0.05 ns of phase, against 6.5 ns of measurement
  noise each second.
- **Eric-H+ steers the frequency, not the phase.** It holds the frequency to a few hundredths of a
  ppb, but nothing pulls the phase back, so small errors in its 128-second mean add up: the phase
  rose 243 ns in 5 hours, and ADEV × τ rises from 16 ns at 64 s to 45 ns at 4096 s.
- **inindev holds the phase.** Any frequency error shows up as phase, and the loop's integrator
  removes it: over 5 hours the mean frequency error was below 0.001 ppb.
- **inindev keeps ADEV × τ level at about 21 ns from 256 s to 4096 s**: past a few minutes, the
  only error left is GPS noise averaging away. At 4096 s that is 5.0 × 10⁻¹², about half of
  Eric-H+.

**Shortcomings of these measurements:**

- They are from one unit, with one OCXO and one ATGM336H receiver.
- The runs were on different days, so the room temperature and the satellites differed between
  them.
- inindev was measured at its default τ = 300 s only.

## What the GPSDO measures

The OCXO's 10 MHz is multiplied to 70 MHz, which the STM32's TIM1 counts. TIM1 captures the count
at each GPS PPS pulse, so each second gives the number of cycles in that second: 70,000,000 when
the OCXO is exactly on frequency. One cycle more or less is 14.29 ns, or 14.29 ppb over that
second.

The count is whole cycles, but the part of a cycle left over stays in the timer and carries into
the next second. **So the sum of the per-second errors is the OCXO's phase against the GPS PPS**,
accurate to one cycle plus the PPS jitter. Its zero is arbitrary: the moment the warm-up ended.
Seconds without a PPS aren't counted, nor are the two seconds around each write of the settings
to flash, so the phase over those seconds is lost.

Measured on one unit with its ATGM336H receiver: about 6.5 ns rms of timing noise each second,
4.1 ns from the counter's cycle and about 4.25 ns from the receiver's PPS jitter. That noise
averages down over time, which is what both algorithms rely on.

## inindev

### How it works

Each second the loop adds that second's error to the phase `x` and sets the PWM:

```
I    ← I − Ki · x          the integrator: the PWM that holds the frequency
PWM  =  I − Kp · x         plus a correction proportional to the phase

Kp = 2ζ / (K τ)            Ki = 1 / (K τ²)
```

- **K** is the OCXO's tuning gain: how much the frequency changes per PWM step, from the
  [OCXO calibration](ocxo-calibration.md). Without a stored calibration the loop uses
  0.0244 ppb per step, typical of the units measured. The GPSDO Monitor page shows a banner
  until a calibration is stored.
- **τ** is the time constant in seconds: the `Correction factor` setting, shown as `Tau s` on the
  front panel.
- **ζ** is the damping, 0.7: the loop settles with little overshoot.

Because the gains come from K, the loop behaves the same on any unit whose gain is measured. With
the gain wrong by a factor of two, it still locks, just faster or slower than set.

**The integrator removes any constant frequency error.** A steady drift of the OCXO, such as aging,
leaves a constant phase offset of drift × τ²: 0.75 ns for 0.03 ppb per hour at τ = 300 s.

The PWM steps are 0.024 ppb apart. The loop keeps the fraction of a step it couldn't apply and
adds it the next second, so on average it sets the PWM between two steps.

### Start and holdover

- **Start:** when the warm-up ends, and again after a calibration or a change of algorithm. The
  loop starts from the current PWM, so nothing jumps. While the PWM is held from the PC (see
  [Holding the PWM by hand](ocxo-calibration.md#holding-the-pwm-by-hand)) the loop doesn't run.
- **Gear shifting:** a long time constant pulls in slowly from a large error, so the loop starts
  at τ = 100 s. After 3τ with the phase within 100 ns, it doubles τ, up to the setting. Each
  doubling moves the proportional part into the integrator and restarts the phase at zero, so
  the PWM doesn't jump. With the default 300 s it reaches the setting after 15 minutes: 5 minutes
  at 100 s, 10 minutes at 200 s.
- **No GPS PPS:** the PWM stays at its last value, which is close to the integrator's estimate
  of the right frequency. After a gap of more than 3 seconds, the loop's phase restarts at zero
  when the PPS returns; after a gap longer than τ, the gear shifting starts again at 100 s.

The Monitor tab shows the phase (`Phase`) and the loop's current time constant (`inindev loop`).

### Choosing τ

A longer τ averages more of the GPS noise away; a shorter τ follows the OCXO's own wander more
closely. The best τ is where the OCXO's wander overtakes the GPS noise, and it depends on the OCXO,
the receiver and the room.

The loop corrects wander slower than its natural period, 2π × τ, and lets faster wander through.
The measured OCXO's frequency wanders by about ±0.06 ppb over tens of minutes. At the default
τ = 300 s the natural period is 31 minutes, so the loop corrects that wander, and ADEV × τ stays
level from 256 s up (see [Why inindev is the default](#why-inindev-is-the-default)). On a unit
with a quieter OCXO, or in a room with steadier temperature, a longer τ may do better. To compare,
log each setting for a few hours and compare ADEV × τ beyond 256 s.

### Simulated robustness

These cases weren't measured on hardware. The firmware's loop code was run against a model of
the unit:

- an OCXO at 0.02446 ppb per step, with a 2-second PWM response (measured: the frequency
  completes a PWM step within 5–9 seconds)
- 0.03 ppb per hour of drift
- a random-walk frequency noise of 2 × 10⁻¹³ per second
- 4.25 ns of PPS jitter
- the 70 MHz counter

Each run lasted 6 hours, starting 20 ppb off unless stated, with τ = 300 s. Figures are for the
last 3 hours:

| Case | τ reached after | Phase band | PWM range |
| --- | --- | --- | --- |
| Calibrated gain | 970 s | 29 ns (sd 5 ns) | 36428–36437 |
| No calibration (typical gain) | 970 s | 29 ns (sd 5 ns) | 36427–36437 |
| Gain set 2× too high | 1382 s | 29 ns (sd 5 ns) | 36429–36435 |
| Gain set 2× too low | 900 s | 29 ns (sd 4 ns) | 36425–36440 |
| Starting 200 ppb off | 1164 s | 29 ns (sd 5 ns) | 36427–36437 |
| 33 minutes without PPS | 970 s | 43 ns (sd 8 ns) | 36423–36441 |

The loop locks and holds the same band with the gain wrong by a factor of two, without a
calibration and from 200 ppb off. The model's OCXO is quieter than the measured one, so the
simulated bands are narrower than the measured 86 ns; only the comparison between cases carries
over.

## Eric-H+

### How it works

Eric-H+ steers the frequency from the mean error over the last 128 seconds, in ppb × 100:

- **Below the factor:** when |mean| (ppb × 100) is smaller than the factor, it moves the PWM one
  step every factor ÷ |mean| seconds. For example, a mean of 0.5 ppb with the default factor 300
  moves one step every 6 seconds.
- **Above the factor:** it moves mean ÷ factor steps every second.
- **Overshoot suppression:** it keeps a fast average of the per-second error (an exponential
  average with weight 0.33). It moves the PWM only while that average has the same sign as the
  128-second mean. Once the recent error has turned, it waits instead of pushing further.

It doesn't use the tuning gain. On a unit with a gain of 0.02446 ppb per step, factor 300 corrects
a frequency error with a time constant of about 2 minutes (factor ÷ (100 × gain) = 123 s). It acts
on a 128-second mean, which lags the frequency by about a minute. The overshoot suppression
counters the overshoot that lag would cause. *This is an analysis of the code, not a
measurement.*

It steers frequency only. **Nothing pulls the phase back**: errors in the 128-second mean add up
as phase.

### Measured

Over the whole 5.07-hour run (18,255 seconds) on 2026-12-06, factor 300 (the comparison above
uses its first 5.03 hours):

- **Per-second count error:** 57% zero, 22% +1, 22% −1, and 5 seconds of ±2. Nearly all of it is
  the counter's cycle and the receiver's jitter.
- **Frequency:** each hour's mean was within ±0.04 ppb. The mean over the run was 0.014 ppb.
- **PWM:** 36406 to 36436, moved 269 times, always by one step (53 times per hour; median 36 s
  between moves, longest 405 s).
- **Phase:** moved within a 0–271 ns band and ended 257 ns up.

## Watching it yourself

- **GPSDO Monitor:** the Monitor tab shows the mean and per-second frequency error, the PWM, the
  phase and the inindev loop's time constant.
- **Logging:** [`tools/pgdos-log/pgdos_log.py`](../tools/pgdos-log/pgdos_log.py) records each
  second's `$PGDOS` frame to CSV. Its `phase_ticks` column is the phase in 70 MHz cycles, kept by
  the GPSDO, so it isn't broken by lost serial frames. The frame is described in
  [NMEA-0183-extention-PGDOx.md](NMEA-0183-extention-PGDOx.md).
