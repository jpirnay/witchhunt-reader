// Witch Reader web flasher.
//
// Writes a release's full-install image (bootloader, partition table, otadata and firmware, from
// 0x0), or just the firmware at 0x10000 with otadata reset, or a local .bin, over WebSerial with
// esptool-js (Espressif, Apache-2.0), then optionally installs the web interface over the same
// cable. The page and the images of the releases it offers come from GitHub Pages
// (scripts/stage_flasher_site.py writes releases.json); nothing else is fetched.
//
// The two resets that leave the ROM loader are written from Espressif's Technical Reference Manuals,
// since esptool-js 0.7.0 has no watchdog reset and its hard reset never raises RTS:
//   - RTS: the USB Serial/JTAG controller's CDC-ACM line states, ESP32-C3 TRM v1.4, Chapter 30
//     USB Serial/JTAG Controller, Table 30.3-2 "CDC-ACM Settings with RTS and DTR" and Table 30.4-2
//     "Reset SoC into Booting" (ESP32-S3 TRM v1.8: Chapter 33, Table 33.4-4);
//   - the RTC watchdog (RWDT): ESP32-S3 TRM v1.8, Chapter 10 Low-power Management (RTC_CNTL),
//     Registers 10.32/10.33/10.38, Chapter 13 Watchdog Timers, 13.2.2.3 Write Protection, and the
//     base address in Table 4.3-3. See watchdogResetS3() for the one value the TRM does not document.

import { ESPLoader, Transport } from "esptool-js";
import * as lib from "./lib.js";
import { DeviceLink, installPostFlash, sleep } from "./serial-link.js";

const ESPRESSIF_VID = 0x303a;
const $ = (id) => document.getElementById(id);

const state = {
  releases: [], // releases.json's, newest first
  packs: [], // language and hyphenation packs staged on this site
  manifest: null, // the selected one of them
  showPre: false,
  releaseNotice: null, // why the page did not open with the release its address named
  board: lib.BOARDS[0],
  port: null,
  transport: null,
  loader: null,
  chip: null,
  sdm: false, // Secure Download Mode: writes only, no reads, no stub
  locked: null, // why writing would leave the device unbootable, if it would
  flashSize: null,
  mac: null, // the connected chip's, to tell whether `backup` is of this device
  backup: null, // { name, mac, url } of the whole-flash backup saved on this page
  table: undefined, // entries read at 0x8000; null when there is no valid table
  tableKind: null,
  custom: null, // { bytes, info } of the chosen local .bin
  customWeb: null, // { name, data } of the chosen local web bundle
  pendingAfter: null, // { bundle, files } waiting for "Pick the device again"
  busy: false,
};

// ---- Log and messages ---------------------------------------------------------------------------

function log(text) {
  const pre = $("log");
  pre.textContent += text + "\n";
  pre.scrollTop = pre.scrollHeight;
}

const terminal = {
  clean() {},
  writeLine: (data) => log(data),
  write: (data) => log(data),
};

function note(parent, kind, ...parts) {
  const div = document.createElement("div");
  div.className = "note " + kind;
  for (const part of parts) div.append(part);
  parent.append(div);
  return div;
}

function status(text) {
  $("status").textContent = text;
}

// A device that cannot be reached, refuses writes or would not start what is written: some X4 Pro
// units are locked by eFuses to SD-card updates.
function lockedNote(parent, lead) {
  const app = boardImages().app;
  const parts = [lead, " It can only be updated from the SD card: copy "];
  if (app) {
    const a = link(app.file, app.file.split("/").pop());
    a.download = app.file.split("/").pop();
    parts.push(a);
  } else {
    parts.push("the release's firmware .bin for this device");
  }
  parts.push(" to the card's top folder and install it on the device, under Settings > System > System Update > " +
    "SD Card Firmware Update on the original firmware, or Settings > System > SD Firmware Update on Witch Reader.");
  return note(parent, "bad", ...parts);
}

function link(href, text) {
  const a = document.createElement("a");
  a.href = href;
  a.textContent = text;
  return a;
}

// ---- Releases -----------------------------------------------------------------------------------

async function loadReleases() {
  try {
    const res = await fetch("releases.json", { cache: "no-cache" });
    if (!res.ok) throw new Error(res.status);
    const index = await res.json();
    state.releases = Array.isArray(index.releases) ? index.releases : [];
    state.packs = Array.isArray(index.packs) ? index.packs : [];
  } catch (e) {
    state.releases = [];
    state.packs = [];
  }
  renderPacks();
  const rel = $("release");
  const latest = lib.defaultRelease(state.releases);
  if (!latest) {
    rel.textContent = "No release images on this site: only a custom file can be written.";
    return;
  }
  rel.textContent = "Latest release: ";
  rel.append(latest.url ? link(latest.url, latest.name) : latest.name);
  $("release-row").hidden = false;
  $("show-pre-box").hidden = !state.releases.some((r) => r.prerelease);

  const wanted = new URLSearchParams(location.search).get("release");
  const start = lib.initialRelease(state.releases, wanted);
  if (start.missing) {
    state.releaseNotice = `This page does not offer release ${start.missing}, only the ones listed here.`;
    log(`?release=${start.missing}: not on this site`);
  }
  state.showPre = start.showPre;
  $("show-pre").checked = start.showPre;
  selectRelease(start.release);
}

