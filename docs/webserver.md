# Web Interface Guide

Witch Reader has a web interface: while **File Transfer** runs on the reader, any computer, phone or
tablet on the same network can open its pages in a browser. From there you can:

- upload books (and whole folders of them), and organise, rename and delete files on the SD card;
- prepare EPUBs for the reader: shrink their pictures and split overlong chapters;
- correct a book's title, author, series and cover;
- change the reader's settings (Display, Reader, Controls, System, Clock, Weather, KOReader Sync and
  Status Bar), and manage its saved Wi-Fi networks and OPDS catalogs;
- arrange the Home screen: its rows, shortcuts, clock, calendar, weather and pictures, from the card or
  from the web;
- install fonts from the catalog, upload or convert your own, and install language packs;
- install dictionaries for looking up words;
- see your reading statistics;
- add plugins, open plugin catalogs, and download a report for a bug report.

All of this works without an internet connection, except the few things that fetch something from
the internet (noted below).

> **New in 2.40: setup on the first visit.** The web interface's pages are no longer built into the
> firmware; they live on the SD card. The first time you open the reader's address after installing
> 2.40, and after any later update that changes the pages, a setup page puts them there. See
> [The first visit](#3-the-first-visit-setup).

**Contents**

1. [Start File Transfer on the reader](#1-start-file-transfer-on-the-reader)
2. [Open the web interface](#2-open-the-web-interface)
3. [The first visit: setup](#3-the-first-visit-setup)
4. [Finding your way around](#4-finding-your-way-around)
5. [File Manager](#5-file-manager)
6. [Settings](#6-settings)
7. [Home Screen](#7-home-screen)
8. [Font Manager](#8-font-manager)
9. [Dictionaries](#9-dictionaries)
10. [Reading Stats](#10-reading-stats)
11. [Plugins](#11-plugins)
12. [System Info and Diagnostics](#12-system-info-and-diagnostics)
13. [Other ways to reach the card](#13-other-ways-to-reach-the-card)
14. [Leaving File Transfer](#14-leaving-file-transfer)
15. [Troubleshooting](#15-troubleshooting)
16. [Security](#16-security)

---

## 1. Start File Transfer on the reader

Open **File Transfer** from the Home screen (if your Home screen does not show it, it is under
**More**). The screen offers:

| Entry | What it does |
| ----- | ------------ |
| **Join a Network** | The reader joins your Wi-Fi. Your computer or phone must be on the same network. Use this whenever you can: the reader can then download things it needs, such as the web interface itself and fonts. |
| **Calibre Wireless** | Receive books from Calibre's "Connect to device" (see the [User Guide](user-guide/transfer-and-sync.md#calibre-wireless-transfers)). |
| **OPDS Browser** | Browse and download from an online catalog on the reader itself (shown once at least one OPDS server is configured). |
| **Create Hotspot** | The reader makes its own Wi-Fi network, **CrossPoint-Reader** (open, no password), for when there is no Wi-Fi around. Join it from your phone or computer. The reader has no internet connection in this mode. |
| **USB Drive** / **USB Transfer** | Copy files over the cable instead (depends on the model; see the [User Guide](user-guide/transfer-and-sync.md#transfer-methods-at-a-glance)). |

### Joining a network

The reader first tries the networks it has saved and connects by itself when one is in range.
Otherwise it lists the networks it can see: `*` marks a network with a password, `+` one whose
password is saved. Pick yours, enter the password on the on-screen keyboard (on a touch screen, tap
`[abc]` beside it to see what you typed and `[***]` to hide it again), and choose whether to save
it. A saved password is used automatically next time; it is stored scrambled on the SD card and
keeps working if the card moves to another reader.

If a saved password stops working (it was changed on the router, say), the keyboard opens again,
headed **Saved password may be wrong**: type the new one and save it over the old.

Some public networks (hotels, trains) need you to log in through a browser first. The reader then
shows an address to open on another device; once you have logged in there, press **OK**.

### When it is running

The reader shows the address of its web interface, and a QR code for it:

- **On your network:** `http://` followed by the reader's IP address, for example
  `http://192.168.1.42/`, and below it `http://crosspoint.local/`, which works on most computers and
  on iPhones and iPads.
- **In hotspot mode:** first a QR code that joins your phone to the **CrossPoint-Reader** network,
  then one for the address, `http://crosspoint.local/` or `http://192.168.4.1/`. Some
  phones and computers open the home page by themselves after joining.

A bar shows the Wi-Fi signal; a stronger signal makes uploads faster.

## 2. Open the web interface

1. Make sure your computer, phone or tablet is on the **same network** as the reader (in hotspot
   mode: joined to **CrossPoint-Reader**).
2. Open a browser and type the address the reader shows, or scan the QR code with your phone's
   camera. Type `http://`, not `https://`: the reader does not serve encrypted pages.

Any current browser works: Chrome, Edge, Firefox or Safari, on a computer or a phone. A computer is
more comfortable for the File Manager and the optimizer.

## 3. The first visit: setup

The web interface's pages are kept in a small file on the SD card, which must match the firmware.
The first time you open the reader's address, and again after any firmware update that changed the
pages, you see the setup page instead:

- **On your Wi-Fi network** there is nothing to do. The page says *Downloading the web interface…*,
  the reader fetches the matching file from the release on GitHub, and after a few seconds the
  Welcome page opens.
- **In hotspot mode** the reader cannot download anything. The page names the file it needs
  (`web-` followed by a code, ending in `.bin`) and links to the release page where it is attached:

  ![The setup page in hotspot mode](images/web/setup-hotspot.png)

  Download that file beforehand, on a device with internet, then either choose it under **Install
  from a file** and click **Install**, or copy it to the top folder of the SD card and reload the
  page (the reader removes the `web-….bin` file from the card root after installing it). Only the
  exact file for your firmware is accepted. The [Witch Reader flasher](https://jpirnay.github.io/witchhunt-reader/)
  also installs the matching bundle over USB right after writing the firmware.

While setup is needed, the page can also **upload books** by itself (they go to the top folder of the
card), warns if the Wi-Fi signal is weak, and reports stalled or cancelled uploads. Once the web
interface is installed, visiting `http://<reader address>/setup` shows that it is installed with a
button to open the web interface (hiding the manual install and upload forms).

## 4. Finding your way around

![The Welcome page](images/web/welcome.png)

The Welcome page has a button for each part of the web interface. Every other page shows the same
entries along its top: **File Manager**, **Settings**, **Home Screen**, **Font Manager**, **Dictionaries**, **Reading
Stats**, **Plugins**, **System Info** and **Diagnostics**. On a phone this bar scrolls sideways.

The pages follow the language set on the reader, as far as they are translated. So far that is the Welcome page and
this bar, in Chinese, Japanese, Russian and German, and the names of the settings, which come from the reader in every
language. The rest is English. Corrections are welcome: see [Translators](translators.md).

The round button at the right end of the bar switches between automatic colours (following your
computer's or phone's light or dark setting), light and dark. Your browser remembers the choice.

![The File Manager in dark colours](images/web/files-dark.png)

## 5. File Manager

![The File Manager](images/web/files.png)

The File Manager shows one folder of the SD card at a time. The line under the title shows where you
are; click a part of it to go back up, or the house for the top of the card. Click a folder to open
it, click an image (`.png`, `.jpg`, `.jpeg`, `.bmp`, `.gif`, `.webp`) to open an in-browser preview
with a **Download** button, or click any other file to download it. Click a column heading to sort by
name, type or size, and click it again to reverse the order. Turning **Show File Extensions** off in
Settings (**System**) hides extensions here as well as on the reader.

Each book has a label with its format (EPUB, XTC, TXT, MD, or MOBI, AZW and AZW3 for a Kindle book to convert). At the right of each row:

| Button | Does |
| ------ | ---- |
| ℹ️ **Details** (books only) | Edit the book's title, author, series and cover (below) |
| 📂 **Move** | Move it to another folder |
| ✏️ **Rename** | Rename it. A file's name opens selected up to its extension, so what you type keeps the `.epub` |
| 🗑️ **Delete** | Delete it, after asking |

Tick the boxes in front of several items (or the box in the header for all of them) to act on them
together with the buttons at the top: **Move** works on files only (disabled if any folder is
selected — move folders one at a time via their row button; dot-prefixed folders have no checkbox),
**Optimize** works on `.epub`, `.txt` and `.md` files, and **Delete** deletes the selected files and folders.

Moving or renaming a book — or a folder containing books — keeps their reading position, bookmarks,
reading stats, and (for protected EPUBs) `.key`/`.rights` files.

Before a folder is deleted, the dialog says what it holds. **Delete everything** then deletes the folder
with all its files and subfolders, hidden ones too, and the reading position and bookmarks of the books
in it. A large folder can take a while; **Stop** ends it and leaves what is not deleted yet. Deleting
cannot be undone.

Files and folders whose names start with a dot, such as the reader's own `.crosspoint` folder, are
hidden unless **Show Hidden Files** is on in the reader's settings (**System**). Even then, items
whose own name starts with a dot cannot be downloaded, uploaded, renamed, moved or deleted (only
ordinary-named files inside a dot-prefixed folder can), and the files holding your saved Wi-Fi, OPDS,
KOReader and LCP credentials can't be downloaded or overwritten here. To change a saved password, use
[Settings](#6-settings).

### Uploading

Click **Upload**, choose one or more files, and click **Upload** in the dialog: the files go into the
folder you are looking at. You can also **drag files or whole folders** from your computer onto the
page; a dropped folder is created on the card with everything in it (up to 500 files per drop).
Uploaded `.jpg`/`.jpeg` files (outside EPUB optimization) are re-encoded to baseline JPEG (92 %
quality) so the reader's decoder can always open them. A bar shows the progress, and **Cancel** aborts
an active upload or conversion; the list refreshes when the last file has arrived. If any file fails,
a banner lists it with per-file **Retry** and **Retry All Failed Uploads** buttons.

When a file of the same name is already in the folder, you are asked what to do:

![Replace, Keep both or Skip](images/web/upload-clash.png)

- **Replace** overwrites the file on the card. A book replaced keeps its reading position and bookmarks;
- **Keep both** saves the upload as "name (2)";
- **Skip** leaves this file out.

Tick **Do the same for the other files that already exist** to answer once for the whole upload.

### Text files in other encodings

The reader opens `.txt` and `.md` files in UTF-8. Older ones, Chinese, Japanese and Korean above all, are often in
another encoding (GBK, Big5, Shift_JIS and so on). When you upload such a file, a dialog names the encoding it seems to be
in and shows its first lines. If they are not readable, choose another encoding from the list until they are. Look at the
accents too: Polish, Czech, Hungarian, Romanian, Turkish and similar texts are often taken for Western European. Then:

- **Convert to UTF-8** uploads a converted copy; the file on your computer stays as it is;
- **Upload as it is** sends it unchanged;
- **Skip** leaves this file out.

Tick **Do the same for the other files** to answer once for the whole upload. If you chose another encoding than the one
suggested, it is also used for the other files that get the same suggestion, so upload texts in different languages
separately. You are still asked about a file whose encoding cannot be told, or in which much cannot be read.

For files already on the card, tick them and click **Optimize** at the top. The original stays beside the converted file
as `name.txt.bak`; if there already is one, as `name.txt.bak2`, then `name.txt.bak3`. The reading position and bookmarks
start over. Files that reach the card another way (USB, WebDAV, Calibre) are not checked: the reader tells you when you
open a `.txt` it cannot read.

### Kindle books (MOBI and AZW3)

The reader does not open Kindle books, but your browser can make EPUBs of them. Upload a `.mobi`, `.azw` or `.azw3` file as
you would any other: it is converted first, and `name.epub` goes to the card. The file on your computer stays as it is.
With **Optimize EPUB** ticked, the new EPUB is optimized as well.

For Kindle books already on the card, tick them and click **Optimize** at the top. Each one is converted, optimized and
saved as `name.epub` in the same folder. The Kindle book is **deleted** once the reader lists the EPUB in full; if anything
goes wrong before that, it stays. When there is an EPUB of that name already, you are asked what to do.

- **Copy protection:** books with DRM, as those from the Kindle shop usually are, cannot be converted, and neither can the
  newer KFX format. The dialog says so and leaves the file out.
- **Contents:** an old `.mobi` file may hold no list of chapters. Its EPUB has only one entry in the table of contents then.
- Kindle books that reach the card another way (USB, WebDAV, Calibre) are not shown on the reader until you convert them here.

### Optimizing EPUBs

Many EPUBs carry pictures far larger than the reader's screen, and some have chapters so long that
the reader is slow to open them and can run short of memory laying them out. Tick **Optimize EPUB** in
the upload dialog and your browser prepares each EPUB before it is sent. Click **Advanced Mode** to see
the options:

![The optimizer's options](images/web/upload-optimize.png)

- **Pictures** are converted to grayscale JPEGs resized to fit the reader's screen (**Target Device**;
  **Auto** uses the reader you are connected to), at the **JPEG Quality** you choose. By default every
  picture uses **Normal** (resize only, no splitting or rotation). When uploading a **single EPUB**
  with **Advanced Mode** expanded, the right-hand **Image Processing Options** panel lists the book's
  pictures: click an image to cycle between **Normal**, **H-Split** (rotates 90° and slices if wider
  than the screen), **V-Split** (slices wide/landscape pictures left to right), and **Rotate** (90°
  only), or click a legend button to apply a mode to all eligible pictures at once (covers and tiny
  ornaments/separators stay locked). Single-EPUB Advanced Mode also lets you choose **Rotation
  Direction** (`CW`/`CCW`) and **Min Overlap** (`5%`, `10%`, `15%`) between slices. **Keep Cover in
  Color** leaves the cover in colour and only resizes it.
- **Split Long Chapters** (on by default) cuts a chapter of more than 8,000 words or 32 KB into
  several parts, at a heading or scene break where it can, and fixes every link and table-of-contents
  entry to match.
- Empty chapter stubs, comments and invisible characters are removed. Books with content DRM cannot be
  optimized: during **Upload**, optimization is skipped and the original EPUB is uploaded as-is; when
  running **Optimize** on books already on the card, a DRM-protected book is refused rather than
  replaced. Font-obfuscated EPUBs (without content DRM) are optimized normally.
- **Remember These Options** keeps your choices in this browser for next time (open the Upload dialog
  once in the session if you want remembered options applied to in-place **Optimize**). **Auto-download
  Log** saves a report of what was changed.

All the work happens in your browser, so a large book takes a moment on a slow phone.

> **KOReader sync and optimized books.** Optimizing changes the book file. KOReader sync can match a
> book by its contents (KOReader's default) or by its file name (Witch Reader's default). Matched by
> contents, an optimized copy no longer counts as the same book as the original on another device.
> Matched by file name it does, but if chapters were split or stubs removed, the chapters are numbered
> differently, so a synced position can land in the wrong chapter. If you sync with KOReader, read the
> **same file** on every device (copy the optimized book to your other devices too), or turn off
> **Split Long Chapters**.

#### Books already on the card

Tick the EPUBs in the list and click **Optimize** at the top:

![Optimizing books on the card](images/web/optimize-selected.png)

Each book is downloaded to your browser, optimized with the options from the upload dialog (click
**Stop** to abort mid-batch), and put back in its place. The original is kept beside it as
`name.epub.bak`; if there already is one, as `name.epub.bak2`, then `name.epub.bak3`. Delete the copies you no
longer need. When no chapter had to be split or removed, the book keeps its reading position and bookmarks; otherwise
it starts over, like a newly uploaded book. Reading stats always stay.

### Book details

Click ℹ️ beside a book to correct what the reader shows for it:

![The Details dialog](images/web/details.png)

- **Title**, **Author**, **Sort author as** (how the author is filed in the Library's **Authors** tab,
  for example "Le Guin, Ursula K."; left empty, the last word of the name is used, and editing Author
  clears it unless edited separately), **Language**, **Series** and its number, and **Description**.
- **Cover:** choose a JPEG, PNG or BMP picture file, or click the box and paste a picture copied in
  your browser (Ctrl+V, or Cmd+V on a Mac), or — once **Title** is filled in — search **Open Library**,
  **Goodreads** or **Google Books** and pick one of the covers found. **Open Library** searches and
  downloads straight from your browser (the reader needs no internet); **Google Books** searches in
  your browser and downloads the chosen cover through the reader; **Goodreads** uses the reader for
  both search and download. **Remove cover** goes back to the cover inside the book.
- For an EPUB, **Convert its fonts** opens the Font Manager with the fonts the book embeds (see
  [Font Manager](#8-font-manager)).

The book file itself is never changed: the details are saved in a `.opf` file beside the book (up to
16 KB, and the cover in a picture file beside it), which the reader prefers to the book's own. Clear a
field to go back to the book's own value. This works for EPUB, XTC, TXT and Markdown books (if two
books in different formats share the same filename stem, they share one `.opf` and cover sidecar, and
the dialog warns you).

### Creating folders

Click **New folder**, type a name and confirm. Names cannot contain `" * : < > ? / \ |`.

### Plugin cards

Installed plugins can add cards below the file list, such as **Find Duplicates** and **Organize by
Author**. See [Plugins](#11-plugins).

## 6. Settings

![The Settings page with two unsaved changes](images/web/settings-changed.png)

The Settings page exposes the reader's configurable settings, with a line explaining each. Pick a
category on the left (on a phone: along the top): **Display**, **Reader**, **Controls**, **System**,
**Clock**, **Weather**, **KOReader Sync**, and **Customise Status Bar**. Settings that only apply to
some models (the reading light, the touch screen, the tilt sensor, the slide switch) appear only for a
reader that has them. On-device actions and live-scanned pickers — **Language**, **Keyboard Layouts**,
**Dictionary**, **Remap Front Buttons**, **Reading Light** brightness and warmth, **Weather Location**,
**Detect Timezone / Sync Time**, **KOReader Register / Authenticate**, **Bluetooth Remote** pairing,
**Clear Reading Cache**, **Repair Screen**, and **Firmware Updates** — are used on the reader itself.

Changes are not sent straight away. A bar at the bottom counts them, changed settings and their
categories are marked with a dot, and your browser asks before leaving with unsaved edits; click
**Save changes** to send them to the reader, or **Discard**. The font size lists show the sizes the
chosen font offers; after you change the font and save, the list follows.

The **search box** finds a setting in any category — press `/` anywhere on the page to focus it and
`Escape` to clear it. You can also link straight to a panel (`/settings#<category>`, e.g.
`/settings#controls`) or a search (`/settings?q=dictionary`). The category in such a link is its
English name, whatever language the reader is set to:

![Searching the settings](images/web/settings-search.png)

### Wi-Fi networks and OPDS servers

Under **Connections**, **Wi-Fi networks** lists the networks the reader joins by itself (up to 8, with
a **Last connected** badge on the most recent one), and **OPDS servers** lists the catalogs it knows
(up to 8; an address entered without a scheme defaults to `https://`). You can add one, change its
name or address, or forget/remove it; each server or network card is saved on its own.

Above the OPDS server list, a **Downloads** card sets the global **Download folder** and **Filename
format** applied to every OPDS server; unlike individual server cards, changes there save via the
bottom **Save changes** bar.

![Saved Wi-Fi networks](images/web/settings-wifi.png)

A saved password is never shown, so you can't read it or correct a typo in it: type the whole password
again to replace it, leave the field empty to keep the stored one, or tick **Clear the stored
password**.

An empty field keeps the stored password only while the entry still points where it did. Rename a
network, or move a catalog to another server, and the reader drops the password unless you type it
again: the field says **Not kept under a new name - type it again** or **Not kept for another server -
type it again** while you edit. The KOReader sync server works the same way: saving a sync server URL
on another server drops the stored sync password. "Another server" means another host name or port. A
new path on the same server keeps the password, and so does `http://` becoming `https://` when neither
address names a port.

**Plugins** under Connections holds the cards of plugins that add themselves to the Settings page.

## 7. Home Screen

The **Home Screen** page arranges the Home screen of the **Lyra Tiles** theme: which rows it has and
what each row shows. What you build here is Lyra Tiles' **Custom** layout. Saving it also switches the
reader to Lyra Tiles with that layout, so you do not have to change anything on the reader. The three
ready-made layouts (Reader, Dashboard, Gallery) need no web page: choose them under **Settings →
Display → Home screen → Layout** on the reader (see [Home Screen](user-guide/home-and-library.md#home-screen) in
the User Guide).

A line at the top says what the reader shows now: another theme or another layout (saving switches it
to this one), or that its Home already shows this layout.

### Building a layout

1. **Start from** picks the rows to begin with: **This reader's layout** (the Custom layout saved on
   the reader; without one, the ready-made layout the reader shows now), or the **Reader**,
   **Dashboard** or **Gallery** layout.
2. Change the rows. A row holds one widget across the screen, or two side by side (**Add a widget
   beside it**; **✕** next to the second one removes it). **Add a row** adds one at the bottom, the
   arrows move a row up or down, and **✕** on the row removes it. A layout has up to six rows.
3. Check the **Preview**: it shows Home as this reader lays it out, at its own screen size and held as it
   is now. Click a part of the preview to find its row in the list. A row the screen has no room for
   is marked **does not fit on this reader**, and the list under the preview says why a widget is left
   out.
4. Click **Save and use on the reader**. The line beside the button says what was saved and fetched,
   and what was not: **Not saved** only when the layout itself could not be written. When the layout
   was written but the reader could not be switched to it, or a picture from the web could not be set
   up, it says that, and saving again tries once more. The reader shows the new Home when you leave
   File Transfer.

The widgets:

| Widget | Shows | Choices |
|---|---|---|
| **Book card** | The book you read last: its cover, title, author, reading history and progress. Choose it on the reader to read on. Takes a row alone; a layout has one, so the page offers it only until a row holds it. | **Large** takes the height the other rows leave; **Compact** is a smaller card of a fixed height |
| **Also reading** | The three books you read before it. Takes a row alone, one a layout, and is shown only alongside a **Large** book card that keeps enough room beside it (omitted with a Compact or missing book card, and never shown on the Murphy M3) | |
| **Shortcut** | A tile that opens one place | **Library**, **Recent books**, **Reading Stats**, **Bookmarks**, **File Transfer** or **Weather**. Bookmarks is left out until you make a bookmark, Weather while Weather is off in the reader's settings |
| **Clock** | The time and the date, once the reader knows the time. Opens Reading Stats | |
| **Calendar** | This month, each day shaded by the time you read on it. Opens Reading Stats | The week starts on **First Day of Week** (Settings → Clock in Web Settings; Settings → System → Clock Settings on the reader) |
| **This week** | The time you read on each day of this week, the books you finished and are reading, and your streak. Opens Reading Stats | Uses **First Day of Week** (Settings → Clock in Web Settings; Settings → System → Clock Settings on the reader) |
| **Weather** | The last forecast the reader's Weather screen fetched. Opens Weather. Left out while Weather is off in the reader's settings | |
| **Picture** | A picture from the card or from the web (below) | |

**Settings** always closes the screen in a row of its own, paired with **More** whenever any
destination is left out of your shortcut tiles (if your shortcuts already cover every available place,
**Settings** stands alone). Where the screen cannot hold every row with a readable book card, the
reader leaves rows out from the bottom; the preview shows which. Held sideways, the rows with the book
card take the left half of the screen and the others the right half.

### Pictures

A **Picture** widget shows one of these:

- **A picture from /home, a new one each start** (the default): a different picture from the card's
  `/home` folder each time the reader starts.
- One picture already in `/home`, chosen by name.
- **Another file or folder…**: a JPEG, PNG or BMP anywhere on the card, or a folder of them.
- **Upload a picture…**: a JPEG or PNG from your computer or phone. The page makes it smaller first (at
  most 1200 pixels on its longer side) and puts it into `/home`, so the reader converts it quickly.
- **From the web…**: a picture a service draws, fetched again and again (below).

The reader cuts a JPEG or PNG to the widget's place and converts it to black and white once, the first
time Home shows it (it says **Loading** meanwhile). A BMP is drawn as it is, so make one at the size of
its place. A layout shows at most two different pictures. A picture that is not on the card (a picture
from the web before its first fetch) or that the reader cannot convert (a damaged file, or a PNG over
960,000 pixels, such as 800 × 1200) shows **Could not render image** and its name; uploading through this
page keeps pictures small enough.

### Pictures from the web

**From the web…** offers these sources:

| Source | What it shows | Fetched |
|---|---|---|
| **A random photo (Lorem Picsum)** | A different photo each time, from the free photos on Unsplash | Again and again |
| **Month calendar** | This month and its public holidays, drawn for e-ink. Type the **country** in two letters (DE, US, PL…); it sets the holidays and the language. Choose whether weeks start on Monday or Sunday | Again and again |
| **The Sun now (NASA SDO)** | The Sun in visible light, with its sunspots; updated about every 15 minutes | Again and again |
| **The Earth now (NOAA GOES-19)** | The whole Earth as the GOES-19 satellite sees it; updated every 10 minutes, 126 KB a fetch | Again and again |
| **A note** | Your text, black on white | Once, when you save |
| **A QR code** | A link or a text as a QR code | Once, when you save |
| **My own address…** | A JPEG, PNG or BMP from an address you give. `{width}` and `{height}` in the address become the picture's size on this reader, so a server can draw it to fit | Again and again |

**A picture fetched again and again** gets a small plugin of its own, which the page installs when you
save: **Home screen picture 1** (or 2) on the [Plugins](#11-plugins) page, allowed to reach only that
picture's site. For each one, choose when the reader fetches it: **Each time the reader goes to sleep**,
or **After you close a book** (fetched at the next sleep). The reader then joins your last Wi-Fi network,
or another saved one in range, as it goes to sleep, as for any
[plugin that acts while you read](#11-plugins), so going to sleep takes a few seconds longer. Saving fetches each picture once straight away. If a picture's server sends the
reader on to another site, the page asks whether to allow that site; that permission belongs to the
picture's slot and is dropped when the slot changes to a source on another site. A picture plugin you
switch off on the Plugins page stays off when you save again here: the reader does not fetch that
picture until you switch it on there. A source drawn at the picture's
size (the random photo, the month calendar, an address of your own with `{width}` or `{height}`) is set
up only while its row fits on this reader: otherwise the preview and the save say so, and it gets no
plugin until you save again with the row in place. When you remove a picture from the
web from the layout, saving removes its plugin as well.

**A note and a QR code never change.** Your browser asks the service for them once when you save (a
note from placehold.co, a QR code from goqr.me) and puts the picture on the card; the reader never asks
a service for them. Whatever you type for one goes to that service, so never put a password in a note
or a QR code.

Pictures from the web are kept in `/home/web` on the card.

### Going back

The Custom layout stays saved when you switch to another one. To return to a ready-made layout, choose
it under **Settings → Display → Home screen → Layout** on the reader, or on the [Settings](#6-settings)
page. If the layout saved on the reader cannot be read, the page says so: Home shows the Reader layout
until you save a new one here.

The layout is the file `/.crosspoint/home.json`, which you can also write by hand:
[Lyra Tiles' Home layout file](home-layout.md).

## 8. Font Manager

Fonts for reading live on the SD card. The menu on the left switches between five parts: the fonts on
the reader, three ways to add one, and the language packs, which are no fonts and have a group of
their own.

**Installed fonts** lists the font families on the card, with their sizes (a TrueType or OpenType
family shows "all sizes"), and deletes the ones you no longer use. If the card holds many families and has no room for
the reader's list of them, the count ends in "+" and a line below the list says so.

**Download fonts** lists the reading fonts in the online catalog. **Download** installs one, **Update**
appears when a newer version is available (the number beside the menu entry counts them), and
**Download all updates** fetches every missing family and every update, except the families for one
script you have not installed (CJK, Indic, Arabic, Hebrew and Myanmar, each sans serif and serif):
install your language's with its own **Download**. The reader checks the card has room first.
A family too large for the reader's font area is installed but not listed, and the page says so. The
reader downloads the files itself, so it must be online.

![Downloading fonts](images/web/fonts-download.png)

**Upload a font** is the way to add a TrueType or OpenType font of your own (`.ttf`, `.otf`): the
files go onto the card as they are, into the family's folder in `/.crosspoint/fonts/`, and the reader
draws them at every size, like the catalog's TrueType families. A `.woff` file is unpacked in your
browser first (WOFF2 is not). It works without internet, so also in hotspot mode:

![Uploading a font](images/web/fonts-upload.png)

1. Choose the family's files: up to four, for regular, bold, italic and bold italic. Each file's
   style is read from the font itself. Without a bold or italic file the reader draws bold text
   emboldened and italic text slanted. A variable font (one file for every weight) is drawn in its
   default style.
2. Check the **Family name** (letters, digits, `-` and `_`) and click **Upload**. Each style goes
   onto the card as `<family>-Regular.ttf`, `<family>-Bold.ttf` and so on, so uploading a style again
   replaces it.
3. Choose the font on the reader as your reading font, or as your
   [Backup Font](user-guide/languages-and-fonts.md#backup-font-characters-your-font-lacks) for the characters your
   reading font lacks.

The reader checks every file before it goes in: one it cannot draw (a variable CFF2 font, or one
without a Unicode character map) is refused, and so is a font collection (`.ttc`). A family that is
too large for the reader's font area is uploaded but not listed, and the page says so. When the
reader already has a family of that name, the page asks first and adds the files to it; a family
of `.cpfont` files cannot take TrueType files, nor the other way round, so choose another name or
delete that family first. **Upload a font** also takes `.cpfont` files you already have.

**Convert a font** makes `.cpfont` files at the sizes you choose from your own TrueType or OpenType
files (`.ttf`, `.otf`, `.woff`), in your browser, without internet:

![Converting a font](images/web/fonts-convert.png)

1. Choose the family's files: up to four, for regular, bold, italic and bold italic. Each file's
   style is read from the font itself; a regular one is needed. Variable fonts (one file for every
   weight) cannot be converted; use the family's separate files.
2. Check the **Family name** (letters, digits, `-` and `_`, up to 31 characters), the **Characters**
   to include (**Latin, Cyrillic and Greek** or **Latin and Cyrillic** — for CJK, Arabic, Hebrew,
   Indic, or Myanmar fonts, use **Upload a font** with `.ttf`/`.otf` instead), and the **Sizes**
   (checkboxes from 8 to 20 pt; 10–18 pt checked by default).
3. Click **Convert and install** (replaces matching `.cpfont` files in an existing `.cpfont` family of
   the same name without prompting). Then choose the font on the reader as your reading font.

The conversion is the same one the catalog's `.cpfont` fonts are made with, so a converted font looks
just as good. **The fonts of an EPUB** takes the fonts a book embeds instead: choose the book from
your computer (or use **Convert its fonts** in the File Manager's Details), pick a family when the
EPUB embeds several, and convert. IDPF and Adobe font obfuscation are decoded automatically; fonts
protected with content DRM, variable fonts, and WOFF2 fonts are skipped. A font that came with a book
is licensed with that book: convert it for reading on your own reader only.

**Language packs**, under **Languages** in the menu, lists what the reader needs for a language besides
a font of its script, in three groups. English needs none of them. Listing, downloading, updating, and
deleting packs require the reader to be online (not hotspot mode).

![Language packs](images/web/fonts-packs.png)

- **Interface languages**: the menus and messages in one language, one pack each (see
  [Language packs](user-guide/languages-and-fonts.md#language-hyphenation-font--interface-packs)). Install the language you set in Settings; the
  reader uses it from its next start.
- **Book titles in Chinese, Japanese and Korean**: the interface packs (ChineseUI, ChineseTradUI,
  JapaneseUI, KoreanUI) that draw such titles in the menus. They are not reading fonts: for a book,
  download a font of its script under **Download fonts**.
- **Hyphenation**: one pack per language; every language but English hyphenates with its pack (see
  [Hyphenation packs](user-guide/languages-and-fonts.md#hyphenation-packs)). **Download** installs one into the reader's
  `/.crosspoint/hyphenation/` folder, and on the X3 and X4 copies it into the reader's flash as well.

**Download** installs a pack, and the number beside **Language packs** in the menu counts the packs with
an update. **Update all packs** updates the packs you have, but fetches no missing one: install the
languages you need from their rows. **Delete** removes an installed pack, as the Font Manager on the reader
does; it first says what that changes. Without the interface language's own pack the menus are English from
the reader's next start; without a hyphenation pack its language's books are no longer hyphenated; without a
title pack, CJK book titles outside a book show boxes for the characters the menu fonts lack.

## 9. Dictionaries

The reader looks words up in StarDict dictionaries in the card's `/dictionaries` folder (or hidden
`/.dictionaries`, which appears on this page once **Show Hidden Files** is enabled in Settings →
System). This page installs, checks and removes them:

![The Dictionaries page](images/web/dictionary.png)

To install one, choose the archive you downloaded (`.zip`, `.tar.gz`, `.tgz`, `.tar.bz2`, `.tbz2`,
`.tbz` or `.tar`), or the dictionary's own files (`.ifo`, `.idx`/`.idx.gz`, `.dict`/`.dict.dz`/`.dict.gz`,
and optionally `.syn`/`.syn.gz`), or drop them on the page. Your browser unpacks what the reader can't
read compressed, checks the files, and shows a review panel before uploading:

- edit the destination folder name under `/dictionaries/` (normalized to ASCII, up to 127 bytes);
- tick which dictionaries to install when an archive holds several (each goes into its own folder);
- choose whether to **Unpack `.dict.dz` to `.dict`** (checked by default, showing compressed vs.
  unpacked sizes);
- confirm before replacing an existing folder of the same name.

Each installed dictionary is marked **Ready**, **Works** (usable, with a note on what would make it
better) or **Not usable** (with the reason), and **Remove** deletes its folder (note: if a folder
contains hidden files while **Show Hidden Files** is off, enable it or remove the folder on a computer).
Choose the active dictionary on the reader under **Settings → Reader → Dictionary**. See
[Dictionary](./dictionary.md) for full details and where to find dictionaries.

## 10. Reading Stats

![Reading Stats](images/web/stats.png)

The same numbers as the Reading Stats screens on the reader: your total reading time, sessions,
streaks, finished books, pages/min and pages read, a chart of the last 30 days (when clock/daily data
is present; tap, click or point at a day's bar to see its date and time under the chart), **Time per
day** with every day you read on, the latest first, under the total of each month, and a sortable table of the books you have read — click **Title**, **Time**, **Progress**,
**To finish**, or **Last read** to sort ascending or descending. Click any book row to expand its
details (author, average session, pages/min, first/last read, finish count, estimated time left, and a
per-book 30-day sparkline), where **Remove from stats** takes it out of the totals while leaving the
book file itself untouched on the card.

**Download backup** saves your whole history as `reading-stats.json`. Keep it before you go back to an
older firmware.

## 11. Plugins

Plugins add tools to the File Manager and Settings pages, or **catalogs you open directly on the
Plugins page**. They run in your browser, not on the reader; some also have the reader send their
requests (see below).

![The Plugins page](images/web/plugins.png)

- **Installed plugins** lists what is on the card. **Open catalog** (shown on enabled plugins with a
  `device.json` catalog) opens an inline catalog view right on the Plugins page with search,
  pagination, XML/WebDAV folder browsing, direct-to-SD downloads, and OAuth device-code sign-in.
  **Switch off** keeps a plugin while stopping pages from loading it, hiding **Open catalog**, and
  pausing its reader/sleep events; **Switch on** re-enables it; **Remove** deletes it.
- **Available plugins** is the catalog of this project's plugins. Your browser reads it from GitHub,
  so it needs internet (in hotspot mode, use a file instead). Click **Install** (or **Update**) on one.
  **CrossPoint community** shows the plugins written for CrossPoint instead, from its Plugin Hub, each
  marked **runs here**, **partly runs here** (with what does not) or **does not run here**. Witch
  Reader has not checked them.
- **Install from a file** takes a plugin as a `.zip` file.

Each plugin says which page it adds itself to (or that it adds a catalog you open here) and which
internet sites it may reach through the reader (**Reaches**: those its manifest lists, and those
written out in the addresses its reading and sleep events use).
When the reader refused a site such a plugin wanted to send to (one its settings name, say), the plugin shows
"Wants to reach" that site: **Allow** lets it, and the site joins those **Approved by you**, where **Take back**
withdraws it again; **Dismiss** drops the question, and the reader does not ask about that site again.
Only install plugins you trust: a plugin can read, change and delete anything on the card that this web interface
can. For writing your own, see [SD-card web plugins](./sd-plugins.md).

**Plugins that act while you read.** Some community plugins have the reader send something when you read or put it
to sleep: **KOSync Auto-push** sends your reading progress to a KOSync server, **Month Wallpaper** fetches a new sleep
picture. The reader sends only to the sites such a plugin may reach: those it lists (**Reaches**) and those you
approved when its card asked. It keeps what they want to send on the card and sends it whenever it joins Wi-Fi; at
sleep it joins your last network, or another saved one in range, for it (not under 20 % battery), so going to sleep takes a few seconds longer. On the
X3 and X4 it shows the sleep screen first and restarts twice while it sends. Such a plugin's settings (a server, an
account) are made on its card in the web interface. See [Events](./sd-plugins.md#events-the-reader-sends-a-plugins-requests).

**Books with Adobe DRM** (library loans and shops' "Adobe DRM" titles) come in through the community
plugin **Protected Content** (currently marked **partly runs here**): it adds itself to the File
Manager, signs in with your Adobe ID, turns the `.acsm` file the library or shop gives you into the
book, and stores the book's key on the reader. The reader does the plugin's cryptography for it, since
the browser cannot on this page. Note that while the web page runs up to account sign-in, activating
the reader and fetching loans have so far only been tested against a mock Adobe service, not yet with
a real account. See [Protected books](user-guide/reading.md#protected-books) for what the reader then
does.

## 12. System Info and Diagnostics

**System Info** shows the firmware version, the model, display resolution, chip/CPU, flash, MAC
address, network and IP address, uptime, battery, memory, a link to **Diagnostics**, and (after **Load
SD info**, which takes a moment on a large card) the card's **used / total** space.

![System Info](images/web/systeminfo.png)

**Diagnostics** is for bug reports (also viewable on the reader under **Settings → System → Boot
Diagnostics**). It shows the board profile, panel controller and probe, Wi-Fi signal (RSSI), how the
reader last went to sleep and started up, **Boot phases** and wake-gate timings, aborted boots, light
sleep stats, and the **Sleep and boot history** in plain words. **Download report** saves all of it,
with the firmware version and device status, as one JSON file (`diagnostics-<version>-<timestamp>.json`)
to attach to an issue. The report leaves out the IP and MAC address and holds no passwords.

![Diagnostics](images/web/diagnostics.png)

## 13. Other ways to reach the card

- **WebDAV.** While File Transfer runs, the card is also served over WebDAV at the same address, so
  you can connect to `http://<reader address>/` as a network drive in Windows Explorer, macOS Finder or
  a Linux file manager, and copy files without the web page. Folders must be empty to be deleted, and
  dot-prefixed files and folders are completely hidden and inaccessible over WebDAV (even when **Show
  Hidden Files** is on).
- **Calibre.** Calibre's "Connect to device" works through **Calibre Wireless** on the File Transfer
  screen.
- **Scripts.** Every page uses a small HTTP API that `curl` or a script can use too; see
  [Webserver Endpoints](./webserver-endpoints.md).

## 14. Leaving File Transfer

Press **Back** on the reader (the default; can be amended individually under **Settings → Controls → Button Actions** — or tap **Exit** on a touch screen). The web server stops and Wi-Fi is switched off to save battery. On the **X3** and **X4**, the reader restarts quietly into the Home screen to reclaim Wi-Fi memory; on the ESP32-S3 boards (**X4 Pro**, **X4 Classic**, **LilyGo T5 S3**, **Murphy M3**, **BOOX Picco**, **EEGO Reader A4**), it returns straight to the Home screen without restarting unless internal heap is below minimums. Books you uploaded
are in the Library's **Books** tab straight away; **New** and **Authors** pick them up the next time
you open those tabs.

**Back** also works in the middle of an upload from the File Manager or the Font Manager: the upload
is cancelled and the part that arrived is deleted, so send that file again later. A file being copied
over WebDAV finishes arriving first.

## 15. Troubleshooting

**The page does not open.**
- Check that your computer or phone is on the same network as the reader (in hotspot mode, joined
  to **CrossPoint-Reader**; some phones drop a network without internet: allow it to stay connected).
- Type the address with `http://`, not `https://`. If `crosspoint.local` does not work (common on
  Android and on some Windows setups), use the IP address the reader shows.
- Guest or office networks often keep devices from seeing each other. Use your home network, or the
  hotspot.

**The setup page keeps coming back.** After every firmware update that changed the pages, the setup
runs once more; this is normal. In hotspot mode it can't download: use the `web-….bin` file from the
release page (see [The first visit](#3-the-first-visit-setup)). If it fails on your Wi-Fi network,
the download from GitHub did not work: **Try the download again**, or use the file.

**An upload fails.** Check the card's used/total space (**System Info → Load SD info**). Uploads are
faster and more reliable with a strong Wi-Fi signal; the reader's screen shows it. A failed file can
be sent again with **Retry** (or **Retry All Failed Uploads**).

**Something that needs the internet does not work:**
- **Reader must be online** (not hotspot mode): **Download fonts**, **Language packs** (listing,
  downloading, updating, and deleting), **Home Screen** recurring web pictures, **`Open catalog` /
  plugin relays**, **Goodreads** cover search and download, and **Google Books** cover download.
- **Browser must be online:** **Available plugins** / **CrossPoint community** catalogs, **Open
  Library** cover search and download, **Google Books** search, and **Home Screen** Note / QR code
  generation.
- **Works completely offline (including hotspot mode):** file uploads/downloads, EPUB optimization,
  manual metadata editing, **Upload a font**, **Convert a font**, **Dictionaries**, **Reading Stats**,
  **Settings**, and **Diagnostics**.

**The reader seems slow or restarts while the web interface is open.** It has far less memory than a
computer. Avoid having the web interface open in several browser tabs at once, and wait for one large
job (an upload, a font install) to finish before starting the next.

## 16. Security

- The web interface has **no password**: anyone on the same network can read, add and delete files and
  change settings while File Transfer runs. Use it on networks you trust.
- **The reader's hotspot has no password either.** Anyone within Wi-Fi range can join it and do the
  same, so it is not the safer choice. Use it where nobody else is around, and leave File Transfer as
  soon as you are done.
- It runs only while File Transfer is open on the reader, and stops when you leave.
- Pages are served over plain HTTP (port 80); fast uploads use port 81.
- The files that hold your saved Wi-Fi, OPDS, KOReader and LCP credentials can't be downloaded or overwritten
  through the File Manager or WebDAV. The Settings page never shows a saved password: you can replace
  it with a new one or clear it, but you can't read it or correct it in place.
- A saved password goes only where it was saved for. An OPDS catalog's login is sent to the catalog's
  own server only, not to another host its feed links to (a mirror, say). An edit that renames a Wi-Fi
  network, or points a catalog or the KOReader sync server at another server, drops the stored
  password, so nobody on the network can redirect it to a server of their own.
- The reader joins 2.4 GHz Wi-Fi networks only.

---

Related: [User Guide](../USER_GUIDE.md) · [Webserver Endpoints](./webserver-endpoints.md) ·
[Dictionary](./dictionary.md) · [SD-card web plugins](./sd-plugins.md) ·
[Troubleshooting](./troubleshooting.md)
