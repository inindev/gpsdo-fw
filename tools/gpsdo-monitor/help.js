// Help for the page's labels: a label with data-help="<topic>" opens a short explanation when
// clicked (or with Enter or Space), and closes it on a second click, a click elsewhere or Escape.
// Nothing opens on hover. The text of every topic is in HELP below: [title, text], and for some
// topics the article that explains it further, opened by a "Learn more…" link. The articles are
// in learn/ and open in the article dialog; their references link to outside sources.
(function () {
const HELP = {
  // Monitor tab
  "nmea-valid": ["NMEA valid",
    "Lines received with a correct checksum: the GPS module's sentences passed through by the GPSDO, and the GPSDO's own $PGDOS and $PGDOU lines.",
    "nmea"],
  "nmea-bad": ["NMEA checksum bad",
    "Lines whose checksum didn't match, so they were damaged on the way. One at connect is normal (a partial line). A steady count points to a wrong baud rate or a poor connection.",
    "nmea"],
  "pgdos-valid": ["PGDOS valid",
    "$PGDOS status frames received and read. The GPSDO sends one a second while $PGDOx is on (GPS menu, or the Settings dialog)."],
  "pgdos-invalid": ["PGDOS invalid",
    "$PGDOS status frames that arrived intact (their checksum was right) but couldn't be read: a field missing or not a number. It should stay at 0. If it counts up, the page is probably older than the firmware."],
  "device-status": ["Device status",
    "Normal: the correction algorithm is steering the OCXO. Warmup: it waits for the warm-up time after power-on. Calibrating: an OCXO calibration is running, the PWM is held and the outputs aren't disciplined."],
  "gps-status": ["GPS status",
    "Lock: the GPS module's PPS pulses are arriving. No lock: none for 1.5 seconds. It says whether pulses arrive, not how good the fix is: see the GNSS tab for that."],
  "uptime": ["Uptime",
    "Time since the GPSDO was powered on or restarted. It is counted by the GPSDO's own PPS output, so it keeps counting without GPS."],
  "satellites": ["Satellites",
    "Satellites used in the GPS module's fix. The more there are, the steadier its PPS; 7 or more is good."],
  "mean-error": ["Mean frequency error",
    "The OCXO's frequency error averaged over the last 128 seconds, in parts per billion: 1 ppb is 0.01 Hz at 10 MHz. The front panel shows this value, and the GPSDO counts as locked while it stays within the PPB Lock Threshold."],
  "inst-error": ["Instant frequency error",
    "The error in the last second alone. The GPSDO counts 70 MHz cycles between PPS pulses, and one cycle is 14.29 ppb, so this reads 0 or about ±14.3 ppb most of the time. That is measurement noise: the mean shows the real frequency."],
  "pwm": ["OCXO control voltage",
    "The PWM value that sets the OCXO's control voltage, 0 to 65535 (not volts). A higher value raises the frequency, by about 0.024 ppb a step: the OCXO calibration measures the exact amount."],
  "phase": ["Phase",
    "The OCXO's timing against the GPS PPS, from the moment the warm-up ended. Its zero is arbitrary: what matters is how it moves. inindev holds it steady; a slow drift means the frequency is slightly off."],
  "inindev-loop": ["inindev loop",
    "The time constant τ of the inindev loop. It starts at 100 s and doubles each time the phase has stayed within 100 ns for 3τ, up to the setting (300 s by default). Not running: warm-up, calibration, a held PWM, or Eric-H+ selected."],
  "comm-errors": ["Communication errors",
    "Three counters kept by the GPSDO: invalid GPS frames / GPS buffer overflows / PC port buffer overflows. A few invalid frames after power-up are normal. Overflows mean too much data for the baud rates. >=255 means 255 or more."],
  "ppb-history": ["PPB history",
    "The mean (left scale) and instant (right scale) frequency error over time. A gap of more than 2 seconds between frames breaks the line and counts as a pause."],
  "recent-frames": ["Recent PGDOS frames",
    "The latest $PGDOS frames, newest first. $PGDOS is the status line the GPSDO sends on its PC port once a second, in NMEA format. OCXO is the PWM value; Errors are the three communication error counters."],

  // GNSS tab
  "fix": ["Fix",
    "The GPS module's position fix: 3D or 2D, and its type (GPS fix, DGPS, ...). Stale: no GGA sentence for 3 seconds. No fix: the module is still searching."],
  "sats-used": ["Satellites used / in view",
    "Satellites used in the fix, and all satellites the module reports tracking. Satellites in view but not used are usually low or weak."],
  "hdop": ["HDOP",
    "Horizontal dilution of precision: how much the satellites' layout magnifies the module's horizontal error. Below 1 is ideal, 1 to 2 excellent, 2 to 5 good, 5 to 10 moderate. Satellites spread across the sky give low values.",
    "dop"],
  "pdop-vdop": ["PDOP / VDOP",
    "The same measure for 3D position (PDOP) and height (VDOP). VDOP is usually larger than HDOP, because every satellite is above the antenna.",
    "dop"],
  "time": ["Time",
    "UTC time from the module's sentences. It is the time of the last fix, so it lags real time by a fraction of a second."],
  "date": ["Date (UTC)",
    "The date from the module's RMC or ZDA sentences, in UTC: it can differ from your local date."],
  "antenna": ["Antenna",
    "The antenna state the module reports. OK: an active antenna draws current. OPEN: no current, so the antenna is disconnected or passive. SHORT: a short in the antenna or its cable."],
  "last-fix": ["Last fix",
    "Time since the last GGA sentence arrived. It should stay below about 1 second; after 3 seconds the fix shows as Stale."],
  "sky-plot": ["Sky plot",
    "Where each satellite is: north up, straight overhead at the centre, the horizon at the edge. Filled markers are used in the fix, outlined ones only tracked. The colour is the constellation."],
  "signal": ["Signal strength",
    "Each satellite's signal-to-noise density in dB-Hz. Filled bars are used in the fix, outlined bars only tracked. Above 35 is good, below 25 weak. Low values on all satellites point to the antenna or its placement."],
  "position": ["Position",
    "The antenna's position, averaged over the stability window. Hide position hides it on the page, for example before sharing a screenshot."],
  "altitude": ["Altitude",
    "Height above mean sea level (the geoid), as the module reports it.",
    "heights"],
  "geoid": ["Geoid separation",
    "How far mean sea level (the geoid) lies above the WGS84 ellipsoid here. Height above the ellipsoid is the altitude plus this value.",
    "heights"],
  "locator": ["Maidenhead locator",
    "The grid square used by radio amateurs to give a location briefly. Six characters give a square of about 5 km."],
  "stability": ["Position stability",
    "Each fix's offset from the average over the window. A stationary antenna should give a tight cluster: a wide or drifting one means weak signals or reflections, which also make the PPS noisier."],
  "fixes": ["Fixes",
    "The number of fixes in the window, one a second while the module has a fix."],
  "sd-east": ["Std dev east",
    "The standard deviation of the fixes east and west of their average."],
  "sd-north": ["Std dev north",
    "The standard deviation of the fixes north and south of their average."],
  "hrms": ["Horizontal RMS",
    "The combined horizontal scatter: the square root of the east and north variances added. About 63% of fixes lie within this distance of the average."],
  "2drms": ["2DRMS",
    "Twice the horizontal RMS. About 95% of fixes lie within this distance of the average: the dashed circle in the plot."],
  "sd-alt": ["Std dev altitude",
    "The standard deviation of the altitude. It is usually larger than the horizontal scatter, for the reason VDOP is larger than HDOP."],

  // Terminal tab
  "port": ["Port",
    "Whether the page is connected to the serial port."],
  "last-tx": ["Last TX",
    "When the last command was sent from this tab, or Send failed."],
  "received-lines": ["Received lines",
    "Lines received since the page was opened or the log was last cleared."],
  "command-mode": ["Command mode",
    "NMEA payload: type the part between $ and *, and the page adds the $, the checksum and the line end. Raw command line: the text is sent as typed, with a line end."],
  "command": ["Command",
    "Sends a line to the PC port. The GPSDO answers its own $PGDOC commands and passes everything else to the GPS module. Load hot start fills in PCAS10,0, the ATGM336H's hot restart."],
  "serial-log": ["Serial log",
    "Everything received (RX) and sent (TX) on the port, with timestamps."]
};

const tip = document.createElement("div");
tip.id = "helpTip";
tip.className = "toggletip";
tip.setAttribute("popover", "");
tip.setAttribute("role", "note");
const tipTitle = document.createElement("strong");
const tipText = document.createElement("p");
const tipLink = document.createElement("a");
tipLink.className = "learn-more";
tipLink.textContent = "Learn more…";
tipLink.href = "#";
tip.append(tipTitle, tipText, tipLink);
document.body.append(tip);

let current = null;    // the label whose help is open
let wasOpenFor = null; // the label whose help was open when the pointer went down

// Below the label's card (or the label itself outside a card), so the value stays visible, with
// the arrow pointing at the label; above it when there is no room below
function place(trigger) {
  const r = trigger.getBoundingClientRect();
  const card = trigger.closest(".metric, .summary-item");
  const anchor = card ? card.getBoundingClientRect() : r;
  const width = tip.offsetWidth;
  const height = tip.offsetHeight;
  const viewWidth = document.documentElement.clientWidth;
  const left = Math.max(12, Math.min(r.left, viewWidth - width - 12));
  const above = anchor.bottom + 8 + height > window.innerHeight && anchor.top - 8 - height > 0;
  const top = above ? anchor.top - 8 - height : anchor.bottom + 8;
  tip.classList.toggle("above", above);
  tip.style.left = `${left + window.scrollX}px`;
  tip.style.top = `${top + window.scrollY}px`;
  tip.style.setProperty("--arrow", `${Math.max(12, Math.min(r.left - left + 12, width - 24))}px`);
}

function open(trigger) {
  const [title, text, article] = HELP[trigger.dataset.help];
  tipTitle.textContent = title;
  tipText.textContent = text;
  tipLink.hidden = article === undefined;
  tipLink.dataset.article = article ?? "";
  if (!tip.matches(":popover-open")) {
    tip.showPopover();
  }
  if (current !== null && current !== trigger) {
    current.setAttribute("aria-expanded", "false");
  }
  current = trigger;
  trigger.setAttribute("aria-expanded", "true");
  place(trigger);
}

function toggle(trigger) {
  if (wasOpenFor === trigger || current === trigger) {
    tip.hidePopover();
  } else {
    open(trigger);
  }
  wasOpenFor = null;
}

// The toggle event comes late: after a click on another label has already reopened the help
tip.addEventListener("toggle", (event) => {
  if (event.newState === "closed" && !tip.matches(":popover-open") && current !== null) {
    current.setAttribute("aria-expanded", "false");
    current = null;
  }
});

for (const trigger of document.querySelectorAll("[data-help]")) {
  if (!HELP[trigger.dataset.help]) {
    console.warn(`No help topic "${trigger.dataset.help}"`);
    continue;
  }
  trigger.classList.add("has-help");
  trigger.tabIndex = 0;
  trigger.setAttribute("role", "button");
  trigger.setAttribute("aria-expanded", "false");
  trigger.setAttribute("aria-controls", tip.id);
  // A click outside closes the popover before the click reaches the label: remember whether
  // this label's help was open, so clicking it again closes it instead of reopening it
  trigger.addEventListener("pointerdown", () => { wasOpenFor = current; });
  trigger.addEventListener("click", () => toggle(trigger));
  trigger.addEventListener("keydown", (event) => {
    if (event.key === "Enter" || event.key === " ") {
      event.preventDefault();
      wasOpenFor = current;
      toggle(trigger);
    }
  });
}

window.addEventListener("resize", () => {
  if (current !== null) {
    place(current);
  }
});
// ---------- articles ----------

const articleDialog = document.getElementById("articleDialog");
const articleTitle = document.getElementById("articleDialogTitle");
const articleBody = document.getElementById("articleBody");

async function showArticle(key) {
  const template = document.getElementById(`article-${key}`);
  if (template === null) {
    console.warn(`No article "${key}"`);
    return;
  }
  // The build copies each article into its template; served from the sources, fetch it
  if (template.content.querySelector("article") === null && template.dataset.src) {
    try {
      const response = await fetch(template.dataset.src);
      if (response.ok) {
        template.innerHTML = await response.text();
      }
    } catch (error) {
      console.warn(`Article "${key}" could not be loaded: ${error}`);
    }
  }
  const article = template.content.querySelector("article");
  if (article === null) {
    return;
  }
  articleTitle.textContent = article.dataset.title;
  articleBody.replaceChildren(article.cloneNode(true));
  for (const link of articleBody.querySelectorAll('a[href^="http"]')) {
    link.target = "_blank";
    link.rel = "noopener noreferrer";
  }
  if (!articleDialog.open) {
    articleDialog.showModal();
  }
  articleBody.scrollTop = 0;
}

tipLink.addEventListener("click", (event) => {
  event.preventDefault();
  tip.hidePopover();
  showArticle(tipLink.dataset.article);
});
// Links from one article to another
articleBody.addEventListener("click", (event) => {
  const link = event.target.closest("a[data-article]");
  if (link !== null) {
    event.preventDefault();
    showArticle(link.dataset.article);
  }
});
document.getElementById("articleCloseBtn").addEventListener("click", () => articleDialog.close());

// A tab change hides the label: close its help
document.addEventListener("click", (event) => {
  if (current !== null && event.target.closest?.(".tab-button")) {
    tip.hidePopover();
  }
});
})();