function selectRelease(release) {
  state.manifest = release;
  // Update only keeps the table the device has when it is this release's.
  if (state.loader && state.table !== undefined) state.tableKind = lib.classifyTable(state.table, oursTable());
  // The address names the release, for a link to it; the default needs no name.
  const url = new URL(location.href);
  if (release === lib.defaultRelease(state.releases)) url.searchParams.delete("release");
  else url.searchParams.set("release", release.tag);
  history.replaceState(null, "", url);
  renderReleases();
}

function renderReleases() {
  const select = $("release-select");
  select.replaceChildren();
  for (const o of lib.releaseOptions(state.releases, { boardId: state.board.id, showPre: state.showPre })) {
    const option = document.createElement("option");
    option.value = o.tag;
    option.textContent = o.text;
    option.disabled = o.disabled;
    select.append(option);
  }
  const m = state.manifest;
  if (!m) return;
  select.value = m.tag;

  const info = $("release-info");
  info.replaceChildren();
  if (state.releaseNotice) note(info, "warn", state.releaseNotice);
  const notes = m.url ? [" ", link(m.url, "Release notes"), "."] : [];
  switch (lib.releaseKind(state.releases, m)) {
    case "latest":
      break;
    case "older":
      note(info, "warn", "An older release, to go back to when a newer one misbehaves. Settings added since are " +
        "dropped when it saves the settings, so after the next update they may be back at their defaults. Its " +
        "update check offers the latest release again.", ...notes);
      break;
    case "pre":
      note(info, "warn", "A pre-release: a test version ahead of the latest release, which may still have bugs.",
        ...notes);
      break;
  }
  if (!lib.releaseHasBoard(m, state.board.id)) {
    note(info, "bad", `This release has nothing for the ${state.board.label}: pick another release.`);
  }

  const links = $("app-links");
  links.textContent = "Firmware images of this release: ";
  let listed = 0;
  for (const b of lib.BOARDS) {
    const app = m.boards[b.id] && m.boards[b.id].app;
    if (!app) continue;
    if (listed++) links.append(", ");
    const a = link(app.file, b.label);
    a.download = app.file.split("/").pop();
    links.append(a);
  }
}

async function fetchImage(entry) {
  const res = await fetch(entry.file, { cache: "no-cache" });
  if (!res.ok) throw new Error(`could not load ${entry.file} (${res.status})`);
  const data = new Uint8Array(await res.arrayBuffer());
  const sha = lib.toHex(new Uint8Array(await crypto.subtle.digest("SHA-256", data)));
  if (data.length !== entry.size || sha !== entry.sha256) throw new Error(`${entry.file} is not the file the release lists`);
  return data;
}

const packSizeText = (bytes) => (bytes < 1024 ? `${bytes} B` : lib.sizeText(bytes));

function renderPacks() {
  const box = $("packs-box");
  const select = $("pack-lang");
  select.replaceChildren();
  if (!state.packs.length) {
    box.hidden = true;
    return;
  }
  for (const p of state.packs) {
    const option = document.createElement("option");
    option.value = p.id;
    option.textContent = lib.packOptionText(p);
    select.append(option);
  }
  const preferred = lib.defaultPackId(state.packs, navigator.languages || [navigator.language]);
  if (preferred) select.value = preferred;
  syncPackChecks();
  box.hidden = false;
}

function selectedPack() {
  const id = $("pack-lang").value;
  return state.packs.find((p) => p.id === id) || null;
}

function syncPackChecks() {
  const pack = selectedPack();
  $("pack-ui").checked = !!(pack && pack.ui);
  $("pack-hyph").checked = !!(pack && pack.hyph);
}

// ---- Board picker -------------------------------------------------------------------------------

function renderBoards() {
  const box = $("boards");
  for (const b of lib.BOARDS) {
    const label = document.createElement("label");
    label.className = "board-card";
    const input = document.createElement("input");
    input.type = "radio";
    input.name = "board";
    input.value = b.id;
    input.checked = b === state.board;
    input.addEventListener("change", () => {
      state.board = b;
      renderBoardNote();
      if (state.manifest) renderReleases();
      refresh();
    });
    const name = document.createElement("span");
    name.className = "board-name";
    name.textContent = b.label;
    const meta = document.createElement("small");
    meta.className = "board-meta";
    meta.textContent = b.experimental ? `${b.chip} · experimental` : b.chip;
    label.append(input, name, meta);
    box.append(label);
  }
  renderBoardNote();
}

function renderBoardNote() {
  const box = $("board-note");
  box.replaceChildren();
  if (!state.board.experimental) return;
  note(box, "warn", `Experimental: Witch Reader is built for the ${state.board.label}, but has not been run on ` +
    "one by its developers. It may not start, sleep or wake properly. Back up the whole flash first (step 2), " +
    "so you can go back, and ", link("https://github.com/jpirnay/witchhunt-reader/issues", "report"),
    " what works and what does not.");
}

const boardImages = () => (state.manifest && state.manifest.boards[state.board.id]) || { app: null, full: null };

// ---- Connect ------------------------------------------------------------------------------------

// "Reset SoC into Booting" (ESP32-C3 TRM v1.4, Table 30.4-2): clear DTR, clear RTS (download flag
// cleared), set RTS (RTS=1, DTR=0: reset), clear RTS (exit reset). esptool-js 0.7.0's hard reset
// only clears RTS, which on a USB Serial/JTAG port whose lines are already low changes nothing.
class RtsHardReset {
  constructor(transport) {
    this.transport = transport;
  }
  async reset() {
    await this.transport.setDTR(false);
    await this.transport.setRTS(false);
    await this.transport.setRTS(true);
    await sleep(100);
    await this.transport.setRTS(false);
  }
}

