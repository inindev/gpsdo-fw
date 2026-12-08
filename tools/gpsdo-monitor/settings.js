// Settings dialog: the front panel's settings, read with $PGDOC,GET and changed with
// $PGDOC,SET and $PGDOC,SAVE (src/settings.c, doc/NMEA-0183-extention-PGDOx.md).
(function () {
const REPLY_TIMEOUT_MS = 1500;
const BAUDS = [9600, 19200, 38400, 57600, 115200, 230400, 460800, 921600];
const ATGM336H = 0;
const ININDEV = 4;
const ALGO_FACTOR = {       // [min, max, step, default] as the firmware allows
  3: [10, 600, 10, 300],    // Eric-H+
  4: [100, 4000, 100, 300]  // inindev: time constant in seconds
};

const options = (pairs) => pairs.map(([value, text]) => ({ value, text }));
const offsets = [];
for (let h = -14; h <= 14; h += 1) offsets.push([h, h === 0 ? "UTC" : `UTC${h > 0 ? "+" : "−"}${Math.abs(h)} h`]);

// Each field: name (as in the firmware), label, kind, and its range or options. scale divides
// the firmware value for display (ppb/100 shown as ppb).
const GROUPS = [
  { title: "Display", fields: [
    { name: "contrast", label: "Contrast", kind: "number", min: 0, max: 100, step: 1, unit: "%" },
    { name: "boot", label: "Screen at start", kind: "select",
      options: options([[0, "Main"], [1, "Date"], [2, "Date and time"], [3, "Trend"]]),
      help: () => (state.autoSave ? "The AutoSave firmware also changes this to the last of these screens shown for a while." : "") },
    { name: "datefmt", label: "Date format", kind: "select",
      options: options([[0, "dd/mm/yy"], [1, "mm/dd/yy"], [2, "yy/mm/dd"], [3, "dd.mm.yy"], [4, "yy-mm-dd"]]) },
    { name: "utcoff", label: "Time zone", kind: "select", options: options(offsets),
      help: () => "Hours added to the GPS time (UTC) on the display. Daylight saving time is not followed." },
    { name: "trendav", label: "Trend: automatic vertical scale", kind: "toggle" },
    { name: "trendv", label: "Trend: vertical scale", kind: "number", scale: 100, min: 0.7, max: 1000, step: 0.1, unit: "ppb",
      disabled: (v) => v.trendav === 1, help: () => "The largest value on the graph. The GPSDO rounds it like the front panel does." },
    { name: "trendah", label: "Trend: automatic time scale", kind: "toggle" },
    { name: "trendh", label: "Trend: time scale", kind: "select",
      options: options([1, 2, 4, 8, 16, 32, 64].map((n) => [n, `${n} s per column`])), disabled: (v) => v.trendah === 1 }
  ] },
  { title: "Frequency correction", fields: [
    { name: "algo", label: "Algorithm", kind: "select",
      options: options([[ININDEV, "inindev (default)"], [3, "Eric-H+"]]),
      help: (v) => (v.algo === ININDEV
        ? "Locks the OCXO's phase to the GPS with a PI loop set from the calibrated gain. Changing the algorithm sets its default factor."
        : "Steers the frequency from its 128-second mean. Changing the algorithm sets its default factor.") },
    { name: "factor", label: (v) => (v.algo === ININDEV ? "Time constant" : "Correction factor"), kind: "number",
      unit: (v) => (v.algo === ININDEV ? "s" : ""),
      range: (v) => ALGO_FACTOR[v.algo] || ALGO_FACTOR[ININDEV],
      help: (v) => (v.algo === ININDEV
        ? "How slowly the loop follows the GPS. Longer averages out more GPS noise, shorter follows the OCXO's own wander more closely. Default 300 s."
        : "Higher values correct more slowly. Default 300.") },
    { name: "warmup", label: "Warm-up time", kind: "number", min: 0, max: 1000, step: 1, unit: "s",
      help: () => "Time after power-on before the correction starts." },
    { name: "lock", label: "Lock threshold", kind: "number", scale: 100, min: 0, max: 10, step: 0.05, unit: "ppb",
      help: () => "The GPSDO is locked while the 128-second mean is within ± this value." },
    { name: "pwmsave", label: "Store the PWM when first locked", kind: "toggle",
      help: () => "Used as the starting PWM at the next power-on." }
  ] },
  { title: "PPS output", fields: [
    { name: "ppssync", label: "Resync when it drifts", kind: "toggle",
      help: () => "Resyncs the PPS output to the GPS PPS when they differ by more than the threshold for longer than the delay." },
    { name: "ppsdelay", label: "Resync delay", kind: "number", min: 1, max: 3600, step: 1, unit: "s", disabled: (v) => v.ppssync === 0 },
    { name: "ppsthr", label: "Resync threshold", kind: "number", min: 100, max: 1000000, step: 100, unit: "cycles",
      disabled: (v) => v.ppssync === 0, help: (v) => `One cycle is 100 ns: ${formatCycles(v.ppsthr)}.` },
    { name: "ppsauto", label: "Resync when first locked", kind: "toggle" }
  ] },
  { title: "GPS module", fields: [
    { name: "gpsmodel", label: "Model", kind: "select",
      options: options([[0, "ATGM336H"], [1, "NEO-6M"], [2, "NEO-M9N"], [3, "Auto"]]),
      help: () => "The GPSDO detects the module at start and sets this itself. Set it only if the detection is wrong." },
    { name: "gpsbaud", label: "Baud rate", kind: "select",
      options: () => options(BAUDS.filter((b) => state.form.gpsmodel !== ATGM336H || b <= 115200).map((b) => [b, String(b)])),
      warn: () => "Leave this at 9600 unless you have a reason. The ATGM336H keeps a new rate only while its small backup battery lasts, 10 to 20 minutes without power, then goes back to 9600 and the GPSDO hears nothing from it until this is set to 9600 again." }
  ] },
  { title: "PC port", fields: [
    { name: "commbaud", label: "Baud rate", kind: "select", options: options(BAUDS.map((b) => [b, String(b)])),
      warn: () => "The port changes speed after the settings are saved, and this page reconnects at the new rate by itself. Your USB serial adapter must support it, and it should be higher than the GPS module's rate." },
    { name: "pgdox", label: "Send the $PGDOS status line every second", kind: "toggle",
      help: () => "The $PGDOx item in the GPS menu. Answers to commands are always sent.",
      warn: (v) => (v.pgdox === 0 ? "Without it the Monitor tab shows nothing and the calibration's live chart stays empty. Settings still work, so you can turn it on again here." : "") }
  ] }
];

const FIELDS = GROUPS.flatMap((g) => g.fields);
// SET order: the algorithm before its factor, the PC port's rate last
const ORDER = FIELDS.map((f) => f.name).filter((n) => n !== "factor" && n !== "commbaud");
ORDER.splice(ORDER.indexOf("algo") + 1, 0, "factor");
ORDER.push("commbaud");

const $ = (id) => document.getElementById(id);
const elements = {
  openBtn: $("settingsOpenBtn"), menuHint: $("settingsMenuHint"), dialog: $("settingsDialog"), closeBtn: $("settingsCloseBtn"),
  form: $("settingsForm"), status: $("settingsStatus"), applyBtn: $("settingsApplyBtn"), revertBtn: $("settingsRevertBtn")
};

const state = {
  partial: "",
  device: null,         // values from the GPSDO, null until read
  incoming: {},         // values arriving before SETEND
  form: {},             // values in the form
  autoSave: false,
  busy: false,
  waiter: null,         // { match(body), resolve, timer }
  getTimer: null
};

function formatCycles(cycles) {
  const ns = cycles * 100;
  return ns >= 1e6 ? `${(ns / 1e6).toFixed(ns % 1e6 ? 1 : 0)} ms` : `${(ns / 1e3).toFixed(ns % 1e3 ? 1 : 0)} µs`;
}

function nmeaChecksum(payload) {
  let value = 0;
  for (let i = 0; i < payload.length; i += 1) value ^= payload.charCodeAt(i);
  return value;
}

function command(payload) {
  return `$${payload}*${nmeaChecksum(payload).toString(16).toUpperCase().padStart(2, "0")}\r\n`;
}

function isConnected() {
  return window.gpsdoSerialIsConnected?.() === true;
}

function send(payload) {
  if (isConnected()) window.gpsdoSerialWrite(command(payload));
}

function setStatus(text, tone) {
  elements.status.textContent = text;
  elements.status.className = `result ${tone}`;
}

// --- Answers

function handleReply(f) {
  switch (f[0]) {
    case "SET":
      if (!state.waiter) state.incoming[f[1]] = Number(f[2]);
      break;
    case "SETEND":
      clearTimeout(state.getTimer);
      state.autoSave = f[1] === "1";
      state.device = { ...state.incoming };
      state.incoming = {};
      state.form = { ...state.device };
      if (elements.status.textContent === "Reading") setStatus("Read from the GPSDO", "neutral");
      buildForm();
      break;
    default:
      break;
  }
  if (state.waiter && state.waiter.match(f)) {
    const w = state.waiter;
    state.waiter = null;
    clearTimeout(w.timer);
    w.resolve(f);
  }
}

function receiveText(text) {
  state.partial += text;
  const lines = state.partial.split("\n");
  state.partial = lines.pop() || "";
  if (state.partial.length > 4096) state.partial = state.partial.slice(-256);
  for (const raw of lines) {
    const line = raw.trim();
    const i = line.indexOf("$PGDOU,");
    if (i < 0) continue;
    const match = /^\$(PGDOU,[^*]*)\*([0-9A-Fa-f]{2})$/.exec(line.slice(i));
    if (!match || nmeaChecksum(match[1]) !== parseInt(match[2], 16)) continue;
    const f = match[1].split(",").slice(1);
    if (["SET", "SETEND", "SETERR", "SAVED", "SAVEERR"].includes(f[0])) handleReply(f);
  }
}

// Sends a command and waits for the answer that match() accepts; null after the timeout
function ask(payload, match) {
  return new Promise((resolve) => {
    state.waiter = {
      match, resolve,
      timer: setTimeout(() => { state.waiter = null; resolve(null); }, REPLY_TIMEOUT_MS)
    };
    send(payload);
  });
}

function readSettings() {
  state.incoming = {};
  clearTimeout(state.getTimer);
  send("PGDOC,GET");
  state.getTimer = setTimeout(() => {
    if (state.device === null) {
      setStatus("No answer", "fail");
      elements.form.replaceChildren(note("This firmware can't change its settings over the PC port, or the GPSDO didn't answer. Update the firmware, or try again."));
      updateButtons();
    }
  }, REPLY_TIMEOUT_MS);
}

// --- Form

function note(text, className = "muted") {
  const p = document.createElement("p");
  p.className = className;
  p.textContent = text;
  return p;
}

function fieldOptions(field) {
  return typeof field.options === "function" ? field.options() : field.options;
}

function fieldRange(field) {
  if (field.range) {
    const [min, max, step] = field.range(state.form);
    return { min, max, step };
  }
  return { min: field.min, max: field.max, step: field.step };
}

function changed() {
  if (!state.device) return [];
  return ORDER.filter((n) => state.form[n] !== undefined && state.form[n] !== state.device[n]);
}

function buildForm() {
  if (!state.device) return;
  const v = state.form;
  const root = document.createDocumentFragment();
  for (const group of GROUPS) {
    const section = document.createElement("section");
    section.className = "settings-group";
    const heading = document.createElement("h3");
    heading.textContent = group.title;
    section.append(heading);
    for (const field of group.fields) {
      if (v[field.name] === undefined) continue;   // a setting this firmware doesn't have
      section.append(buildField(field));
    }
    root.append(section);
  }
  elements.form.replaceChildren(root);
  updateButtons();
}

function buildField(field) {
  const v = state.form;
  const row = document.createElement("div");
  row.className = "settings-row";
  if (v[field.name] !== state.device[field.name]) row.classList.add("changed");
  const id = `setting-${field.name}`;
  const label = document.createElement("label");
  label.htmlFor = id;
  label.textContent = typeof field.label === "function" ? field.label(v) : field.label;
  let input;
  const disabled = state.busy || (field.disabled ? field.disabled(v) : false);

  if (field.kind === "toggle") {
    input = document.createElement("input");
    input.type = "checkbox";
    input.checked = v[field.name] === 1;
    input.addEventListener("change", () => update(field, input.checked ? 1 : 0));
    row.classList.add("toggle");
    row.append(input, label);
  } else if (field.kind === "select") {
    input = document.createElement("select");
    let found = false;
    for (const o of fieldOptions(field)) {
      const option = document.createElement("option");
      option.value = String(o.value);
      option.textContent = o.text;
      if (o.value === v[field.name]) { option.selected = true; found = true; }
      input.append(option);
    }
    if (!found) {   // a value from the GPSDO that isn't in the list
      const option = document.createElement("option");
      option.value = String(v[field.name]);
      option.textContent = String(v[field.name]);
      option.selected = true;
      input.prepend(option);
    }
    input.addEventListener("change", () => update(field, Number(input.value)));
    row.append(label, input);
  } else {
    const scale = field.scale || 1;
    const { min, max, step } = fieldRange(field);
    input = document.createElement("input");
    input.type = "number";
    input.min = String(min);
    input.max = String(max);
    input.step = String(step);
    input.value = String(+(v[field.name] / scale).toFixed(4));
    input.addEventListener("change", () => {
      let value = Number(input.value);
      if (!Number.isFinite(value) || input.value === "") value = v[field.name] / scale;
      value = Math.min(max, Math.max(min, Math.round(value / step) * step));
      update(field, Math.round(value * scale));
    });
    const wrap = document.createElement("span");
    wrap.className = "settings-input";
    wrap.append(input);
    const unitText = typeof field.unit === "function" ? field.unit(v) : field.unit;
    if (unitText) {
      const unit = document.createElement("span");
      unit.className = "muted";
      unit.textContent = unitText;
      wrap.append(unit);
    }
    row.append(label, wrap);
  }
  input.id = id;
  input.disabled = disabled;

  const help = field.help ? field.help(v) : "";
  const warn = field.warn && v[field.name] !== state.device[field.name] ? field.warn(v) : "";
  if (help) row.append(note(help, "muted settings-help"));
  if (warn) row.append(note(warn, "settings-warn"));
  return row;
}

function update(field, value) {
  state.form[field.name] = value;
  if (field.name === "algo") {
    // The GPSDO sets the new algorithm's default factor; show it
    state.form.factor = value === state.device.algo ? state.device.factor : ALGO_FACTOR[value][3];
  }
  if (field.name === "gpsmodel" && value === ATGM336H && state.form.gpsbaud > 115200) {
    state.form.gpsbaud = 115200;
  }
  buildForm();
  const n = changed().length;
  setStatus(n ? `${n} change${n > 1 ? "s" : ""} not applied` : "Read from the GPSDO", n ? "warn" : "neutral");
}

function updateButtons() {
  const connected = isConnected();
  const n = changed().length;
  elements.openBtn.disabled = !connected;
  elements.applyBtn.disabled = !connected || state.busy || n === 0;
  elements.revertBtn.disabled = state.busy || n === 0;
}

// --- Apply

function fieldLabel(name) {
  const field = FIELDS.find((f) => f.name === name);
  return typeof field.label === "function" ? field.label(state.form) : field.label;
}

async function apply() {
  const names = changed();
  if (names.length === 0) return;
  state.busy = true;
  buildForm();
  const failed = [];
  for (const name of names) {
    // The factor goes with the algorithm: the GPSDO already set the default when it changed
    if (name === "factor" && names.includes("algo") && state.form.factor === ALGO_FACTOR[state.form.algo][3]) continue;
    setStatus(`Setting ${fieldLabel(name).toLowerCase()}…`, "neutral");
    const answer = await ask(`PGDOC,SET,${name},${state.form[name]}`, (f) => (f[0] === "SET" || f[0] === "SETERR") && f[1] === name);
    if (!answer || answer[0] === "SETERR") failed.push(name);
  }
  setStatus("Saving…", "neutral");
  const saved = await ask("PGDOC,SAVE", (f) => f[0] === "SAVED" || f[0] === "SAVEERR");
  const newBaud = names.includes("commbaud") && !failed.includes("commbaud") && saved && saved[0] === "SAVED" ? state.form.commbaud : null;
  if (newBaud) {
    setStatus(`Reconnecting at ${newBaud}…`, "neutral");
    await new Promise((r) => setTimeout(r, 200));
    try {
      await window.gpsdoSerialReopen(newBaud);
    } catch (error) {
      state.busy = false;
      setStatus(`Couldn't reopen the port at ${newBaud}`, "fail");
      return;
    }
  }
  state.busy = false;
  state.device = null;
  readSettings();
  await new Promise((r) => setTimeout(r, 400));
  const labels = failed.map(fieldLabel);
  if (!saved || saved[0] !== "SAVED") {
    setStatus(saved ? "Applied, but writing to flash failed" : "No answer to the save", "fail");
  } else if (failed.length) {
    setStatus(`Saved, except: ${labels.join(", ")}`, "fail");
  } else {
    setStatus("Applied and saved", "pass");
  }
}

// --- Controls

elements.applyBtn.addEventListener("click", apply);
elements.revertBtn.addEventListener("click", () => {
  state.form = { ...state.device };
  buildForm();
  setStatus("Read from the GPSDO", "neutral");
});
elements.openBtn.addEventListener("click", () => {
  if (!elements.dialog.open) elements.dialog.showModal();
  state.device = null;
  state.form = {};
  elements.form.replaceChildren(note("Asking the GPSDO…"));
  setStatus("Reading", "neutral");
  updateButtons();
  readSettings();
});
elements.closeBtn.addEventListener("click", () => elements.dialog.close());
elements.dialog.addEventListener("cancel", (event) => { if (state.busy) event.preventDefault(); });

function connectionChanged(connected) {
  elements.menuHint.hidden = connected;
  elements.menuHint.textContent = connected ? "" : "Connect a GPSDO first";
  updateButtons();
}

window.settingsReceiveText = receiveText;
window.settingsSetConnectionStatus = connectionChanged;
connectionChanged(false);
})();
