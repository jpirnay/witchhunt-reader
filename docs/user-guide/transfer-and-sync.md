[← User Guide](../../USER_GUIDE.md) · [Getting Started](getting-started.md) | [Home & Library](home-and-library.md) | [Reading](reading.md) | [Controls & Touch](controls-and-touch.md) | **Transfer & Sync** | [Languages & Fonts](languages-and-fonts.md) | [Settings](settings.md) | [Troubleshooting](troubleshooting-and-limitations.md)

# File Transfer, OPDS & KOReader Sync

This guide covers every way to get books onto your device, browse OPDS catalogs, manage Wi-Fi and OPDS settings from the web, and sync reading progress with KOReader.

## On this page

- [Transfer Methods at a Glance](#transfer-methods-at-a-glance)
- [Web Interface (File Transfer)](#web-interface-file-transfer)
- [Calibre Wireless Transfers](#calibre-wireless-transfers)
- [USB Drive (ESP32-S3 Devices)](#usb-drive-esp32-s3-devices)
- [USB Transfer Over the Cable (X3 & X4)](#usb-transfer-over-the-cable-x3--x4)
- [OPDS Catalogs](#opds-catalogs)
  - [Setting Up OPDS Servers](#setting-up-opds-servers)
  - [Browsing a Catalog](#browsing-a-catalog)
- [Web Settings (Wi-Fi & OPDS)](#web-settings-wi-fi--opds)
- [KOReader Sync](#koreader-sync)
  - [Option A: Free Public Server (`sync.koreader.rocks`)](#option-a-free-public-server-synckoreaderrocks)
  - [Option B: Self-Hosted Server (Docker Compose)](#option-b-self-hosted-server-docker-compose)
  - [Using Sync While Reading](#using-sync-while-reading)
  - [Sync Options](#sync-options)
  - [Automatic Sync](#automatic-sync)
  - [Sending the Book's Details](#sending-the-books-details)
- [Leaving a Wi-Fi Screen](#leaving-a-wi-fi-screen)

---

## Transfer Methods at a Glance

| Method | Connection | Supported Devices | Best For |
| --- | --- | --- | --- |
| **[Web Interface](#web-interface-file-transfer)** | Wi-Fi / Hotspot | All devices | Uploading books/folders, optimising EPUBs, editing metadata, Home Screen layouts, fonts, dictionaries, settings & plugins |
| **[Calibre Wireless](#calibre-wireless-transfers)** | Wi-Fi | All devices | Sending books straight from Calibre ("Send to device") |
| **[USB Drive](#usb-drive-esp32-s3-devices)** | USB cable | X4 Pro, X4 Classic, T5 S3, Murphy M3, BOOX Picco, EEGO A4 | Copying files like an ordinary USB stick with no extra software |
| **[USB Transfer](#usb-transfer-over-the-cable-x3--x4)** | USB cable | X3, X4 | Copying files over USB via Calibre plugin, CLI, or Total/Double Commander |
| **[OPDS Browser](#opds-catalogs)** | Wi-Fi | All devices | Browsing and downloading books directly on the device from Calibre, Kavita or public catalogs |

You can also always remove the microSD card and copy books onto it in a computer's card reader.

---

## Web Interface (File Transfer)

The **File Transfer** screen lets you upload new e-books and manage the reader from any browser. When you enter the screen, you are prompted with a Wi-Fi selection dialog and then your device starts hosting a web server.

The **[Web Interface Guide](../webserver.md)** walks through every page of the web interface: connecting, the first-visit setup, uploading and organising books, the EPUB optimizer, book details, settings, Home Screen layouts, fonts, dictionaries, reading stats, plugins (including plugin catalogs), system info and diagnostics.

- **Web pages on the SD card:** The web interface's pages are kept on the SD card, not in the firmware. The first time you open the device's address, and after a firmware update that changed them, a setup page installs them: on your Wi-Fi network it downloads them by itself; in hotspot mode, choose the `web-….bin` file from the release page, or copy it to the top folder of the SD card. The [Witch Reader flasher](https://jpirnay.github.io/witchhunt-reader/) installs them over the USB cable right after it writes the firmware (and can optionally copy your UI language and hyphenation packs over USB at the same time). While setup is needed, the setup page can also upload books on its own.
- **Dictionaries:** The **Dictionaries** page installs dictionaries for looking up words while you read. Choose or drop the StarDict dictionary you downloaded, as an archive (`.zip`, `.tar.gz`, `.tgz`, `.tar.bz2`, `.tbz2`, `.tbz`, `.tar`) or as its files; your browser unpacks the parts the reader cannot use compressed, checks them and puts each dictionary into its own folder under `/dictionaries`. Then choose it on the device under **Settings → Reader → Dictionary**. The page also shows whether each installed dictionary is usable, and removes one. See [Dictionary](../dictionary.md).
- **Diagnostics:** The **Diagnostics** page shows the board/panel status, how the device last slept and started, boot phases, and the history of its last sleeps and starts. **Download report** saves it — without IP, MAC address, or passwords — as one JSON file to attach to a bug report.
- **Security & cancellation:** The web server has no password, so it keeps away from what it should not touch: the files holding your saved Wi-Fi, OPDS, KOReader and LCP credentials can never be downloaded or changed, and folders whose names start with a dot, such as the reader's own `/.crosspoint`, can be opened only when **Show Hidden Files** is on (and never over WebDAV). **Back** leaves the screen even while the web page is uploading a book or a font; the upload is cancelled.

> [!TIP]
> Advanced users can also manage files programmatically or via the command line using `curl`. See [Webserver Endpoints](../webserver-endpoints.md) for details.

---

## Calibre Wireless Transfers

Witch Reader supports sending books from Calibre using the CrossPoint Reader device plugin.

1. Install the plugin in Calibre:
   - Head to https://github.com/crosspoint-reader/calibre-plugins/releases to download the latest version of the `crosspoint_reader` plugin.
   - Download the zip file.
   - Open Calibre → Preferences → Plugins → Load plugin from file → Select the zip file.
2. On the device: **File Transfer → Calibre Wireless** (select your Wi-Fi network if not already saved).
3. Make sure your computer is on the same Wi-Fi network.
4. In Calibre, click **Send to device** to transfer books.

---

## USB Drive (ESP32-S3 Devices)

On every supported device except the **X3** and **X4** (and the experimental Sticky), *File Transfer* offers **USB Drive** in place of USB Transfer. The reader appears on your computer as an ordinary USB stick, so you can copy books on and off — and reorganise folders, or clear caches — with your normal file manager. No plugin, no protocol, no Wi-Fi.

1. Choose **File Transfer → USB Drive**, then connect the cable. The screen says *USB Drive Connected* once your computer has it mounted; give it up to half a minute the first time.
2. **When you're done, eject the drive on your computer** (or just unplug the cable). The reader then restarts by itself and returns to Home — that restart is deliberate, because your computer may have changed anything on the card and the reader has to re-read it. Nothing is lost: your reading position is saved before the drive starts.

While the drive is connected the reader is a disk and nothing else — buttons, sleep and the page you were reading are all suspended until you eject.

> [!NOTE]
> These boards can do this because their USB-C port is wired straight to the processor's own USB hardware. The X3 and X4 cannot: their ESP32-C3 has no USB device controller for it.

---

## USB Transfer Over the Cable (X3 & X4)

> [!NOTE]
> Some readers are sold with their USB port switched off for good inside the chip; one such X4 is known. They charge over the cable, but no computer ever sees them. *File Transfer* leaves the USB entry out on them: use Wi-Fi or the SD card instead. **Settings → System → System Information** then shows **Locked** with "USB serial" under **Chip**.

If you'd rather not use Wi-Fi on an X3 or X4, you can transfer books over the USB cable. On the device choose **File Transfer → USB Transfer**; the screen then waits for a host connection and shows per-operation status (e.g. *Receiving 'book.epub'*, *Saved …*).

This uses a serial protocol that is wire-compatible with **[MicroReader](https://github.com/CidVonHighwind/microreader)** by CidVonHighwind — a clean-room, independently written reimplementation of its protocol — so MicroReader's host tools work unchanged:

- Its **Calibre device plugin** ("Send to device" over USB), and
- Its `tools/serial_cmd.py` command-line tool (`--upload`, `--list`, …).

A **Total Commander / Double Commander file-system plugin (WFX)** that works with both Witch Reader and MicroReader is available at **[jpirnay/x4-filemanager-plugin](https://github.com/jpirnay/x4-filemanager-plugin)**. It lets you browse and manage the SD card directly from the file manager over the USB cable.

Full credit to CidVonHighwind for the original protocol and tooling. While a transfer is in progress the device pauses on-screen redraws and on-wire logging so the binary stream stays clean.

**Open this screen first, then connect.** Opening the USB port from a computer briefly resets the device (a hardware quirk of the ESP32-C3's USB port). As long as you've opened the **USB Transfer** screen first, the device automatically returns to this screen after that reset, so the transfer just works — press **Back** when you're done. (If you connect while on another screen, the device will simply reboot to Home; open USB Transfer and reconnect.)

---

## OPDS Catalogs

Once at least one OPDS server is set up, **File Transfer** lists **OPDS Browser**. It connects to Wi-Fi by itself and opens the catalog; with more than one server, you pick the server first. Books you download are saved to the **Download folder** chosen under **Settings → System → OPDS Servers** (the card's root unless you change it). If a file of that name is already there, a newer copy of the same book takes its place and opens where you left off. Another book is saved beside it, as "Name (1).epub".

The browser reads both kinds of catalog: OPDS 1 (Atom feeds, such as Calibre's) and OPDS 2 (JSON feeds). It tells them apart by itself, so whichever address a server gives works.

### Setting Up OPDS Servers

Witch Reader supports saving up to 8 OPDS servers and switching between them when browsing catalogs.

1. Open **Settings → System → OPDS Servers**.
2. Select **Add Server** to create a new entry, or select an existing server to edit it.
3. Configure these fields:
   - **Server Name**: Optional display name (for example, "Home Calibre" or "Public Catalog").
   - **OPDS Server URL**: Full catalog root URL (for Calibre Content Server, usually ends with `/opds`).
   - **Username / Password**: Optional credentials for authenticated servers.
4. Use **Delete Server** inside a server entry to remove it.
5. Below the server list, two download settings apply to all OPDS servers:
   - **Download folder**: Where downloaded books are saved on the SD card (defaults to the SD card root).
   - **Filename format**: How downloaded books are named — **Author - Title** (default), **Title - Author**, or **Title**.

Behavior notes:

- You can store up to 8 OPDS servers.
- OPDS authentication supports HTTP Basic auth. If you use Calibre Content Server with authentication enabled, set it to Basic (not Digest).
- When the server turns the username or password down, the browser says **Authentication failed**.
- A catalog without a username and password is opened even when its HTTPS certificate cannot be checked against the reader's certificates: nothing secret goes over that connection, so the reader continues without the check (and notes it in the log). A catalog with a login is always checked, unless **Skip HTTPS validation** is on.
- Saved OPDS and KOReader passwords are stored scrambled on the SD card and keep working when the card moves to another reader.
- A catalog's login goes to the catalog's own server only. A feed that links to books or covers on another host (a mirror, say) gets those without the login.

You can also manage OPDS servers from the web interface while in File Transfer mode; see **[Web Settings (Wi-Fi & OPDS)](#web-settings-wi-fi--opds)**.

### Browsing a Catalog

Open a catalog from **File Transfer → OPDS Browser**. The catalog follows **[Moving Through Lists](getting-started.md#moving-through-lists)**.

- A short **Left** opens **Search** when the catalog offers one, and a short **Right** opens **Info** for the selected book. Where either does not apply, that button does nothing on a short press, and its hint shows only the arrow.
- Hold **Left** / **Right**, or swipe on a touch screen, to page through a long catalog; **Up** / **Down** move one row.
- **Confirm** opens a folder or downloads a book. When a book comes in several formats, you choose one from a short list that works the same way. A book the catalog offers only in formats the reader cannot open (PDF or MOBI, say) is still listed, with **Format not supported** in place of its author; **Confirm** on it says so in a box, which the next press, tap or swipe takes down.
- In an OPDS 2 catalog, a group (such as *New* or *Popular*) that has a page of its own is listed as one folder, which opens that page; a group without one has its books listed in place.
- Library loans protected with **Readium LCP** are not offered yet: such a book is not listed, or is listed with **Format not supported**. The reader is ready for them, and they come on once the Free-Ink LCP service they go through is certified.
- **Back** from the server list or the top of the catalog returns to File Transfer, with **OPDS Browser** selected; hold **Back** to go Home instead. If the browser had connected to Wi-Fi, it lets go of it on the way, as every Wi-Fi screen does (see **[Leaving a Wi-Fi Screen](#leaving-a-wi-fi-screen)**). A catalog opened from a finished book's author search returns to Home.

---

## Web Settings (Wi-Fi & OPDS)

While in **File Transfer** mode, the web settings page has **Wi-Fi networks** and **OPDS servers** in its menu, to manage both:

1. On the device: open **File Transfer** and connect to Wi-Fi.
2. In a browser, open `http://<device-ip>/settings` or `http://crosspoint.local/settings`.
3. In **Wi-Fi networks**, add, edit, or forget saved network entries (up to 8; SSID + optional password; the most recent network shows a **Last connected** badge).
4. In **OPDS servers**, add, edit, or remove OPDS catalogs (up to 8; schemeless URLs default to `https://`), and set the global **Download folder** and **Filename format** under **Downloads** (saved via the bottom **Save changes** bar).

Behavior notes:

- Passwords are never shown back in the web UI after saving.
- Leaving Password blank while editing keeps the existing saved password, unless the edit renames the network or moves the OPDS catalog to another server (another host name or port): then the reader drops the password, and the field says so while you type. Type the password again to keep the login. The KOReader sync server URL works the same way. Details: [Web Interface Guide](../webserver.md#wi-fi-networks-and-opds-servers).
- The web UI can save hidden-network SSIDs. On the device, join one through **Add hidden network...** in the network list; its saved password is reused.

---

## KOReader Sync

Witch Reader can sync reading progress with KOReader-compatible sync servers automatically and bidirectionally. It also interoperates with KOReader apps/devices when they use the same server and credentials.

### Option A: Free Public Server (`sync.koreader.rocks`)

1. Go to **Settings → System → KOReader Sync**.
2. Set **Sync Server URL** to `https://sync.koreader.rocks` (or leave it empty — the default points to the same server).
3. Enter your **Username** and **Password**.
4. Select **Register** to create a new account on the server — Witch Reader handles the registration on-device, including the required MD5 password hashing. If the username is already taken, choose a different one and try again.
5. Once registration succeeds, select **Authenticate** to confirm the credentials are working.

Already have KOReader Sync credentials? Skip **Register** and go straight to **Authenticate**.

### Option B: Self-Hosted Server (Docker Compose)

1. Start a sync server on your computer or home server:

```bash
mkdir -p kosync-quickstart && cd kosync-quickstart

cat > compose.yaml <<'YAML'
services:
  kosync:
    image: koreader/kosync:latest
    ports:
      - "7200:7200"
      - "17200:17200"
    volumes:
      - ./data/redis:/var/lib/redis
    environment:
      - ENABLE_USER_REGISTRATION=true
    restart: unless-stopped
YAML

docker compose up -d
```

> [!NOTE]
> Set `ENABLE_USER_REGISTRATION=false` after creating your accounts to prevent unexpected registrations.

2. On the device, go to **Settings → System → KOReader Sync**:
   - Set **Sync Server URL** to `http://<server-ip>:17200` (or `https://<server-ip>:7200` for the TLS listener).
   - Enter your **Username** and **Password**.
   - Select **Register** to create the account directly from the device.
   - Select **Authenticate** to confirm.

### Using Sync While Reading

Press **Confirm** and open **Progress** (the dial) in the reader bars: **Pull** and **Push** there do the first two of these. All three are in the reader menu's **Sync** tab (**Confirm**, then **More**):

- **Pull progress from other devices** — jump to the position stored on the server.
- **Push progress from this device** — send the current position to the server.
- **Compare progress with other devices** — show which side is further on and let you choose. A long **Confirm** while reading does the same; in a text file, or without an account, it says why it cannot.

On every device but the X3 and X4 the **Sync** tab is there before an account is set up: its one row, **KOReader Sync**, opens the KOReader settings over the book, and with an account entered the tab offers the three rows above.

A synced position lands on the exact page, in both directions, when the page starts in text, and which side is further is decided by chapter and paragraph rather than by percentage. To fetch your progress before a book opens, hold **Confirm** on it in the Library, or choose **Fetch Progress & Open** in its options menu.

### Sync Options

Under **Settings → System → KOReader Sync**, two behavior settings control how books are matched and how conflicts are resolved:

- **Document Matching**: How a book is identified on the sync server — **Filename** (matches by file name) or **Binary** (matches by a partial MD5 hash of the file contents, matching KOReader's default so renamed copies still sync).
- **Sync Conflict**: What happens when the server and the device are at different places — **Ask every time** (shows both positions and lets you choose) or **Use furthest** (automatically keeps whichever position is further on in the book). If you go back in a book, your new place is kept: a further position on the server counts only when it comes from another device. With two readers, that also means: go back on one, and the other one's place, still further on, wins at the next sync after it has been sent again. Go back on both, or choose **Ask every time**.

### Automatic Sync

**On Closing a Book** sends your position to the server when you close a book: "Always", only after a session of at least a set number of pages, or "Never".

On every device but the **X3** and **X4**, sync can also run in the background. That is useful if you read on more than one device and rarely close a book. These options sit in the **Automatic Sync** submenu of the KOReader Sync settings, and all of them are off by default:

- **Receive → On Wake**: Fetch the position from the server when the device wakes.
- **Send → While Reading**: Send your position every set number of pages, or "Never".
- **Send → On Sleep**: Send your position when the device goes to sleep.
- **Send → On Closing a Book**: As above.
- **Status Bar → Show Sync Indicator**: Show a small indicator in the reader's status bar while a background sync is running.

A background sync leaves Wi-Fi on if the screen you are using needs it. The X3 and X4 do not have enough memory to sync in the background, so they offer **On Closing a Book** only.

### Sending the Book's Details

**Send Document Metadata** (off by default) adds the book's details to every position it sends: its file name, title and authors, and, when the book gives them, its ISBN, Amazon ASIN, series and number in the series. A self-hosted server can use them to recognise the book; KOReader's own server ignores them. The ISBN, ASIN and series come from the Library's record of the book, so a book that has never been shown in the Library sends only its file name, title and authors. A book's `.opf` metadata file overrides them as it does its title.

---

## Leaving a Wi-Fi Screen

Wi-Fi takes memory the reader needs back. On the **X3** and **X4**, leaving a screen that used Wi-Fi (File Transfer, Calibre Wireless, the OPDS Browser, the Font Manager, Check for Updates, KOReader sync, Weather, Sync Time and the other Wi-Fi settings) restarts the device quickly, and it comes back where you were going. All the other boards turn Wi-Fi off and go straight on while enough memory is free, and restart the same way only when it is not. Either way, a language pack, theme, font size or time zone that arrived during the session (from the web page, for example) is in use afterwards.

**Backing out of a Wi-Fi join** (at the scan, while it connects, or at the network list) leaves Wi-Fi on; the reader lets go of it and comes back where you were going rather than at Home. Choose **OPDS Browser**, **USB Drive** or **USB Transfer** in File Transfer after such a join, and that choice opens. **Back** from Calibre Wireless returns to File Transfer on its row, **Check for Updates** and the Font Manager return to Settings, and **Sync Time** and **Detect Timezone** to Clock Settings (**Sync Time** from a button or gesture: to the book you were in, or to Home).

---

[← Previous: Buttons, Touch, Remotes & Reading Light](controls-and-touch.md) · [User Guide](../../USER_GUIDE.md) · [Next: Languages, Scripts & Fonts →](languages-and-fonts.md)
