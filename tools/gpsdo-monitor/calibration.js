// OCXO calibration dialog. The calibration runs in the GPSDO (src/cal.c); this page starts it,
// follows it from the $PGDOU,CAL* answers and the $PGDOS frames, draws its charts and gives
// advice on the result. See doc/ocxo-calibration.md.
(function () {
const INFO_TIMEOUT_MS = 1500;
const NOISY_CPPB = 100;           // a level with a larger error bar is drawn amber
const FEW_SATS = 7;
const DRIFT_WARN_PPB = 0.5;
const CHANGE_WARN = 0.10;         // gain change against the stored one worth a remark
const ZERO_CHANGE_WARN_PPB = 5;   // zero point change, as a frequency, worth a remark
const LONG_STEP_SECONDS = 600;

const COLORS = {
  surface: "#f9fbfc",
  grid: "#d8e0e8",
  text: "#657384",
  ink: "#18212a",
  dot: "#94a3b8",
  mean: "#2563eb",
  band: "rgba(37, 99, 235, 0.18)",
  settle: "rgba(100, 116, 139, 0.14)",
  noisy: "#b7791f",
  stored: "#657384",
  zeroBand: "rgba(13, 148, 136, 0.16)",
  strip: "#0d9488"
};

const ERRORS = {
  NOGPS: ["No GPS", "There was no PPS, or it stopped for too long during a step.", "Check the antenna and its view of the sky, then run again."],
  WARMUP: ["Warm-up", "The GPSDO is still in its warm-up time.", "Wait until the warm-up has ended, ideally 30 minutes after power-on."],
  DRIFT: ["Still drifting", "The steps at the starting PWM differed by more than 1 ppb, twice.", "Wait longer after power-on, keep the unit out of drafts and sun, and run again."],
  GAIN: ["Gain out of range", "The frequency moved the wrong way or by an implausible amount.", "Check the PWM output, its filter and the OCXO's tuning input."],
  RANGE: ["Out of tuning range", "The zero point lies outside 0–65535: the OCXO can't reach 10 MHz.", "The OCXO is out of its tuning range: see 'PWM stuck at maximum' in the hardware notes."],
  BUSY: ["Busy", "A calibration is already running or waiting to be saved.", "Finish it first."],
  CANCELLED: ["Cancelled", "The calibration was stopped.", "The stored calibration is unchanged."]
};

function nmeaChecksum(payload) {
  let value = 0;
  for (let i = 0; i < payload.length; i += 1) {
    value ^= payload.charCodeAt(i);
  }
  return value;
}

function command(payload) {
  return `$${payload}*${nmeaChecksum(payload).toString(16).toUpperCase().padStart(2, "0")}\r\n`;
}

function signed32(hex) {
  const value = parseInt(hex, 16);
  return value >= 0x80000000 ? value - 0x100000000 : value;
}

// --- Analysis, shared with node tests ------------------------------------------------------

// levels: [{ step, pwm, mean (ppb), unc (ppb), t (s) }] for the 7 steps, P0 at steps 1, 4, 7.
// Removes the drift (a line through the P0 steps, referred to the last one) and fits a straight
// line. Returns the corrected points, the line and its uncertainty, and the residuals.
function analyse(levels) {
  if (levels.length < 7) {
    return null;
  }
  const base = [levels[0], levels[3], levels[6]];
  const tb = base.reduce((s, l) => s + l.t, 0) / 3;
  const yb = base.reduce((s, l) => s + l.mean, 0) / 3;
  let num = 0, den = 0;
  for (const l of base) {
    num += (l.t - tb) * (l.mean - yb);
    den += (l.t - tb) ** 2;
  }
  const drift = den > 0 ? num / den : 0;     // ppb per second
  const tRef = levels[6].t;
  const p0 = levels[0].pwm;
  const points = levels.map((l) => ({ ...l, x: l.pwm - p0, y: l.mean - drift * (l.t - tRef) }));

  const n = points.length;
  const xm = points.reduce((s, p) => s + p.x, 0) / n;
  const ym = points.reduce((s, p) => s + p.y, 0) / n;
  let sxx = 0, sxy = 0, varK = 0, varA = 0;
  for (const p of points) {
    sxx += (p.x - xm) ** 2;
    sxy += (p.x - xm) * (p.y - ym);
  }
  const gain = sxy / sxx;                     // ppb per step
  const a = ym - gain * xm;                   // ppb at P0
  for (const p of points) {
    varK += ((p.x - xm) ** 2) * p.unc ** 2;
    varA += p.unc ** 2;
  }
  varK /= sxx * sxx;
  varA /= n * n;
  const f0 = (points[0].y + points[3].y + points[6].y) / 3;
  const residuals = points.map((p) => p.y - (a + gain * p.x));
  // The noise the residuals can be expected to show: twice the typical level uncertainty
  const noise = 2 * Math.sqrt(points.reduce((s, p) => s + p.unc ** 2, 0) / n);
  return {
    p0, xm, points, gain, gainUnc: Math.sqrt(varK), a, varA, varK,
    zero: p0 - f0 / gain,
    zeroUnc: Math.sqrt(varA) / Math.abs(gain),
    drift, residuals, noise,
    lineUnc: (x) => Math.sqrt(varA + (x - xm) ** 2 * varK)
  };
}

function pct(result) {
  return `${((100 * result.gainUnc) / result.gain).toFixed(1)}%`;
}

// The advice for a finished calibration. Returns [{ tone, title, text, action }].
function advise(result, levels, stored) {
  const fit = analyse(levels);
  const out = [];
  // Noisy as the firmware judged it: the gain's uncertainty above 3%
  const noisy = (result.checks & 1) !== 0;
  const minSats = Math.min(...levels.map((l) => l.satMin));
  let longer = false;
  if (noisy && minSats < FEW_SATS) {
    out.push({ tone: "warn", title: "Noisy, few satellites",
      text: `The gain is uncertain by ${pct(result)}: the PPS was noisy. As few as ${minSats} satellites were in use, and the GPS time solution is weak with few satellites or soon after a fix.`,
      action: "Give the antenna more sky (outdoors or on a roof rather than at a window), wait 10–15 minutes after the fix and run again." });
  } else if (noisy) {
    longer = true;
    out.push({ tone: "warn", title: "Noisy, many satellites",
      text: `The gain is uncertain by ${pct(result)}: the PPS wanders even with ${minSats} or more satellites. Reflections near the antenna, or the receiver's own noise.`,
      action: "Move the antenna away from walls and metal, then run again with longer steps." });
  }
  if ((result.checks & 4) || Math.abs(result.drift / 100) > DRIFT_WARN_PPB) {
    out.push({ tone: "warn", title: "The steps at the starting PWM disagree",
      text: `The OCXO drifted ${(result.drift / 100).toFixed(2)} ppb during the calibration${result.checks & 4 ? ", and the first cycle had to be repeated" : ""}: the oven hasn't settled, or the room temperature is changing.`,
      action: "Wait longer after power-on, keep the unit out of drafts and sun, and run again." });
  }
  if (fit && fit.residuals.some((r) => Math.abs(r) > fit.noise) && !noisy) {
    out.push({ tone: "neutral", title: "The tuning curve bends here",
      text: "Some levels sit outside the residual band, further from the line than the noise explains.",
      action: "Nothing to fix. The OCXO is probably near the end of its tuning range." });
  } else if (result.checks & 2) {
    out.push({ tone: "neutral", title: "Different gains above and below",
      text: `The gain above the starting PWM (${(result.gainUp / 1e6).toFixed(4)}) and below it (${(result.gainDown / 1e6).toFixed(4)} ppb per step) differ by more than 20%.`,
      action: noisy ? "Judge it again with a cleaner run." : "The tuning curve is not straight around the operating point." });
  }
  if (stored) {
    const gainChange = Math.abs(result.gain - stored.gain) / stored.gain;
    const zeroChangePpb = Math.abs(result.zero - stored.zero) * result.gain / 1e6;
    if (gainChange > CHANGE_WARN || zeroChangePpb > ZERO_CHANGE_WARN_PPB) {
      out.push({ tone: "neutral", title: "Far from the stored values",
        text: `The gain changed ${(gainChange * 100).toFixed(0)}% and the zero point ${(zeroChangePpb).toFixed(1)} ppb since the stored calibration: a different OCXO, a change to the board, or aging.`,
        action: "Check the hardware. If the change is expected, save the new values." });
    }
  }
  if (out.length === 0) {
    out.push({ tone: "good", title: "A good calibration",
      text: `The gain is known to ${pct(result)} and the tuning is straight within the noise.`,
      action: "Save it." });
  }
  return { advice: out, longer };
}

if (typeof module !== "undefined") {
  module.exports = { analyse, advise, command, signed32 };
}
if (typeof document === "undefined") {
  return;
}

// --- Page ----------------------------------------------------------------------------------

const $ = (id) => document.getElementById(id);
const elements = {
  openBtn: $("calOpenBtn"), menuHint: $("calMenuHint"), dialog: $("calDialog"), closeBtn: $("calCloseBtn"),
  stored: $("calStored"), startBtn: $("calStartBtn"), cancelBtn: $("calCancelBtn"), progress: $("calProgress"),
  status: $("calStatus"), live: $("calLiveChart"), resultSection: $("calResultSection"), lin: $("calLinChart"),
  rows: $("calResultRows"), advice: $("calAdvice"), saveBtn: $("calSaveBtn"), discardBtn: $("calDiscardBtn"),
  longerBtn: $("calLongerBtn"), tooltip: $("calTooltip"), banner: $("calBanner"), bannerBtn: $("calBannerBtn"), decide: $("calDecide"), storedHead: $("calStoredHead")
};

const state = {
  partial: "",
  supported: null,       // null: not known yet
  stored: undefined,     // undefined: not known, null: none
  running: false,
  step: null,            // { step, steps, pwm, stepSeconds, secondsLeft, at (uptime) }
  startUptime: null,
  levels: [],
  samples: [],           // { u (uptime), ppb, pwm, sats }
  result: null,
  outcome: null,         // "saved" or "discarded" once the result is decided; it stays on show until the dialog is reopened
  before: undefined,     // the calibration stored before the decision, for the comparison
  error: null,
  uptime: null,
  infoTimer: null
};

function isConnected() {
  return window.gpsdoSerialIsConnected?.() === true;
}

function send(payload) {
  if (isConnected()) {
    window.gpsdoSerialWrite(command(payload));
  }
}

function setStatus(text, tone) {
  elements.status.textContent = text;
  elements.status.className = `result ${tone}`;
}

function formatGain(g) { return `${(g / 1e6).toFixed(5)} ppb/step`; }
function formatDate(d) {
  if (!d) return "unknown";
  const s = String(d).padStart(6, "0");
  return `20${s.slice(0, 2)}-${s.slice(2, 4)}-${s.slice(4, 6)}`;
}
function formatTime(seconds) {
  const s = Math.max(0, Math.round(seconds));
  return `${Math.floor(s / 60)}:${String(s % 60).padStart(2, "0")}`;
}

// --- Messages

function handleReply(body) {
  const f = body.split(",");
  switch (f[0]) {
    case "CALINFO":
      state.supported = true;
      clearTimeout(state.infoTimer);
      state.stored = f[1] === "NONE" ? null : {
        gain: +f[1], zero: +f[2], date: +f[3], delta: +f[4], resid: +f[5], checks: +f[6]
      };
      break;
    case "CALSTEP": {
      const step = { step: +f[1], steps: +f[2], pwm: +f[3], stepSeconds: +f[4], secondsLeft: +f[5], at: state.uptime };
      if (step.step === 1 || !state.running) {
        // A new run, or the cycle starting again (larger step size or drift): the levels so far no longer count
        if (!state.running) {
          state.samples = [];
          state.startUptime = null;
          state.outcome = null;
        }
        state.levels = [];
        state.result = null;
        state.error = null;
      }
      if (state.startUptime === null && state.uptime !== null) {
        state.startUptime = state.uptime - (step.steps * step.stepSeconds - step.secondsLeft);
      }
      state.running = true;
      state.step = step;
      break;
    }
    case "CALLVL": {
      const level = { step: +f[1], pwm: +f[2], mean: +f[3] / 100, unc: +f[4] / 100, satMin: +f[5], satMax: +f[6], t: +f[7] };
      state.levels = state.levels.filter((l) => l.step !== level.step);
      state.levels.push(level);
      state.levels.sort((a, b) => a.step - b.step);
      break;
    }
    case "CALRES":
      state.running = false;
      state.result = { gain: +f[1], zero: +f[2], drift: +f[3], resid: +f[4], checks: +f[5], gainUp: +f[6], gainDown: +f[7], gainUnc: +f[8] };
      break;
    case "CALERR":
      if (f[1] === "NONE") break;
      if (f[1] !== "BUSY") {
        state.running = false;
      }
      state.error = f[1];
      break;
    default:
      return;
  }
  render();
}

function handlePgdos(fields) {
  // $PGDOS,<state>,<uptime>,<sats>,<mean>,<inst>,<pwm>,<errors>[,<phase>,<tau>]
  const uptime = parseInt(fields[2], 16);
  state.uptime = uptime;
  const calibrating = fields[1][0] === "C";
  if (calibrating && !state.running && state.result === null && state.supported) {
    send("PGDOC,CAL,INFO");    // a run started elsewhere (the front panel): pick it up
  }
  if (state.running) {
    const inst = signed32(fields[5]);
    state.samples.push({
      u: uptime,
      ppb: inst === 0x7fffffff ? null : inst / 100,
      pwm: parseInt(fields[6], 16),
      sats: parseInt(fields[3], 16)
    });
    if (state.samples.length > 30000) state.samples.shift();
    scheduleRender();
  }
}

function receiveText(text) {
  state.partial += text;
  const lines = state.partial.split("\n");
  state.partial = lines.pop() || "";
  if (state.partial.length > 4096) {
    state.partial = state.partial.slice(-256);
  }
  for (const raw of lines) {
    const line = raw.trim();
    const i = line.search(/\$PGDO[US],/);
    if (i < 0) continue;
    const match = /^\$(PGDO[US],[^*]*)\*([0-9A-Fa-f]{2})$/.exec(line.slice(i));
    if (!match || nmeaChecksum(match[1]) !== parseInt(match[2], 16)) continue;
    if (match[1].startsWith("PGDOU,CAL")) {
      handleReply(match[1].slice(6));
    } else if (match[1].startsWith("PGDOS,")) {
      handlePgdos(match[1].split(","));
    }
  }
}

// --- Rendering

let renderPending = false;
function scheduleRender() {
  if (!renderPending) {
    renderPending = true;
    requestAnimationFrame(() => { renderPending = false; render(); });
  }
}

// Across the top of the page while the connected GPSDO has no calibration stored
function renderBanner() {
  elements.banner.hidden = !(isConnected() && state.supported === true && state.stored === null);
}

function render() {
  renderBanner();
  if (!elements.dialog.open) {
    updateButtons();
    return;
  }
  renderStored();
  renderProgress();
  drawLive();
  renderResult();
  updateButtons();
}

function renderStored() {
  const s = state.stored;
  if (state.supported === false) {
    elements.stored.textContent = "This firmware has no OCXO calibration. Update the firmware first.";
  } else if (s === undefined) {
    elements.stored.textContent = "Asking the GPSDO…";
  } else if (s === null) {
    elements.stored.textContent = "None. This GPSDO has not been calibrated.";
  } else {
    const quality = s.checks & 1 ? "noisy" : s.checks & 2 ? "bends" : "good";
    elements.stored.textContent = `Gain ${formatGain(s.gain)}, zero point ${s.zero}, measured ${formatDate(s.date)} with steps of ${s.delta}. Largest residual ${(s.resid / 100).toFixed(2)} ppb (${quality}).`;
  }
}

function renderProgress() {
  if (state.running && state.step) {
    const s = state.step;
    const elapsedInStep = state.uptime !== null && s.at !== null ? state.uptime - s.at : 0;
    const left = Math.max(0, s.secondsLeft - elapsedInStep);
    const total = s.steps * s.stepSeconds;
    elements.progress.value = Math.round(1000 * (1 - left / total));
    const noPps = state.samples.length && state.uptime - state.samples[state.samples.length - 1].u > 3;
    setStatus(`Step ${s.step} of ${s.steps} · PWM ${s.pwm} · ${formatTime(left)} left${noPps ? " · no GPS" : ""}`, "neutral");
  } else if (state.error) {
    const e = ERRORS[state.error] || [state.error, "", ""];
    setStatus(e[0], state.error === "CANCELLED" ? "neutral" : "fail");
  } else if (state.result && state.outcome) {
    elements.progress.value = 1000;
    setStatus(state.outcome === "saved" ? "Saved" : "Discarded", state.outcome === "saved" ? "pass" : "neutral");
  } else if (state.result) {
    elements.progress.value = 1000;
    setStatus("Finished: save or discard", "pass");
  } else {
    elements.progress.value = 0;
    setStatus("Idle", "neutral");
  }
}

// The calibration the result is compared with: the one stored before it was saved
function comparedStored() {
  return state.outcome ? state.before : state.stored;
}

function updateButtons() {
  const connected = isConnected();
  // A saved result keeps Start off until the dialog is reopened; a discarded one doesn't
  const blocking = state.result !== null && state.outcome !== "discarded";
  elements.startBtn.disabled = !connected || !state.supported || state.running || blocking;
  elements.cancelBtn.disabled = !connected || !state.running;
  const pending = state.result !== null && state.outcome === null;
  elements.saveBtn.disabled = !connected || !pending;
  elements.discardBtn.disabled = !connected || !pending;
}

function setupCanvas(canvas) {
  const rect = canvas.getBoundingClientRect();
  const dpr = window.devicePixelRatio || 1;
  const width = Math.max(320, Math.floor(rect.width * dpr));
  const height = Math.max(200, Math.floor(rect.height * dpr));
  if (canvas.width !== width || canvas.height !== height) {
    canvas.width = width;
    canvas.height = height;
  }
  const ctx = canvas.getContext("2d");
  ctx.fillStyle = COLORS.surface;
  ctx.fillRect(0, 0, width, height);
  ctx.font = `${12 * dpr}px system-ui, sans-serif`;
  return { ctx, width, height, dpr };
}

function niceTicks(min, max, count) {
  const span = max - min || 1;
  const raw = span / count;
  const mag = 10 ** Math.floor(Math.log10(raw));
  const step = [1, 2, 5, 10].map((m) => m * mag).find((s) => s >= raw);
  const ticks = [];
  for (let v = Math.ceil(min / step) * step; v <= max + 1e-9; v += step) ticks.push(+v.toFixed(10));
  return ticks;
}

// A panel: a y-scale over a band of the canvas, with recessive grid and labels
function panel(ctx, area, yMin, yMax, label, dpr, ticks = 4) {
  const y = (v) => area.top + (1 - (v - yMin) / (yMax - yMin)) * area.height;
  ctx.strokeStyle = COLORS.grid;
  ctx.lineWidth = 1 * dpr;
  ctx.fillStyle = COLORS.text;
  ctx.textAlign = "right";
  ctx.textBaseline = "middle";
  for (const v of niceTicks(yMin, yMax, ticks)) {
    ctx.beginPath();
    ctx.moveTo(area.left, y(v));
    ctx.lineTo(area.left + area.width, y(v));
    ctx.stroke();
    ctx.fillText(String(v), area.left - 6 * dpr, y(v));
  }
  ctx.save();
  ctx.translate(14 * dpr, area.top + area.height / 2);
  ctx.rotate(-Math.PI / 2);
  ctx.textAlign = "center";
  ctx.fillText(label, 0, 0);
  ctx.restore();
  return y;
}

function emptyChart(canvas, text) {
  const { ctx, width, height } = setupCanvas(canvas);
  ctx.fillStyle = COLORS.text;
  ctx.textAlign = "center";
  ctx.textBaseline = "middle";
  ctx.fillText(text, width / 2, height / 2);
}

let liveHover = null;    // { x (canvas px), t (s) } for the crosshair

function drawLive() {
  const canvas = elements.live;
  if (state.startUptime === null || state.samples.length === 0) {
    emptyChart(canvas, state.running ? "Waiting for data" : "The frequency, PWM and satellites appear here during a calibration");
    return;
  }
  const { ctx, width, height, dpr } = setupCanvas(canvas);
  const left = 64 * dpr, right = 16 * dpr;
  const plotW = width - left - right;
  // Three panels on one time axis; the bottom keeps room for the time labels
  const usable = height - (12 + 18 + 14 + 24) * dpr;
  const freqArea = { left, width: plotW, top: 12 * dpr, height: usable * 0.66 };
  const pwmArea = { left, width: plotW, top: freqArea.top + freqArea.height + 18 * dpr, height: usable * 0.19 };
  const satArea = { left, width: plotW, top: pwmArea.top + pwmArea.height + 14 * dpr, height: usable * 0.15 };

  const t0 = state.startUptime;
  const s = state.step;
  const tEnd = Math.max(s ? s.steps * s.stepSeconds : 1260, state.samples[state.samples.length - 1].u - t0);
  const x = (u) => left + ((u - t0) / tEnd) * plotW;

  // Frequency scale: the step means, with room for the per-second scatter
  const means = state.levels.map((l) => l.mean);
  const recent = state.samples.slice(-120).map((p) => p.ppb).filter((v) => v !== null);
  const recentMean = recent.length ? recent.reduce((a, b) => a + b, 0) / recent.length : 0;
  const centres = means.length ? means.concat([recentMean]) : [recentMean];
  const yMin = Math.min(...centres) - 20, yMax = Math.max(...centres) + 20;
  const yF = panel(ctx, freqArea, yMin, yMax, "ppb", dpr);

  // Settling minutes and step means with their uncertainty
  const stepSeconds = s ? s.stepSeconds : 180;
  const measured = stepSeconds - 60;
  for (const l of state.levels) {
    const a = t0 + l.t - measured / 2, b = t0 + l.t + measured / 2;
    ctx.fillStyle = COLORS.settle;
    ctx.fillRect(x(a - 60), freqArea.top, x(a) - x(a - 60), freqArea.height);
    ctx.fillStyle = COLORS.band;
    ctx.fillRect(x(a), yF(l.mean + l.unc), x(b) - x(a), Math.max(1, yF(l.mean - l.unc) - yF(l.mean + l.unc)));
  }
  if (state.running && s && s.at !== null) {
    ctx.fillStyle = COLORS.settle;
    ctx.fillRect(x(s.at), freqArea.top, x(s.at + 60) - x(s.at), freqArea.height);
  }
  // Per-second values: light dots, clipped to the panel
  ctx.save();
  ctx.beginPath();
  ctx.rect(freqArea.left, freqArea.top, freqArea.width, freqArea.height);
  ctx.clip();
  ctx.fillStyle = COLORS.dot;
  for (const p of state.samples) {
    if (p.ppb === null) continue;
    ctx.beginPath();
    ctx.arc(x(p.u), yF(p.ppb), 1.6 * dpr, 0, 2 * Math.PI);
    ctx.fill();
  }
  ctx.restore();
  ctx.strokeStyle = COLORS.mean;
  ctx.lineWidth = 3 * dpr;
  ctx.lineCap = "round";
  for (const l of state.levels) {
    ctx.strokeStyle = l.unc * 100 > NOISY_CPPB ? COLORS.noisy : COLORS.mean;
    ctx.beginPath();
    ctx.moveTo(x(t0 + l.t - measured / 2), yF(l.mean));
    ctx.lineTo(x(t0 + l.t + measured / 2), yF(l.mean));
    ctx.stroke();
  }

  // PWM staircase and satellites
  const pwms = state.samples.map((p) => p.pwm);
  const pMin = Math.min(...pwms), pMax = Math.max(...pwms);
  const yP = panel(ctx, pwmArea, pMin - (pMax - pMin) * 0.15 - 1, pMax + (pMax - pMin) * 0.15 + 1, "PWM", dpr, 2);
  const sats = state.samples.map((p) => p.sats);
  const yS = panel(ctx, satArea, Math.max(0, Math.min(...sats) - 1), Math.max(...sats) + 1, "sats", dpr, 2);
  for (const [area, y, key] of [[pwmArea, yP, "pwm"], [satArea, yS, "sats"]]) {
    ctx.strokeStyle = COLORS.strip;
    ctx.lineWidth = 2 * dpr;
    ctx.beginPath();
    state.samples.forEach((p, i) => {
      if (i === 0) ctx.moveTo(x(p.u), y(p[key]));
      else {
        ctx.lineTo(x(p.u), y(state.samples[i - 1][key]));
        ctx.lineTo(x(p.u), y(p[key]));
      }
    });
    ctx.stroke();
  }

  // Time axis
  ctx.fillStyle = COLORS.text;
  ctx.textAlign = "center";
  ctx.textBaseline = "top";
  for (const m of niceTicks(0, tEnd / 60, 7)) {
    ctx.fillText(`${m} min`, x(t0 + m * 60), satArea.top + satArea.height + 4 * dpr);
  }

  // Crosshair
  if (liveHover) {
    ctx.strokeStyle = COLORS.text;
    ctx.lineWidth = 1 * dpr;
    ctx.setLineDash([4 * dpr, 4 * dpr]);
    ctx.beginPath();
    ctx.moveTo(liveHover.x, freqArea.top);
    ctx.lineTo(liveHover.x, satArea.top + satArea.height);
    ctx.stroke();
    ctx.setLineDash([]);
  }
  drawLive.map = { x, t0, tEnd, left, plotW, dpr };
}

function drawLin() {
  const canvas = elements.lin;
  const fit = analyse(state.levels);
  if (!fit) {
    emptyChart(canvas, "Not enough levels");
    return;
  }
  const { ctx, width, height, dpr } = setupCanvas(canvas);
  const left = 64 * dpr, right = 16 * dpr;
  const plotW = width - left - right;
  const usable = height - (12 + 20 + 36) * dpr;
  const main = { left, width: plotW, top: 12 * dpr, height: usable * 0.74 };
  const resid = { left, width: plotW, top: main.top + main.height + 26 * dpr, height: usable * 0.26 - 6 * dpr };

  const xs = fit.points.map((p) => p.pwm);
  const span = Math.max(...xs) - Math.min(...xs);
  const xMin = Math.min(...xs) - span * 0.08, xMax = Math.max(...xs) + span * 0.08;
  const X = (pwm) => left + ((pwm - xMin) / (xMax - xMin)) * plotW;
  const ys = fit.points.flatMap((p) => [p.y - p.unc, p.y + p.unc]);
  const yLo = Math.min(...ys), yHi = Math.max(...ys), pad = (yHi - yLo) * 0.1 + 0.5;
  const Y = panel(ctx, main, yLo - pad, yHi + pad, "ppb", dpr, 5);
  const line = (pwm) => fit.a + fit.gain * (pwm - fit.p0);

  // Fitted line with its uncertainty band (widened 2x so it can be seen)
  ctx.fillStyle = COLORS.band;
  ctx.beginPath();
  for (let i = 0; i <= 40; i += 1) {
    const pwm = xMin + (xMax - xMin) * i / 40;
    const yv = line(pwm) + 2 * fit.lineUnc(pwm - fit.p0);
    i === 0 ? ctx.moveTo(X(pwm), Y(yv)) : ctx.lineTo(X(pwm), Y(yv));
  }
  for (let i = 40; i >= 0; i -= 1) {
    const pwm = xMin + (xMax - xMin) * i / 40;
    ctx.lineTo(X(pwm), Y(line(pwm) - 2 * fit.lineUnc(pwm - fit.p0)));
  }
  ctx.fill();
  ctx.save();
  ctx.beginPath();
  ctx.rect(main.left, main.top, main.width, main.height);
  ctx.clip();
  // Stored calibration
  const stored = comparedStored();
  if (stored) {
    const g = stored.gain / 1e6;
    ctx.strokeStyle = COLORS.stored;
    ctx.lineWidth = 2 * dpr;
    ctx.setLineDash([6 * dpr, 5 * dpr]);
    ctx.beginPath();
    ctx.moveTo(X(xMin), Y(g * (xMin - stored.zero)));
    ctx.lineTo(X(xMax), Y(g * (xMax - stored.zero)));
    ctx.stroke();
    ctx.setLineDash([]);
  }
  ctx.strokeStyle = COLORS.mean;
  ctx.lineWidth = 2 * dpr;
  ctx.beginPath();
  ctx.moveTo(X(xMin), Y(line(xMin)));
  ctx.lineTo(X(xMax), Y(line(xMax)));
  ctx.stroke();
  ctx.restore();

  // Points with error bars (P0 is measured three times: drawn side by side)
  const drawPoint = (px, py, unc, color) => {
    ctx.strokeStyle = color;
    ctx.lineWidth = 2 * dpr;
    ctx.beginPath();
    ctx.moveTo(px, Y(py - unc));
    ctx.lineTo(px, Y(py + unc));
    ctx.moveTo(px - 4 * dpr, Y(py - unc));
    ctx.lineTo(px + 4 * dpr, Y(py - unc));
    ctx.moveTo(px - 4 * dpr, Y(py + unc));
    ctx.lineTo(px + 4 * dpr, Y(py + unc));
    ctx.stroke();
    ctx.fillStyle = color;
    ctx.strokeStyle = COLORS.surface;
    ctx.beginPath();
    ctx.arc(px, Y(py), 5 * dpr, 0, 2 * Math.PI);
    ctx.fill();
    ctx.stroke();
  };
  const offset = (p) => (p.x === 0 ? ([1, 4, 7].indexOf(p.step) - 1) * 10 * dpr : 0);
  drawLin.hits = [];
  fit.points.forEach((p, i) => {
    const color = p.unc * 100 > NOISY_CPPB ? COLORS.noisy : COLORS.mean;
    const px = X(p.pwm) + offset(p);
    drawPoint(px, p.y, p.unc, color);
    drawLin.hits.push({ px, py: Y(p.y), p, r: fit.residuals[i] });
  });
  // Direct labels on the line ends
  ctx.fillStyle = COLORS.ink;
  ctx.textAlign = "left";
  ctx.textBaseline = "bottom";
  ctx.fillText(`fit: ${fit.gain.toFixed(5)} ppb/step`, left + 6 * dpr, main.top + 16 * dpr);
  if (stored) {
    ctx.fillStyle = COLORS.text;
    ctx.fillText(`${state.outcome === "saved" ? "previous" : "stored"}: ${(stored.gain / 1e6).toFixed(5)} ppb/step`, left + 6 * dpr, main.top + 32 * dpr);
  }

  // Residuals, magnified, against the band the noise explains
  const rMax = Math.max(fit.noise, ...fit.residuals.map((r, i) => Math.abs(r) + fit.points[i].unc)) * 1.2;
  const YR = panel(ctx, resid, -rMax, rMax, "ppb", dpr, 4);
  ctx.fillStyle = COLORS.ink;
  ctx.textAlign = "left";
  ctx.textBaseline = "top";
  ctx.fillText("Residuals: distance from the fitted line, magnified", left + 6 * dpr, resid.top - 16 * dpr);
  ctx.fillStyle = COLORS.zeroBand;
  ctx.fillRect(left, YR(fit.noise), plotW, YR(-fit.noise) - YR(fit.noise));
  fit.points.forEach((p, i) => {
    const color = p.unc * 100 > NOISY_CPPB ? COLORS.noisy : COLORS.mean;
    const px = X(p.pwm) + offset(p);
    const r = fit.residuals[i];
    ctx.strokeStyle = color;
    ctx.lineWidth = 2 * dpr;
    ctx.beginPath();
    ctx.moveTo(px, YR(r - p.unc));
    ctx.lineTo(px, YR(r + p.unc));
    ctx.stroke();
    ctx.fillStyle = color;
    ctx.beginPath();
    ctx.arc(px, YR(r), 4 * dpr, 0, 2 * Math.PI);
    ctx.fill();
  });
  // PWM axis
  ctx.fillStyle = COLORS.text;
  ctx.textAlign = "center";
  ctx.textBaseline = "top";
  for (const v of niceTicks(xMin, xMax, 6)) {
    ctx.fillText(String(v), X(v), resid.top + resid.height + 4 * dpr);
  }
  ctx.textAlign = "right";
  ctx.fillText("PWM", left + plotW, resid.top + resid.height + 18 * dpr);
}

function renderResult() {
  const r = state.result;
  const showError = !state.running && state.error && state.error !== "BUSY" && state.error !== "CANCELLED";
  elements.resultSection.hidden = !r && !showError;
  if (showError && !r) {
    const e = ERRORS[state.error] || [state.error, "", ""];
    elements.rows.innerHTML = "";
    elements.advice.innerHTML = "";
    elements.advice.append(adviceBox({ tone: "bad", title: e[0], text: e[1], action: `${e[2]} The stored calibration is unchanged.` }));
    if (state.levels.length >= 7) drawLin(); else emptyChart(elements.lin, "Not enough levels for a fit");
    elements.longerBtn.hidden = true;
    return;
  }
  if (!r) return;
  drawLin();
  const fit = analyse(state.levels);
  const s = comparedStored();
  elements.storedHead.textContent = state.outcome === "saved" ? "Previous" : "Stored";
  const rows = [
    ["Gain (ppb per PWM step)", s ? (s.gain / 1e6).toFixed(5) : "–", `${(r.gain / 1e6).toFixed(5)} ± ${(r.gainUnc / 1e6).toFixed(5)} (${pct(r)})`, s ? `${(((r.gain - s.gain) / s.gain) * 100).toFixed(1)}%` : ""],
    ["Zero point (PWM)", s ? String(s.zero) : "–", `${r.zero} ± ${fit ? Math.round(fit.zeroUnc) : "?"}`, s ? `${r.zero - s.zero > 0 ? "+" : ""}${r.zero - s.zero}` : ""],
    ["Drift during the run", "", `${(r.drift / 100).toFixed(2)} ppb`, ""],
    ["Largest residual", s ? `${(s.resid / 100).toFixed(2)} ppb` : "–", `${(r.resid / 100).toFixed(2)} ppb`, ""]
  ];
  elements.rows.innerHTML = "";
  for (const row of rows) {
    const tr = document.createElement("tr");
    for (const cell of row) {
      const td = document.createElement("td");
      td.textContent = cell;
      tr.append(td);
    }
    elements.rows.append(tr);
  }
  const { advice, longer } = advise(r, state.levels, s);
  elements.advice.innerHTML = "";
  if (state.outcome) {
    elements.advice.append(adviceBox(state.outcome === "saved"
      ? { tone: "good", title: "Saved", text: `The GPSDO now uses gain ${(r.gain / 1e6).toFixed(5)} ppb/step and zero point ${r.zero}.`, action: "To calibrate again, close this dialog and open it again." }
      : { tone: "neutral", title: "Discarded", text: "The stored calibration is unchanged.", action: "To calibrate again, click Start." }));
  } else {
    for (const a of advice) elements.advice.append(adviceBox(a));
  }
  elements.decide.hidden = state.outcome !== null;
  elements.longerBtn.hidden = !longer;
}

function adviceBox(a) {
  const div = document.createElement("div");
  div.className = `advice ${a.tone}`;
  const title = document.createElement("strong");
  title.textContent = a.title;
  const text = document.createElement("p");
  text.textContent = a.text;
  const action = document.createElement("p");
  action.textContent = a.action;
  div.append(title, text, action);
  return div;
}

// --- Hover

function showTooltip(event, text) {
  elements.tooltip.textContent = text;
  elements.tooltip.hidden = false;
  elements.tooltip.style.left = `${event.clientX + 14}px`;
  elements.tooltip.style.top = `${event.clientY + 14}px`;
}

elements.live.addEventListener("mousemove", (event) => {
  const map = drawLive.map;
  if (!map || state.samples.length === 0) return;
  const rect = elements.live.getBoundingClientRect();
  const px = (event.clientX - rect.left) * map.dpr;
  const u = map.t0 + ((px - map.left) / map.plotW) * map.tEnd;
  let best = state.samples[0];
  for (const p of state.samples) if (Math.abs(p.u - u) < Math.abs(best.u - u)) best = p;
  liveHover = { x: map.x(best.u) };
  drawLive();
  const level = state.levels.find((l) => Math.abs(map.t0 + l.t - best.u) <= (state.step ? state.step.stepSeconds : 180) / 2);
  showTooltip(event, `${formatTime(best.u - map.t0)} into the run\nfrequency ${best.ppb === null ? "–" : best.ppb.toFixed(2)} ppb\nPWM ${best.pwm} · ${best.sats} satellites` +
    (level ? `\nstep ${level.step} mean ${level.mean.toFixed(2)} ± ${level.unc.toFixed(2)} ppb` : ""));
});
elements.live.addEventListener("mouseleave", () => {
  liveHover = null;
  elements.tooltip.hidden = true;
  drawLive();
});
elements.lin.addEventListener("mousemove", (event) => {
  const hits = drawLin.hits || [];
  const rect = elements.lin.getBoundingClientRect();
  const dpr = window.devicePixelRatio || 1;
  const px = (event.clientX - rect.left) * dpr, py = (event.clientY - rect.top) * dpr;
  const hit = hits.find((h) => Math.hypot(h.px - px, h.py - py) < 14 * dpr);
  if (!hit) {
    elements.tooltip.hidden = true;
    return;
  }
  const p = hit.p;
  showTooltip(event, `step ${p.step}: PWM ${p.pwm}\n${p.y.toFixed(2)} ± ${p.unc.toFixed(2)} ppb (drift removed)\nresidual ${hit.r.toFixed(2)} ppb\n${p.satMin}–${p.satMax} satellites${p.unc * 100 > NOISY_CPPB ? "\nerror bar over 1 ppb" : ""}`);
});
elements.lin.addEventListener("mouseleave", () => { elements.tooltip.hidden = true; });

// --- Controls

elements.startBtn.addEventListener("click", () => {
  state.error = null;
  send("PGDOC,CAL,START");
});
elements.longerBtn.addEventListener("click", () => {
  send("PGDOC,CAL,DISCARD");
  state.result = null;
  state.error = null;
  setTimeout(() => send(`PGDOC,CAL,START,${LONG_STEP_SECONDS}`), 300);
});
elements.cancelBtn.addEventListener("click", () => send("PGDOC,CAL,CANCEL"));
// The result stays on show, marked saved or discarded, until the dialog is reopened or a new run starts
function decide(outcome) {
  send(`PGDOC,CAL,${outcome === "saved" ? "SAVE" : "DISCARD"}`);
  state.before = state.stored;
  state.outcome = outcome;
  render();
}
elements.saveBtn.addEventListener("click", () => decide("saved"));
elements.discardBtn.addEventListener("click", () => decide("discarded"));

function askInfo() {
  send("PGDOC,CAL,INFO");
  clearTimeout(state.infoTimer);
  state.infoTimer = setTimeout(() => {
    if (state.supported !== true) {
      state.supported = false;
      render();
    }
  }, INFO_TIMEOUT_MS);
}

elements.openBtn.addEventListener("click", () => {
  if (state.outcome && !state.running) {
    // A decided result was on show: open ready for a new run
    state.result = null;
    state.outcome = null;
    state.levels = [];
    state.samples = [];
    state.startUptime = null;
    state.step = null;
  }
  if (!elements.dialog.open) {
    elements.dialog.showModal();
  }
  askInfo();
  render();
});
elements.closeBtn.addEventListener("click", () => elements.dialog.close());
elements.bannerBtn.addEventListener("click", () => elements.openBtn.click());
elements.dialog.addEventListener("close", () => { elements.tooltip.hidden = true; });
window.addEventListener("resize", () => { if (elements.dialog.open) render(); });
setInterval(() => { if (elements.dialog.open && state.running) renderProgress(); }, 1000);

function connectionChanged(connected) {
  elements.openBtn.disabled = !connected;
  elements.menuHint.hidden = connected;
  elements.menuHint.textContent = connected ? "" : "Connect a GPSDO first";
  if (connected) {
    state.supported = null;
    state.stored = undefined;
    setTimeout(askInfo, 600);   // after the port settles, and after the firmware page's query
  } else {
    state.running = false;
  }
  render();
}

window.calibrationReceiveText = receiveText;
window.calibrationSetConnectionStatus = connectionChanged;
connectionChanged(false);
})();
