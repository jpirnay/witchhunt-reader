// Witch Reader web flasher: image and partition-table logic, with no browser API in it.
//
// The formats are ESP-IDF's: the image header (esp_image_header_t, the 0xE9 magic), the app
// description (esp_app_desc_t, magic 0xABCD5432) and the partition table (32-byte entries with the
// 0x50AA magic and an MD5 entry). scripts/full_install_image.py builds and checks the full images
// with the same rules; partitions.csv is the table "ours" means.

export const APP_OFFSET = 0x10000;
export const OTADATA_OFFSET = 0xe000;
export const OTADATA_SIZE = 0x2000;
export const TABLE_OFFSET = 0x8000;
export const TABLE_SIZE = 0xc00;

const IMAGE_MAGIC = 0xe9;
const APP_DESC_MAGIC = 0xabcd5432;
// esp_image_header_t.chip_id
export const CHIP_IDS = { "ESP32-C3": 5, "ESP32-S3": 9 };

// The boards the page offers. `chip` is esptool-js's CHIP_NAME; `reset` is how the device leaves
// the ROM loader after a write (flasher.js, restart()): the C3 boards by the USB Serial/JTAG RTS
// reset, the S3 boards by the RTC watchdog, since an RTS reset has left our S3 boards in the ROM
// loader. `experimental`: built for the board but never run on one by this project
// (platformio.ini, "EXPERIMENTAL BOARDS"); the page says so. The experimental Seeed Sticky is not
// listed: its USB port is a WCH serial bridge, which the port picker's Espressif filter hides.
export const BOARDS = [
  { id: "x3x4", label: "Xteink X3 / X4", chip: "ESP32-C3", reset: "hard" },
  { id: "x4pro", label: "Xteink X4 Pro", chip: "ESP32-S3", reset: "watchdog" },
  { id: "lilygo", label: "LilyGo T5 S3", chip: "ESP32-S3", reset: "watchdog" },
  { id: "murphy", label: "Murphy M3", chip: "ESP32-S3", reset: "watchdog" },
  { id: "picco", label: "BOOX Picco", chip: "ESP32-S3", reset: "watchdog" },
  { id: "x4c", label: "Xteink X4 Classic", chip: "ESP32-S3", reset: "watchdog" },
  { id: "eego_a4", label: "EEGO Reader A4", chip: "ESP32-S3", reset: "watchdog" },
];

const u16 = (b, o) => b[o] | (b[o + 1] << 8);
const u32 = (b, o) => (b[o] | (b[o + 1] << 8) | (b[o + 2] << 16) | (b[o + 3] << 24)) >>> 0;

function cString(bytes) {
  const end = bytes.indexOf(0);
  return new TextDecoder("latin1").decode(end < 0 ? bytes : bytes.subarray(0, end));
}

// ---- Partition table ----------------------------------------------------------------------------

// Entries of the table in `blob` (read from 0x8000), or null when it is not a valid table: no
// entry, a bad entry, or an MD5 entry that does not match.
export function parseTable(blob) {
  const entries = [];
  const md5 = new Md5();
  for (let pos = 0; pos + 32 <= blob.length; pos += 32) {
    const e = blob.subarray(pos, pos + 32);
    if (e[0] === 0xaa && e[1] === 0x50) {
      entries.push({
        label: cString(e.subarray(12, 28)),
        type: e[2],
        subtype: e[3],
        offset: u32(e, 4),
        size: u32(e, 8),
        flags: u32(e, 28),
      });
      md5.update(e);
      continue;
    }
    if (e[0] === 0xeb && e[1] === 0xeb) {
      const want = toHex(e.subarray(16, 32));
      return entries.length && md5.hex() === want ? entries : null;
    }
    // Tables built without the MD5 entry end in 0xFF.
    return entries.length && e.every((x) => x === 0xff) ? entries : null;
  }
  return null;
}

const sameEntry = (a, b) =>
  a.label === b.label && a.type === b.type && a.subtype === b.subtype && a.offset === b.offset && a.size === b.size;

// The flash area the firmware takes from a table is the data partition of subtype spiffs labelled
// "spiffs" (lib/hal/EspPartitionFlash.cpp). AREA_BYTES is its size in partitions.csv
// (FlashArea::kExpectedBytes): an X3 or X4 whose table has less runs in emergency mode
// (docs/design/flash-area.md).
export const AREA_BYTES = 0x360000;
const isArea = (e) => e.type === 0x01 && e.subtype === 0x82 && e.label === "spiffs";