async function connect() {
  if (!("serial" in navigator)) return;
  const dev = $("device");
  dev.replaceChildren();
  let port;
  try {
    port = await navigator.serial.requestPort({ filters: [{ usbVendorId: ESPRESSIF_VID }] });
  } catch (e) {
    return; // the user closed the picker
  }
  setBusy(true);
  status("Connecting...");
  state.port = port;
  state.transport = new Transport(port, false);
  state.loader = new ESPLoader({
    transport: state.transport,
    baudrate: 921600,
    romBaudrate: 115200,
    terminal,
    resetConstructors: { hardReset: (transport) => new RtsHardReset(transport) },
  });
  try {
    await state.loader.main();
  } catch (e) {
    log("connect: " + (e && e.message ? e.message : e));
    await dropConnection();
    note(dev, "warn", "The device's ROM loader did not answer (" + String(e && e.message ? e.message : e) + "). " +
      "Wake the device, close other programs that use the port, and try again.");
    lockedNote(dev, "If it never answers, this device is probably locked.");
    status("");
    setBusy(false);
    return;
  }
  state.chip = state.loader.chip.CHIP_NAME;
  state.sdm = !!state.loader.secureDownloadMode;
  state.mac = null;
  if (!state.sdm) {
    try {
      state.mac = await state.loader.chip.readMac(state.loader);
    } catch (e) {
      log("MAC: not available (" + (e && e.message ? e.message : e) + ")");
    }
  }
  await readSecurity();
  await readFlashLayout();
  $("connect").hidden = true;
  $("disconnect").hidden = false;
  status("");
  setBusy(false);
}

async function readSecurity() {
  state.locked = null;
  try {
    const info = await state.loader.getSecurityInfo();
    const flags = Object.entries(info.parsedFlags || {}).filter(([, on]) => on).map(([name]) => name);
    log(`security info: flags 0x${info.flags.toString(16)} [${flags.join(", ") || "none"}], ` +
      `flash_crypt_cnt ${info.flashCryptCnt}, key purposes [${info.keyPurposes.join(", ")}]`);
    // Flash encryption is on while an odd number of SPI_BOOT_CRYPT_CNT bits is set.
    const crypt = info.flashCryptCnt.toString(2).split("1").length - 1;
    if (info.parsedFlags && info.parsedFlags.SECURE_BOOT_EN) state.locked = "Secure Boot is enabled";
    else if (crypt % 2 === 1) state.locked = "flash encryption is enabled";
  } catch (e) {
    log("security info: not available (" + (e && e.message ? e.message : e) + ")");
  }
}

async function readFlashLayout() {
  state.table = undefined;
  state.tableKind = null;
  state.flashSize = null;
  if (state.sdm) {
    state.tableKind = {
      kind: "unknown",
      why: "the chip is in Secure Download Mode (locked by an eFuse): it takes writes but refuses to be read",
    };
    return;
  }
  try {
    state.flashSize = await state.loader.detectFlashSize();
  } catch (e) {
    log("flash size: " + e);
  }
  try {
    const blob = await state.loader.readFlash(lib.TABLE_OFFSET, lib.TABLE_SIZE);
    state.table = lib.parseTable(blob);
    if (state.table) log("partition table:\n" + lib.describeTable(state.table));
    state.tableKind = lib.classifyTable(state.table, oursTable());
  } catch (e) {
    log("read partition table: " + (e && e.message ? e.message : e));
    state.tableKind = { kind: "unknown", why: "the chip refused to read its flash" };
  }
}

// Where a firmware image alone goes on the connected device: our table or Onyx's Picco table.
function appTarget() {
  return state.tableKind && state.table ? lib.appTarget(state.tableKind, state.table) : null;
}

// The release's table, or the one in a chosen custom full image.
function oursTable() {
  if (state.manifest && state.manifest.table) return state.manifest.table;
  if (state.custom && state.custom.info.kind === "full") return state.custom.info.table;
  return null;
}

async function dropConnection() {
  try {
    if (state.transport) await state.transport.disconnect();
  } catch (e) {
    // already closed
  }
  state.transport = null;
  state.loader = null;
  state.chip = null;
  state.mac = null;
  state.table = undefined;
  state.tableKind = null;
  $("connect").hidden = false;
  $("disconnect").hidden = true;
}

// ---- What can be written ------------------------------------------------------------------------

