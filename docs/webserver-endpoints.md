# Webserver Endpoints

This document describes all HTTP, WebDAV and WebSocket endpoints available on the CrossPoint Reader webserver.

- [Webserver Endpoints](#webserver-endpoints)
  - [Overview](#overview)
  - [Pages](#pages)
  - [Web Interface Bundle](#web-interface-bundle)
    - [GET `/api/web/status` - Bundle State](#get-apiwebstatus---bundle-state)
    - [POST `/api/web/install` - Install the Bundle](#post-apiwebinstall---install-the-bundle)
  - [Status](#status)
    - [GET `/api/status` - Device Status](#get-apistatus---device-status)
    - [GET `/api/status/fast` - Device Status without SD stats](#get-apistatusfast---device-status-without-sd-stats)
    - [GET `/api/diagnostics/boot` - Boot and Sleep History](#get-apidiagnosticsboot---boot-and-sleep-history)
  - [Files](#files)
    - [GET `/api/files` - List Files](#get-apifiles---list-files)
    - [GET `/download` - Download File](#get-download---download-file)
    - [POST `/upload` - Upload File](#post-upload---upload-file)
    - [POST `/mkdir` - Create Folder](#post-mkdir---create-folder)
    - [POST `/rename` - Rename File or Folder](#post-rename---rename-file-or-folder)
    - [POST `/move` - Move File or Folder](#post-move---move-file-or-folder)
    - [POST `/delete` - Delete Files or Folders](#post-delete---delete-files-or-folders)
  - [Settings](#settings)
    - [GET `/api/settings` - List Settings](#get-apisettings---list-settings)
    - [POST `/api/settings` - Change Settings](#post-apisettings---change-settings)
  - [Home Screen](#home-screen)
    - [GET `/api/home-layout` - The Layout and the Screen](#get-apihome-layout---the-layout-and-the-screen)
    - [POST `/api/home-layout` - Save the Layout](#post-apihome-layout---save-the-layout)
  - [Reading Stats](#reading-stats)
    - [GET `/api/stats` - Dashboard Data](#get-apistats---dashboard-data)
    - [GET `/api/stats/export` - Download a Backup](#get-apistatsexport---download-a-backup)
    - [POST `/api/stats/remove` - Remove a Book from the Stats](#post-apistatsremove---remove-a-book-from-the-stats)
  - [Fonts](#fonts)
  - [Saved Networks and Servers](#saved-networks-and-servers)
    - [Wi-Fi networks](#wi-fi-networks)
    - [OPDS servers](#opds-servers)
  - [Plugin Endpoints](#plugin-endpoints)
  - [WebDAV](#webdav)
  - [WebSocket Endpoint](#websocket-endpoint)
    - [Port 81 - Fast Binary Upload](#port-81---fast-binary-upload)
  - [Network Modes](#network-modes)
    - [Station Mode (STA)](#station-mode-sta)
    - [Access Point Mode (AP)](#access-point-mode-ap)
  - [Notes](#notes)


## Overview

The CrossPoint Reader exposes a webserver for file management and device monitoring:

- **HTTP Server**: Port 80 (the routes below, plus [WebDAV](#webdav) on any other path)
- **WebSocket Server**: Port 81 (for fast binary uploads)

The routes are registered in `CrossPointWebServer::begin()`.

When the largest free heap block is too small, the JSON endpoints answer
`503` with `{"error":"low memory"}` and a `Retry-After: 5` header. Retry after a moment.

---

## Pages

Each page is one HTML file from `src/network/html/`, gzip-encoded
(`Content-Encoding: gzip`). The pages call the API below.

Only the setup page is in the firmware. The others are a bundle on the SD card,
in `/.crosspoint/web/`, which the setup page installs (see
[Web Interface Bundle](#web-interface-bundle)). Until it is installed, `/` serves
the setup page and every other page redirects (`302`) to `/setup`.

| Path          | Page                                       |
| ------------- | ------------------------------------------ |
| `/`           | Welcome page, with links to the others; the setup page while the bundle is not installed |
| `/setup`      | Setup page: installs the web interface, and uploads books without it |
| `/files`      | File Manager                               |
| `/settings`   | Settings                                   |
| `/home-screen`| Home Screen: the Lyra Tiles Home's rows, with a preview, picture upload and save |
| `/stats`      | Reading Stats                              |
| `/fonts`      | Font Manager                               |
| `/dictionary` | Dictionaries: lists, installs and removes StarDict dictionaries |
| `/plugins`    | Plugins: install, switch off and remove web-interface plugins |
| `/systeminfo` | System Info                                |
| `/diagnostics`| Diagnostics: device status, boot and sleep history, and a report to download |

The Dictionaries page needs no endpoint of its own. It unpacks archives and
compressed files in the browser, then works through
[`/api/files`](#get-apifiles---list-files), [`/download`](#get-download---download-file)
(to read each `.ifo`), [`/mkdir`](#post-mkdir---create-folder),
[`/upload`](#post-upload---upload-file) and [`/delete`](#post-delete---delete-files-or-folders),
one request at a time. The route is singular so it is never mistaken for the
`/dictionaries` folder. See [docs/dictionary.md](dictionary.md#install-from-the-web-interface).

`GET /js/<name>` serves a script or asset from the bundle by its name, gzip-encoded
(`Content-Encoding: gzip`), or `404` when the bundle is not installed or has no such
entry (for example `jszip.min.js`, `metadata-editor.js`, `txt-converter.js`, `mobi-converter.js`, `foliate-mobi.js`, `home-layout.js`,
`plugin-catalog.js`, `epub-fonts.js`, `font-converter.js`, and the FreeType/cpfont WASM helpers). Pages are
not served under `/js/`. Any other path that WebDAV does not claim answers `404` with a plain-text body.

`GET /js/texts.js` answers with the pages' texts in the language set on the reader, a script that sets
`window.WEB_TEXTS` ([docs/i18n.md](i18n.md#the-web-interface)). It is empty for English and for a language the bundle
has no texts for. Its `ETag` names the language as well, so that a browser asks again after the language was changed.

Pages and scripts from the bundle carry `Cache-Control: no-cache` and the bundle's name as
their `ETag`. A browser asks again before each use, sending `If-None-Match`, and gets a bodiless
`304` while the same bundle is installed; after another one is installed, it gets the new file
straight away.

```bash
curl http://crosspoint.local/
```

---

## Web Interface Bundle

The pages other than `/setup` are built into one file, `web-<hash>.bin`, which
is attached to each GitHub release. The firmware knows the exact hash of its own
bundle and installs only that file, from wherever it comes.

### GET `/api/web/status` - Bundle State

```bash
curl http://crosspoint.local/api/web/status
```

```json
{"state":"installed","release":"2.38","repo":"jpirnay/witchhunt-reader","asset":"web-996781e9ef9c.bin","online":true,"onCard":false}
```

| Field     | Type    | Description |
| --------- | ------- | ----------- |
| `state`   | string  | `installed`; `missing` (nothing installed, or a file is gone); `stale` (a bundle from another firmware build) |
| `release` | string  | Release this firmware is published under, empty for development builds |
| `repo`    | string  | GitHub repository of that release |
| `asset`   | string  | File name of this firmware's bundle |
| `online`  | boolean | `false` in hotspot mode, where the device cannot download |
| `onCard`  | boolean | A file named `asset` is in the SD card's top folder |
| `rssi`    | number  | Wi-Fi signal in dBm; absent in hotspot mode |
| `lastUpload` | object | Only after a `/upload` broke off, until the next one starts: `name`, `received` (file bytes), `expected` (request bytes), `ms`, `idleMs` (since data last arrived), `reason` (`stalled`: no data for 10 s; `closed`; `cancelled` on the device), and `rssi` at that moment |

The device drops an upload that breaks off without answering the request, so the browser sees only a
broken connection; the setup page reads `lastUpload` to say what happened.

### POST `/api/web/install` - Install the Bundle

| Parameter | Description |
| --------- | ----------- |
| `source`  | `release` downloads `asset` from `release`; `card` installs `/<asset>` from the SD card and deletes it |

```bash
# Download and install from the release
curl -X POST "http://crosspoint.local/api/web/install?source=release"

# Upload the file to the card's top folder, then install it
curl -F "file=@web-996781e9ef9c.bin" "http://crosspoint.local/upload?path=/"
curl -X POST "http://crosspoint.local/api/web/install?source=card"
```

Answers `{"ok":true}`, `400` with `{"ok":false,"error":"unknown source"}` when `source` is
neither `release` nor `card`, or `500` with `{"ok":false,"error":"..."}` when the
download fails or the file is not this firmware's bundle. `source=release` in
hotspot mode answers `409`.

---

## Status

### GET `/api/status` - Device Status

Returns JSON with device status information. The plain endpoint never touches
the SD card and responds immediately; pass `phase=full` to additionally
collect SD usage stats (`sdTotal`/`sdUsed`/`sdFree`), which scans the FAT and
can take tens of seconds on large cards.

**Request:**
```bash
curl http://crosspoint.local/api/status
# Include SD usage stats (slow):
curl "http://crosspoint.local/api/status?phase=full"
# A device ID for a plugin (deviceId):
curl "http://crosspoint.local/api/status?plugin=protected-content"
```

`?plugin=<name>` adds `deviceId`: the hex SHA-256 of the device secret (32 random bytes in NVS, made on
first use) and the name in lower case. It is stable across card swaps, differs per plugin, and reveals no
hardware ID; the Adobe plugin activates with it. As upstream answers it.

**Query Parameters:**

| Parameter | Required | Default | Description                                        |
| --------- | -------- | ------- | -------------------------------------------------- |
| `phase`   | No       | (fast)  | `full` = also collect SD usage stats (slow)        |

**Response (200 OK):**
```json
{
  "version": "1.0.0",
  "deviceType": "X4",
  "device": "X4",
  "displayWidth": 800,
  "displayHeight": 480,
  "chipVersion": "ESP32-C3 rev 4",
  "chipLock": "",
  "cpuMHz": 160,
  "ip": "192.168.1.100",
  "mode": "STA",
  "rssi": -45,
  "macAddress": "AA:BB:CC:DD:EE:FF",
  "freeHeap": 123456,
  "minFreeHeap": 98304,
  "maxAllocHeap": 61440,
  "flashTotal": 16777216,
  "appPartitionSize": 6553600,
  "batteryPercent": 87,
  "charging": false,
  "uptime": 3600,
  "sdReady": false,
  "sdTotal": 0,
  "sdUsed": 0,
  "sdFree": 0
}
```

| Field              | Type   | Description                                                                |
| ------------------ | ------ | -------------------------------------------------------------------------- |
| `version`          | string | CrossPoint firmware version                                                |
| `deviceType`       | string | Board name: `"X3"`, `"X4"`, `"X4 Pro"`, `"X4 Classic"`, `"T5 S3 Pro"`, `"Murphy M3"`, `"Picco"`, `"EEGO A4"`, or `"Sticky"` |
| `device`           | string | Same value as `deviceType`, kept for the Calibre plugin's model detection  |
| `displayWidth`, `displayHeight` | number | Panel size in pixels                                  |
| `chipVersion`      | string | SoC model and revision                                                     |
| `chipLock`         | string | What is locked for good in the chip's fuses, such as `"USB serial, USB flashing"`; empty on an open one |
| `cpuMHz`           | number | CPU clock in MHz                                                           |
| `ip`               | string | Device IP address                                                          |
| `mode`             | string | `"STA"` (connected to WiFi) or `"AP"` (access point mode)                  |
| `rssi`             | number | WiFi signal strength in dBm (0 in AP mode)                                 |
| `macAddress`       | string | WiFi MAC address                                                           |
| `freeHeap`         | number | Free heap memory in bytes                                                  |
| `minFreeHeap`      | number | Lowest free heap since boot                                                |
| `maxAllocHeap`     | number | Largest single block that can be allocated now                             |
| `flashTotal`       | number | Flash size in bytes                                                        |
| `appPartitionSize` | number | Size of the running app partition in bytes                                 |
| `batteryPercent`   | number | Battery charge in percent                                                  |
| `charging`         | bool   | `true` while charging                                                      |
| `uptime`           | number | Seconds since device boot                                                  |
| `sdReady`          | bool   | `true` only with `phase=full`; the `sd*` fields are valid only then        |
| `sdTotal`, `sdUsed`, `sdFree` | number | SD card bytes; ignore unless `sdReady` is `true`                |

### GET `/api/status/fast` - Device Status without SD stats

The same JSON as `/api/status`, with `sdReady` always `false`. It takes no
parameters and never scans the card. The System Info page uses it for its first paint.

```bash
curl http://crosspoint.local/api/status/fast
```

### GET `/api/diagnostics/boot` - Boot and Sleep History

The boot and sleep history the device records: the hardware variant, how this
boot started, and the last 16 sleep and boot events kept on the card
(`/.crosspoint/bootdiag.bin`). Builds with `ENABLE_BOOT_DIAGNOSTICS_SCREEN` also
show it on the device under **Settings → System → Boot Diagnostics**. Values are
short English tokens, untranslated, so reports from different devices compare.
The Diagnostics page reads it and saves it, with `/api/status`, as a bug report.
Streamed; no parameters.

```bash
curl http://crosspoint.local/api/diagnostics/boot
```

**Response (200 OK)**, abridged:
```json
{
  "hardware": {"board": "xteink_x4", "displayController": "SSD1677", "promotedByProbe": false,
               "panelProbe": "ver 00 00 00 00 00 flg 00 v1"},
  "thisBoot": {
    "resetReason": "deep-sleep", "wakeCause": "gpio", "previousSessionSlept": true,
    "wakeGate": {"verdict": "long-hold", "heldMs": 310, "decidedAtMs": 402, "requiredMs": 300},
    "firstPaintMs": 1830,
    "phases": [{"name": "entry", "ms": 80}, {"name": "gate", "ms": 402}, {"name": "sd", "ms": 650}],
    "abortedBoots": {"thisRun": 0, "lifetime": 0, "undrained": 0},
    "lightSleep": {"sleptMs": 120000, "awakeMs": 40000, "attempts": 55, "gpioWakes": 2}
  },
  "history": [
    {"seq": 41, "kind": "boot", "resetReason": "deep-sleep", "wakeCause": "gpio", "gate": "long-hold",
     "gateDecidedMs": 402, "gateHeldMs": 310, "sdMountMs": 650},
    {"seq": 40, "kind": "sleep", "outcome": "slept", "stage": "wake-armed", "trigger": "power-hold",
     "latchKept": false, "fromReader": true, "releaseWaitMs": 120, "releaseTimedOut": false, "uptimeS": 1200},
    {"seq": 39, "kind": "aborted", "trigger": "gate-rejected", "gate": "released-early", "count": 3, "capped": false}
  ]
}
```

| Field | Meaning |
| ----- | ------- |
| `hardware.panelProbe` | The display-bus probe's raw bytes, or `null` when no probe ran |
| `thisBoot.previousSessionSlept` | `false` when this boot directly followed another boot, so the session between them never reached the sleep path (a reset or a crash); `null` while the history holds fewer than two records |
| `thisBoot.phases` | The `millis()` stamp of each boot phase this boot reached (`BootDiag::BootPhase`), in the order it reached them; the page shows the differences |
| `thisBoot.abortedBoots` | Wakes refused since the last completed boot (`thisRun`, from the card), ever (`lifetime`, NVS), and counted but not yet written to the card (`undrained`) |
| `history` | Newest first. `kind` is `sleep`, `boot` or `aborted` (a run of wakes that went straight back to sleep, `count` times; `capped` once the count stopped at its limit) |
| `outcome` | `slept`, `release-timeout`, `powered-off` (the rail was cut, as the sleep asked), `powered-off-unasked`, `did-not-sleep` or `unfinished` (no boot after it yet) |

Token lists: `stage` and `trigger` are `BootDiag::stageName()` / `triggerName()`,
`resetReason` and `wakeCause` are `BootDiag::resetReasonName()` / `wakeCauseName()`,
`gate` and `wakeGate.verdict` are `HalGPIO::wakeVerdictName()`. Nothing secret is
included.

---

## Files

### GET `/api/files` - List Files

Returns a JSON array of files and folders in the specified directory. The array
is streamed in chunks.

**Request:**
```bash
# List root directory
curl http://crosspoint.local/api/files

# List specific directory
curl "http://crosspoint.local/api/files?path=/Books"
```

**Query Parameters:**

| Parameter | Required | Default | Description            |
| --------- | -------- | ------- | ---------------------- |
| `path`    | No       | `/`     | Directory path to list |

**Response (200 OK):**
```json
[
  {"name": "MyBook.epub", "size": 1234567, "isDirectory": false, "isEpub": true},
  {"name": "Notes", "size": 0, "isDirectory": true, "isEpub": false},
  {"name": "document.pdf", "size": 54321, "isDirectory": false, "isEpub": false}
]
```

| Field         | Type    | Description                              |
| ------------- | ------- | ---------------------------------------- |
| `name`        | string  | File or folder name                      |
| `size`        | number  | Size in bytes (0 for directories)        |
| `isDirectory` | boolean | `true` if the item is a folder           |
| `isEpub`      | boolean | `true` if the file has `.epub` extension |

**Notes:**
- Hidden files (starting with `.`) are filtered out unless **Show Hidden Files** is on
- System folders (`System Volume Information`, `XTCache`) are always hidden
- Every path parameter on this page is normalised first, so `..` cannot step outside the folder it is joined to
- A dot folder named by `path` (`/.crosspoint`, a plugin's folder) lists whatever **Show Hidden Files** says, as
  upstream's does: plugins look for their files that way. The listing still leaves out its dot entries and system
  folders, and reading what it shows follows [Protected paths](#protected-paths)
- A system folder or an 8.3 alias spelling answers `403 Cannot access protected items`

---

### GET `/download` - Download File

Streams one file to the client as an attachment.

**Request:**
```bash
curl -OJ "http://crosspoint.local/download?path=/Books/mybook.epub"
```

**Query Parameters:**

| Parameter | Required | Description                 |
| --------- | -------- | --------------------------- |
| `path`    | Yes      | Path of the file to fetch   |

**Response (200 OK):** the file bytes, with `Content-Disposition: attachment`.
`Content-Type` is `application/epub+zip` for `.epub` files, else `application/octet-stream`.

**Error Responses:**

| Status | Body                            | Cause                          |
| ------ | ------------------------------- | ------------------------------ |
| 400    | `Missing path`                  | `path` not provided            |
| 400    | `Invalid path`                  | Empty path or `/`              |
| 400    | `Path is a directory`           | Only files can be downloaded   |
| 403    | `Cannot access protected items` | A [protected path](#protected-paths) |
| 404    | `Item not found`                | Path does not exist            |
| 500    | `Failed to open file`           | SD card error                  |

---

### POST `/upload` - Upload File

Uploads a file to the SD card via multipart form data.

**Request:**
```bash
# Upload to root directory
curl -X POST -F "file=@mybook.epub" http://crosspoint.local/upload

# Upload to specific directory
curl -X POST -F "file=@mybook.epub" "http://crosspoint.local/upload?path=/Books"
```

**Query Parameters:**

| Parameter | Required | Default | Description                                                  |
| --------- | -------- | ------- | ------------------------------------------------------------ |
| `path`    | No       | `/`     | Target directory for the upload                              |
| `t`       | No       | -       | Client Unix time in seconds; used to set the device clock when it is not synced (AP mode) |

**Response (200 OK):**
```
File uploaded successfully: mybook.epub
```

**Error Responses:**

| Status | Body                                            | Cause                       |
| ------ | ----------------------------------------------- | --------------------------- |
| 400    | `Invalid file name`                             | Name has a separator, or is `.` or `..` |
| 400    | `Cannot write to a protected location`          | Folder or target is a [protected path](#protected-paths) |
| 400    | `Failed to create file on SD card`              | Cannot create file          |
| 400    | `Failed to write to SD card - disk may be full` | Write error during upload   |
| 400    | `Failed to write final data to SD card`         | Error flushing final buffer |
| 400    | `Upload aborted`                                | Client aborted the upload   |
| 400    | `Unknown error during upload`                   | Unspecified error           |
| 415    | `{"error":"send the file as multipart/form-data"}` | Request is not `multipart/form-data` or has no file |
| 503    | `<reason>` (with `Retry-After: 5`)              | Low memory; retry after the indicated delay |

**Notes:**
- Existing files with the same name are replaced
- Uses a 4KB buffer for efficient SD card writes
- The book's layout cache is cleared on success, so an overwritten book is re-indexed. Its reading position,
  bookmarks and per-book settings stay
- Pressing **Back** on the device cancels the upload. The server checks for it on every
  received chunk (`CrossPointWebServer::setUploadCancelCheck()`), closes the connection,
  deletes the partial file and leaves File Transfer. The client sees the connection drop,
  with no response.

---

### POST `/mkdir` - Create Folder

Creates a new folder on the SD card.

**Request:**
```bash
curl -X POST -d "name=NewFolder&path=/" http://crosspoint.local/mkdir
```

**Form Parameters:**

| Parameter | Required | Default | Description                  |
| --------- | -------- | ------- | ---------------------------- |
| `name`    | Yes      | -       | Name of the folder to create |
| `path`    | No       | `/`     | Parent directory path        |

**Response (200 OK):**
```
Folder created: NewFolder
```

**Error Responses:**

| Status | Body                          | Cause                         |
| ------ | ----------------------------- | ----------------------------- |
| 400    | `Missing folder name`         | `name` parameter not provided |
| 400    | `Folder name cannot be empty` | Empty folder name             |
| 400    | `Invalid folder name`         | Name has a separator, or is `.` or `..` |
| 403    | `Cannot create a protected folder` | Parent or new folder is a [protected path](#protected-paths) |
| 400    | `Folder already exists`       | Folder with same name exists  |
| 500    | `Failed to create folder`     | SD card error                 |

---

### POST `/rename` - Rename File or Folder

Renames an item in place. Books keep their reading position, bookmarks, place in
the recent list and reading history: everything the reader keeps under a book's
path moves with it (`BookRelocation::bookMoved()`). A new name that is no book's, or another
kind of book's (`novel.epub.bak`), leaves the position, bookmarks and settings waiting under the
old name: renamed back, the book has them again. Protection sidecars (`.epub.key`,
`.epub.rights`) are renamed with the book (`SidecarFiles::moveProtection()`); cover
and `.opf` metadata sidecars stay behind.

**Request:**
```bash
curl -X POST -d "path=/Books/old.epub&name=new.epub" http://crosspoint.local/rename
```

**Form Parameters:**

| Parameter | Required | Description                                          |
| --------- | -------- | ---------------------------------------------------- |
| `path`    | Yes      | Current path of the item                             |
| `name`    | Yes      | New name only, with no `/` or `\`; surrounding spaces are trimmed |

**Response (200 OK):** `Renamed successfully`, or `Name unchanged` when the name is the same. A name that differs
only in letter case is a new name (`FileRespell`).

**Error Responses:**

| Status | Body                                | Cause                                         |
| ------ | ----------------------------------- | --------------------------------------------- |
| 400    | `Missing path or new name`          | A parameter is absent                         |
| 400    | `Invalid path`                      | Empty path or `/`                             |
| 400    | `New name cannot be empty`          | Empty name                                    |
| 400    | `Invalid file name`                 | Name contains `/` or `\`                      |
| 403    | `Cannot rename to protected name`   | New name starts with `.`, is a protected folder, or lands on a [protected path](#protected-paths) |
| 403    | `Cannot rename protected item`      | The item is a [protected path](#protected-paths) |
| 404    | `Item not found`                    | Path does not exist                           |
| 409    | `Target already exists`             | Something already has the new name            |
| 500    | `Failed to open file`, `Failed to rename` | SD card error                           |

Protection sidecars (`.epub.key`, `.epub.rights`) are renamed with the book (`SidecarFiles::moveProtection()`); cover and `.opf` metadata sidecars are not (see [sidecar-files.md](sidecar-files.md)).

---

### POST `/move` - Move File or Folder

Moves an item into another folder, keeping its name. As for `/rename`, books
keep their reading position, bookmarks, recent-list row and reading history.

**Request:**
```bash
curl -X POST -d "path=/Books/mybook.epub&dest=/Books/SciFi" http://crosspoint.local/move
```

**Form Parameters:**

| Parameter | Required | Description                       |
| --------- | -------- | --------------------------------- |
| `path`    | Yes      | Path of the item to move          |
| `dest`    | Yes      | Destination folder (must exist)   |

**Response (200 OK):** `Moved successfully`, or `Already in destination`.

**Error Responses:**

| Status | Body                              | Cause                                 |
| ------ | --------------------------------- | ------------------------------------- |
| 400    | `Missing path or destination`     | A parameter is absent                 |
| 400    | `Invalid path`, `Invalid destination` | Empty path or `/` as the item     |
| 400    | `Cannot move folder into itself`  | `dest` is inside the item             |
| 400    | `Destination is not a folder`     | `dest` is a file                      |
| 403    | `Cannot move protected item`      | Item, destination or result is a [protected path](#protected-paths) |
| 404    | `Item not found`, `Destination not found` | Path does not exist           |
| 409    | `Target already exists`           | Name already used in `dest`           |
| 500    | `Failed to open file`, `Failed to move` | SD card error                   |

Protection sidecars (`.epub.key`, `.epub.rights`) are moved with the book (`BookRelocation::bookMoved()` / `SidecarFiles::moveProtection()`); cover and `.opf` metadata sidecars are not (see [sidecar-files.md](sidecar-files.md)).

---

### POST `/delete` - Delete Files or Folders

Deletes one or more files or empty folders from the SD card, or one folder with everything in it.
A deleted book's cache goes with it, position and bookmarks included; its sidecar files are not touched
(those in a folder deleted with its content go as any other file in it).

**Request:**
```bash
# Delete one item
curl -X POST -d "path=/Books/mybook.epub" http://crosspoint.local/delete

# Delete several items
curl -X POST --data-urlencode 'paths=["/Books/a.epub","/OldFolder"]' http://crosspoint.local/delete

# Delete a folder with everything in it; repeat while the answer is 202
curl -X POST -d "path=/OldFolder" -d "recursive=1" http://crosspoint.local/delete
```

**Form Parameters** (send exactly one of `path` and `paths`):

| Parameter   | Description                                                                        |
| ----------- | ---------------------------------------------------------------------------------- |
| `path`      | Path to one item                                                                   |
| `paths`     | JSON array of paths                                                                |
| `recursive` | `1` with `path`: a folder goes with everything in it, hidden files included        |

Files and folders are told apart on the device, so no `type` is needed.

**Response (200 OK):**
```
All items deleted successfully
```

**Response (202 Accepted):** with `recursive=1` only. The reader works on a folder for about two seconds a
request, then answers
```
More to delete: send the same request again
```
What it has deleted so far is gone. A client that stops here leaves the rest in place.

**Error Responses:**

| Status | Body                                               | Cause                                  |
| ------ | -------------------------------------------------- | -------------------------------------- |
| 400    | ``Missing `path` or `paths` argument``             | Neither given                          |
| 400    | `Provide either 'path' or 'paths', not both`       | Both given                             |
| 400    | `'recursive' takes one 'path'`                     | `recursive=1` with `paths`             |
| 400    | `Invalid paths format`, `No paths provided`        | `paths` is not a non-empty JSON array  |
| 500    | `Failed to delete some items: <list>`              | At least one item failed               |

The 500 body lists each failure as `<path> (<reason>)`, where the reason is one of
`cannot delete root`, `protected item`, `not found`, `folder not empty` (without `recursive=1`) or
`deletion failed`. The other items in the request are still processed. A recursive delete stops at the
first thing it cannot delete; what is left stays.

### Protected paths

Every path a request names is checked segment by segment, before the card is touched,
by the file endpoints above, `/upload`, the WebSocket upload, the plugin write
endpoints and WebDAV. The rules are in
`ProtectedPaths` (`lib/FsHelpers/ProtectedPaths.h`); `isProtectedWebPath()`
(`src/network/WebPathGuard.cpp`) applies them with the on-card alias lookup described below.

- The credential stores (`/.crosspoint/wifi.json`, `opds.json`, `koreader.json`, `lcp.json`)
  are never reachable, and neither is a file whose path starts with one of them, such as
  a temporary or backup copy beside it. Their passwords are obfuscated with a key derived
  from the device's MAC address, which any client on the network can see. With **Show
  Hidden Files** on, the listing of `/.crosspoint` still shows them, but opening one is refused.
- `System Volume Information` and `XTCache` are never reachable, at any depth.
- A segment starting with `.` is refused at any depth, unless **Show Hidden Files**
  is on. Then dot folders can be listed and walked through, so caches under
  `/.crosspoint` can be cleaned up. But an item whose own name starts with `.` still
  cannot be read, written, renamed, moved or deleted. `/api/files` lists a dot folder
  named by its path in any case (names only). WebDAV ignores the setting and always
  refuses dot segments.
- One exception, for plugins: `/download` reads a file inside a plugin folder
  (`/.crosspoint/plugins/<name>/...`, and the other plugin roots) at its exact path,
  whatever the setting, and the plugin write endpoints write inside the calling plugin's own
  folder. Plugins keep their token and settings there. While hidden files are off the folders stay
  out of their parent's listing, but `/api/files` lists one named by its path.
  The same holds for the exact files an installed plugin's `device.json` names as its token
  or config (`token.file`, `token.refresh_file`, `config.file`), wherever they are, as upstream
  allows: `/download` reads them and the calling plugin's writes reach them. A credential store,
  the host approvals (`/.crosspoint/plugin-hosts.json`, which only `/api/plugins/hosts` reads
  and changes for a plugin), the firmware's rename note (`/.crosspoint/renaming`), a system folder or
  an 8.3 alias spelling is refused even then.
- Names are judged as the SD library opens them: leading spaces and trailing dots
  and spaces are dropped, so `/ .crosspoint` and `/.crosspoint.` are
  `/.crosspoint`. Matching ignores case.
- A path that names an entry by its 8.3 short alias rather than its real name, such
  as `/CROSSP~1` for `/.crosspoint`, is refused. So is the hashed form the SD library
  gives a name whose `~1` is taken, such as `/CRO~A3F2`. A file whose real name happens
  to look like an alias stays reachable. The handle an alias opens names itself by the alias, so
  the guard looks the entry up in a walk of its parent folder, by its directory index, to read its
  real name; a walk that cannot be done counts as an alias (`spelledByAlias()` in
  `WebPathGuard.cpp`).

---

## Settings

The Settings page edits the same settings as the on-device Settings screens.

### GET `/api/settings` - List Settings

Returns a streamed JSON array with one object per setting. The rows are visited one at a
time (`forEachSetting()`) and only the ones this board offers are listed: a setting for
hardware the board lacks, such as a front light or a touch panel, is left out.

```bash
curl http://crosspoint.local/api/settings
```

**Response (200 OK)**, abridged and with illustrative values, from a reader set to German:
```json
[
  {"key": "fontFamily", "name": "Lese-Schriftfamilie", "category": "Lesen", "categoryEn": "Reader",
   "subcategory": "Zeichensatz", "subcategoryEn": "Reader Font", "submenu": "Zeichensatz",
   "type": "enum", "value": 0, "options": ["Serif", "Noto Sans"]},
  {"key": "fontSize", "name": "Schriftgröße", "category": "Lesen", "categoryEn": "Reader",
   "subcategory": "", "subcategoryEn": "", "submenu": "Zeichensatz", "type": "enum", "value": 1,
   "options": ["10pt", "12pt", "14pt", "16pt", "18pt", "20pt", "22pt", "24pt", "26pt"]},
  {"key": "sleepTimeoutMinutes", "name": "Standby-Modus nach", "category": "Anzeige", "categoryEn": "Display",
   "subcategory": "", "subcategoryEn": "", "submenu": "", "type": "value", "value": 10, "min": 0, "max": 60, "step": 1}
]
```

| Field                      | Type   | Description                                                       |
| -------------------------- | ------ | ----------------------------------------------------------------- |
| `key`                      | string | Setting key; the name used by `POST /api/settings`                |
| `name`, `category`, `subcategory`, `submenu` | string | Labels in the device language; the last two may be empty |
| `categoryEn`, `subcategoryEn` | string | The same category and section by their English names, whatever the device language |
| `type`                     | string | `toggle`, `enum`, `value` or `string`                             |
| `value`                    | number or string | Current value. Toggles are `0` or `1`; enums are an index into `options` |
| `options`                  | array  | `enum` only: option labels. For `fontFamily` this includes the families found on the SD card |
| `min`, `max`, `step`       | number | `value` only: allowed range                                       |
| `obfuscated`, `isSet`      | bool   | `string` only, for credentials: `value` is always `""`; `isSet` says whether one is stored |

Actions without a key are not listed.

Show the names in the device language and go by the English ones. The Settings page finds its explanations by them and
names its panels after them, so `/settings#controls` opens Controls in every language. A row whose `categoryEn` is
`None` belongs to no category; the page leaves it out.

`fontSize` lists the sizes the selected family offers, read when the request is served
(`SettingInfo::withDynamicOptions`). Its `value` is the position of the stored size in that
list, or of the closest one when the family does not offer it. The settings file stores the
point size itself under the same key; only this API deals in positions.

### POST `/api/settings` - Change Settings

Applies the keys present in a JSON body and saves. Unknown keys, keys for settings this
board does not offer, and out-of-range values are skipped silently.

`fontFamily` is applied after every other key. A `fontSize` in the same body is therefore
read against the sizes of the family that was selected before the request, which is the list
the page was showing. After saving a family
change the Settings page fetches `/api/settings` again, because the size lists follow the family.

```bash
curl -X POST -H "Content-Type: application/json" \
  -d '{"sleepTimeoutMinutes": 15, "fontFamily": 1}' http://crosspoint.local/api/settings
```

**Response (200 OK):** `Applied <n> setting(s)`, where `<n>` counts the keys accepted.

| Status | Body                                         | Cause                                                            |
| ------ | -------------------------------------------- | ---------------------------------------------------------------- |
| 400    | `Missing JSON body`                          | No body                                                          |
| 400    | `Invalid JSON: <error>`                      | Body does not parse                                              |
| 500    | `the settings file could not be written ...` | Applied but not saved: the values last until the reader restarts |

For a credential (`obfuscated`) string, sending the key replaces the stored
value, so the page sends it only when the user typed something.

---

## Home Screen

The Home Screen page edits `/.crosspoint/home.json`, Lyra Tiles' **Custom** layout
([home-layout.md](home-layout.md)). The device cannot draw Home while it serves the page, so the page
lays the rows out itself (`js/home-layout.js`: the same parser, filter and placement as
`HomeTilesLayout`, checked against the device's own code by `test/web/home_layout_test.mjs`).
Pictures go through `/upload` into `/home`, scaled down in the browser first (longest side
1200 px, JPEG).

### GET `/api/home-layout` - The Layout and the Screen

```bash
curl http://crosspoint.local/api/home-layout
```

```json
{"file": "{\"version\":1,\"rows\":[[{\"widget\":\"book\"}]]}",
 "screen": {"w": 480, "h": 800}, "content": [0, 0, 480, 760], "top": 40, "compact": false,
 "available": ["library", "stats", "transfer", "weather", "recent"]}
```

| Field       | Description |
| ----------- | ----------- |
| `file`      | `home.json` as it is on the card; absent when there is none (or it is over 4 KB) |
| `screen`    | The panel as it is held now, in pixels |
| `content`   | `[x, y, w, h]`: where Lyra Tiles lays Home out, above the button hints, with Lyra Tiles' metrics whatever theme is in use |
| `top`       | The first line under the status line |
| `compact`   | The compact panel's sizes (Murphy M3) |
| `available` | The destinations with something behind them now; a shortcut to another is left out on Home |

### POST `/api/home-layout` - Save the Layout

Saves the body as `/.crosspoint/home.json`, written whole through a temporary file, once the
device's own parser reads it as a layout (version 1, at least one widget it knows). The page then
sets `uiTheme` and `homeLayout` through `POST /api/settings`.

```bash
curl -X POST -H "Content-Type: application/json" \
  -d '{"version":1,"rows":[[{"widget":"book"}],[{"widget":"clock"},{"widget":"picture"}]]}' \
  http://crosspoint.local/api/home-layout
```

**Response (200 OK):** `Saved`

| Status | Body                                   | Cause |
| ------ | -------------------------------------- | ----- |
| 400    | `Missing JSON body`                    | No body |
| 400    | `Layout too large`                     | Over 4 KB |
| 400    | `Not a layout this reader can show`    | Another version, no rows, or no widget it knows |
| 500    | `The layout file could not be written` | SD card error; the file on the card is as it was |

---

## Reading Stats

The numbers behind the Reading Stats screens. The history is read one book at a
time and streamed, never loaded whole.

### GET `/api/stats` - Dashboard Data

```bash
curl http://crosspoint.local/api/stats
```

**Response (200 OK)**, abridged:
```json
{
  "totalSeconds": 86400, "totalSessions": 41, "totalPagesTurned": 5200,
  "bookCount": 12, "finishedBookCount": 3, "todayDayIndex": 20733,
  "currentStreak": 4, "longestStreak": 9,
  "globalDays": [],
  "books": [
    {"docId": "...", "title": "...", "author": "...", "totalSeconds": 7200, "pagesTurned": 300,
     "sessions": 5, "firstReadEpoch": 0, "lastReadEpoch": 0, "progress": 42,
     "finishedCount": 0, "lastFinishedEpoch": 0, "finished": false, "days": [],
     "etaSeconds": 9000}
  ]
}
```

`currentStreak` and `longestStreak` appear only when the clock is set and there is history.
`todayDayIndex` is the device's current local day; the browser uses it to place the
`days` arrays on a calendar. `etaSeconds` is present when an estimate is possible.
With no history at all the body is `{"totalSeconds":0,"books":[]}`.
A history that cannot be read answers `500` with `{"error":"Reading stats could not be read"}`.
A card error at one book's record, after the `200`, breaks the answer off: the connection closes
without the last chunk, and a client reports a broken transfer.

### GET `/api/stats/export` - Download a Backup

Streams the history in the `reading-stats.json` format older firmware reads, as an
attachment named `reading-stats.json`. It is the backup, and the way back after a
firmware downgrade.

```bash
curl -OJ http://crosspoint.local/api/stats/export
```

`404` with `{}` when there is no history; `500` with `{}` when it cannot be read. A card error in
the middle breaks the download off, as for `/api/stats`. A book whose record is damaged for good is
in the file without its title, sessions and days.

### POST `/api/stats/remove` - Remove a Book from the Stats

Does what the on-device per-book stats screen does: the book's entry goes and its
time comes out of the totals.

```bash
curl -X POST -H "Content-Type: application/json" -d '{"docId":"..."}' http://crosspoint.local/api/stats/remove
```

| Status | Body                                                  | Cause                      |
| ------ | ----------------------------------------------------- | -------------------------- |
| 200    | `{"ok":true}`                                         | Removed                    |
| 400    | `{"error":"Invalid request"}`                         | No body, or no `docId`     |
| 404    | `{"error":"Book not found"}`                          | Unknown `docId`            |
| 500    | `{"error":"Could not update the reading stats"}`      | Write failed or no memory  |

---

## Fonts

Manages the font families on the SD card: `.cpfont` bitmap families and TrueType or OpenType outline families. Bodies are JSON. `/api/fonts/manifest`
and `/api/fonts/download` need the device to be online, because the device itself fetches
from the font server over TLS.

| Method | Path                  | Request                                                 | Response                                                                 |
| ------ | --------------------- | ------------------------------------------------------- | ------------------------------------------------------------------------ |
| GET    | `/api/fonts`          | -                                                       | `{"leftOut":false,"families":[{"name","outline","sizes":[pt...],"files":[{"name","size"}]}]}` |
| GET    | `/api/fonts/manifest` | -                                                       | `{"families":[{"name","description","installed","hasUpdate","ownFiles","hyphenation","language","interfacePack","inUse","totalSize","fileCount"}],"ok":true}` |
| POST   | `/api/fonts/download` | `{"family":"Name"}`, or `{"all":true}` with an optional `"list":"fonts"` or `"packs"` | `{"ok":true,"installedCount":N,"notListed":["Name",...]}` |
| POST   | `/api/fonts/upload`   | multipart: one `.ttf`, `.otf` or `.cpfont` file; `?family=Name` in the URL | `{"ok":true,"listed":true}`                         |
| POST   | `/api/fonts/delete`   | `{"family":"Name"}`, or `{"family":"Name","pack":true}` for a language or hyphenation pack | `{"ok":true}`                    |

Notes:
- Both lists are sent a family at a time (chunked), as `/api/settings` is: the device never builds the whole
  answer, and `manifest` reads the downloaded manifest off the card family by family instead of holding it.
  `manifest` answers 500 when the manifest cannot be fetched or is not one the reader reads; a read that breaks off
  once the list has started ends it with `"ok":false,"error"`, so read `ok` after the families.
- `/api/fonts` rescans the SD card first and sends the families in alphabetical order. `leftOut` is true when the card
  holds more than are sent: it took no file for their names (`font_names.bin`, needed past about 40 families), as when
  it is full, and the first ones by name are sent.
- `/api/fonts` marks an outline (TrueType or OpenType) family with `"outline":true`; its `sizes` are empty.
- `manifest` marks a hyphenation pack `"hyphenation":true`, an interface language pack `"language":true` and a
  CJK interface pack (ChineseUI and the like) `"interfacePack":true`; the Font Manager page lists these three
  under Language packs, apart from the fonts. `inUse` marks an installed pack the interface language uses (its
  strings, its hyphenation pack or its CJK interface pack). `interfacePack` and `inUse` appear only when true.
- `delete` with `"pack":true` deletes a language or hyphenation pack as the reader's Font Manager does: the device
  fetches the manifest (so it must be online), finds the pack and removes its files. A CJK interface pack is a font
  folder and goes without `pack`.
- `download` with `all` installs every missing family the manifest puts in Download all, and every update;
  with `"list":"fonts"`, only those that are no pack; with `"list":"packs"`, only the updates of the installed packs
  (the three kinds above), no missing one. With `family`, that one (the CJK families are installed one at a
  time). The files of a batch share one
  TLS connection. Downloads are checked by file kind: `.cpfont` magic, TrueType or `OTTO` (CFF) outlines.
  `notListed` names the outline families installed that the reader does not list because they are too
  large for its font area; it is empty when there are none. The card needs the family's size plus 1 MB free.
- `upload` takes the family name from the query string, because multipart fields are not
  available until the file has arrived. A `.ttf` or `.otf` file goes into `/.crosspoint/fonts/<family>/` as it is,
  for the TrueType engine to draw at every size, as the catalog's TrueType families; a `.cpfont` file as the
  converter made it. The family name must be valid, and the file name must end in `.ttf` or `.otf` (any case) or
  `.cpfont`, be at most 60 characters, carry no path separators or `..`, and the file must start as its kind does
  (`CPFONT\0\0`, TrueType outlines, or `OTTO`). A `.ttf` or `.otf` file must also be one the engine draws (the
  probe the reader lists families with): a variable CFF2 font, or one without a Unicode `cmap`, is refused before
  it replaces a file of its name. The two kinds never share a family folder: a `.ttf` or `.otf` file is refused
  for a folder holding `.cpfont` fonts, and a `.cpfont` file for one holding `.ttf` or `.otf` files. The card needs
  the request's size plus 1 MB free. A request refused on its names, its folder or the card's room writes nothing
  and leaves the installed fonts alone; a file that fails a check, or whose transfer breaks off, is deleted.
  `listed` says whether the reader lists the family once the file is in: `false` for a TrueType family too large
  for the font area.
- Pressing **Back** on the device cancels an `upload` as it does for [`/upload`](#post-upload---upload-file):
  the connection is closed and the partial file deleted.

**Errors:**

| Status | Body                                                    | Cause                                      |
| ------ | ------------------------------------------------------- | ------------------------------------------ |
| 400    | `{"ok":false,"error":"Invalid request"}`                | `download` body is not JSON                |
| 400    | `{"ok":false,"error":"Missing family"}`                 | `download` with neither `family` nor `all` |
| 400    | `{"ok":false,"error":"<reason>"}`                       | `upload` refused: the family or file name, the folder's other kind of font, the card's room, the file's start, a font the engine cannot draw, or a write |
| 400    | `{"error":"Invalid request"}`                           | `delete` body has no `family`              |
| 404    | `{"ok":false,"error":"Pack not found in manifest"}`     | `delete` with `pack` of no pack the manifest lists |
| 404    | `{"ok":false,"error":"Family not found in manifest"}`   | `download` of an unknown family            |
| 415    | `{"error":"send the file as multipart/form-data"}`      | `upload` request is not `multipart/form-data` or has no file |
| 500    | `{"ok":false,"error":"<message>"}`                      | Manifest fetch or install failed; install failures also carry `family` and `installedCount` |
| 500    | `{"ok":false,"error":"Out of memory"}`                  | `download` could not build its list        |
| 500    | `{"ok":false,"error":"Not enough space on the SD card: 8.0 MB needed, 2.1 MB free","family","installedCount"}` | `download` of a family the card cannot hold (sizes in MB, the total plus 1 MB) |
| 500    | `{"error":"Delete failed"}`                             | `delete` failed                            |
| 503    | `{"error":"low memory"}` (with `Retry-After: 5`)        | `upload` refused due to low memory; retry after the indicated delay |

---

## Saved Networks and Servers

Both stores follow the same pattern. A saved entry is addressed by its `index` in the
list. Passwords are never returned: the list only says whether one is set. In a POST,
leaving `password` out keeps the stored one only when the target stays the same —
changing a Wi-Fi entry's `ssid` or moving an OPDS server to a different origin drops
the stored password instead of carrying it over; sending `""` explicitly sets an empty password.
The delete routes are POSTs because the device's HTTP server cannot take a body on `DELETE`.

### Wi-Fi networks

| Method | Path               | Body                                            | Response                                   |
| ------ | ------------------ | ----------------------------------------------- | ------------------------------------------ |
| GET    | `/api/wifi`        | -                                               | `[{"index","ssid","hasPassword","isLastConnected"}]` |
| POST   | `/api/wifi`        | `{"ssid","password"?,"index"?}`                 | `OK`                                       |
| POST   | `/api/wifi/delete` | `{"index"}`                                     | `OK`                                       |

POST with `index` edits that entry (the SSID can change); without it, adds a new one.
Errors are `400` with a plain-text body: `Missing JSON body`, `Invalid JSON: ...`, `SSID is required`,
`Invalid network index`, `Missing index`, `Cannot add network (limit reached)`; `500` when the
networks file could not be written: `Failed to update Wi-Fi network`, `Failed to save Wi-Fi network`,
`Failed to delete Wi-Fi network`.

### OPDS servers

| Method | Path                | Body                                                   | Response                                    |
| ------ | ------------------- | ------------------------------------------------------ | ------------------------------------------- |
| GET    | `/api/opds`         | -                                                      | `[{"index","name","url","username","hasPassword"}]` |
| POST   | `/api/opds`         | `{"name","url","username","password"?,"index"?}`       | `OK`                                        |
| POST   | `/api/opds/delete`  | `{"index"}`                                            | `OK`                                        |

POST with `index` edits that entry; without it, adds one. The URL is normalised and
must be valid. Errors are `400` with a plain-text body: `Missing JSON body`, `Invalid JSON: ...`,
`Invalid URL`, `Server name too long`, `URL too long`, `Username too long`, `Password too long`,
`Invalid server index`, `Cannot add server (limit reached)`, `Missing index`;
`500` for `Failed to save server` and `Failed to delete server`.

---

## Plugin Endpoints

Discovery and file serving for SD-card web plugins. The firmware only enumerates
plugin folders and serves their bytes — plugin code runs in the browser. See
[sd-plugins.md](sd-plugins.md) for the folder layout and the JS contract.

### GET `/api/plugins` - List Plugins

Scans `/.crosspoint/plugins`, `/plugins`, and `/.plugins` and returns every
folder holding a `plugin.js` or a `device.json`.

**Request:**
```bash
curl http://crosspoint.local/api/plugins
```

**Response (200 OK):**
```json
[{"name":"organize-by-author","title":"Organize by Author","mount":"files","root":"/.crosspoint/plugins",
  "disabled":false,"web":true,"device":false,"description":"Sorts the EPUBs of one folder ...","version":"1.0.0"}]
```

| Field          | Description                                                              |
| -------------- | ------------------------------------------------------------------------ |
| `name`         | Folder name; the value to pass to `/plugin`                              |
| `title`        | From `manifest.json`, falling back to `name`                             |
| `mount`        | `settings` (default) or `files` — which page loads the plugin            |
| `root`         | The plugins folder it was found in                                       |
| `disabled`     | Switched off on the Plugins page; the pages do not load it               |
| `web`          | It has a `plugin.js`, which the Settings or File Manager page loads      |
| `device`       | It has a `device.json`, a catalog the Plugins page opens                 |
| `description`, `version`, `requires`, `allowedHosts` | From `manifest.json`, when present |
| `wants`        | Hosts its device events were refused for and the user has not answered (at most 4), when there are any |

Always 200 with an array; an unreadable or absent plugins folder yields `[]`.

### GET `/api/book/opf` - An EPUB's Own Metadata

`?path=<epub>` answers the OPF package document from inside the book, as it is
(`application/oebps-package+xml`), without the `.opf` sidecar that may override
it. The File Manager's Details dialog reads a book's own metadata from it instead
of downloading the whole book. `404` for a path that is not an EPUB, `422` when
the book has no OPF. A read that fails part-way ends the response early, which a
client sees as malformed XML.

```bash
curl "http://crosspoint.local/api/book/opf?path=/Books/mybook.epub"
```

### POST `/api/book/replace` - Swap In a New Copy of a Book

What the File Manager's in-place **Optimize** uses: it downloads a book, optimizes it in the
browser (or converts a text file to UTF-8) and sends the result here as a `multipart/form-data` file. A Kindle book, which
becomes a file of another name, goes through [`/upload`](#post-upload---upload-file) and
[`/delete`](#post-delete---delete-files-or-folders) instead.

```bash
curl -X POST -F "file=@optimized.epub" \
  "http://crosspoint.local/api/book/replace?path=%2FBooks%2Fbook.epub&keep=1"
# -> {"ok":true,"path":"/Books/book.epub","backup":"/Books/book.epub.bak","keptReadingState":true}
```

| Parameter | Description |
| --------- | ----------- |
| `path`    | An existing `.epub`, `.txt` or `.md` the file endpoints may write (the same check as `/upload`'s target) |
| `keep`    | `1` when the new copy has the same chapter list: the reading position, the link Back stack, the bookmarks and the learned KOReader sync method stay, and only the laid-out chapters, indexes and thumbnails are dropped. Without it the book starts afresh, and its entries leave the bookmark index. A `.txt` or `.md` always starts afresh, whatever `keep` says. |

The body is written to `<path>.new` and swapped in only once complete. The original is kept as
`<path>.bak`, or as `<path>.bak2`, `.bak3` and so on when there are older copies: none is replaced or
removed, and `backup` in the answer names the new one. Reading stats follow the file name, so they always stay.

| Status | Cause |
| ------ | ----- |
| 400    | No such book, a refused path, or the upload was cut off |
| 413    | Body over 512 MB |
| 415    | Not a `multipart/form-data` body, or one with no file in it |
| 500    | Could not write the new file, set the original aside, or swap the new one in |

### Installing and managing plugins

What the Plugins page (`GET /plugins`) uses. Installs go to
`/.crosspoint/plugins/<name>`, which the file endpoints leave alone unless
**Show Hidden Files** is on. `name` and `file` must each be a single path
component.

| Endpoint | Does |
| --- | --- |
| `POST /api/plugins/begin?name=` | Starts an install: an empty staging folder `<name>.new` |
| `POST /api/plugins/file?name=&file=` | One file into the staging folder; the file is sent as `multipart/form-data` (binary-safe, at most 512 KB) |
| `POST /api/plugins/commit?name=` | Puts the staging folder in the place of the installed plugin, whose saved files move into it ([sd-plugins.md](sd-plugins.md)); `400` without a `plugin.js` or a `device.json`, `500` with the installed plugin still there when the card refuses |
| `POST /api/plugins/remove?name=` | Removes the plugin from every plugins folder; `404` if there is none |
| `POST /api/plugins/enable?name=&on=0` | Switches the plugin off (a `disabled` file in its folder); `on=1` switches it back on |

```bash
curl -X POST "http://crosspoint.local/api/plugins/begin?name=my-plugin"
curl -X POST -F "file=@plugin.js" \
  "http://crosspoint.local/api/plugins/file?name=my-plugin&file=plugin.js"
curl -X POST "http://crosspoint.local/api/plugins/commit?name=my-plugin"
```

Each answers `{"ok":true}`, or an error status with `{"error":"..."}`.

### GET `/api/relay` - Fetch a URL for a Plugin

Fetches a URL the browser cannot reach itself and streams the body back. A page
served from the device may not read a cross-origin response unless the remote
sends CORS headers, and most do not; the device is not a browser, so it fetches
on the page's behalf and answers same-origin.

**Request:**
```bash
curl "http://crosspoint.local/api/relay?plugin=metadata-editor&url=https%3A%2F%2Fcovers.example.org%2Fb%2F1.jpg"
```

**Query Parameters:**

| Parameter | Required | Description                                   |
| --------- | -------- | --------------------------------------------- |
| `plugin`  | Yes      | Plugin folder name; its manifest is the allowlist |
| `url`     | Yes      | Absolute `http://` or `https://` URL           |

The body streams back as `application/octet-stream` — response headers are not
forwarded, so the caller infers the type from what it asked for.

**Constraints:**

- **GET only.** A plugin cannot make the device POST anywhere.
- **Allowlisted per plugin.** The host must appear in that plugin's
  `manifest.json` `allowedHosts`, or be one the user approved
  (`/api/plugins/hosts`). A bare entry matches exactly; one starting
  with a dot matches that suffix. Hosts compare without case. No list, no access.
- **The host judged is the host reached.** The allowlist reads the URL with the
  HTTP client's own parser (`crosspoint::splitUrl()`). A URL with user info
  (`https://user@host/`, `https://a.com:443@b.com/`), a host with a byte other
  than a letter, digit, `-`, `.` or `_` (an IPv6 literal among them), or a port
  outside 1-65535 has no host to judge and is refused with `400`.
- **Redirects stay inside the allowlist.** A redirect is followed only to a host
  the same `allowedHosts` list allows, or that the user approved. One to any
  other host fails the request with the same `403` and `host` as a refused first
  request, here and in `/api/fetch`, so the page can ask for that host too.
  Following them blindly would mean the host actually fetched was never checked
  against the allowlist.
- **Streamed, not buffered**, with a 4MB ceiling. Nothing large is resident:
  during a web session the largest free block is around 53KB, so a buffered
  response would fail on an ordinary cover image.

**Error Responses:**

| Status | Cause                                                        |
| ------ | ------------------------------------------------------------ |
| 400    | Missing `plugin`/`url`, a non-http(s) URL, or one with no host to judge |
| 403    | Host not listed in the plugin's `allowedHosts`, nor approved  |
| 502    | The fetch failed before any data arrived                      |
| 503    | Heap too low to serve the request                             |

A transfer that fails or hits the ceiling *after* data has been sent ends as a
truncated 200; the failure is logged (`[WEB]`).


### POST `/api/relay` - Relay a Request for a Plugin (upstream's form)

The relay plugins written for upstream crosspoint-reader use. Body (`application/json` only, see
[sd-plugins.md](sd-plugins.md#trust)):

```json
{"plugin": "wallabag", "method": "POST", "url": "https://wallabag.example/oauth/v2/token",
 "headers": {"Content-Type": "application/x-www-form-urlencoded"}, "body": "grant_type=password&..."}
```

- `method`: GET, HEAD, POST, PUT, PATCH, DELETE, OPTIONS or a WebDAV method (PROPFIND, MKCOL, MOVE, COPY,
  LOCK, UNLOCK); `headers` an object, or a list of `[name, value]` pairs. Host, Content-Length, Connection and
  the other framing headers are refused (`400`).
- The host must be one the plugin may reach (its manifest's `allowedHosts`, or one approved through
  `/api/plugins/hosts`); otherwise `403 {"error": ..., "host": "<host>"}`.
- Answer: `200`, the upstream status in `X-Relay-Status`, its headers in `X-Relay-Headers` (a JSON list of
  `[name, value]` pairs, UTF-8, at most 3 KB: headers past that are left out), the body streamed (at most
  4 MB). A 3xx is returned as it is, not followed. `502` when the request failed before an answer.
- With headers, a body, or a method other than GET and HEAD the request is a credentialed one: the certificate must
  verify.
- The request's JSON is at most 64 KB, body included (`413` beyond; files go up through `/upload`), and `503` with
  `Retry-After` answers one the heap has no room to parse now. The body goes out from the parsed request, not a copy.

### GET/POST `/api/plugins/hosts` - Hosts Approved for Plugins

`GET` answers `{"<plugin>": ["host", ...]}`. `POST` (`application/json`) with
`{"plugin": "<name>", "host": "<host>", "allow": true}` approves a host for that plugin (at most 16 a plugin),
`"allow": false` takes the approval back. The host is stored in lower case, and only one a URL can name (no port,
user info or path) is approved. Stored in `/.crosspoint/plugin-hosts.json`; removing a plugin drops its
approvals. An approval also answers the plugin's request for that host (`wants` in `/api/plugins`);
`{"plugin": "<name>", "host": "<host>", "dismiss": true}` drops the request instead, and the plugin is not asked
about that host again until it is installed anew. The requests live in the plugin's folder (`wanted-hosts`), so
removing the plugin removes them.

### POST `/api/fetch` - Download to the SD Card

Downloads a URL straight to the card. Relaying through the browser and uploading
the bytes back would move the file twice over WiFi and hold all of it in browser
memory — tolerable for a cover, prohibitive for a book.

```bash
curl -X POST "http://crosspoint.local/api/fetch?plugin=my-plugin&url=https%3A%2F%2Fexample.org%2Fbook.epub&dest=%2FBooks%2Fbook.epub"
# -> {"ok":true,"complete":true,"status":200,"bytes":523431,"dest":"/Books/book.epub"}
```

Upstream's form takes the same fields as an `application/json` body, with optional `headers` (an object),
`method` and `body`: `{"plugin": ..., "url": ..., "dest": ..., "headers": {"Authorization": "Bearer ..."}}`.
Headers, a body or a method other than GET make the download a credentialed one (the certificate must verify). A
GET goes through the same chunked download as the query form; another method, or a body, is sent once and its answer
written to the file. The JSON is held to the relay's 64 KB.

Same host rules as `/api/relay`. `dest` is normalised, so `..`
cannot climb above the card root, must name a file (not `/` and no trailing `/`), and is
judged as an item under [Protected paths](#protected-paths), as `/upload` judges its target, except that a plugin
may also write inside its own folder and to the files its `device.json` names (`pluginWriteTarget()`). The book's
layout cache is invalidated on success.

| Status | Cause                                          |
| ------ | ---------------------------------------------- |
| 400    | Missing `plugin`/`url`/`dest`, bad scheme, or a refused destination |
| 403    | Host not in the plugin's `allowedHosts` (`host` names it)          |
| 413    | The JSON form's request over 64 KB                                  |
| 503    | No room on the heap to parse the JSON form's request (`Retry-After`) |
| 502    | Download failed. `status` holds the file server's answer (0 or less when none came) and `error` names it (`"the server answered 404"`); `"unauthorized": true` when it answered 401 or 403 |

### POST `/api/book-key` - Store a Protected Book's Content Key

Stores the content key of a protected EPUB, from the plugin that fulfilled it, wrapped to this device
(AES-256-GCM under a key derived from the device secret) as `<path>.key` beside the book. The reader opens the
book with it ([protected-content.md](future_work/protected-content.md)); a copied card does not open on another
reader. Upstream's endpoint and file format.

```bash
curl -X POST http://crosspoint.local/api/book-key -H "Content-Type: application/json" \
  -d '{"path": "/Books/Loan.epub", "key": "<base64 of 16 or 32 bytes>", "expires": 1893456000}'
# -> {"ok":true}
```

`expires`: the loan's due date in epoch seconds, 0 or absent for none. `path` must name an `.epub` that a web
request may reach ([Protected paths](#protected-paths)).

| Status | Cause                                                   |
| ------ | ------------------------------------------------------- |
| 400    | Not JSON, a refused path, a key that is not 16 or 32 bytes of base64, an `expires` that is negative or not a whole number |
| 500    | The key could not be wrapped or written                  |

### POST `/api/crypto` - Crypto for a Plugin's Page

Runs one crypto operation for a plugin's page, which has no `crypto.subtle`: that exists only in a secure
context, and the reader serves `http://`. Upstream's endpoint and ops (crosspoint-reader #3114), on the Free-Ink
SDK's `WolfsslCrypto` (`lib/PluginCrypto`). The Plugin Hub's `protected-content` (Adobe loans) uses every op.
Binary fields are base64 in both directions; nothing is kept between calls.

```bash
curl -X POST http://crosspoint.local/api/crypto -H "Content-Type: application/json" \
  -d '{"op": "sha1", "data": "aGVsbG8="}'
# -> {"data":"qvTGHdzF6KLavt4PO0gs2a6pQ00="}
```

| `op`         | Fields                  | Answer                 | Notes                                                    |
| ------------ | ----------------------- | ---------------------- | -------------------------------------------------------- |
| `random`     | `len` (default 16)      | `data`                 | At most 4096 bytes                                       |
| `sha1`       | `data`                  | `data`                 |                                                          |
| `sha256`     | `data`                  | `data`                 |                                                          |
| `aesenc`     | `key`, `iv`, `data`     | `data`                 | AES-128-CBC, PKCS#7 padding added                        |
| `aesdec`     | `key`, `iv`, `data`     | `data`                 | AES-128-CBC, the raw blocks: the caller removes the padding |
| `rsadec`     | `private`, `data`       | `data`                 | Raw `m^d` with a PKCS#8 key; the caller removes the padding |
| `sign`       | `private`, `hash`       | `data`                 | PKCS#1 type 1 over a bare 20-byte hash, as Adobe signs   |
| `keygen`     |                         | `public`, `private`    | RSA-1024: SPKI and PKCS#8 DER                            |
| `pubencrypt` | `cert`, `data`          | `data`                 | PKCS#1 v1.5 to the public key of a DER certificate       |
| `pkcs12`     | `data`, `password`      | `key`, `cert`          | The bundle's private key (PKCS#8) and certificate (DER)  |

A failed op answers `200` with `{"error": "..."}`, as upstream's does; an unknown `op` too.

| Status | Cause                                                                     |
| ------ | ------------------------------------------------------------------------- |
| 400    | Not JSON                                                                  |
| 415    | Not `application/json`                                                    |
| 503    | No 16 KB block free on the heap, or no room for an input or the answer    |

### POST `/api/plugin-fs` - Write a Small File

Writes one small file, sent as `multipart/form-data`. `/upload` already does this; it exists for compatibility with plugins written against the
upstream API.

```bash
curl -X POST -F "file=@cover.jpg" \
  "http://crosspoint.local/api/plugin-fs?plugin=my-plugin&path=%2FBooks%2Fbook.jpg"
# -> {"ok":true,"path":"/Books/book.jpg"}
```

The file is streamed to the card as it arrives, so binary files arrive intact.
It is written to `<path>.part` and renamed over `path` at the end, so a file that
is too large or cut off never replaces an existing one. Capped at 64KB, to keep it to small files; bulk transfers belong
in `/upload`. `path` passes the same check as `dest` above.

| Status | Cause                                   |
| ------ | --------------------------------------- |
| 400    | Missing `plugin`/`path`, or a refused path; or the upload was cut off |
| 413    | Body over 64KB — use `/upload`          |
| 415    | Request is not `multipart/form-data` or has no file (`{"error":"send the file as multipart/form-data"}`) |
| 500    | Could not create the file, short write, or could not replace the existing file |

### GET `/plugin` - Serve a Plugin File

Serves one file from a plugin's folder.

**Request:**
```bash
curl "http://crosspoint.local/plugin?name=organize-by-author&file=plugin.js"
```

**Query Parameters:**

| Parameter | Required | Description                          |
| --------- | -------- | ------------------------------------ |
| `name`    | Yes      | Plugin folder name                   |
| `file`    | Yes      | File within that folder (flat, no subdirectories) |

Content-Type is derived from the extension (`.js`, `.css`, `.html`, `.json`,
`.svg`), else `application/octet-stream`.

**Error Responses:**

| Status | Body                | Cause                                                   |
| ------ | ------------------- | ------------------------------------------------------- |
| 400    | `Bad plugin path`   | `name` or `file` empty, containing `/` or `\`, or exactly `.` or `..` |
| 404    | `Plugin not found`  | No such folder in any plugins root                      |
| 404    | `File not found`    | No such file in that folder, or it is a directory       |

---

## WebDAV

A WebDAV class 1 handler (`WebDAVHandler`) answers the methods below on any path that no
route above claims, so a file manager or a mounted network drive can use the card directly:

```bash
curl -X PROPFIND -H "Depth: 1" http://crosspoint.local/Books/
```

| Method           | Behaviour                                                                                  |
| ---------------- | ------------------------------------------------------------------------------------------ |
| `OPTIONS`        | Returns `DAV: 1` and the `Allow` list                                                      |
| `PROPFIND`       | Lists a file or folder. `Depth` 0 or 1 (anything else counts as 1). Children whose names start with `.`, and the system folders, are left out. `207` multistatus; `403` on a protected path; `404` if absent |
| `GET`, `HEAD`    | Streams a file. A folder answers `405`                                                     |
| `PUT`            | Writes `<name>.davtmp`, then renames it over the target, so a failed upload keeps the old file. The parent folder must exist. The body comes with a `Content-Length` or `Transfer-Encoding: chunked`; any other transfer encoding answers `501`. `201` new, `204` replaced |
| `DELETE`         | Removes a file or an **empty** folder (`409` otherwise). `204`. A deleted book's cache goes with it, position and bookmarks included; sidecars are not removed |
| `MKCOL`          | Creates a folder. `201`; `405` if it exists; `409` if the parent is missing; `415` if the request has a body |
| `MOVE`           | Needs a `Destination` header; `Overwrite: F` is honoured (`412`). A name that differs only in letter case is a new name (`201`), whatever `Overwrite` says. A folder cannot be moved into itself (`403`). `201` or `204` |
| `COPY`           | As `MOVE`, but files only: copying a folder answers `403`. The copy takes the destination's place only once complete: one that fails part-way, a read error included, answers `500` and leaves the destination as it was. Once in place, the destination's book cache (layout, index, thumbnails) is cleared, as after a `PUT`; the position and bookmarks stay |
| `LOCK`, `UNLOCK` | Dummy: returns a fixed token so clients that insist on locking keep working. Nothing is locked |

For `PROPFIND`, `GET`, `HEAD`, `PUT`, `DELETE` and `MKCOL`, and for both ends of `MOVE` and
`COPY`, a path with a hidden segment (starting with `.`) or inside `System Volume Information`
or `XTCache` answers `403`, at any depth, including spellings the SD library maps onto one
(see [Protected paths](#protected-paths)). WebDAV refuses dot segments whatever **Show
Hidden Files** says (`WebDAVHandler::isProtectedPath()`). So `/.crosspoint` cannot be listed,
and the listing of any other folder leaves out its dot-named and system entries. The root
cannot be deleted or moved.

A `PUT`, `COPY` or `MOVE` that writes a book clears what was kept for it, as an upload does; one that writes a
cover sidecar (`book.jpg` beside `book.epub`) drops that book's cached covers and thumbnails
([sidecar-files.md](sidecar-files.md)).

Pressing **Back** on the device does not interrupt a `PUT`: the body is read whole inside one
request, and File Transfer is left once it has arrived.

---

## WebSocket Endpoint

### Port 81 - Fast Binary Upload

A WebSocket endpoint for high-speed binary file uploads. More efficient than HTTP multipart for large files.

**Connection:**
```
ws://crosspoint.local:81/
```

**Protocol:**

1. **Client** sends TEXT message: `START:<filename>:<size>:<path>`
2. **Server** responds with TEXT: `READY`
3. **Client** sends BINARY messages with file data chunks
4. **Server** sends TEXT progress updates: `PROGRESS:<received>:<total>`
5. **Server** sends TEXT when complete: `DONE` or `ERROR:<message>`

**Example Session:**

```
Client -> "START:mybook.epub:1234567:/Books"
Server -> "READY"
Client -> [binary chunk 1]
Client -> [binary chunk 2]
Server -> "PROGRESS:65536:1234567"
Client -> [binary chunk 3]
...
Server -> "PROGRESS:1234567:1234567"
Server -> "DONE"
```

**Error Messages:**

| Message                           | Cause                              |
| --------------------------------- | ---------------------------------- |
| `ERROR:Failed to create file`     | Cannot create file on SD card      |
| `ERROR:Invalid START format`      | Malformed START message            |
| `ERROR:Invalid file name`         | File name has a separator, or is `.` or `..` |
| `ERROR:Cannot write to a protected location` | Folder or target is a [protected path](#protected-paths) |
| `ERROR:Upload already in progress` | A second START arrived while an upload was active |
| `ERROR:No upload in progress`     | Binary data received without START |
| `ERROR:Upload overflow`           | More data arrived than the size in START; the partial file is deleted |
| `ERROR:Write failed - disk full?` | SD card write error; the partial file is deleted |

**Example with `websocat`:**
```bash
# Interactive session
websocat ws://crosspoint.local:81

# Then type:
START:mybook.epub:1234567:/Books
# Wait for READY, then send binary data
```

**Notes:**
- Progress updates are sent every 64KB or at completion
- A START with size `0` creates an empty file and answers `DONE` at once, without `READY`
- Disconnection during upload will delete the incomplete file
- Existing files with the same name will be overwritten

---

## Network Modes

The device can operate in two network modes:

### Station Mode (STA)
- Device connects to an existing WiFi network
- IP address assigned by router/DHCP
- `mode` field in `/api/status` returns `"STA"`
- `rssi` field shows signal strength

### Access Point Mode (AP)
- Device creates its own WiFi hotspot
- Default IP is typically `192.168.4.1`
- The hotspot's DNS answers every name with the device's IP. A `GET` or `HEAD`
  request whose `Host` is any other domain name (not an IP address, a `.local`
  name or a single-label name such as `crosspoint`) gets
  `302 Location: http://<AP IP>/`, so phones and computers can open the home
  page as a captive portal. Other methods are not redirected.
- `mode` field in `/api/status` returns `"AP"`
- `rssi` field returns `0`

---

## Notes

- These examples use `crosspoint.local`. If your network does not support mDNS or the address does not resolve, replace it with the specific **IP Address** displayed on your device screen (e.g., `http://192.168.1.102/`).
- All paths on the SD card start with `/`
- Trailing slashes are automatically stripped (except for root `/`)
- The webserver uses chunked transfer encoding for file listings. A listing the SD card breaks off (`/api/files`, WebDAV
  `PROPFIND`) ends without the last chunk and the connection closes, so the client reports a failed transfer: a list
  that arrives whole is all there is
