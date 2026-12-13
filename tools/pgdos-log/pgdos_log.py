#!/usr/bin/env python3
"""Record $PGDOS frames from the GPSDO's PC communication port to a CSV file.

Turn `$PGDOx` ON in the GPS menu first. The port also carries the GPS receiver's NMEA
passthrough; the last GGA fix quality, satellites used and HDOP are added to each row.

Uses only the Python standard library (termios), so it runs on Linux and macOS as is.

    python3 pgdos_log.py /dev/ttyUSB0
    python3 pgdos_log.py /dev/ttyUSB0 --baud 115200 --out run1.csv --note "Eric-H+, factor 300"

One row per second, flushed immediately, so the file can be read while logging runs and
survives Ctrl-C. Lines starting with '#' are comments (metadata and events).

Columns:
  host_utc      host clock when the frame was read (ISO 8601, UTC)
  uptime_s      seconds since the device powered on (counted by its own PPS output, so it
                keeps counting without GPS)
  dev           '+' = adjusting, 'W' = warming up, 'C' = OCXO calibration running
  gps           '+' = GPS locked, 'N' = no lock
  sats          satellites, from the device
  mean_ppb      128 s running mean frequency error (ppb), empty while unset
  inst_ppb      this second's frequency error (ppb)
  err_ticks     this second's error in 70 MHz counts (inst_ppb converted back; 1 tick = 14.29 ppb)
  pwm           tuning PWM value (TIM1 CCR2)
  dpwm          change of pwm since the previous row
  gap           seconds of uptime missed before this row (0 = contiguous)
  gga_q         last GGA fix quality (0 none, 1 GPS, 2 DGPS, ...)
  gga_sats      last GGA satellites used
  hdop          last GGA HDOP
  bad_frames    device's invalid GPS frame counter (saturates at 255)
  gps_ovf       device's GPS FIFO overflow counter
  comm_ovf      device's PC comm FIFO overflow counter
  phase_ticks   device's sum of the per-second errors since the warm-up ended, in 70 MHz
                counts: the OCXO's phase against the GPS PPS, with an arbitrary zero. Kept by
                the device, so lost frames don't break it. Empty with earlier firmware.
  tau_s         time constant of the inindev loop in seconds, 0 when it isn't running. Empty
                with earlier firmware.
  qerr_ps       the GPS module's quantization error (qErr) of the PPS behind phase_ticks, in
                picoseconds, as the module reported it in UBX TIM-TP (u-blox modules). Empty when
                there was none, and with earlier firmware. See doc/qerr.md.
"""

import argparse
import datetime
import os
import sys
import termios
import time

UNSET = 0x7FFFFFFF
PPB_PER_TICK_X100 = 1_000_000_000 * 100 / 70_000_000  # inst_ppb hundredths per 70 MHz tick

COLUMNS = ["host_utc", "uptime_s", "dev", "gps", "sats", "mean_ppb", "inst_ppb", "err_ticks",
           "pwm", "dpwm", "gap", "gga_q", "gga_sats", "hdop", "bad_frames", "gps_ovf", "comm_ovf",
           "phase_ticks", "tau_s", "qerr_ps"]

BAUD = {9600: termios.B9600, 19200: termios.B19200, 38400: termios.B38400,
        57600: termios.B57600, 115200: termios.B115200}
for _rate in (230400, 460800, 921600):
    if hasattr(termios, f"B{_rate}"):
        BAUD[_rate] = getattr(termios, f"B{_rate}")


def open_serial(path, baud):
    fd = os.open(path, os.O_RDONLY | os.O_NOCTTY)
    attrs = termios.tcgetattr(fd)
    iflag, oflag, cflag, lflag, _, _, cc = attrs
    iflag = 0
    oflag = 0
    lflag = 0
    cflag = termios.CS8 | termios.CREAD | termios.CLOCAL
    cc[termios.VMIN] = 1
    cc[termios.VTIME] = 0
    speed = BAUD[baud]
    termios.tcsetattr(fd, termios.TCSANOW, [iflag, oflag, cflag, lflag, speed, speed, cc])
    termios.tcflush(fd, termios.TCIFLUSH)
    return fd


def read_lines(fd):
    buf = b""
    while True:
        chunk = os.read(fd, 4096)
        if not chunk:
            time.sleep(0.05)
            continue
        buf += chunk
        while b"\n" in buf:
            line, buf = buf.split(b"\n", 1)
            yield line.strip(b"\r").decode("ascii", errors="replace")
        if len(buf) > 4096:  # no newline in a long run of bytes: drop it
            buf = b""


def nmea_payload(line):
    """Return the payload between '$' and '*' if the checksum is valid, else None.

    The sentence starts at the last '$': a binary UBX frame from a u-blox module can come just
    before it on the same line, and its bytes may include '$'.
    """
    start = line.rfind("$")
    if start < 0:
        return None
    line = line[start:]
    star = line.rfind("*")
    if star < 0 or len(line) < star + 3:
        return None
    payload = line[1:star]
    checksum = 0
    for ch in payload:
        checksum ^= ord(ch)
    try:
        if checksum != int(line[star + 1:star + 3], 16):
            return None
    except ValueError:
        return None
    return payload


