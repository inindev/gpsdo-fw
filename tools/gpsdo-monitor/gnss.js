(function () {
// GNSS tab: decodes the receiver's NMEA sentences (GGA, GSA, GSV, RMC, ZDA, TXT) that the
// GPSDO passes through to the PC port, and shows fix, sky plot, signal strength, position
// and position stability. Lines arrive here from app.js after their checksum was verified.

const RENDER_INTERVAL_MS = 500;
const SAT_STALE_MS = 5000;        // drop satellites not reported in GSV for this long
const FIX_STALE_MS = 3000;        // fix data older than this is shown as stale
const GN_GSA_BURST_MS = 300;      // GN GSA sentences without system ID closer than this belong to one epoch
const MAX_POSITIONS = 7200;       // 2 h of 1 Hz fixes
const SNR_MAX = 55;
const EARTH_RADIUS_M = 6371008.8;
const HIDE_KEY = "gnssHidePosition";

// Constellation colors avoid the page's status colors (red, amber, green) and its teal accent;
// all are dark enough for white satellite numbers inside the sky plot markers
const SYSTEMS = {
  GPS:     { label: "GPS",     color: "#2563eb" },
  SBAS:    { label: "SBAS",    color: "#64748b" },
  GLONASS: { label: "GLONASS", color: "#7c3aed" },
  Galileo: { label: "Galileo", color: "#be185d" },
  BeiDou:  { label: "BeiDou",  color: "#c2410c" },
  QZSS:    { label: "QZSS",    color: "#0e7490" },
  NavIC:   { label: "NavIC",   color: "#4d7c0f" },
  Other:   { label: "Other",   color: "#94a3b8" }
};
const SYSTEM_ORDER = ["GPS", "SBAS", "GLONASS", "Galileo", "BeiDou", "QZSS", "NavIC", "Other"];

const TALKER_SYSTEMS = { GP: "GPS", GL: "GLONASS", GA: "Galileo", GB: "BeiDou", BD: "BeiDou", GQ: "QZSS", QZ: "QZSS", GI: "NavIC" };
const GSA_SYSTEM_IDS = { 1: "GPS", 2: "GLONASS", 3: "Galileo", 4: "BeiDou", 5: "QZSS", 6: "NavIC" };
const GGA_QUALITY = { 0: "No fix", 1: "GPS fix", 2: "DGPS fix", 3: "PPS fix", 4: "RTK fixed", 5: "RTK float", 6: "Estimated", 7: "Manual", 8: "Simulation" };

const $ = (id) => document.getElementById(id);
const elements = {
  hideToggle: $("gnssHideToggle"),
  clearBtn: $("gnssClearBtn"),
  fixStatus: $("gnssFixStatus"),
  satsValue: $("gnssSatsValue"),
  hdopValue: $("gnssHdopValue"),
  pvdopValue: $("gnssPvdopValue"),
  timeValue: $("gnssTimeValue"),
  dateValue: $("gnssDateValue"),
  antennaStatus: $("gnssAntennaStatus"),
  ageValue: $("gnssAgeValue"),
  skyPlot: $("gnssSkyPlot"),
  skyNote: $("gnssSkyNote"),
  snrChart: $("gnssSnrChart"),
  legend: $("gnssLegend"),
  latValue: $("gnssLatValue"),
  lonValue: $("gnssLonValue"),
  latDmsValue: $("gnssLatDmsValue"),
  lonDmsValue: $("gnssLonDmsValue"),
  altValue: $("gnssAltValue"),
  sepValue: $("gnssSepValue"),
  locatorValue: $("gnssLocatorValue"),
  osmLink: $("gnssOsmLink"),
  appleLink: $("gnssAppleLink"),
  windowSelect: $("gnssWindowSelect"),
  scatter: $("gnssScatter"),
  statSamples: $("gnssStatSamples"),
  statEast: $("gnssStatEast"),
  statNorth: $("gnssStatNorth"),
  statHrms: $("gnssStatHrms"),
  stat2drms: $("gnssStat2drms"),
  statAlt: $("gnssStatAlt")
};

const state = makeState();
let renderTimer = null;

function makeState() {
  return {
    fix: null,            // latest GGA: { time, lat, lon, quality, used, hdop, alt, sep, at }
    gsa: null,            // latest DOP / fix type: { mode, fixType, pdop, hdop, vdop, at }
    usedSets: new Map(),  // system key -> { ids: Set("System:prn"), at }
    lastGnGsaAt: 0,
    gsvPending: new Map(),
    gsvSets: new Map(),   // talker:signal -> { sats: [...], at }
    date: null,           // { day, month, year }
    utcTime: null,
    rmcValid: null,
    antenna: null,
    positions: []         // { lat, lon, alt, at }
  };
}

function resetState() {
  Object.assign(state, makeState());
}

// ---------- parsing helpers ----------

function num(text) {
  if (text === undefined || text === "") {
    return null;
  }
  const value = Number(text);
  return Number.isFinite(value) ? value : null;
}

function parseCoord(text, hemi) {
  const value = num(text);
  if (value === null || !hemi) {
    return null;
  }
  const degrees = Math.floor(value / 100);
  const decimal = degrees + (value - degrees * 100) / 60;
  return hemi === "S" || hemi === "W" ? -decimal : decimal;
}

function parseTime(text) {
  if (!text || text.length < 6) {
    return null;
  }
  return `${text.slice(0, 2)}:${text.slice(2, 4)}:${text.slice(4, 6)}`;
}

function systemForPrn(prn) {
  if (prn >= 1 && prn <= 32) return "GPS";
  if (prn >= 33 && prn <= 64) return "SBAS";
  if (prn >= 65 && prn <= 96) return "GLONASS";
  if (prn >= 193 && prn <= 200) return "QZSS";
  if (prn >= 201 && prn <= 263) return "BeiDou";
  if (prn >= 301 && prn <= 336) return "Galileo";
  return "Other";
}

function systemForTalker(talker, prn) {
  const system = TALKER_SYSTEMS[talker];
  if (system === undefined) {
    return systemForPrn(prn);
  }
  // NMEA 4.x reports SBAS satellites (PRN 33-64) in GPS sentences
  if (system === "GPS" && prn >= 33 && prn <= 64) {
    return "SBAS";
  }
  return system;
}

// ---------- sentence handlers ----------

function handleGga(f, now) {
  const quality = num(f[6]);
  const fix = {
    time: parseTime(f[1]),
    lat: parseCoord(f[2], f[3]),
    lon: parseCoord(f[4], f[5]),
    quality: quality === null ? 0 : quality,
    used: num(f[7]),
    hdop: num(f[8]),
    alt: num(f[9]),
    sep: num(f[11]),
    at: now
  };
  state.fix = fix;
  if (fix.time !== null) {
    state.utcTime = fix.time;
  }

  if (fix.quality > 0 && fix.lat !== null && fix.lon !== null) {
    state.positions.push({ lat: fix.lat, lon: fix.lon, alt: fix.alt, at: now });
    if (state.positions.length > MAX_POSITIONS) {
      state.positions.shift();
    }
  }
}

function handleGsa(talker, f, now) {
  const systemId = num(f[18]);
  const explicitSystem = systemId !== null ? GSA_SYSTEM_IDS[systemId] : TALKER_SYSTEMS[talker];
  const ids = new Set();
  for (let i = 3; i <= 14; i += 1) {
    const prn = num(f[i]);
    if (prn === null) {
      continue;
    }
    let system = explicitSystem !== undefined ? explicitSystem : systemForPrn(prn);
    if (system === "GPS" && prn >= 33 && prn <= 64) {
      system = "SBAS"; // matches how GSV sentences are classified
    }
    ids.add(`${system}:${prn}`);
  }

  if (explicitSystem !== undefined) {
    state.usedSets.set(explicitSystem, { ids, at: now });
  } else {
    // Multi-system GSA without a system ID: the sentences of one epoch arrive back to back
    if (now - state.lastGnGsaAt > GN_GSA_BURST_MS) {
      state.usedSets.set("GN", { ids: new Set(), at: now });
    }
    const entry = state.usedSets.get("GN") || { ids: new Set(), at: now };
    ids.forEach((id) => entry.ids.add(id));
    entry.at = now;
    state.usedSets.set("GN", entry);
    state.lastGnGsaAt = now;
  }

  state.gsa = {
    mode: f[1] || null,
    fixType: num(f[2]),
    pdop: num(f[15]),
    hdop: num(f[16]),
    vdop: num(f[17]),
    at: now
  };
}

function handleGsv(talker, f, now) {
  const total = num(f[1]);
  const index = num(f[2]);
  if (total === null || index === null) {
    return;
  }
  const rest = f.slice(4);
  const signalId = rest.length % 4 === 1 ? rest[rest.length - 1] : "";
  const key = `${talker}:${signalId}`;

  if (index === 1) {
    state.gsvPending.set(key, []);
  }
  const pending = state.gsvPending.get(key);
  if (pending === undefined) {
    return; // started mid-sequence
  }

  for (let i = 0; i + 3 < rest.length; i += 4) {
    const prn = num(rest[i]);
    if (prn === null) {
      continue;
    }
    pending.push({
      prn,
      system: systemForTalker(talker, prn),
      elev: num(rest[i + 1]),
      az: num(rest[i + 2]),
      snr: num(rest[i + 3])
    });
  }

  if (index === total) {
    state.gsvSets.set(key, { sats: pending, at: now });
    state.gsvPending.delete(key);
  }
}

function handleRmc(f) {
  const time = parseTime(f[1]);
  if (time !== null) {
    state.utcTime = time;
  }
  state.rmcValid = f[2] === "A";
  const date = f[9];
  if (date && date.length === 6) {
    state.date = {
      day: Number(date.slice(0, 2)),
      month: Number(date.slice(2, 4)),
      year: 2000 + Number(date.slice(4, 6))
    };
  }
}

function handleZda(f) {
  const time = parseTime(f[1]);
  if (time !== null) {
    state.utcTime = time;
  }
  const day = num(f[2]);
  const month = num(f[3]);
  const year = num(f[4]);
  if (day !== null && month !== null && year !== null) {
    state.date = { day, month, year };
  }
}

function handleTxt(f) {
  const text = f.slice(4).join(",").trim();
  const match = text.match(/^ANTENNA\s*(.*)$/i);
  if (match) {
    state.antenna = match[1].trim().toUpperCase() || text.toUpperCase();
  }
}

function handleNmea(payload) {
  const f = payload.split(",");
  const address = f[0];
  if (address.length !== 5) {
    return; // proprietary sentences ($PGDOS, $PCAS...) are not GNSS data
  }
  const talker = address.slice(0, 2);
  const type = address.slice(2);
  const now = Date.now();

  switch (type) {
    case "GGA": handleGga(f, now); break;
    case "GSA": handleGsa(talker, f, now); break;
    case "GSV": handleGsv(talker, f, now); break;
    case "RMC": handleRmc(f); break;
    case "ZDA": handleZda(f); break;
    case "TXT": handleTxt(f); break;
    default: return;
  }
  scheduleRender();
}

// ---------- derived data ----------

function usedIds(now) {
  const ids = new Set();
  state.usedSets.forEach((entry) => {
    if (now - entry.at <= SAT_STALE_MS) {
      entry.ids.forEach((id) => ids.add(id));
    }
  });
  return ids;
}

function satellitesInView(now) {
  const byId = new Map();
  state.gsvSets.forEach((set) => {
    if (now - set.at > SAT_STALE_MS) {
      return;
    }
    for (const sat of set.sats) {
      const id = `${sat.system}:${sat.prn}`;
      const existing = byId.get(id);
      // Same satellite reported on several signals: keep position, strongest signal
      if (existing === undefined) {
        byId.set(id, { ...sat, id });
      } else {
        if (sat.snr !== null && (existing.snr === null || sat.snr > existing.snr)) existing.snr = sat.snr;
        if (existing.elev === null) existing.elev = sat.elev;
        if (existing.az === null) existing.az = sat.az;
      }
    }
  });

  const used = usedIds(now);
  const sats = [...byId.values()];
  sats.forEach((sat) => { sat.used = used.has(sat.id); });
  sats.sort((a, b) =>
    SYSTEM_ORDER.indexOf(a.system) - SYSTEM_ORDER.indexOf(b.system) || a.prn - b.prn);
  return sats;
}

function maidenhead(lat, lon) {
  const A = "A".charCodeAt(0);
  const a = "a".charCodeAt(0);
  let x = lon + 180;
  let y = lat + 90;
  const fieldX = Math.floor(x / 20);
  const fieldY = Math.floor(y / 10);
  x -= fieldX * 20;
  y -= fieldY * 10;
  const squareX = Math.floor(x / 2);
  const squareY = Math.floor(y);
  x -= squareX * 2;
  y -= squareY;
  const subX = Math.floor(x * 12);
  const subY = Math.floor(y * 24);
  return String.fromCharCode(A + fieldX, A + fieldY) + squareX + squareY +
    String.fromCharCode(a + subX, a + subY);
}

function toDms(value, positive, negative) {
  const hemi = value < 0 ? negative : positive;
  const abs = Math.abs(value);
  let deg = Math.floor(abs);
  let min = Math.floor((abs - deg) * 60);
  let sec = ((abs - deg) * 60 - min) * 60;
  if (sec >= 59.995) { sec = 0; min += 1; }
  if (min >= 60) { min = 0; deg += 1; }
  return `${deg}° ${String(min).padStart(2, "0")}′ ${sec.toFixed(2).padStart(5, "0")}″ ${hemi}`;
}

function positionStats(now) {
  const windowS = Number(elements.windowSelect.value);
  const points = windowS > 0
    ? state.positions.filter((p) => now - p.at <= windowS * 1000)
    : state.positions;
  if (points.length === 0) {
    return null;
  }

  const lat0 = points.reduce((s, p) => s + p.lat, 0) / points.length;
  const lon0 = points.reduce((s, p) => s + p.lon, 0) / points.length;
  const rad = Math.PI / 180;
  const kNorth = EARTH_RADIUS_M * rad;
  const kEast = EARTH_RADIUS_M * rad * Math.cos(lat0 * rad);
  const offsets = points.map((p) => ({ e: (p.lon - lon0) * kEast, n: (p.lat - lat0) * kNorth, at: p.at }));

  const sd = (values) => {
    if (values.length < 2) return 0;
    const mean = values.reduce((s, v) => s + v, 0) / values.length;
    return Math.sqrt(values.reduce((s, v) => s + (v - mean) * (v - mean), 0) / (values.length - 1));
  };
  const sdEast = sd(offsets.map((o) => o.e));
  const sdNorth = sd(offsets.map((o) => o.n));
  const alts = points.filter((p) => p.alt !== null).map((p) => p.alt);
  const hrms = Math.sqrt(sdEast * sdEast + sdNorth * sdNorth);

  return {
    count: points.length,
    lat0,
    lon0,
    alt0: alts.length ? alts.reduce((s, v) => s + v, 0) / alts.length : null,
    offsets,
    sdEast,
    sdNorth,
    sdAlt: sd(alts),
    hrms,
    drms2: 2 * hrms
  };
}

// ---------- rendering ----------

function setText(element, text) {
  element.textContent = text;
}

function setPill(element, label, tone) {
  element.textContent = label;
  if (tone) {
    element.dataset.tone = tone;
  } else {
    element.removeAttribute("data-tone");
  }
}

function fmt(value, digits, unit) {
  return value === null || value === undefined ? "--" : `${value.toFixed(digits)}${unit || ""}`;
}

function formatMeters(value) {
  if (value < 1) return `${(value * 100).toFixed(0)} cm`;
  return `${value.toFixed(2)} m`;
}

function renderSummary(now, sats) {
  const fix = state.fix;
  const gsa = state.gsa;
  const fixStale = fix === null || now - fix.at > FIX_STALE_MS;

  if (fix === null) {
    setPill(elements.fixStatus, "--");
  } else if (fixStale) {
    setPill(elements.fixStatus, "Stale", "warn");
  } else if (fix.quality === 0) {
    setPill(elements.fixStatus, "No fix", "bad");
  } else {
    const dim = gsa && gsa.fixType === 3 ? "3D" : gsa && gsa.fixType === 2 ? "2D" : "";
    const quality = GGA_QUALITY[fix.quality] || `Quality ${fix.quality}`;
    setPill(elements.fixStatus, dim ? `${dim} · ${quality}` : quality, fix.quality === 6 ? "warn" : "good");
  }

  const usedCount = fix && fix.used !== null ? fix.used : sats.filter((s) => s.used).length;
  setText(elements.satsValue, sats.length || fix ? `${usedCount} / ${sats.length}` : "--");
  setText(elements.hdopValue, fmt(fix ? fix.hdop : gsa ? gsa.hdop : null, 1));
  setText(elements.pvdopValue, gsa ? `${fmt(gsa.pdop, 1)} / ${fmt(gsa.vdop, 1)}` : "--");
  setText(elements.timeValue, state.utcTime ? `${state.utcTime} UTC` : "--");
  setText(elements.dateValue, state.date
    ? `${state.date.year}-${String(state.date.month).padStart(2, "0")}-${String(state.date.day).padStart(2, "0")}`
    : "--");

  if (state.antenna === null) {
    setPill(elements.antennaStatus, "--");
  } else {
    const tone = state.antenna === "OK" ? "good" : /SHORT/.test(state.antenna) ? "bad" : "warn";
    setPill(elements.antennaStatus, state.antenna, tone);
  }

  setText(elements.ageValue, fix === null ? "--" : `${((now - fix.at) / 1000).toFixed(1)} s ago`);
}

function disableMapLinks() {
  for (const link of [elements.osmLink, elements.appleLink]) {
    link.removeAttribute("href");
    link.setAttribute("aria-disabled", "true");
  }
}

function renderPosition(stats) {
  const hidden = elements.hideToggle.checked;
  const fix = state.fix;
  const hasFix = fix !== null && fix.quality > 0 && fix.lat !== null;
  // Prefer the averaged position: it is steadier than a single fix
  const lat = stats ? stats.lat0 : hasFix ? fix.lat : null;
  const lon = stats ? stats.lon0 : hasFix ? fix.lon : null;

  if (lat === null || lon === null) {
    [elements.latValue, elements.lonValue, elements.latDmsValue, elements.lonDmsValue, elements.locatorValue]
      .forEach((el) => setText(el, "--"));
    disableMapLinks();
  } else if (hidden) {
    [elements.latValue, elements.lonValue, elements.latDmsValue, elements.lonDmsValue, elements.locatorValue]
      .forEach((el) => setText(el, "hidden"));
    disableMapLinks();
  } else {
    setText(elements.latValue, `${lat.toFixed(6)}°`);
    setText(elements.lonValue, `${lon.toFixed(6)}°`);
    setText(elements.latDmsValue, toDms(lat, "N", "S"));
    setText(elements.lonDmsValue, toDms(lon, "E", "W"));
    setText(elements.locatorValue, maidenhead(lat, lon));
    const la = lat.toFixed(6);
    const lo = lon.toFixed(6);
    elements.osmLink.href = `https://www.openstreetmap.org/?mlat=${la}&mlon=${lo}#map=18/${la}/${lo}`;
    elements.appleLink.href = `https://maps.apple.com/?ll=${la},${lo}&q=GPSDO`;
    elements.osmLink.removeAttribute("aria-disabled");
    elements.appleLink.removeAttribute("aria-disabled");
  }

  setText(elements.altValue, hidden ? "hidden" : fmt(fix ? fix.alt : null, 1, " m MSL"));
  setText(elements.sepValue, fmt(fix ? fix.sep : null, 1, " m"));
}

function renderStats(stats) {
  if (stats === null) {
    [elements.statSamples, elements.statEast, elements.statNorth, elements.statHrms, elements.stat2drms, elements.statAlt]
      .forEach((el) => setText(el, "--"));
    return;
  }
  setText(elements.statSamples, String(stats.count));
  setText(elements.statEast, formatMeters(stats.sdEast));
  setText(elements.statNorth, formatMeters(stats.sdNorth));
  setText(elements.statHrms, formatMeters(stats.hrms));
  setText(elements.stat2drms, formatMeters(stats.drms2));
  setText(elements.statAlt, formatMeters(stats.sdAlt));
}

function renderLegend(sats) {
  const systems = SYSTEM_ORDER.filter((name) => sats.some((s) => s.system === name));
  elements.legend.textContent = "";
  for (const name of systems) {
    const item = document.createElement("span");
    const swatch = document.createElement("i");
    swatch.className = "gnss-swatch";
    swatch.style.background = SYSTEMS[name].color;
    item.appendChild(swatch);
    item.appendChild(document.createTextNode(SYSTEMS[name].label));
    elements.legend.appendChild(item);
  }
  const used = document.createElement("span");
  used.textContent = "Filled = used in fix, hollow = tracked only";
  elements.legend.appendChild(used);
}

function prepareCanvas(canvas) {
  const rect = canvas.getBoundingClientRect();
  const dpr = window.devicePixelRatio || 1;
  const width = Math.max(200, Math.floor(rect.width * dpr));
  const height = Math.max(160, Math.floor(rect.height * dpr));
  if (canvas.width !== width || canvas.height !== height) {
    canvas.width = width;
    canvas.height = height;
  }
  const ctx = canvas.getContext("2d");
  ctx.fillStyle = "#f9fbfc";
  ctx.fillRect(0, 0, width, height);
  return { ctx, width, height, dpr };
}

function drawMessage(ctx, width, height, dpr, text) {
  ctx.fillStyle = "#657384";
  ctx.font = `${14 * dpr}px system-ui, sans-serif`;
  ctx.textAlign = "center";
  ctx.textBaseline = "middle";
  ctx.fillText(text, width / 2, height / 2);
}

function drawSatMarker(ctx, x, y, r, sat, dpr) {
  const color = SYSTEMS[sat.system].color;
  ctx.beginPath();
  ctx.arc(x, y, r, 0, Math.PI * 2);
  ctx.lineWidth = 2 * dpr;
  ctx.strokeStyle = color;
  if (sat.used) {
    ctx.fillStyle = color;
    ctx.fill();
  } else {
    ctx.fillStyle = "#ffffff";
    ctx.fill();
  }
  ctx.stroke();
}

function drawSkyPlot(sats) {
  const { ctx, width, height, dpr } = prepareCanvas(elements.skyPlot);
  const cx = width / 2;
  const cy = height / 2;
  const radius = Math.min(width, height) / 2 - 26 * dpr;
  const rFor = (elev) => radius * (1 - Math.max(0, Math.min(90, elev)) / 90);

  ctx.strokeStyle = "#d8e0e8";
  ctx.lineWidth = 1 * dpr;
  ctx.fillStyle = "#657384";
  ctx.font = `${11 * dpr}px system-ui, sans-serif`;
  ctx.textAlign = "left";
  ctx.textBaseline = "bottom";
  for (const elev of [0, 30, 60]) {
    const label = elev > 0; // the 0° label would collide with "N"
    ctx.beginPath();
    ctx.arc(cx, cy, rFor(elev), 0, Math.PI * 2);
    ctx.stroke();
    if (label) ctx.fillText(`${elev}°`, cx + 3 * dpr, cy - rFor(elev) - 1 * dpr);
  }
  for (let az = 0; az < 360; az += 30) {
    const a = (az * Math.PI) / 180;
    ctx.beginPath();
    ctx.moveTo(cx, cy);
    ctx.lineTo(cx + radius * Math.sin(a), cy - radius * Math.cos(a));
    ctx.stroke();
  }

  ctx.fillStyle = "#334155";
  ctx.font = `600 ${13 * dpr}px system-ui, sans-serif`;
  ctx.textAlign = "center";
  ctx.textBaseline = "middle";
  const off = radius + 14 * dpr;
  ctx.fillText("N", cx, cy - off);
  ctx.fillText("S", cx, cy + off);
  ctx.fillText("E", cx + off, cy);
  ctx.fillText("W", cx - off, cy);

  const placed = sats.filter((s) => s.elev !== null && s.az !== null);
  const markerR = 9 * dpr;
  // Draw tracked-only first so used satellites stay on top
  for (const sat of [...placed.filter((s) => !s.used), ...placed.filter((s) => s.used)]) {
    const a = (sat.az * Math.PI) / 180;
    const r = rFor(sat.elev);
    const x = cx + r * Math.sin(a);
    const y = cy - r * Math.cos(a);
    drawSatMarker(ctx, x, y, markerR, sat, dpr);
    ctx.fillStyle = sat.used ? "#ffffff" : SYSTEMS[sat.system].color;
    ctx.font = `700 ${9 * dpr}px system-ui, sans-serif`;
    ctx.fillText(String(sat.prn), x, y + 0.5 * dpr);
  }

  if (sats.length === 0) {
    drawMessage(ctx, width, height, dpr, "Waiting for GSV sentences");
  }
  const unplaced = sats.length - placed.length;
  setText(elements.skyNote, unplaced > 0
    ? `${unplaced} satellite${unplaced === 1 ? "" : "s"} without a position not shown`
    : "North up, horizon at the edge");
}

function drawSnrChart(sats) {
  const { ctx, width, height, dpr } = prepareCanvas(elements.snrChart);
  if (sats.length === 0) {
    drawMessage(ctx, width, height, dpr, "Waiting for GSV sentences");
    return;
  }

  const pad = { left: 40 * dpr, right: 12 * dpr, top: 22 * dpr, bottom: 44 * dpr };
  const plotW = width - pad.left - pad.right;
  const plotH = height - pad.top - pad.bottom;
  const yFor = (snr) => pad.top + plotH * (1 - Math.min(snr, SNR_MAX) / SNR_MAX);

  // Quality bands: weak below 25 dB-Hz, good above 35
  ctx.fillStyle = "rgba(180, 35, 24, 0.05)";
  ctx.fillRect(pad.left, yFor(25), plotW, yFor(0) - yFor(25));
  ctx.fillStyle = "rgba(20, 108, 67, 0.05)";
  ctx.fillRect(pad.left, yFor(SNR_MAX), plotW, yFor(35) - yFor(SNR_MAX));

  ctx.strokeStyle = "#d8e0e8";
  ctx.lineWidth = 1 * dpr;
  ctx.fillStyle = "#657384";
  ctx.font = `${11 * dpr}px system-ui, sans-serif`;
  ctx.textAlign = "right";
  ctx.textBaseline = "middle";
  for (let snr = 0; snr <= 50; snr += 10) {
    const y = yFor(snr);
    ctx.beginPath();
    ctx.moveTo(pad.left, y);
    ctx.lineTo(width - pad.right, y);
    ctx.stroke();
    ctx.fillText(String(snr), pad.left - 6 * dpr, y);
  }
  ctx.save();
  ctx.translate(11 * dpr, pad.top + plotH / 2);
  ctx.rotate(-Math.PI / 2);
  ctx.textAlign = "center";
  ctx.fillText("C/N0 dB-Hz", 0, 0);
  ctx.restore();

  // Leave a gap between constellations
  const groups = [];
  for (const sat of sats) {
    if (groups.length === 0 || groups[groups.length - 1].system !== sat.system) {
      groups.push({ system: sat.system, sats: [] });
    }
    groups[groups.length - 1].sats.push(sat);
  }
  const slots = sats.length + (groups.length - 1) * 0.8;
  const slotW = plotW / slots;
  const barW = Math.max(3 * dpr, Math.min(28 * dpr, slotW * 0.7));

  let slot = 0;
  for (const group of groups) {
    const color = SYSTEMS[group.system].color;
    const groupStart = pad.left + slot * slotW;
    for (const sat of group.sats) {
      const x = pad.left + (slot + 0.5) * slotW;
      const base = yFor(0);
      if (sat.snr !== null) {
        const top = yFor(sat.snr);
        ctx.lineWidth = 2 * dpr;
        ctx.strokeStyle = color;
        ctx.fillStyle = sat.used ? color : "rgba(255, 255, 255, 0.9)";
        ctx.fillRect(x - barW / 2, top, barW, base - top);
        ctx.strokeRect(x - barW / 2, top, barW, base - top);
        ctx.fillStyle = "#334155";
        ctx.font = `${10 * dpr}px system-ui, sans-serif`;
        ctx.textAlign = "center";
        ctx.textBaseline = "bottom";
        ctx.fillText(String(sat.snr), x, top - 2 * dpr);
      } else {
        ctx.fillStyle = "#94a3b8";
        ctx.font = `${10 * dpr}px system-ui, sans-serif`;
        ctx.textAlign = "center";
        ctx.textBaseline = "bottom";
        ctx.fillText("–", x, base - 2 * dpr);
      }
      ctx.fillStyle = "#334155";
      ctx.font = `${10 * dpr}px system-ui, sans-serif`;
      ctx.textAlign = "center";
      ctx.textBaseline = "top";
      ctx.fillText(String(sat.prn), x, base + 5 * dpr);
      slot += 1;
    }
    ctx.fillStyle = color;
    ctx.font = `600 ${11 * dpr}px system-ui, sans-serif`;
    ctx.textAlign = "center";
    ctx.fillText(SYSTEMS[group.system].label, (groupStart + pad.left + slot * slotW) / 2, yFor(0) + 22 * dpr);
    slot += 0.8;
  }
}

function niceScale(maxAbs) {
  const steps = [0.1, 0.2, 0.5, 1, 2, 5, 10, 20, 50, 100, 200, 500];
  return steps.find((s) => s >= maxAbs) || steps[steps.length - 1];
}

function drawScatter(stats, now) {
  const { ctx, width, height, dpr } = prepareCanvas(elements.scatter);
  if (stats === null || stats.count === 0) {
    drawMessage(ctx, width, height, dpr, "Waiting for position fixes");
    return;
  }

  const maxAbs = Math.max(0.05, ...stats.offsets.map((o) => Math.max(Math.abs(o.e), Math.abs(o.n))), stats.drms2);
  const scale = niceScale(maxAbs * 1.05);
  const cx = width / 2;
  const cy = height / 2;
  const radius = Math.min(width, height) / 2 - 24 * dpr;
  const px = radius / scale;

  ctx.strokeStyle = "#d8e0e8";
  ctx.lineWidth = 1 * dpr;
  ctx.beginPath();
  ctx.moveTo(cx - radius, cy);
  ctx.lineTo(cx + radius, cy);
  ctx.moveTo(cx, cy - radius);
  ctx.lineTo(cx, cy + radius);
  ctx.stroke();
  for (const frac of [0.5, 1]) {
    ctx.beginPath();
    ctx.arc(cx, cy, radius * frac, 0, Math.PI * 2);
    ctx.stroke();
  }

  ctx.fillStyle = "#657384";
  ctx.font = `${11 * dpr}px system-ui, sans-serif`;
  ctx.textAlign = "left";
  ctx.textBaseline = "bottom";
  ctx.fillText(`${formatMeters(scale / 2)}`, cx + radius * 0.5 * Math.SQRT1_2 + 2 * dpr, cy - radius * 0.5 * Math.SQRT1_2);
  ctx.fillText(`${formatMeters(scale)}`, cx + radius * Math.SQRT1_2 + 2 * dpr, cy - radius * Math.SQRT1_2);
  ctx.font = `600 ${12 * dpr}px system-ui, sans-serif`;
  ctx.textAlign = "center";
  ctx.textBaseline = "middle";
  ctx.fillText("N", cx, cy - radius - 12 * dpr);
  ctx.fillText("E", cx + radius + 12 * dpr, cy);

  // Older fixes fade out
  const oldest = stats.offsets[0].at;
  const span = Math.max(1, now - oldest);
  for (const o of stats.offsets) {
    const age = (now - o.at) / span;
    ctx.fillStyle = `rgba(15, 118, 110, ${0.15 + 0.6 * (1 - age)})`;
    ctx.beginPath();
    ctx.arc(cx + o.e * px, cy - o.n * px, 2.2 * dpr, 0, Math.PI * 2);
    ctx.fill();
  }

  // 2DRMS circle (about 95 % of fixes inside)
  ctx.setLineDash([5 * dpr, 4 * dpr]);
  ctx.strokeStyle = "#b42318";
  ctx.lineWidth = 1.5 * dpr;
  ctx.beginPath();
  ctx.arc(cx, cy, stats.drms2 * px, 0, Math.PI * 2);
  ctx.stroke();
  ctx.setLineDash([]);

  const last = stats.offsets[stats.offsets.length - 1];
  ctx.fillStyle = "#0f4f86";
  ctx.beginPath();
  ctx.arc(cx + last.e * px, cy - last.n * px, 4 * dpr, 0, Math.PI * 2);
  ctx.fill();
}

function isVisible() {
  return document.getElementById("gnssTab").classList.contains("active") && !document.hidden;
}

function render() {
  if (renderTimer !== null) {
    window.clearTimeout(renderTimer);
    renderTimer = null;
  }
  const now = Date.now();
  const sats = satellitesInView(now);
  const stats = positionStats(now);
  renderSummary(now, sats);
  renderPosition(stats);
  renderStats(stats);
  renderLegend(sats);
  if (isVisible()) {
    drawSkyPlot(sats);
    drawSnrChart(sats);
    drawScatter(stats, now);
  }
}

function scheduleRender() {
  if (renderTimer !== null) {
    return;
  }
  renderTimer = window.setTimeout(() => {
    renderTimer = null;
    render();
  }, RENDER_INTERVAL_MS);
}

// ---------- wiring ----------

elements.hideToggle.checked = window.localStorage.getItem(HIDE_KEY) === "1";
elements.hideToggle.addEventListener("change", () => {
  window.localStorage.setItem(HIDE_KEY, elements.hideToggle.checked ? "1" : "0");
  render();
});
elements.clearBtn.addEventListener("click", () => {
  resetState();
  render();
});
elements.windowSelect.addEventListener("change", render);
window.addEventListener("resize", () => { if (isVisible()) render(); });
// Keep the "last fix" age and stale markers current even if the stream stops
window.setInterval(() => { if (isVisible()) render(); }, 1000);

window.gnssHandleNmea = handleNmea;
window.gnssRender = render;

render();
})();