// Onyx's BOOX Picco table (partitions_picco.csv): its `safeboot` recovery as the factory app and one
// OTA slot at 0xE0000. Witch Reader runs on it too ([env:picco_stock]), but cannot update itself there.
export const ONYX_APP_OFFSET = 0xe0000;
const isOnyxTable = (entries) =>
  entries.some((e) => e.type === 0x00 && e.subtype === 0x00 && e.label === "safeboot") &&
  entries.some((e) => e.type === 0x00 && e.subtype === 0x10 && e.offset === ONYX_APP_OFFSET);

// What the device's table means for an install:
//   ours:    exactly `ours`, the release's table, which Update only keeps;
//   foreign: any other valid table: another firmware's, or an old layout of this one. `areaBytes` is
//            the size of its area partition, 0 when it has none (a stock X4 Pro, issue #733); `onyx`
//            when it is the Picco's stock table;
//   unknown: no valid table.
export function classifyTable(entries, ours) {
  if (!entries) return { kind: "unknown", why: "no valid partition table at 0x8000 (empty or foreign flash)" };
  if (ours && entries.length === ours.length && entries.every((e, i) => sameEntry(e, ours[i]))) {
    return { kind: "ours", why: "Witch Reader's partition table" };
  }
  const area = entries.find(isArea);
  return { kind: "foreign", why: "not Witch Reader's", areaBytes: area ? area.size : 0, onyx: isOnyxTable(entries) };
}

// Sizes as the device's emergency notice writes them (FlashLayoutNotice::sizeText): "80 KB", "1.0 MB".
export function sizeText(bytes) {
  return bytes >= 1024 * 1024 ? `${(bytes / (1024 * 1024)).toFixed(1)} MB` : `${Math.floor(bytes / 1024)} KB`;
}

// The note on a classified table, or null for an unknown one (the page says why it could not tell).
// `choices`, when present, are list items that follow `text`.
// A table with less than AREA_BYTES puts an X3 or X4 (ESP32-C3, no PSRAM) in emergency mode, which
// the page names in the device notice's words (STR_FLASH_EMERGENCY_*), so that a reader who scanned
// that notice's QR code finds it here. The S3 boards hold the area in PSRAM instead
// (lib/hal/FlashArea.cpp) and are never in emergency mode. Onyx's Picco table is a choice rather than
// a fault: the note sets out what each table means for updates (docs/contributing/board-support.md,
// "Two partition tables").
export function layoutNote(tableKind, chip) {
  if (tableKind.kind === "ours") {
    return { level: "ok", text: "Partition table: Witch Reader's. Full install or update only." };
  }
  if (tableKind.kind !== "foreign") return null;
  if (tableKind.onyx) {
    return {
      level: "warn",
      text: "Partition table: Onyx's, as the Picco comes. Witch Reader runs on it and on its own; Onyx's firmware " +
        "is replaced either way. What differs is how Witch Reader is updated afterwards:",
      choices: [
        "Full install, Witch Reader's table: it updates itself over Wi-Fi and from the SD card, and this page's " +
          "Update only works. Onyx's boot loader and its recovery, which installs updates from the SD card, are " +
          "replaced. Only a backup of the whole flash brings them back.",
        "Update only, Onyx's table kept: the firmware goes into Onyx's app slot, and Onyx's boot loader and " +
          "recovery stay. The table has one app slot, so Witch Reader cannot update itself on it: no update over " +
          "Wi-Fi or from the SD card. Every later update comes from this page's Update only again.",
      ],
    };
  }
  const writes = "the full install: it writes Witch Reader's table. Update only would keep this one, so it is not " +
    "offered.";
  if (tableKind.areaBytes >= AREA_BYTES) {
    return { level: "warn", text: `Partition table: ${tableKind.why}. Use ${writes}` };
  }
  const has = tableKind.areaBytes ? sizeText(tableKind.areaBytes) : "no space";
  const lead = `Partition table: ${tableKind.why}. It has ${has} for fonts, interface language and hyphenation, ` +
    `where Witch Reader needs ${sizeText(AREA_BYTES)}.`;
  if (chip === "ESP32-C3") {
    return {
      level: "warn",
      text: `${lead} On it, Witch Reader runs only in emergency mode: some features are slower or missing, such as ` +
        `TrueType fonts. We strongly recommend ${writes}`,
    };
  }
  return {
    level: "warn",
    text: `${lead} Witch Reader keeps them in PSRAM instead, saved to the SD card. Use ${writes}`,
  };
}