function refresh() {
  const dev = $("device");
  const plan = $("plan");
  plan.replaceChildren();
  const imgs = boardImages();
  const mode = document.querySelector('input[name="mode"]:checked').value;
  $("custom").hidden = mode !== "custom";

  if (state.loader) {
    dev.replaceChildren();
    const p = document.createElement("p");
    p.textContent = `Connected: ${state.chip}` + (state.flashSize ? `, ${state.flashSize} flash` : "") +
      (state.sdm ? ", Secure Download Mode" : "") + ".";
    dev.append(p);
    if (state.chip !== state.board.chip) {
      note(dev, "bad", `This is an ${state.chip}, but the ${state.board.label} has an ${state.board.chip}. ` +
        "Pick the right device above, or connect the right one.");
    }
    if (state.locked) {
      lockedNote(dev, `This device is locked: ${state.locked}, so firmware written over USB would not start on it.`);
    }
    if (state.tableKind) {
      const t = state.tableKind;
      const layout = lib.layoutNote(t, state.chip);
      if (layout) {
        const parts = [layout.text];
        if (layout.choices) {
          const list = document.createElement("ul");
          for (const choice of layout.choices) {
            const item = document.createElement("li");
            item.textContent = choice;
            list.append(item);
          }
          parts.push(list);
        }
        note(dev, layout.level, ...parts);
      } else if (state.table === undefined) {
        note(dev, "warn", `Partition table: unknown, because ${t.why}. Use the full install.`);
      } else {
        note(dev, "warn", `Partition table: ${t.why}. Use the full install.`);
      }
    }
  }

  for (const input of document.querySelectorAll("input")) input.disabled = false;
  $("release-select").disabled = false;
  $("pack-lang").disabled = false;
  $("connect").disabled = !("serial" in navigator);
  $("disconnect").disabled = false;
  $("reconnect").disabled = false;
  const fullInput = document.querySelector('input[name="mode"][value="full"]');
  const updateInput = document.querySelector('input[name="mode"][value="update"]');
  fullInput.disabled = !imgs.full;
  $("full-info").textContent = imgs.full
    ? "The boot loader, the partition table and the firmware, written from the start of the flash. Needed when " +
      "the device runs other firmware, or an old layout of this one, and the fix when Witch Reader shows " +
      "Emergency mode."
    : "This release has no full-install image for this device. Use update only on a device that already runs " +
      "Witch Reader, or a custom file.";
  const target = appTarget();
  updateInput.disabled = !imgs.app || (state.loader && !target);
  $("update-info").textContent = !imgs.app
    ? "This release has no firmware image for this device."
    : target && target.onyx
      ? "Just the firmware, into Onyx's app slot, with the boot selection pointing at it. Onyx's boot loader, " +
        "recovery and partition table stay. Witch Reader cannot update itself on that table, so its later updates " +
        "come from here too."
      : "Just the firmware. Only for a device that already has this reader's partition table, or a BOOX Picco on " +
        "Onyx's partition table" + (state.loader && !target ? ": this one has neither." : ".");
  if (document.querySelector('input[name="mode"]:checked').disabled) {
    const firstFree = [fullInput, updateInput].find((i) => !i.disabled);
    (firstFree || document.querySelector('input[name="mode"][value="custom"]')).checked = true;
    return refresh();
  }
  // A copy of the whole flash covers all of it, and brings back firmware this release's pages may not fit.
  const restore = mode === "custom" && state.custom && state.custom.whole;
  $("erase").disabled = state.sdm || !isFullWrite(mode) || restore;
  if ($("erase").disabled) $("erase").checked = false;
  $("web").disabled = !webBundleFor(mode) || restore;
  if ($("web").disabled) $("web").checked = false;
  $("install-packs").disabled = !state.packs.length || restore;
  if ($("install-packs").disabled) $("install-packs").checked = false;
  const showPacks = $("install-packs").checked && !!state.packs.length;
  $("packs-picker").hidden = !showPacks;
  if (showPacks) {
    const pack = selectedPack();
    $("pack-ui").disabled = !(pack && pack.ui);
    if ($("pack-ui").disabled) $("pack-ui").checked = false;
    $("pack-hyph").disabled = !(pack && pack.hyph);
    if ($("pack-hyph").disabled) $("pack-hyph").checked = false;
    const chosen = lib.selectedPackEntries(pack, { ui: $("pack-ui").checked, hyph: $("pack-hyph").checked });
    if (chosen.length) {
      const totalBytes = chosen.reduce((n, f) => n + f.size, 0);
      const names = chosen.map((f) => `${f.name} (${packSizeText(f.size)})`).join(" and ");
      $("pack-info").textContent = `Copies ${names} (${packSizeText(totalBytes)} total) to the SD card.`;
    } else {
      $("pack-info").textContent = "Pick Interface language, Hyphenation, or both to copy.";
    }
  }

  $("backup-box").hidden = !state.loader;
  const backupBlocked = state.sdm
    ? "Secure Download Mode takes writes but refuses reads, so this device cannot be backed up over USB."
    : !lib.flashSizeBytes(state.flashSize)
      ? "The device did not report its flash size, so the page does not know how much to read."
      : null;
  $("backup").disabled = !!backupBlocked;
  if (backupBlocked) $("backup-info").textContent = backupBlocked;

  const problem = writeProblem(mode);
  if (problem) note(plan, "warn", problem);
  $("write").disabled = !!problem;
  if (state.busy) {
    for (const el of document.querySelectorAll("input, button, select")) el.disabled = true;
  }
}

const isFullWrite = (mode) => mode === "full" || (mode === "custom" && state.custom && state.custom.info.kind === "full");

function webBundleFor(mode) {
  if (mode === "custom") return state.customWeb || (state.manifest && state.manifest.web);
  return state.manifest && state.manifest.web;
}

function writeProblem(mode) {
  if (!state.loader) return "Connect the device first.";
  if (state.chip !== state.board.chip) return "The connected chip does not match the device picked above.";
  if (state.locked) return "This device is locked; update it from the SD card.";
  if (state.tableKind && state.tableKind.onyx && state.board.id !== "picco") {
    return "This device has the BOOX Picco's partition table: pick the BOOX Picco above.";
  }
  if (mode === "custom") {
    if (!state.custom) return "Choose a .bin file.";
    const info = state.custom.info;
    if (info.kind === "unknown") return `That file is ${info.why}.`;
    if (info.chip !== state.chip) return `That file is built for an ${info.chip}, this device is an ${state.chip}.`;
    if (state.custom.whole) {
      const from = state.custom.backupOf;
      if (from && from.board !== state.board.id) {
        return `That copy was saved from a ${boardLabel(from.board)}; the device picked above is the ` +
          `${state.board.label}.`;
      }
      const flash = lib.flashSizeBytes(state.flashSize);
      if (flash && flash !== state.custom.bytes.length) {
        const size = lib.sizeText(state.custom.bytes.length);
        return `That copy is of a ${size} flash; this device has ${state.flashSize}.`;
      }
      return null;
    }
    if (info.kind === "app" && !appTarget()) {
      return "A firmware image alone needs this reader's partition table on the device, or Onyx's on a BOOX " +
        "Picco, which it does not have (or which could not be read). Use a full image.";
    }
  }
  if (isFullWrite(mode) && state.flashSize && state.flashSize !== "16MB") {
    return `The images are made for 16 MB of flash; this device reports ${state.flashSize}.`;
  }
  return null;
}