def signed32(text):
    raw = int(text, 16)
    if raw == UNSET:
        return None
    return raw - 0x1_0000_0000 if raw >= 0x8000_0000 else raw


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("port", help="serial device, e.g. /dev/ttyUSB0")
    ap.add_argument("--baud", type=int, default=115200, choices=sorted(BAUD))
    ap.add_argument("--out", help="CSV file (default: pgdos-YYYYmmdd-HHMMSS.csv)")
    ap.add_argument("--note", default="", help="free text stored in the file header, e.g. algorithm and settings")
    ap.add_argument("--raw", action="store_true", help="also write every received line to <out>.raw.txt")
    args = ap.parse_args()

    start = datetime.datetime.now(datetime.timezone.utc)
    out_path = args.out or start.strftime("pgdos-%Y%m%d-%H%M%S.csv")
    fd = open_serial(args.port, args.baud)

    out = open(out_path, "a", buffering=1)
    raw = open(out_path + ".raw.txt", "a", buffering=1) if args.raw else None
    if out.tell() == 0:
        out.write(f"# pgdos_log start {start.isoformat(timespec='seconds')} baud={args.baud}\n")
        out.write("# 1 tick = 1/70 MHz = 14.29 ns; err_ticks summed over time = phase in ticks\n")
        if args.note:
            out.write(f"# note: {args.note}\n")
        out.write(",".join(COLUMNS) + "\n")
    else:
        out.write(f"# resumed {start.isoformat(timespec='seconds')} note: {args.note}\n")

    gga = {"q": "", "sats": "", "hdop": ""}
    prev_uptime = None
    prev_pwm = None
    rows = 0
    last_status = time.monotonic()

    print(f"logging to {out_path}, Ctrl-C to stop", file=sys.stderr)
    try:
        for line in read_lines(fd):
            if raw:
                raw.write(line + "\n")
            payload = nmea_payload(line)
            if payload is None:
                continue
            fields = payload.split(",")

            if fields[0].endswith("GGA") and len(fields) >= 9:
                gga = {"q": fields[6], "sats": fields[7], "hdop": fields[8]}
                continue
            # 8 fields from earlier firmware, then PHASE and TAU, then QERR
            if fields[0] != "PGDOS" or len(fields) < 8:
                continue

            try:
                status = fields[1]
                uptime = int(fields[2], 16)
                sats = int(fields[3], 16)
                mean = signed32(fields[4])
                inst = signed32(fields[5])
                pwm = int(fields[6], 16)
                errs = fields[7]
                bad, govf, covf = int(errs[0:2], 16), int(errs[2:4], 16), int(errs[4:6], 16)
                phase = ""
                tau = ""
                qerr = ""
                if len(fields) >= 11:
                    qerr = signed32(fields[10])
                    qerr = "" if qerr is None else qerr
                if len(fields) >= 10:
                    phase = int(fields[8], 16)
                    phase = phase - 2**32 if phase >= 2**31 else phase
                    tau = int(fields[9], 16)
            except (ValueError, IndexError):
                out.write(f"# unparsable: {line}\n")
                continue

            if prev_uptime is not None and uptime <= prev_uptime:
                out.write(f"# device restarted or uptime went back: {prev_uptime} -> {uptime}\n")
                prev_uptime = None
                prev_pwm = None
            gap = 0 if prev_uptime is None else uptime - prev_uptime - 1
            dpwm = "" if prev_pwm is None else pwm - prev_pwm
            err_ticks = "" if inst is None else round(inst / PPB_PER_TICK_X100)

            row = [
                datetime.datetime.now(datetime.timezone.utc).isoformat(timespec="milliseconds"),
                uptime, status[0], status[1], sats,
                "" if mean is None else f"{mean / 100:.2f}",
                "" if inst is None else f"{inst / 100:.2f}",
                err_ticks, pwm, dpwm, gap,
                gga["q"], gga["sats"], gga["hdop"], bad, govf, covf, phase, tau, qerr,
            ]
            out.write(",".join(str(v) for v in row) + "\n")
            prev_uptime, prev_pwm = uptime, pwm
            rows += 1

            now = time.monotonic()
            if now - last_status >= 60:
                last_status = now
                print(f"{rows} rows, uptime {uptime}, pwm {pwm}, mean {row[5]} ppb", file=sys.stderr)
    except KeyboardInterrupt:
        pass
    finally:
        out.write(f"# stop {datetime.datetime.now(datetime.timezone.utc).isoformat(timespec='seconds')} rows={rows}\n")
        out.close()
        if raw:
            raw.close()
        os.close(fd)
        print(f"\n{rows} rows written to {out_path}", file=sys.stderr)


if __name__ == "__main__":
    main()