export function describeTable(entries) {
  const typeName = (t) => (t === 0 ? "app" : t === 1 ? "data" : "0x" + t.toString(16));
  return entries
    .map((e) => `${e.label.padEnd(9)} ${typeName(e.type)}/0x${e.subtype.toString(16).padStart(2, "0")} ` +
      `0x${e.offset.toString(16).padStart(6, "0")} +0x${e.size.toString(16)}`)
    .join("\n");
}

// ---- Firmware image alone -----------------------------------------------------------------------

// Where a firmware image alone goes, taken from the device's own table: its ota_0 slot and its
// otadata. Only on our table (0x10000, otadata 0xE000) and on Onyx's Picco table (0xE0000, otadata
// 0x15000), where Witch Reader runs as it is (docs/contributing/board-support.md, "Two partition
// tables"); any other table gets the full install. Null when there is no such target.
export function appTarget(tableKind, entries) {
  if (!entries || !(tableKind.kind === "ours" || tableKind.onyx)) return null;
  const slot = entries.find((e) => e.type === 0x00 && e.subtype === 0x10);
  const otadata = entries.find((e) => e.type === 0x01 && e.subtype === 0x00);
  if (!slot || !otadata || otadata.size !== OTADATA_SIZE) return null;
  return { app: slot.offset, appBytes: slot.size, otadata: otadata.offset, onyx: !!tableKind.onyx };
}

// otadata whose first sector selects ota_0 (sequence 1), byte for byte the boot_app0.bin that
// Arduino-ESP32 ships and that [env:picco_stock] writes at 0x15000 (scripts/stock_table_upload.py),
// with which the Picco booted Witch Reader. Onyx's table needs it written: there a blank otadata
// starts Onyx's recovery, which is how a stock Picco reaches a USB port in the first place.
// The CRC is esp_rom_crc32_le(UINT32_MAX, &seq, 4), as in ota_boot::computeSeqCrc().
export function otadataSelectingFirstSlot() {
  const data = new Uint8Array(OTADATA_SIZE).fill(0xff);
  const seq = new Uint8Array([1, 0, 0, 0]);
  data.set(seq, 0);
  new DataView(data.buffer).setUint32(28, crc32(seq, 0xffffffff), true);
  data.set([0, 0, 0, 0], 0x1000); // boot_app0.bin's second sector: sequence 0 under an erased CRC, no entry
  return data;
}

// The writes for a firmware image alone: the image into the target's slot, then otadata. The image
// goes first, so a write that stops leaves the boot selection as it was. `error` when the image does
// not fit the slot.
export function appWritePlan(target, app, otadata) {
  if (app.length > target.appBytes) {
    return { error: `the firmware is ${app.length} bytes, more than the device's app slot (${target.appBytes})` };
  }
  return { files: [{ data: app, address: target.app }, { data: otadata, address: target.otadata }] };
}

// ---- Backup -------------------------------------------------------------------------------------

// A backup reads the flash in pieces of BACKUP_CHUNK. esptool-js 0.7.0's readFlash grows its result
// by one copy per 4 KB packet, so a single read of 16 MB would copy gigabytes; and it does not read
// the MD5 the stub sends after the data, so each piece is checked against the chip here.
export const BACKUP_CHUNK = 0x40000;

// Bytes of an esptool-js flash size name ("16MB"), or null.
export function flashSizeBytes(name) {
  const m = /^(\d+)(KB|MB)$/.exec(name || "");
  return m ? Number(m[1]) * (m[2] === "MB" ? 1024 * 1024 : 1024) : null;
}

// "picco-flash-9c96d5e1d82c-2026-11-15.bin": which board, which unit, which day.
export function backupFileName(boardId, mac, date) {
  const day = [date.getFullYear(), date.getMonth() + 1, date.getDate()].map((n) => String(n).padStart(2, "0"));
  return `${boardId}-flash-${(mac || "unknown").replace(/:/g, "").toLowerCase()}-${day.join("-")}.bin`;
}