// ---- Custom file --------------------------------------------------------------------------------

async function chooseCustom(file) {
  state.custom = null;
  const info = $("custom-info");
  info.textContent = "";
  if (file) {
    const bytes = new Uint8Array(await file.arrayBuffer());
    const detected = lib.detectImage(bytes);
    const whole = lib.isWholeFlashImage(detected, bytes.length);
    const backupOf = whole ? lib.parseBackupName(file.name) : null;
    state.custom = { bytes, info: detected, name: file.name, whole, backupOf };
    if (whole) {
      const from = state.custom.backupOf;
      info.textContent = `${file.name}: a copy of a whole ${lib.sizeText(bytes.length)} flash for the ` +
        `${detected.chip}` + (from ? `, saved from the ${boardLabel(from.board)} ${from.mac} on ${from.date}` : "") +
        ". It is not an install: written, it puts back everything the copy holds, boot loader, partition table, " +
        "firmware and the device's own data, over everything on the device. The web interface and language packs " +
        "are not installed afterwards.";
    } else if (detected.kind === "full") {
      info.textContent = `${file.name}: a full image for the ${detected.chip}, ${bytes.length} bytes, written from 0x0.`;
    } else if (detected.kind === "app") {
      info.textContent = `${file.name}: a firmware image for the ${detected.chip}, ${bytes.length} bytes, ` +
        "written into the device's app slot, with the boot selection pointing at it.";
    } else {
      info.textContent = `${file.name}: ${detected.why}.`;
    }
    if (state.loader && state.table !== undefined) state.tableKind = lib.classifyTable(state.table, oursTable());
  }
  refresh();
}

async function chooseCustomWeb(file) {
  state.customWeb = null;
  if (file) {
    const data = new Uint8Array(await file.arrayBuffer());
    const sha = lib.toHex(new Uint8Array(await crypto.subtle.digest("SHA-256", data)));
    if (lib.bundleNameMatches(file.name, sha)) state.customWeb = { name: file.name, data };
    else log(`${file.name}: not a web bundle whose name matches its SHA-256; ignored`);
  }
  refresh();
}

// ---- Backup -------------------------------------------------------------------------------------

// The whole flash as a file on this computer, every piece checked against the chip's own MD5
// (lib.readWholeFlash). Written back with Custom file it is a full image like any other, so the
// device returns to what it holds now.
async function backup() {
  const size = lib.flashSizeBytes(state.flashSize);
  const result = $("backup-result");
  const progress = $("backup-progress");
  result.replaceChildren();
  if (!state.loader || !size) return;
  setBusy(true);
  progress.value = 0;
  progress.hidden = false;
  const started = Date.now();
  try {
    const image = await lib.readWholeFlash({
      size,
      read: (addr, len) => state.loader.readFlash(addr, len),
      chipMd5: (addr, len) => state.loader.flashMd5sum(addr, len),
      onRetry: (addr, e) => log(`backup: 0x${addr.toString(16)} read again (${e && e.message ? e.message : e})`),
      onProgress: (done, total) => {
        progress.value = (100 * done) / total;
      },
    });
    const sha = lib.toHex(new Uint8Array(await crypto.subtle.digest("SHA-256", image)));
    const name = lib.backupFileName(state.board.id, state.mac, new Date());
    if (state.backup) URL.revokeObjectURL(state.backup.url);
    state.backup = { name, mac: state.mac, url: URL.createObjectURL(new Blob([image])) };
    const seconds = Math.round((Date.now() - started) / 1000);
    log(`backup: ${name}, ${size} bytes in ${seconds} s, md5 ${lib.md5Hex(image)}, sha256 ${sha}`);
    const a = link(state.backup.url, name);
    a.download = name;
    note(result, "ok", "Saved the whole flash (" + state.flashSize + ", every piece checked against the chip) as ", a,
      `. SHA-256 ${sha}. Keep it somewhere safe; if the download did not start, save it from that link. To leave ` +
      "without writing, press Disconnect: it restarts the device.");
    a.click();
  } catch (e) {
    log("backup: " + (e && e.message ? e.message : e));
    note(result, "bad", "The backup failed (" + (e && e.message ? e.message : e) + "); nothing was saved. " +
      "Reconnect and try again.");
  } finally {
    progress.hidden = true;
    setBusy(false);
  }
}

// ---- Write --------------------------------------------------------------------------------------

const boardLabel = (id) => (lib.BOARDS.find((b) => b.id === id) || { label: id }).label;

