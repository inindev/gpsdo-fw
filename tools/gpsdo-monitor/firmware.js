// Firmware update over the PC Communication Port. The device side and the protocol are
// described in src/fwupdate.c.
(function () {
const FLASH_BASE = 0x08000000;
const SRAM_BASE = 0x20000000;
const SRAM_END = SRAM_BASE + 0x10000;
const MAX_IMAGE_SIZE = 512 * 1024;
const MAX_BLOCK = 512;
const READY_TIMEOUT_MS = 15000;   // the device erases the staging area first
const BLOCK_TIMEOUT_MS = 2500;
const BLOCK_ATTEMPTS = 4;         // 4 x 2.5 s stays below the device's 15 s timeout
const COMMIT_TIMEOUT_MS = 10000;
const INFO_QUERY = "$PGDOC,FWINFO*6C\r\n";
const INFO_TIMEOUT_MS = 1500;
const INFO_ATTEMPTS = 3;
const RESTART_TIMEOUT_MS = 30000; // installing takes a few seconds, then the firmware starts
const PAGE_VERSION = "@PROJECT_VERSION@";  // replaced by the build; unchanged in the source page
const ID_PREFIX = "GPSDO-FW,";    // every image since 1.2.1 carries "GPSDO-FW,<version>,<variant>"

const DEVICE_ERRORS = {
  NOSPACE: "This GPSDO's chip doesn't have the 128 KB of flash that an update over the serial port needs. Nothing was installed, and the GPSDO is still running its current firmware. To update it, use a programmer such as an ST-Link: see \"Flashing the firmware\" in the README.",
  NOUPPER: "This GPSDO's chip has only 64 KB of usable flash, and an update over the serial port needs 128 KB. Nothing was installed, and the GPSDO is still running its current firmware. To update it, use a programmer such as an ST-Link: see \"Flashing the firmware\" in the README.",
  SIZE: "The image is too large for this unit, or the transfer was incomplete.",
  FLASH: "Writing the flash failed. Nothing was installed; try again.",
  CRC: "The image arrived damaged (CRC mismatch). Nothing was installed; try again.",
  IMAGE: "The file is not a firmware image for this device. Nothing was installed.",
  TIMEOUT: "The GPSDO stopped waiting for data. Nothing was installed; try again."
};

const CRC_TABLE = (() => {
  const table = new Uint32Array(256);
  for (let n = 0; n < 256; n += 1) {
    let c = n;
    for (let k = 0; k < 8; k += 1) {
      c = c & 1 ? 0xedb88320 ^ (c >>> 1) : c >>> 1;
    }
    table[n] = c >>> 0;
  }
  return table;
})();

function crc32(bytes) {
  let crc = 0xffffffff;
  for (let i = 0; i < bytes.length; i += 1) {
    crc = CRC_TABLE[(crc ^ bytes[i]) & 0xff] ^ (crc >>> 8);
  }
  return (crc ^ 0xffffffff) >>> 0;
}

function hex(value, digits) {
  return value.toString(16).toUpperCase().padStart(digits, "0");
}

function nmeaChecksum(payload) {
  let value = 0;
  for (let i = 0; i < payload.length; i += 1) {
    value ^= payload.charCodeAt(i);
  }
  return value;
}

function startCommand(size, crc) {
  const payload = `PGDOC,FWUPD,${size},${hex(crc, 8)}`;
  return `$${payload}*${hex(nmeaChecksum(payload), 2)}\r\n`;
}

// 0x7E type offset(u32 LE) length(u16 LE) data crc(u32 LE), crc over type..data
function buildFrame(type, offset, data) {
  const frame = new Uint8Array(8 + data.length + 4);
  const view = new DataView(frame.buffer);
  frame[0] = 0x7e;
  frame[1] = type.charCodeAt(0);
  view.setUint32(2, offset, true);
  view.setUint16(6, data.length, true);
  frame.set(data, 8);
  view.setUint32(8 + data.length, crc32(frame.subarray(1, 8 + data.length)), true);
  return frame;
}

// Returns an error message, or null when the file looks like a firmware image
function checkImage(image) {
  if (image.length >= 4 && image[0] === 0x7f && image[1] === 0x45 && image[2] === 0x4c && image[3] === 0x46) {
    return "This is the .elf file: choose the .bin file.";
  }
  if (image.length < 8) {
    return "The file is too small to be a firmware image.";
  }
  if (image.length > MAX_IMAGE_SIZE) {
    return "The file is too large to be a firmware image.";
  }
  const view = new DataView(image.buffer, image.byteOffset, image.byteLength);
  const sp = view.getUint32(0, true);
  const reset = view.getUint32(4, true);
  const resetAddress = reset & ~1;
  if (sp <= SRAM_BASE || sp > SRAM_END || (sp & 3) !== 0
      || (reset & 1) !== 1 || resetAddress < FLASH_BASE + 8 || resetAddress >= FLASH_BASE + image.length) {
    return "The file doesn't start like a firmware image for this device: choose a gpsdo-x.y.z-<variant>.bin file.";
  }
  return null;
}

// Collects the device's $PGDOU answers from the received text
class ReplyReader {
  constructor() {
    this.partial = "";
    this.replies = [];
    this.waiter = null;
  }

  clear() {
    this.partial = "";
    this.replies = [];
  }

  receiveText(text) {
    this.partial += text;
    const lines = this.partial.split("\n");
    this.partial = lines.pop() || "";
    if (this.partial.length > 4096) {
      this.partial = this.partial.slice(-256);
    }
    for (const raw of lines) {
      const match = /^\$PGDOU,([^*]*)\*([0-9A-Fa-f]{2})$/.exec(raw.trim());
      if (match && nmeaChecksum(`PGDOU,${match[1]}`) === parseInt(match[2], 16)) {
        this.replies.push(match[1]);
      }
    }
    this.wake();
  }

  wake() {
    if (this.waiter === null) {
      return;
    }
    const index = this.replies.findIndex(this.waiter.accept);
    if (index >= 0) {
      const reply = this.replies[index];
      this.replies.splice(0, index + 1);
      const waiter = this.waiter;
      this.waiter = null;
      clearTimeout(waiter.timer);
      waiter.resolve(reply);
    }
  }

  // Resolves with the first answer that accept() takes, or null after timeoutMs
  waitFor(accept, timeoutMs) {
    return new Promise((resolve) => {
      const timer = setTimeout(() => {
        this.waiter = null;
        resolve(null);
      }, timeoutMs);
      this.waiter = { accept, resolve, timer };
      this.wake();
    });
  }
}

function deviceError(reply) {
  const reason = reply.split(",")[1] || "";
  return new Error(DEVICE_ERRORS[reason] || `The GPSDO refused the update (${reason || reply}).`);
}

// This page's version, or null for the source page, which isn't built
function pageVersion() {
  return /^\d+\.\d+\.\d+$/.test(PAGE_VERSION) ? PAGE_VERSION : null;
}

// Compares two x.y.z versions: negative when a is older than b, 0 when equal, positive when newer
function compareVersions(a, b) {
  const pa = a.split(".").map(Number);
  const pb = b.split(".").map(Number);
  for (let i = 0; i < 3; i += 1) {
    if (pa[i] !== pb[i]) {
      return pa[i] - pb[i];
    }
  }
  return 0;
}

// Reads { version, variant } from "<version>,<variant>", or null when it isn't one
function parseId(text) {
  const match = /^(\d+\.\d+\.\d+),(AutoSave|ManualSave)$/.exec(text);
  return match ? { version: match[1], variant: match[2] } : null;
}

// Finds the version and variant an image carries, or null for an image without them
// (firmware before 1.2.1)
function imageId(image) {
  const prefix = new TextEncoder().encode(ID_PREFIX);
  outer: for (let i = 0; i + prefix.length < image.length; i += 1) {
    for (let k = 0; k < prefix.length; k += 1) {
      if (image[i + k] !== prefix[k]) {
        continue outer;
      }
    }
    let end = i + prefix.length;
    while (end < image.length && end - i < 64 && image[end] >= 0x20 && image[end] < 0x7f) {
      end += 1;
    }
    return parseId(new TextDecoder().decode(image.subarray(i + prefix.length, end)));
  }
  return null;
}

// Asks the device whether it can be updated over the serial port. Resolves with
// { maxImageSize, flashKb, version, variant } (maxImageSize 0: this unit can't; version and
// variant null from firmware before 1.2.1), or null when the firmware doesn't answer (no
// support for updates).
async function queryInfo({ write, reader }) {
  reader.clear();   // only an answer to this query counts
  for (let attempt = 1; attempt <= INFO_ATTEMPTS; attempt += 1) {
    await write(new TextEncoder().encode(INFO_QUERY));
    const reply = await reader.waitFor((r) => r.startsWith("INFO,"), INFO_TIMEOUT_MS);
    if (reply !== null) {
      const [, max, flashKb, ...rest] = reply.split(",");
      const id = parseId(rest.join(","));
      return {
        maxImageSize: parseInt(max, 10) || 0,
        flashKb: parseInt(flashKb, 10) || 0,
        version: id ? id.version : null,
        variant: id ? id.variant : null
      };
    }
  }
  return null;
}

// Sends the image. write(bytes) sends to the port, reader gets the received text,
// report(text) and progress(fraction) inform the user, cancelled() asks to stop.
async function runUpdate({ image, write, reader, report, progress, cancelled }) {
  const crc = crc32(image);
  reader.clear();
  report(`Image: ${image.length} bytes, CRC-32 ${hex(crc, 8)}`);
  report("Asking the GPSDO to receive a new firmware");
  await write(new TextEncoder().encode(startCommand(image.length, crc)));

  const ready = await reader.waitFor((r) => r.startsWith("READY") || r.startsWith("ERR"), READY_TIMEOUT_MS);
  if (ready === null) {
    throw new Error("No answer from the GPSDO. Its firmware may not support updates over the serial port yet: install this version once with pyocd.");
  }
  if (ready.startsWith("ERR")) {
    throw deviceError(ready);
  }
  const block = Math.min(parseInt(ready.split(",")[1], 10) || MAX_BLOCK, MAX_BLOCK) & ~1;
  report(`GPSDO ready, sending ${Math.ceil(image.length / block)} blocks`);

  let offset = 0;
  while (offset < image.length) {
    if (cancelled()) {
      await write(buildFrame("X", 0, new Uint8Array(0)));
      await reader.waitFor((r) => r === "ABORTED" || r.startsWith("ERR"), BLOCK_TIMEOUT_MS);
      throw new Error("Cancelled. Nothing was installed.");
    }
    const length = Math.min(block, image.length - offset);
    const frame = buildFrame("D", offset, image.subarray(offset, offset + length));
    let next = null;
    for (let attempt = 1; attempt <= BLOCK_ATTEMPTS && next === null; attempt += 1) {
      await write(frame);
      const reply = await reader.waitFor(
        (r) => r === `ACK,${offset}` || r.startsWith("NAK,") || r.startsWith("ERR"), BLOCK_TIMEOUT_MS);
      if (reply === null) {
        report(`No answer for the block at ${offset}, sending it again`);
      } else if (reply.startsWith("ERR")) {
        throw deviceError(reply);
      } else if (reply.startsWith("NAK,")) {
        // The GPSDO says where it stands: go on from there
        const expected = parseInt(reply.split(",")[1], 10);
        report(`GPSDO asked for offset ${expected} (${reply.split(",")[2] || "?"})`);
        if (Number.isInteger(expected) && expected >= 0 && expected <= image.length && expected !== offset) {
          next = expected;
        }
      } else {
        next = offset + length;
      }
    }
    if (next === null) {
      throw new Error(`The GPSDO stopped answering at offset ${offset}. Nothing was installed.`);
    }
    offset = next;
    progress(offset / image.length);
  }

  report("All blocks sent, asking the GPSDO to check and install");
  await write(buildFrame("C", 0, new Uint8Array(0)));
  const done = await reader.waitFor((r) => r === "DONE" || r.startsWith("ERR"), COMMIT_TIMEOUT_MS);
  if (done === null) {
    throw new Error("No answer to the install request. If the GPSDO restarted, check its Version screen.");
  }
  if (done.startsWith("ERR")) {
    throw deviceError(done);
  }
  report("Image checked. The GPSDO is installing it and restarts in a few seconds: keep it powered.");
}

// After DONE the device installs the image with its serial port idle, then restarts. The new
// firmware answers the info query once it runs, so an answer means it has restarted.
// Resolves with its answer (as queryInfo) when it answers within timeoutMs, null otherwise.
async function waitForRestart({ write, reader, timeoutMs = RESTART_TIMEOUT_MS }) {
  const deadline = Date.now() + timeoutMs;
  while (Date.now() < deadline) {
    reader.clear();
    try {
      const info = await queryInfo({ write, reader });
      if (info !== null) {
        return info;
      }
    } catch (error) {
      // The port can fail a write while the device restarts: keep asking
      await new Promise((resolve) => setTimeout(resolve, INFO_TIMEOUT_MS));
    }
  }
  return null;
}

// Shared with the tests (node), which have no page
if (typeof module !== "undefined") {
  module.exports = { crc32, startCommand, buildFrame, checkImage, ReplyReader, queryInfo, runUpdate, waitForRestart,
    compareVersions, parseId, imageId };
}
if (typeof document === "undefined") {
  return;
}

const elements = {
  openBtn: document.getElementById("firmwareOpenBtn"),
  menuHint: document.getElementById("firmwareMenuHint"),
  dialog: document.getElementById("firmwareDialog"),
  closeBtn: document.getElementById("firmwareCloseBtn"),
  fileInput: document.getElementById("firmwareFileInput"),
  fileInfo: document.getElementById("firmwareFileInfo"),
  startBtn: document.getElementById("firmwareStartBtn"),
  cancelBtn: document.getElementById("firmwareCancelBtn"),
  progressBar: document.getElementById("firmwareProgress"),
  status: document.getElementById("firmwareStatus"),
  log: document.getElementById("firmwareLog"),
  banner: document.getElementById("versionBanner"),
  bannerText: document.getElementById("versionBannerText"),
  bannerBtn: document.getElementById("versionBannerBtn")
};

const state = {
  image: null,
  running: false,
  cancelRequested: false,
  reader: new ReplyReader(),
  maxImageSize: 0,     // from the device; the menu item is only enabled when it is above 0
  device: null,        // the device's info answer (see queryInfo), null when unknown
  imageId: null,       // version and variant of the chosen image, null when it has none
  querying: false
};

function isConnected() {
  return window.gpsdoSerialIsConnected?.() === true;
}

function setStatus(text, tone) {
  elements.status.textContent = text;
  elements.status.className = `result ${tone}`;
}

function report(text) {
  elements.log.textContent += `[${new Date().toLocaleTimeString()}] ${text}\n`;
  elements.log.scrollTop = elements.log.scrollHeight;
}

function updateButtons() {
  elements.startBtn.disabled = state.running || state.image === null || !isConnected();
  elements.cancelBtn.disabled = !state.running;
  elements.fileInput.disabled = state.running;
  // While an update runs the dialog stays open: no close button, no Escape
  elements.closeBtn.disabled = state.running;
  elements.dialog.classList.toggle("busy", state.running);
  if ("closedBy" in elements.dialog) {
    elements.dialog.closedBy = state.running ? "none" : "closerequest";
  }
}

function describeImage(id) {
  return id ? `v${id.version} ${id.variant}` : "version not recorded (before 1.2.1)";
}

// What to point out about the chosen image against the installed firmware, or null
function imageNote(id) {
  const device = state.device;
  if (id === null || device === null || device.version === null) {
    return null;
  }
  const notes = [];
  const order = compareVersions(id.version, device.version);
  if (order < 0) {
    notes.push(`It is older than the installed v${device.version}`);
  } else if (order === 0) {
    notes.push(`v${device.version} is already installed`);
  }
  if (id.variant !== device.variant) {
    notes.push(`It is the ${id.variant} variant; the GPSDO runs ${device.variant}`);
  }
  return notes.length ? notes.join(". ") : null;
}

async function loadFile() {
  state.image = null;
  state.imageId = null;
  const file = elements.fileInput.files[0];
  if (file) {
    const image = new Uint8Array(await file.arrayBuffer());
    let problem = checkImage(image);
    if (problem === null && image.length > state.maxImageSize) {
      problem = `The image (${image.length} bytes) is larger than this unit accepts (${state.maxImageSize} bytes).`;
    }
    if (problem === null) {
      state.image = image;
      state.imageId = imageId(image);
      elements.fileInfo.textContent = `${file.name}: ${describeImage(state.imageId)}, ${image.length} bytes, CRC-32 ${hex(crc32(image), 8)}`;
      setStatus("Ready", "neutral");
      const note = imageNote(state.imageId);
      if (note) {
        elements.fileInfo.textContent += `. ${note}`;
      }
    } else {
      elements.fileInfo.textContent = `${file.name}: ${problem}`;
      setStatus("Wrong file", "fail");
    }
  } else {
    elements.fileInfo.textContent = "No file chosen";
  }
  updateButtons();
}

async function startUpdate() {
  if (state.image === null || !isConnected()) {
    return;
  }
  state.running = true;
  state.cancelRequested = false;
  elements.progressBar.value = 0;
  setStatus("Updating", "neutral");
  updateButtons();
  if (state.device !== null && state.device.flashKb === 64) {
    report("This chip reports 64 KB of flash. The GPSDO tests the flash above that first.");
  }
  try {
    await runUpdate({
      image: state.image,
      write: (bytes) => window.gpsdoSerialWriteBytes(bytes),
      reader: state.reader,
      report,
      progress: (fraction) => {
        elements.progressBar.value = Math.round(fraction * 100);
      },
      cancelled: () => state.cancelRequested || !isConnected()
    });
    elements.progressBar.value = 100;
    setStatus("Restarting", "neutral");
    report("Waiting for the GPSDO to restart");
    const info = await waitForRestart({
      write: (bytes) => window.gpsdoSerialWriteBytes(bytes),
      reader: state.reader
    });
    if (info !== null) {
      setDevice(info);
      const wanted = state.imageId;
      if (wanted === null) {
        report("The GPSDO restarted with the new firmware. This image doesn't record its version: check the Version screen.");
        setStatus("Installed", "pass");
      } else if (info.version === wanted.version && info.variant === wanted.variant) {
        report(`The GPSDO restarted with v${info.version} ${info.variant}.`);
        setStatus(`Installed v${info.version}`, "pass");
      } else {
        const running = info.version ? `v${info.version} ${info.variant}` : "a firmware that doesn't report its version";
        report(`The GPSDO restarted, but it runs ${running}, not v${wanted.version} ${wanted.variant}. Try the update again.`);
        setStatus("Wrong version", "fail");
      }
    } else {
      report("The GPSDO hasn't answered since installing. Check that it is running and look at its Version screen; if it stays blank, program it with pyocd.");
      setStatus("No answer", "fail");
    }
  } catch (error) {
    report(error.message);
    setStatus("Not installed", "fail");
  } finally {
    state.running = false;
    updateButtons();
  }
}

elements.fileInput.addEventListener("change", loadFile);
elements.startBtn.addEventListener("click", startUpdate);
elements.cancelBtn.addEventListener("click", () => {
  state.cancelRequested = true;
  report("Cancelling after the current block");
});

elements.bannerBtn.addEventListener("click", () => elements.openBtn.click());

elements.openBtn.addEventListener("click", () => {
  if (!elements.dialog.open) {
    elements.dialog.showModal();
  }
});
elements.closeBtn.addEventListener("click", () => {
  if (!state.running) {
    elements.dialog.close();
  }
});
// Escape asks to close the dialog: refuse while an update runs
elements.dialog.addEventListener("cancel", (event) => {
  if (state.running) {
    event.preventDefault();
  }
});
// Leaving or reloading the page mid-update would stop the transfer
window.addEventListener("beforeunload", (event) => {
  if (state.running) {
    event.preventDefault();
  }
});

// The menu item is enabled only when the connected device says it can be updated; otherwise
// its hint says why. reason: null (available) or the text to show.
function setAvailability(reason) {
  elements.openBtn.disabled = reason !== null;
  elements.menuHint.textContent = reason ?? "";
  elements.menuHint.hidden = reason === null;
  if (reason !== null && elements.dialog.open && !state.running) {
    elements.dialog.close();
  }
}

// Keeps the device's info answer and shows whether it matches this page
function setDevice(info) {
  state.device = info;
  renderBanner();
}

function renderBanner() {
  const page = pageVersion();
  const device = state.device;
  let text = null;
  let offerUpdate = false;
  if (page !== null && device !== null && isConnected()) {
    if (device.version === null) {
      text = `This GPSDO runs firmware v1.2.0 or earlier; this page is v${page}. Update the firmware so they match.`;
      offerUpdate = true;
    } else {
      const order = compareVersions(device.version, page);
      if (order < 0) {
        text = `This GPSDO runs firmware v${device.version}; this page is v${page}. Update the firmware so they match.`;
        offerUpdate = true;
      } else if (order > 0) {
        text = `This page is v${page}, older than the GPSDO's firmware v${device.version}. Use gpsdo-monitor-${device.version}.html from the same release as the firmware.`;
      }
    }
  }
  if (offerUpdate && state.maxImageSize === 0) {
    // Too little flash for an update over the serial port
    text = text.replace("Update the firmware so they match.", "Update the firmware with a debug probe so they match.");
    offerUpdate = false;
  }
  elements.banner.hidden = text === null;
  elements.bannerText.textContent = text ?? "";
  elements.bannerBtn.hidden = !offerUpdate;
}

async function checkSupport() {
  if (state.querying || state.running) {
    return;
  }
  state.querying = true;
  setAvailability("Checking…");
  try {
    // Let the port settle after opening
    await new Promise((resolve) => setTimeout(resolve, 300));
    const info = isConnected()
      ? await queryInfo({ write: (bytes) => window.gpsdoSerialWriteBytes(bytes), reader: state.reader })
      : null;
    state.maxImageSize = info ? info.maxImageSize : 0;
    setDevice(info);
    if (!isConnected()) {
      setAvailability("Connect a GPSDO first");
    } else if (info === null) {
      setAvailability("This firmware can't be updated over the serial port");
    } else if (state.maxImageSize === 0) {
      setAvailability(`Only ${info.flashKb} KB of flash: update with a programmer (ST-Link)`);
    } else {
      setAvailability(null);
    }
  } catch (error) {
    state.maxImageSize = 0;
    setDevice(null);
    setAvailability("This firmware can't be updated over the serial port");
  } finally {
    state.querying = false;
  }
}

function connectionChanged(connected) {
  if (connected) {
    checkSupport();
  } else if (!state.running) {
    state.maxImageSize = 0;
    setDevice(null);
    setAvailability("Connect a GPSDO first");
  }
  updateButtons();
}

window.firmwareReceiveText = (text) => state.reader.receiveText(text);
window.firmwareSetConnectionStatus = connectionChanged;

setAvailability("Connect a GPSDO first");
updateButtons();
})();