// What a backup's file name (backupFileName) says: board id, MAC as esptool-js writes it, day; null
// for any other name. A browser names a second download of the same file "... (1).bin".
export function parseBackupName(name) {
  const m = /^([a-z0-9]+)-flash-([0-9a-f]{12})-(\d{4}-\d{2}-\d{2})(?: \(\d+\))?\.bin$/i.exec(name || "");
  return m ? { board: m[1].toLowerCase(), mac: m[2].toLowerCase().match(/../g).join(":"), date: m[3] } : null;
}

// A full image as large as a whole flash chip (a power of two, 1 MB or more) is a copy of a device's
// flash, a backup: written back, it replaces everything, the device's own data too. An install image
// ends after the firmware, a few MB into a 16 MB chip.
export function isWholeFlashImage(info, length) {
  return info.kind === "full" && length >= 0x100000 && (length & (length - 1)) === 0;
}

// The whole flash, `size` bytes from 0: each piece read with `read(addr, len)` and compared with
// `chipMd5(addr, len)`, the chip's own MD5 of that range; a piece that fails or differs is read
// again, `tries` times in all, and the backup fails rather than keep it. `onRetry(addr, error)` and
// `onProgress(done, size)` report.
export async function readWholeFlash({ size, read, chipMd5, chunk = BACKUP_CHUNK, tries = 3, onRetry, onProgress }) {
  const image = new Uint8Array(size);
  for (let addr = 0; addr < size; addr += chunk) {
    const len = Math.min(chunk, size - addr);
    let error = null;
    for (let attempt = 1; attempt <= tries; attempt++) {
      try {
        const data = await read(addr, len);
        if (data.length !== len) throw new Error(`got ${data.length} of ${len} bytes`);
        const want = String(await chipMd5(addr, len)).toLowerCase();
        if (md5Hex(data) !== want) throw new Error("the bytes read differ from the chip's checksum");
        image.set(data, addr);
        error = null;
        break;
      } catch (e) {
        error = e;
        if (onRetry) onRetry(addr, e);
      }
    }
    if (error) throw new Error(`at 0x${addr.toString(16)}: ${error.message || error}`);
    if (onProgress) onProgress(addr + len, size);
  }
  return image;
}

// ---- Image files --------------------------------------------------------------------------------

// What a .bin is, by its content:
//   full: an image header at 0 (the bootloader) and a partition table at 0x8000, so it is written
//         from 0x0;
//   app:  an app image (header, then the app description in its first segment), written at 0x10000.
// `chip` is the chip the image is built for, from the header's chip id.
export function detectImage(bytes) {
  if (bytes.length < 0x30 || bytes[0] !== IMAGE_MAGIC) return { kind: "unknown", why: "not an ESP32 image" };
  const chip = chipOf(u16(bytes, 12));
  if (bytes.length > TABLE_OFFSET + 2 && bytes[TABLE_OFFSET] === 0xaa && bytes[TABLE_OFFSET + 1] === 0x50) {
    const table = parseTable(bytes.subarray(TABLE_OFFSET, TABLE_OFFSET + TABLE_SIZE));
    if (!table) return { kind: "unknown", why: "a partition table at 0x8000 that does not parse" };
    const app = bytes.length > APP_OFFSET + 0x30 ? appInfo(bytes.subarray(APP_OFFSET)) : null;
    return { kind: "full", chip, table, app };
  }
  const app = appInfo(bytes);
  if (app) return { kind: "app", chip, app };
  return { kind: "unknown", why: "an image header, but neither an app nor a full image" };
}

function chipOf(id) {
  return Object.keys(CHIP_IDS).find((name) => CHIP_IDS[name] === id) || `chip id ${id}`;
}

// esp_app_desc_t sits at the start of the first segment: 24-byte image header + 8-byte segment
// header. Null when that is not an app.
export function appInfo(bytes) {
  if (bytes.length < 0x30 + 0x100 || bytes[0] !== IMAGE_MAGIC) return null;
  const desc = 24 + 8;
  if (u32(bytes, desc) !== APP_DESC_MAGIC) return null;
  return {
    version: cString(bytes.subarray(desc + 16, desc + 48)),
    project: cString(bytes.subarray(desc + 48, desc + 80)),
    time: cString(bytes.subarray(desc + 80, desc + 96)),
    date: cString(bytes.subarray(desc + 96, desc + 112)),
    chip: chipOf(u16(bytes, 12)),
  };
}

// ---- Checksums ----------------------------------------------------------------------------------