// The confirmation for a copy of the whole flash: it is not an install, and it may be another unit's.
function restoreText() {
  const { name, backupOf: from } = state.custom;
  const lines = [`Write ${name} over the whole flash of the ${state.board.label}?`, "",
    "This is a copy of a whole flash, not an install. It replaces everything on the device: the boot loader, the " +
    "partition table, the firmware and the data in the device's own memory (settings, Wi-Fi passwords, " +
    "calibration), with what the copy holds" + (from ? `, as it was on ${from.date}` : "") + ". The SD card is not " +
    "touched."];
  if (from && state.mac && from.mac !== state.mac) {
    lines.push("", `The copy was saved from another device (${from.mac}), not from this one (${state.mac}). This ` +
      "one would take over that device's own data. Write it only if that is what you want.");
  } else if (from && state.mac) {
    lines.push("", "The copy was saved from this device.");
  }
  if (state.backup && state.mac && state.backup.mac === state.mac && state.backup.name !== name) {
    lines.push("", `What the device holds now was saved on this page as ${state.backup.name}.`);
  } else if (!(state.backup && state.mac && state.backup.mac === state.mac)) {
    lines.push("", "What the device holds now was not saved on this page; it is lost unless you have a copy.");
  }
  return lines.join("\n");
}

async function buildPlan(mode) {
  const imgs = boardImages();
  const ourOtadata = async () =>
    state.manifest && state.manifest.otadata
      ? fetchImage(state.manifest.otadata)
      : new Uint8Array(lib.OTADATA_SIZE).fill(0xff); // erased otadata also boots app0 on our table
  const appWrite = async (data) => {
    const target = appTarget();
    if (!target) throw new Error("the device's partition table takes no firmware image alone");
    // On Onyx's table an erased otadata starts Onyx's recovery, so the selection is always written.
    const plan = lib.appWritePlan(target, data, target.onyx ? lib.otadataSelectingFirstSlot() : await ourOtadata());
    if (plan.error) throw new Error(plan.error);
    return plan.files;
  };
  if (mode === "full") {
    const data = await fetchImage(imgs.full);
    const info = lib.detectImage(data);
    if (info.kind !== "full" || info.chip !== state.chip) throw new Error("the full image does not match this device");
    return { files: [{ data, address: 0 }], what: `the full install of ${state.manifest.name}` };
  }
  if (mode === "update") {
    const data = await fetchImage(imgs.app);
    const info = lib.detectImage(data);
    if (info.kind !== "app" || info.chip !== state.chip) throw new Error("the firmware image does not match this device");
    return { files: await appWrite(data), what: `the firmware of ${state.manifest.name}` };
  }
  const { bytes, info, name } = state.custom;
  if (info.kind === "full") return { files: [{ data: bytes, address: 0 }], what: name };
  return { files: await appWrite(bytes), what: name };
}

function confirmText(mode, plan) {
  if (mode === "custom" && state.custom.whole) return restoreText();
  const lines = [`Write ${plan.what} to the ${state.board.label}?`];
  const onyxApp = !isFullWrite(mode) && appTarget() && appTarget().onyx;
  const replacesOther = (isFullWrite(mode) && state.tableKind && state.tableKind.kind !== "ours") || onyxApp;
  if (isFullWrite(mode)) {
    if (state.tableKind && state.tableKind.kind !== "ours") {
      lines.push("", "This replaces the firmware that is on it now. Anything the old firmware kept in the device's " +
        "memory (on original firmware: its Wi-Fi passwords and settings) is lost; the SD card is not touched. " +
        "There is no way back without a backup of the whole flash.");
      if (state.tableKind.onyx && mode === "full") {
        lines.push("", "On this Picco that includes Onyx's boot loader and its recovery. Witch Reader then updates " +
          "itself, over Wi-Fi and from the SD card.");
      }
    } else {
      lines.push("", "The SD card is not touched.");
    }
    if ($("erase").checked) lines.push("", "The whole flash is erased first.");
  } else if (onyxApp) {
    lines.push("", "It goes into Onyx's app slot. Onyx's boot loader, recovery and partition table stay. The " +
      "firmware in that slot is replaced: if that is still Onyx's own, only a backup of the whole flash brings it " +
      "back.",
    "", "Witch Reader cannot update itself on this table: update it from this page again.");
  }
  if (replacesOther) {
    if (state.backup && state.mac && state.backup.mac === state.mac) {
      lines.push("", `This device's whole flash was saved on this page as ${state.backup.name}.`);
    } else {
      lines.push("", "No backup of this device's whole flash was saved on this page. If you may want what is on it " +
        "now back, cancel and use Back up the whole flash (step 2) first.");
    }
  }
  return lines.join("\n");
}

async function write() {
  const mode = document.querySelector('input[name="mode"]:checked').value;
  const after = $("after");
  after.replaceChildren();
  $("reconnect").hidden = true;
  let plan;
  setBusy(true);
  try {
    status("Loading the image...");
    plan = await buildPlan(mode);
  } catch (e) {
    note(after, "bad", "Could not prepare the image: " + (e.message || e));
    status("");
    setBusy(false);
    return;
  }
  if (!window.confirm(confirmText(mode, plan))) {
    status("");
    setBusy(false);
    return;
  }
  const progress = $("progress");
  progress.hidden = false;
  progress.value = 0;
  const total = plan.files.reduce((n, f) => n + f.data.length, 0);
  const done = plan.files.map(() => 0);
  try {
    status($("erase").checked ? "Erasing the flash, then writing..." : "Writing...");
    await state.loader.writeFlash({
      fileArray: plan.files,
      flashMode: "keep",
      flashFreq: "keep",
      flashSize: "keep",
      eraseAll: $("erase").checked,
      compress: true,
      reportProgress: (i, written, size) => {
        done[i] = (written / size) * plan.files[i].data.length;
        progress.value = (100 * done.reduce((a, b) => a + b, 0)) / total;
      },
      // Secure Download Mode refuses the flash MD5 read-back.
      calculateMD5Hash: state.sdm ? undefined : (image) => lib.md5Hex(image),
    });
  } catch (e) {
    log("write: " + (e && e.message ? e.message : e));
    note(after, "warn", "Writing failed (" + (e && e.message ? e.message : e) + "). Reconnect and write again: " +
      "until a write completes, the device starts its old firmware, or none.");
    lockedNote(after, "If it fails again at the start, the device refuses writes: it is locked.");
    status("");
    await dropConnection();
    setBusy(false);
    return;
  }
  progress.value = 100;
  note(after, "ok", state.sdm ? "Written (Secure Download Mode cannot verify it)." : "Written and verified.");
  status("Restarting the device...");
  await restart();
  await dropConnection();
  refresh();

  const bundle = $("web").checked ? await webBundle(mode) : null;
  const packFiles = $("install-packs").checked ? await fetchPackFiles() : [];
  if (bundle || packFiles.length) {
    await installAfter({ bundle, files: packFiles });
  } else {
    note(after, "ok", mode === "custom" && state.custom && state.custom.whole
      ? "Done. The device starts what the copy holds now."
      : "Done. The device starts the new firmware now.");
    status("");
  }
  setBusy(false);
}