export function toHex(bytes) {
  return Array.from(bytes, (x) => x.toString(16).padStart(2, "0")).join("");
}

// CRC-32 (zlib/IEEE, poly 0xEDB88320), as the USB Transfer protocol checks an upload.
let crcTable = null;
export function crc32(bytes, crc = 0) {
  if (!crcTable) {
    crcTable = new Uint32Array(256);
    for (let n = 0; n < 256; n++) {
      let c = n;
      for (let k = 0; k < 8; k++) c = c & 1 ? 0xedb88320 ^ (c >>> 1) : c >>> 1;
      crcTable[n] = c >>> 0;
    }
  }
  crc = ~crc >>> 0;
  for (let i = 0; i < bytes.length; i++) crc = crcTable[(crc ^ bytes[i]) & 0xff] ^ (crc >>> 8);
  return ~crc >>> 0;
}

// MD5 (RFC 1321): esptool-js checks each written region against the flash's MD5, and WebCrypto has
// none. Incremental, for the partition table's MD5 entry as well.
const MD5_S = [7, 12, 17, 22, 5, 9, 14, 20, 4, 11, 16, 23, 6, 10, 15, 21];
const MD5_K = Array.from({ length: 64 }, (_, i) => Math.floor(Math.abs(Math.sin(i + 1)) * 2 ** 32) >>> 0);

export class Md5 {
  constructor() {
    this.h = [0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476];
    this.buf = new Uint8Array(64);
    this.bufLen = 0;
    this.total = 0;
    this.w = new Uint32Array(16);
  }

  update(bytes) {
    let i = 0;
    this.total += bytes.length;
    if (this.bufLen) {
      const take = Math.min(64 - this.bufLen, bytes.length);
      this.buf.set(bytes.subarray(0, take), this.bufLen);
      this.bufLen += take;
      i = take;
      if (this.bufLen < 64) return this;
      this.block(this.buf, 0);
      this.bufLen = 0;
    }
    for (; i + 64 <= bytes.length; i += 64) this.block(bytes, i);
    this.buf.set(bytes.subarray(i), 0);
    this.bufLen = bytes.length - i;
    return this;
  }

  block(b, o) {
    const w = this.w;
    for (let j = 0; j < 16; j++) w[j] = u32(b, o + 4 * j);
    let [a, bb, c, d] = this.h;
    for (let j = 0; j < 64; j++) {
      let f, g;
      if (j < 16) [f, g] = [(bb & c) | (~bb & d), j];
      else if (j < 32) [f, g] = [(d & bb) | (~d & c), (5 * j + 1) % 16];
      else if (j < 48) [f, g] = [bb ^ c ^ d, (3 * j + 5) % 16];
      else [f, g] = [c ^ (bb | ~d), (7 * j) % 16];
      const s = MD5_S[(j >> 4) * 4 + (j % 4)];
      const t = (a + f + MD5_K[j] + w[g]) >>> 0;
      a = d;
      d = c;
      c = bb;
      bb = (bb + ((t << s) | (t >>> (32 - s)))) >>> 0;
    }
    this.h = [(this.h[0] + a) >>> 0, (this.h[1] + bb) >>> 0, (this.h[2] + c) >>> 0, (this.h[3] + d) >>> 0];
  }

  hex() {
    const saved = { h: this.h.slice(), buf: this.buf.slice(), bufLen: this.bufLen, total: this.total };
    const bits = this.total * 8;
    const pad = new Uint8Array(((this.bufLen < 56 ? 56 : 120) - this.bufLen) + 8);
    pad[0] = 0x80;
    const view = new DataView(pad.buffer);
    view.setUint32(pad.length - 8, bits >>> 0, true);
    view.setUint32(pad.length - 4, Math.floor(bits / 2 ** 32), true);
    this.update(pad);
    const out = new Uint8Array(16);
    this.h.forEach((v, i) => new DataView(out.buffer).setUint32(4 * i, v, true));
    Object.assign(this, saved);
    return toHex(out);
  }
}

export const md5Hex = (bytes) => new Md5().update(bytes).hex();

// ---- Releases -----------------------------------------------------------------------------------

// The site's releases.json (scripts/stage_flasher_site.py) lists the releases the page offers, newest
// first: the pre-releases newer than the latest full release, then the last five full releases.