// The C3 boards leave the ROM loader by an RTS reset, the S3 boards by the RTC watchdog: on our S3
// boards an RTS reset has left the chip in the ROM loader. Secure Download Mode refuses register
// writes, so there the S3 boards take the RTS reset too.
async function restart() {
  try {
    // usingUsbOtg false: every board here is on the chip's USB Serial/JTAG port, and asking the
    // chip would read a register, which Secure Download Mode refuses.
    if (state.board.reset === "watchdog" && !state.sdm) await watchdogResetS3(state.loader);
    else await state.loader.after("hard_reset", false);
  } catch (e) {
    log("reset: " + (e && e.message ? e.message : e));
  }
}

// The RTC watchdog (RWDT) reset, ESP32-S3 TRM v1.8:
//   - Low-power Management (RTC_CNTL) at 0x6000_8000 (Table 4.3-3);
//   - RTC_CNTL_RTC_WDTWPROTECT_REG (0x00B0, Register 10.38): writing 0x50D83AA1 to
//     RTC_CNTL_WDT_WKEY lifts the write protection and any other value restores it
//     (13.2.2.3 Write Protection);
//   - RTC_CNTL_RTC_WDTCONFIG1_REG (0x009C, Register 10.33): RTC_CNTL_WDT_STG0_HOLD, stage 0's
//     timeout in RTC slow clock cycles;
//   - RTC_CNTL_RTC_WDTCONFIG0_REG (0x0098, Register 10.32): RTC_CNTL_WDT_EN (bit 31) and
//     RTC_CNTL_WDT_STG0 (bits 30:28), stage 0's action.
// Not from the TRM: the CONFIG0 value is the one `esptool --after watchdog-reset` writes, with which
// these boards are flashed. Its STG0 = 5 is outside the values Register 10.32 documents (1-4, 4 =
// reset the system and RTC), and its bits 8 and 1 lie in the field the TRM marks reserved (8:0).
// It is kept because it is the value known to work on these boards; a TRM-only value (STG0 = 4)
// is untested.
async function watchdogResetS3(loader) {
  const RTC_CNTL_BASE = 0x60008000;
  const WDTWPROTECT = RTC_CNTL_BASE + 0xb0;
  const WDTCONFIG0 = RTC_CNTL_BASE + 0x98;
  const WDTCONFIG1 = RTC_CNTL_BASE + 0x9c;
  const WDT_WKEY = 0x50d83aa1;
  log("Resetting with the RTC watchdog...");
  await loader.writeReg(WDTWPROTECT, WDT_WKEY); // unlock
  await loader.writeReg(WDTCONFIG1, 2000); // stage 0 hold
  await loader.writeReg(WDTCONFIG0, ((1 << 31) | (5 << 28) | (1 << 8) | 2) >>> 0); // enable, see above
  await loader.writeReg(WDTWPROTECT, 0); // lock
  await sleep(500);
}

async function webBundle(mode) {
  try {
    if (mode === "custom" && state.customWeb) return state.customWeb;
    const web = state.manifest && state.manifest.web;
    if (!web) return null;
    return { name: web.name, data: await fetchImage(web) };
  } catch (e) {
    note($("after"), "warn", "The web interface could not be loaded (" + (e.message || e) + "). It installs itself " +
      "the first time you open the device's web pages.");
    return null;
  }
}

// After the restart the device leaves the USB bus and comes back as a new port. The browser lets
// the page reopen a port it was granted without asking, so look for it among those.
// A port tells nothing but its USB ids, so with two Espressif devices granted the page cannot know
// which one it just wrote: then it takes the port object it flashed through if that one is back,
// and otherwise asks the user to pick the device, rather than talk to the other one.
async function findPort(timeoutMs) {
  const deadline = Date.now() + timeoutMs;
  await sleep(2000);
  while (Date.now() < deadline) {
    const ports = (await navigator.serial.getPorts()).filter((p) => p.getInfo().usbVendorId === ESPRESSIF_VID);
    const candidates = ports.length === 1 ? ports : ports.filter((p) => p === state.port);
    if (ports.length > 1 && !candidates.length) {
      log(`${ports.length} Espressif ports are granted to this page; not guessing which one was written`);
      return null;
    }
    for (const port of candidates) {
      const link = new DeviceLink(port, log);
      try {
        await link.open();
        return link;
      } catch (e) {
        // not back yet, or still the old port
      }
    }
    await sleep(1000);
  }
  return null;
}