// The release the page selects unless the address names another: the newest full release.
export function defaultRelease(releases) {
  return releases.find((r) => !r.prerelease) || releases[0] || null;
}

// Whether `release` has anything to write to the board: a full install or a firmware image.
export function releaseHasBoard(release, boardId) {
  const images = release && release.boards && release.boards[boardId];
  return !!(images && (images.app || images.full));
}

// The release the page opens with: the one ?release=<tag> names, else the default. Naming a
// pre-release lists the pre-releases; a tag the site does not offer comes back as `missing`.
export function initialRelease(releases, wanted) {
  const fallback = { release: defaultRelease(releases), showPre: false, missing: null };
  if (!wanted) return fallback;
  const release = releases.find((r) => r.tag === wanted);
  if (!release) return { ...fallback, missing: wanted };
  return { release, showPre: !!release.prerelease, missing: null };
}

// "latest" (the default), "older" (a full release before it) or "pre" (a pre-release).
export function releaseKind(releases, release) {
  if (release.prerelease) return "pre";
  return release === defaultRelease(releases) ? "latest" : "older";
}

// The picker's entries: pre-releases only with `showPre`; one with nothing for the board is disabled.
export function releaseOptions(releases, { boardId, showPre }) {
  const latest = defaultRelease(releases);
  return releases
    .filter((r) => showPre || !r.prerelease)
    .map((r) => {
      const usable = releaseHasBoard(r, boardId);
      const marks = [];
      if (r === latest) marks.push("latest");
      if (r.prerelease) marks.push("pre-release");
      if (!usable) marks.push("nothing for this device");
      const text = (r.name || r.tag) + (marks.length ? ` (${marks.join(", ")})` : "");
      return { tag: r.tag, text, disabled: !usable };
    });
}

// ---- The web bundle -----------------------------------------------------------------------------

// web-<hash>.bin is named after the first 12 hex digits of its SHA-256 (scripts/build_html.py), and
// the firmware checks the whole digest when it installs it. `sha256` is WebCrypto's digest.
export function bundleNameMatches(name, sha256Hex) {
  const m = /^web-([0-9a-f]{12})\.bin$/.exec(name);
  return !!m && sha256Hex.startsWith(m[1]);
}

// ---- Language packs and their fonts --------------------------------------------------------------

// Best matching pack id for the browser's preferred languages (`navigator.languages`), checking
// each BCP-47 tag whole and then shorter by one subtag at a time (e.g. "pt-br" exact,
// "de-AT" -> "de"). The middle step matters for Chinese: "zh-Hant-TW" has to stop at "zh-hant"
// (Traditional) before the bare "zh" that Simplified claims. Falls back to the first offered pack
// when none match (English is built in and has no pack).
export function defaultPackId(packs, browserLanguages) {
  if (!packs || !packs.length) return null;
  const tags = (browserLanguages || [])
    .filter(Boolean)
    .map((l) => String(l).toLowerCase().replace(/_/g, "-"));
  for (const tag of tags) {
    const subtags = tag.split("-");
    for (let n = subtags.length; n > 0; n--) {
      const prefix = subtags.slice(0, n).join("-");
      const match = packs.find((p) => (p.locales || []).includes(prefix));
      if (match) return match.id;
    }
  }
  return packs[0].id;
}

// What a language's entry may hold, in the order it is copied: the small files first. `ui` and `hyph` are one file
// each, `titles` (a CJK interface pack) and `font` (a reading font) a font family with its files.
export const PACK_PARTS = [
  { kind: "ui", text: "UI" },
  { kind: "hyph", text: "hyphenation" },
  { kind: "titles", text: "book titles" },
  { kind: "font", text: "reading font" },
];

export function packOptionText(pack) {
  const parts = PACK_PARTS.filter((p) => pack[p.kind]).map((p) => p.text);
  if (!parts.length) return pack.label;
  return `${pack.label} (${parts.length === 1 ? `${parts[0]} only` : parts.join(" + ")})`;
}

// The files to copy for the parts `wanted` ({ ui: true, font: true, ... }) names and `pack` has.
export function selectedPackEntries(pack, wanted) {
  if (!pack) return [];
  return PACK_PARTS.filter((p) => wanted[p.kind] && pack[p.kind]).flatMap((p) => {
    const part = pack[p.kind];
    return (part.files || [part]).map((file) => ({ kind: p.kind, label: `${pack.label} ${p.text}`, ...file }));
  });
}