async function fetchPackFiles() {
  const pack = selectedPack();
  const entries = lib.selectedPackEntries(pack, { ui: $("pack-ui").checked, hyph: $("pack-hyph").checked });
  const files = [];
  for (const entry of entries) {
    try {
      files.push({ ...entry, data: await fetchImage(entry) });
    } catch (e) {
      note($("after"), "warn", `Could not load ${entry.label} (${entry.name}: ${e.message || e}). ` +
        "You can install it later in the device's Font Manager.");
    }
  }
  return files;
}

async function installAfter(job, link = null) {
  const after = $("after");
  const { bundle, files } = job;
  const what = bundle && files.length
    ? "the web interface and language packs"
    : bundle
      ? "the web interface"
      : "the language packs";
  status("Waiting for the device to start...");
  link = link || (await findPort(30000));
  if (!link) {
    note(after, "warn", `The device did not come back on USB by itself. Wake it (see "If something goes wrong"), ` +
      `then press "Pick the device again" to install ${what}, or leave it: the firmware is installed.`);
    $("reconnect").hidden = false;
    state.pendingAfter = job;
    status("");
    return;
  }
  try {
    const res = await installPostFlash(link, job, (text) => status(text));
    const okParts = [];
    if (bundle) {
      log("web interface: " + (res.webError || res.web));
      if (res.web === "installed" || res.web === "already installed") {
        okParts.push(`web interface ${res.web}`);
      } else if (res.webError) {
        note(after, "warn", "The firmware is installed, but the web interface could not be installed over USB (" +
          res.webError + "). The pages install themselves the first time you open them.");
      } else if (res.web) {
        note(after, "warn", `The web interface was not installed over USB (${res.web}). The firmware is installed; ` +
          "the pages install themselves the first time you open them.");
      }
    }
    if (files.length) {
      if (res.files.length) {
        const names = res.files.map((f) => f.name).join(", ");
        log("language packs copied: " + names);
        okParts.push(`copied ${names}`);
      }
      for (const fail of res.failedFiles) {
        log(`language pack ${fail.file.name}: ${fail.error}`);
        note(after, "warn", `Could not copy ${fail.file.name} over USB (${fail.error}). ` +
          "You can install it later in the device's Font Manager.");
      }
    }
    if (okParts.length) {
      const uiCopied = res.files.some((f) => f.kind === "ui");
      const tail = uiCopied
        ? " The device restarts to Home — pick the language under Settings > System > Language if not already active."
        : res.restarted
          ? " The device restarts to Home."
          : "";
      note(after, "ok", `Done: ${okParts.join("; ")}.${tail}`);
    }
  } catch (e) {
    log("post-flash USB: " + (e && e.message ? e.message : e));
    note(after, "warn", `The firmware is installed, but ${what} could not be installed over USB (` +
      (e && e.message ? e.message : e) + "). You can install them later over Wi-Fi.");
  } finally {
    await link.close();
    status("");
  }
}

async function reconnect() {
  let port;
  try {
    port = await navigator.serial.requestPort({ filters: [{ usbVendorId: ESPRESSIF_VID }] });
  } catch (e) {
    return;
  }
  $("reconnect").hidden = true;
  const link = new DeviceLink(port, log);
  try {
    await link.open();
  } catch (e) {
    note($("after"), "bad", "Could not open the port: " + (e.message || e));
    return;
  }
  setBusy(true);
  await installAfter(state.pendingAfter, link);
  state.pendingAfter = null;
  setBusy(false);
}

// While busy every control is off; refresh() decides what is on again.
function setBusy(busy) {
  state.busy = busy;
  refresh();
}

// ---- Start --------------------------------------------------------------------------------------

async function start() {
  renderBoards();
  if (!("serial" in navigator)) {
    $("unsupported").hidden = false;
    $("connect").disabled = true;
  }
  await loadReleases();
  $("release-select").addEventListener("change", (e) => {
    state.releaseNotice = null;
    selectRelease(state.releases.find((r) => r.tag === e.target.value));
    refresh();
  });
  $("show-pre").addEventListener("change", (e) => {
    state.showPre = e.target.checked;
    if (!state.showPre && state.manifest && state.manifest.prerelease) {
      selectRelease(lib.defaultRelease(state.releases));
      refresh();
    } else {
      renderReleases();
    }
  });
  $("connect").addEventListener("click", connect);
  // Connected, the device waits in its ROM loader: after a backup, or a look at its table, it
  // would sit there until reset by hand.
  $("disconnect").addEventListener("click", async () => {
    setBusy(true);
    if (state.loader) await restart();
    await dropConnection();
    $("device").replaceChildren();
    setBusy(false);
  });
  $("write").addEventListener("click", write);
  $("backup").addEventListener("click", backup);
  $("reconnect").addEventListener("click", reconnect);
  $("custom-file").addEventListener("change", (e) => chooseCustom(e.target.files[0]));
  $("custom-web").addEventListener("change", (e) => chooseCustomWeb(e.target.files[0]));
  $("install-packs").addEventListener("change", refresh);
  $("pack-lang").addEventListener("change", () => {
    syncPackChecks();
    refresh();
  });
  $("pack-ui").addEventListener("change", refresh);
  $("pack-hyph").addEventListener("change", refresh);
  for (const input of document.querySelectorAll('input[name="mode"]')) input.addEventListener("change", refresh);
  navigator.serial?.addEventListener("disconnect", (e) => {
    if (state.port && e.target === state.port && !state.busy) {
      log("the device left the USB bus");
      dropConnection().then(refresh);
    }
  });
  refresh();
}

start();
