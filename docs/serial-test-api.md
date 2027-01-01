# Serial Test API

The firmware can be driven and observed over its USB serial port. A host (a person at a terminal,
a script, or an AI agent) sends one text line per command and gets one reply line back: press a
button, open a screen or a book at a given page, read or change a setting, look a word up in the
dictionary, wait until the device has finished drawing and building, ask what is on screen, take a
screenshot or the reader's page as text, copy files to and from the card. This page explains what
the commands do, how to use them, and how to add one.

- [Why it exists](#why-it-exists)
- [Which builds have it](#which-builds-have-it)
- [Connecting](#connecting)
  - [Over the network](#over-the-network)
- [How a command works](#how-a-command-works)
- [Command reference](#command-reference)
  - [Buttons: `BTN`](#buttons-btn)
  - [Screens: `ACT`](#screens-act)
  - [What is on screen: `STATE`](#what-is-on-screen-state)
  - [Screenshots: `SCREENSHOT`](#screenshots-screenshot)
  - [The page as text: `PAGE`](#the-page-as-text-page)
  - [Waiting: `IDLE`](#waiting-idle)
  - [Events: `EVENTS`](#events-events)
  - [Settings: `GET` and `SET`](#settings-get-and-set)
  - [Dictionary: `ACT:DICT`](#dictionary-actdict)
  - [Touch: `TOUCH` and `SWIPE`](#touch-touch-and-swipe)
  - [CrossPoint's bench commands: `KEY`, `TAP` and `LIGHT`](#crosspoints-bench-commands-key-tap-and-light)
  - [Logging: `LOG`](#logging-log)
  - [Power: `SLEEP` and `REBOOT`](#power-sleep-and-reboot)
  - [CPU clock: `CPU`](#cpu-clock-cpu)
  - [Idle light sleep: `LSLEEP`](#idle-light-sleep-lsleep)
  - [Panel waveform lab: `LAB`](#panel-waveform-lab-lab)
  - [Motion sensor: `IMU`](#motion-sensor-imu)
  - [Bluetooth LE radio: `BLE`](#bluetooth-le-radio-ble)
  - [A standing lend: `LEND`](#a-standing-lend-lend)
  - [Card errors: `CARDFAULT`](#card-errors-cardfault)
  - [Low battery: `BATTSIM`](#low-battery-battsim)
  - [Heap ballast: `HEAP`](#heap-ballast-heap)
  - [TrueType fonts: `TTF`](#truetype-fonts-ttf)
  - [Files on the card: `FS`](#files-on-the-card-fs)
  - [The web bundle: `WEB`](#the-web-bundle-web)
  - [Other: `BOOTLOG`, `VERSION`, `HELP`](#other-bootlog-version-help)
- [The USB Transfer screen](#the-usb-transfer-screen)
- [Safety notes](#safety-notes)
- [A worked session with tools/devctl.py](#a-worked-session-with-toolsdevctlpy)
- [Adding a command](#adding-a-command)

## Why it exists

E-reader bugs live on the device: a page that renders wrong, a popup that never goes away, a
setting that does not stick, a screen that hangs after a particular sequence of presses. Checking a
fix used to mean a person pressing buttons and looking at the screen. With these commands that can
be a script:

- **Automated device tests.** Open a book, turn pages, check the chapter and page in the status
  bar, compare a screenshot.
- **Regression checks after a merge.** Run the same script against the new build and see whether
  anything changed: screens reached, settings round-tripped, heap left after a chapter build.
- **Reproducing a bug report.** Replay the exact presses from a report, with the serial log
  captured alongside, until the bug shows up.
- **AI-driven testing.** An agent can navigate the device closed-loop: take a screenshot, decide,
  press, check `STATE`, repeat. Everything replies in plain lines that are easy to parse.

The commands go through the same routes the UI uses. A press goes in where a real key press
enters the firmware (release builds: a step later, see [Buttons](#buttons-btn)), so the user's button mapping and long/double-press handling apply; a screen is
opened with the same navigation call the menus use; a setting is changed by the same code as the
web settings page. A test therefore exercises the real code paths, not a back door.

## Which builds have it

The development builds (`pio run -e default`, `-e x4pro`, `-e lilygo_t5s3`, `-e murphy`, `-e picco`,
`-e picco_stock`, `-e x4c`, `-e eego_a4`, and the experimental `-e sticky`) are compiled with `-DSERIAL_TEST_API=1` and have everything on this page. The release builds
(`gh_release`, `gh_release_rc` and the other boards' twins) and `slim` leave the flag off and
keep only these:

| Command | In a release build |
| --- | --- |
| `BTN` | the six front and side keys, `:LONG`; the same key again only after 300 ms |
| `ACT` | `HOME`, `READER:<path>`, `SETTINGS`, `BOOKMARKS`, `FILES`, `LIBRARY`, `USB_TRANSFER` |
| `STATE` | screen, stack, the reader's book, spine and page, and the reader bars' focus |
| `WEB` | all of it ([The web bundle](#the-web-bundle-web)) |
| `SCREENSHOT`, `BOOTLOG`, `VERSION`, `HELP` | all of it |

The USB Transfer screen answers them too, and its file-transfer protocol is the same in every
build. `ACT:USB_TRANSFER` and `WEB` are there for the web flasher (`flasher/`), which writes the
web bundle to the card after a flash and installs it, so a fresh install needs no Wi-Fi for its
pages. Anything else gets `CMD_ERROR:unknown command`, and `CMD:HELP` lists what the build in hand
has.

The full set costs about 19.4 KB of flash and 280 B of RAM on the X4 build: `PAGE` and the file
commands brought 9 KB of the flash and no RAM, since their 2 KB scratch comes from the heap for the
length of a command (the basic commands are about 3 KB more than before this API). A new command
belongs inside `#if SERIAL_TEST_API`, and should hold no static buffer: `.bss` lowers every heap
figure a development build reports.

## Connecting

Most supported boards have a native USB serial port on the chip itself (see [debugging.md](debugging.md)):
`/dev/ttyACM0` on Linux, `/dev/tty.usbmodem*` on macOS, `COMx` on Windows. Use 115200 baud (the
link is USB, so the number is not critical) and leave DTR/RTS as the serial library opens them.
The exception is the experimental Seeed reTerminal Sticky (`sticky_board`), whose USB-C port routes
through a WCH UART bridge on UART0 rather than the S3's native USB — the native-USB Serial Test API
does not apply there and hears nothing on that board.

Things to know about the port:

- **Write something after opening it.** On the ESP32-C3 boards (X3, X4) the device holds back its
  output until the host has written to the port. Send a blank line (`\r\n`) right after opening;
  the firmware ignores it.
- **Opening the port does not reset the device** with the default DTR/RTS lines.
  `tools/serial_transfer.py` deasserts them, and that *does* reset an ESP32-C3 (see
  [The USB Transfer screen](#the-usb-transfer-screen)).
- **Closing it can.** On Windows a plain close drops DTR before RTS, and an ESP32-C3 takes RTS high
  with DTR low as a reset request: it restarts to Home (`resetReason=11` in the boot log). Set RTS
  low, then DTR low, then close, as `tools/devctl.py` does.
- **The port goes away when the cable is pulled or the device goes into deep sleep.** Only then
  does a long-running host have to close and reopen it; `tools/devctl.py` does this by itself, and
  drops what it had read from the old port. A command whose write fails that way may or may not
  have reached the device, so do not send it again blindly: `devctl.py` fails that step with
  `DELIVERY UNCERTAIN: CMD:<text> (port reopened, not resent)` and goes on with the next one on the
  reopened port. A reset does not take the port away on the ESP32-C3 boards (X3, X4): their USB
  serial port stays up through a restart (`CMD:REBOOT`) and through a reset from the host (RTS), so
  a reply outstanding when the device resets never comes, and `devctl.py` stops the run with
  `LINK UNSYNCED`.
- **One program at a time.** Close your monitor before running a script, and never hold the port
  while flashing.
- **Log lines share the wire.** The device keeps printing its log (`[1234] [INF] [ERS] ...`) between
  replies. A host must pick out the reply by its prefix and skip everything else. Each reply line
  goes out in one write, so a log line lands inside it only when the host lags far enough behind
  for that write to come back short. A line left unfinished (a log line the USB link cut short, or a
  reply the device gave up on after 2 s without the host reading, 50 ms for an `EVT:` line) is
  followed by a line break before the next reply, so that reply starts a fresh line. Log lines may
  still sit between replies.

### Over the network

Some X4s are sold with a locked chip whose USB port gives no serial link at all. For those there is a development build
that takes the same commands over Wi-Fi: `pio run -e default_netapi` (X4 and X3, `src/NetworkTestPort.h`). No other
build has the code. It also keeps its log on the card ([testing-debugging.md](contributing/testing-debugging.md)).

Setting it up:

1. Make a key of 16 to 64 printable characters and keep it on the computer:
   `mkdir -p ~/.config/witch-reader && openssl rand -hex 24 > ~/.config/witch-reader/net-test.key`, then
   `chmod 600` the file.
2. Put a copy on the reader's card as `/net-test.key`. The next boot moves it into the chip's own storage and deletes
   the file. Without a key the port never opens.
3. The reader joins the Wi-Fi network it used last. The card log says at which address
   (`[NETTEST] Joined after ... listening on 192.168.0.42:8135`); the router knows it too.
4. `tools/devctl.py --port tcp:192.168.0.42 state`. All steps work as over USB, `shot:`, `put:` and `get:` included.
   `--key <file>` names another key file.

To close the port for good, put a `/net-test.key` with the single word `off` on the card and restart. Do that before
another build goes on the reader, which would leave the key where it is.

The login proves that both sides have the key, without sending it. What follows is not encrypted, and it includes the
log and any file copied, so use it in a network you trust.

What is different from USB on an X4 or X3:

- **Wi-Fi takes about 60 KB of heap.** The second framebuffer is given up for it as long as the port is there. Pages
  come without anti-aliasing and refresh as in a build that is short of memory. Do not judge ghosting, refresh or
  memory figures from such a session.
- **The port goes away while a chapter is laid out,** which needs that memory. The reader leaves Wi-Fi, lays the
  chapter out, draws the page and joins again. That took 8 to 12 s for each of six chapters on the X3 (2026-12-30). A
  chapter that is on the card already does not need it. `devctl.py` follows by itself; give `idle` time enough (`idle:60000`), as its
  timeout runs on meanwhile. The log of that stretch is in the card log only.
- **A restart ends the connection.** `devctl.py` connects again. A Wi-Fi screen (File Transfer, a sync) has the radio
  to itself, and the port is back after it.
- **One host at a time.** The last one to log in has the port.

For a host of your own: the reader greets with `NET_HELLO:1 <nonce>`, and the host answers `AUTH:<hex>`, the
HMAC-SHA256 of the nonce under the key, within 5 s. `AUTH_OK` or `AUTH_ERROR` follows, and then the stream is the one
of the USB port. Before it leaves for a chapter the reader says `NET_ASIDE:1` when a `CMD:IDLE` is running, which it
answers after the next login, or else `NET_ASIDE:0`. A command that has no answer by then was not taken: send it again.

## How a command works

A command is one line starting with `CMD:`, ended by LF, CR or CRLF, at most 1 KB long (127
bytes on the USB Transfer screen):

```
CMD:BTN:RIGHT
```

Anything that does not start with `CMD:` is ignored, so a stray key in a terminal does no harm.
The firmware reads one command per pass of its main loop (a pass takes about 10 ms when idle) and
answers with one line that starts with a fixed prefix for that command: `BTN_OK`, `STATE:...`,
`SET_ERROR:...`. Errors end in `_ERROR:<reason>` (CrossPoint's [bench
commands](#crosspoints-bench-commands-key-tap-and-light) answer a bare `_ERR`); an unknown command gets
`CMD_ERROR:unknown command <text>`. The replies that are not a single line are `CMD:GET:*` (one
line per setting, then `GET_END:<count>`), `CMD:FS:LS` (one line per entry, then `FS_END`),
`CMD:PAGE` (one line per element and word, then `PAGE_END`), and the three that carry bytes:
`CMD:SCREENSHOT` (binary data between two lines) and the two exchanges `CMD:FS:PUT` and
`CMD:FS:GET` (the file goes in pieces, each acknowledged by the side that takes it).

A reply means the command was **accepted**, not that its effect is finished: after `BTN_OK` the
press is queued and the screen has not been redrawn yet. The device reads the next command once the
press has reached the screen's code, so commands sent back to back keep their order. Use [`CMD:IDLE`](#waiting-idle) to wait for
the effect before you look at the screen.

A command counts as user activity, as a key press does: it restarts the auto-sleep countdown and
keeps the CPU at its full clock, and so does a pending `IDLE` or a press or screen switch still on
its way to the panel, so a session driven only over USB needs no keep-alive presses.

Values that contain spaces are written in double quotes, with `"` and `\` escaped by a backslash,
for example `book="/test/The Anarchy - Dalrymple, William.epub"`. Split such a line on spaces that
are outside quotes.

## Command reference

### Buttons: `BTN`

```
CMD:BTN:<BACK|CONFIRM|LEFT|RIGHT|UP|DOWN|POWER>[:LONG|:DOUBLE|:<ms>]
```

Reply: `BTN_OK`, or `BTN_ERROR:unknown button <name>` / `BTN_ERROR:bad press <text>` /
`BTN_ERROR:busy`.

- The names are the **physical keys**. The user's front-button remapping and the configured
  short/double/long actions apply as they would for a finger (on this X4, `POWER` is bound to the
  dictionary; check `CMD:GET:btnShortPower` first).
- Every press is **a key held down**: 60 ms for a plain `BTN`, 1.1 s for `:LONG`, two times 60 ms for
  `:DOUBLE`, and `:<ms>` (1 to 10000) for as long as it says. It goes in where the board's buttons are
  read, beside the board's own button hook and before the debounce, on every board, so `isPressed()`,
  the release and the held time are a real key's. The input sampler plays it on its own task, so the
  key comes up on time also while the main loop is busy.
- `:LONG` fires mid-hold, at 1 s, as it does for a finger. `POWER:LONG` puts the device to sleep, and so
  does any hold of `POWER` past the power-key duration (see
  [Power](#power-sleep-and-reboot) before you use it).
- `:DOUBLE` falls inside the 300 ms double-press window. A key with no
  double action reads it as two short presses, as it would from a finger.
- **The next command waits** until a plain press, `:LONG` or `:DOUBLE` has been played and taken in.
  The reply comes at once, so the wait shows in the reply to the command after it.
- `:<ms>` does not hold the next command back, so you can ask for `STATE` while the key is down. These
  presses queue (four at most) and play one after the other, each starting once the last release has
  gone through. While one plays, any other press answers `BTN_ERROR:busy`, so wait with `CMD:IDLE` (its
  timeout longer than the hold).
- A real key pressed meanwhile keeps its own press and release; the same key merges with the played
  one into one press, and a press of a key that is still down waits for it to come up, so it
  gets a press of its own.
- A press fails when the input layer does not take it or its release in within a
  second (a finger still on the key keeps the release out), or when its key is
  still down that long after the press is due. A failed press is counted in `STATE`'s `btn_dropped`,
  and the next `IDLE` answers `IDLE_ERROR:press dropped`.
- **Release builds** have no `POWER`, `:DOUBLE` or `:<ms>`. There a press and its release are handed over at once,
  above the debounce, and `:LONG` is dated back 1.5 s: code that checks whether a key is still down never sees it.
  Within 300 ms of a press, another one of the same key answers `BTN_ERROR:busy` and is not made, because the two
  would count as a double press. Send it again after that; the other keys are free meanwhile.

```
> CMD:BTN:DOWN
< BTN_OK
> CMD:BTN:CONFIRM:LONG
< BTN_OK
> CMD:BTN:DOWN:1500
< BTN_OK
```

### Screens: `ACT`

```
CMD:ACT:HOME
CMD:ACT:READER:<path>                     open a book where it was left
CMD:ACT:READER:<path>@<spine>:<page>      open it at a spine item and page (1-based, as STATE shows)
CMD:ACT:READER:<path>@<percent>%          open it at a share of the book (0-100)
CMD:ACT:READER:COLD:<path>[@...]          remove its laid-out chapters first, then open it as above
CMD:ACT:READER:FIRST:<path>[@...]         remove all but the reading state from its cache first
CMD:ACT:SETTINGS[:<DISPLAY|READER|CONTROLS|SYSTEM|0-3>]
CMD:ACT:BOOKMARKS
CMD:ACT:FILES:<folder>                    the library's file browser in that folder
CMD:ACT:LIBRARY[:<BOOKS|RECENT|NEW|AUTHORS>]
CMD:ACT:FILE_TRANSFER                     the File Transfer picker (no Wi-Fi until a mode is chosen)
CMD:ACT:USB_TRANSFER                      the USB Transfer screen
CMD:ACT:DICT:<word>                       see Dictionary below
```

Reply: `ACT_OK`, or `ACT_ERROR:<reason>` (`no such file <path>`, `bad position <text>`,
`unknown activity <name>`, `unknown settings tab <name>`, `unknown library tab <name>`).

- Paths are paths on the SD card (`/test/book.epub`). A file name may itself contain `@`: only the
  text after the last `@` is read as a position, and only when it has one of the two forms. A book
  under `/test/` stays out of the recent books and the reading stats (see
  [Safety notes](#safety-notes)).
- Positions are for EPUB, TXT and Markdown books, and need the full API (so do `DICT`, `FILE_TRANSFER` and the
  settings tab; `USB_TRANSFER` is in every build). `@<spine>:<page>` counts from 1, exactly as `STATE` reports
  `spine=` and `page=`: `@20:12` opens the 12th page of the 20th spine item and `STATE` then says
  `spine=20/.. page=12/..`. That is the page within the spine item; the status bar counts pages in
  the whole TOC chapter (`chapter_page=` in `STATE`), which is a larger number when the chapter
  started in an earlier spine item. `@<spine>:<page>` uses the hand-off the bookmark list uses, so
  it also saves that position as the book's progress. `@<percent>%` lands where the reader's own
  "go to percent" lands.
- `READER:COLD:` and `READER:FIRST:` are for timing or testing what an open builds. Both keep the reading
  position, bookmarks and per-book settings. The files go before the reply, so time the open from `ACT_OK`.

  | Form | Removed first | The open then |
  | --- | --- | --- |
  | `COLD:` | the laid-out chapters (`spines/` in the book's cache folder) | lays the chapter out; index, stylesheets and images are still there |
  | `FIRST:` | all that is derived from the book, its covers too (`BookCache::clear`, as **Clear cache** in the reader menu but for the covers) | does what the first open of a book does, bar its reading state; fonts already installed in flash stay |

  EPUB, TXT and Markdown books and the full API only. Errors: `ACT_ERROR:COLD and FIRST are for EPUB, TXT and Markdown books`, `ACT_ERROR:a book is
  open, leave it first` (`ACT:HOME`), `ACT_ERROR:busy, wait with IDLE first: <reason>`, `ACT_ERROR:could not clear
  the cache of <path>`.
- The new screen opens on the next loop pass; wait with `CMD:IDLE` before you look at it. Opening a
  book at a chapter that is not laid out yet shows its page while the layout goes on, which can take
  seconds: `IDLE:...:SCREEN` answers once that page is complete, a full `CMD:IDLE` once the chapter
  is laid out (see [`IDLE`](#waiting-idle)).

```
> CMD:ACT:READER:/test/The Anarchy - Dalrymple, William.epub@20:5
< ACT_OK
> CMD:IDLE:60000:SCREEN
< IDLE:2458
> CMD:STATE
< STATE:activity=EpubReader stack="" book="/test/The Anarchy - Dalrymple, William.epub" spine=20/40 page=5/40 font=Serif font_pt=14 chapter="1. THE BRITISH" chapter_page=5/40 percent=1 heap=64616 maxblock=57332
```

### What is on screen: `STATE`

```
CMD:STATE
```

Reply: one line, `STATE:` followed by `key=value` pairs.

| Key | Where | Meaning |
| --- | --- | --- |
| `activity` | always | the screen on top (`Home`, `EpubReader`, `Settings`, `DictionaryWordSelect`, ...) |
| `stack` | always | the screens below it, bottom first, comma-separated (`""` when none) |
| `boot` | always | a random number drawn once per boot (eight hex digits): a new value means the device restarted since the last `STATE` or `VERSION`, which the port does not show on the ESP32-C3 boards |
| `orientation` | always | how the screen is held: `portrait`, `landscape_cw`, `portrait_inverted` or `landscape_ccw`; it says how to turn a [screenshot](#screenshots-screenshot) upright |
| `sel`, `label` | menus, lists and the dictionary's word screen | the highlighted row (0-based) and its text, or the word under the cursor; `sel=-1` when a tab bar has the focus |
| `spec`, `span`, `match` | the dictionary's word screen | what the search found for the word under the cursor: `unknown`, `found` or `missing`; how many words the found headword covers (more than 1 only on CJK text); the headword (the longest, on CJK text) |
| `popup`, `popup_ms` | when a popup is up | its text, and how long ago it was drawn |
| `book`, `spine`, `page` | EPUB reader, which reads TXT and Markdown too | the file, spine item `n/count`, page within that spine item `n/count`; both count from 1 |
| `profile` | EPUB reader | the reading profile the book is read with, `<id>:<name>`, in quotes where the name has a space; `0` without one |
| `font`, `font_pt` | EPUB reader | the font family and point size the book is set in |
| `chapter`, `chapter_page`, `percent` | EPUB reader | what the status bar shows: the TOC chapter title, the page within the whole chapter, which can span several spine items (`~` when the total is still an estimate), the book percentage |
| `flow`, `progression`, `input_progression` | EPUB reader, with a section open | how the section on screen runs and which way its pages turn: `horizontal` or `vertical-rl`; `ltr` or `rtl`; `input_progression` is the direction the buttons, taps and bar use, which equals `progression` once the section's first build pass or page has been drawn (while a cold section's "Indexing" popup is up, about 1 s, it still holds the previous section's direction, or `ltr` in a book just opened) |
| `bars`, `focus`, `tab`, `panel`, `row`, `starred` | EPUB reader, while the reader bars are open | `bars=live`; what has the key focus (`none`, `exit`, `star`, `tabs`, `prev`, `goto`, `next`, `layout`, `title`, `pull`, `push`, `list`, `light`); the tab it is on (`navigation`, `progress`, `text`, `layout`, `orientation`, `more`); the panel open above the tabs (`none`, `progress`, `text`, `layout`, `navigation`, `orientation`); with `focus=list`, the list row (0-based); `1` when the page on screen has a bookmark (`ReaderBarsController::appendDebugState`) |
| `target`, `own`, `scope`, `size`, `lines`, `margin`, `darkness`, `weight`, `words`, `letters`, `paragraphs`, `align`, `hyphens`, `bookstyle` | the reader bars' Text and Layout panels | the control with the focus (an index among the panel's own); what the sheet applies to, `scope=book`, `all` or `profile`, and `own=1` with `book`, else `0`; then the values the sheet shows in the settings' numbering: font size in points, the line-spacing step, the left and right margin in pixels, the text-darkness index, the Font Weight step, the Word Spacing and Character Spacing steps (from 0), extra paragraph spacing, the paragraph-alignment index, hyphenation and Book style (each `1`/`0`) |
| `btn_dropped` | when not 0 | presses (`BTN`, `KEY`) that failed: the press or its release was not taken in |
| `heap`, `minheap`, `maxblock` | always | free heap, the lowest it has been since boot, and the largest free block, in bytes. `heap` and `minheap` count internal RAM only (`ESP.getFreeHeap()`, `ESP.getMinFreeHeap()`); a dip between two `STATE`s shows in `minheap` alone; on a PSRAM board `maxblock` is a PSRAM block |
| `imaxblock` | PSRAM boards | the largest free block of internal RAM, the pool a Wi-Fi session narrows (`wifi_session::end()`) |

Everything but `activity`, `stack`, `boot`, `book`, `spine`, `page`, `profile` and the reader bars' `bars`, `focus`, `tab`, `panel`,
`row` and `starred` needs the full API. A popup counts as
on screen until the screen is redrawn (the dictionary's "Not found" is up for 1.5 s). Lists report the row of the list drawn last on the current screen. Screens that draw their
own lists without the shared list code (a few older pickers) report no `sel`.

```
STATE:activity=Settings stack="" boot=5f03c1d2 orientation=portrait sel=1 label=Zeichensatz heap=54396 maxblock=38900
STATE:activity=DictionaryWordSelect stack=EpubReader boot=5f03c1d2 orientation=portrait popup="Nicht gefunden" popup_ms=919 heap=55880 maxblock=51188
```

Labels and popups are in the device's UI language. Compare them with what the screen shows, not
with English text.

### Screenshots: `SCREENSHOT`

```
CMD:SCREENSHOT
```

Reply:

```
SCREENSHOT_START:<width>:<height>:<bytes>
<bytes of raw frame>
SCREENSHOT_END
```

or `SCREENSHOT_ERROR:busy` (the display stayed busy for 5 s, or, at once, an earlier `SCREENSHOT` is
still pending: one at a time, so each gets its reply), `SCREENSHOT_ERROR:framebuffer released` (the
Wi-Fi file server has the memory, on the X3 and X4), `SCREENSHOT_ERROR:transfer stalled` (the host stopped reading).
A screenshot to the card (POWER+DOWN, the reader menu) asked for while a `SCREENSHOT` is pending is
skipped, with a `[SCR]` log line.

The capture waits for the current render pass and copies the frame that is on the panel, not one
being drawn. In the reader, whose next page may already be drawn off-screen in the same memory, the
page on screen is drawn again, status bar included, for the capture. The frame is 1 bit per pixel, rows from top to bottom, 8 pixels per byte with the
leftmost pixel in the highest bit; a set bit is white. It is in the panel's **native** orientation
(800x480 on the X4, landscape), so rotate it to the orientation the screen is used in:

| Screen orientation | `STATE`'s `orientation` | PIL rotation |
| --- | --- | --- |
| Portrait (the default) | `portrait` | `rotate(-90, expand=True)` |
| Portrait, inverted | `portrait_inverted` | `rotate(90, expand=True)` |
| Landscape, clockwise | `landscape_cw` | `rotate(180)` |
| Landscape, counter-clockwise | `landscape_ccw` | none |

```python
from PIL import Image
image = Image.frombytes("1", (width, height), data).rotate(-90, expand=True)
image.save("screen.png")
```

`tools/devctl.py` and `scripts/debugging_monitor.py` decode the frame for you; `devctl.py` also asks `STATE` for the
orientation and turns the picture upright, unless `--rotate` says otherwise.
Replies, event lines and the frame are all written by the main loop, so they never cut into each
other.

### The page as text: `PAGE`

```
CMD:PAGE
```

The EPUB reader's page on screen as text: every element in the page's order, and every word of a
line as the page stores it, with where it is drawn. It is for checks a screenshot cannot make
reliably, such as the order of right-to-left words, a bidi control or zero-width mark in a word, or
which words are glued together.

Reply:

```
PAGE_START:spine=<n>/<count> page=<n>/<count> flow=<horizontal|vertical-rl> elements=<k>
PAGE_LINE:<i> x=<x> y=<y> words=<n> align=<left|right|center|justify> vertical=<0|1>
PAGE_W:<j> x=<x> w=<width> style=<n> glue=<0|1> text="<escaped>"
...                                   (one PAGE_W per word of the line, then the next element)
PAGE_IMAGE:<i> x=<x> y=<y> w=<w> h=<h>
PAGE_BOX:<i> x=<x> y=<y> w=<w> h=<h> edges=<w>/<s>,<w>/<s>,<w>/<s>,<w>/<s> shaded=<0|1>
PAGE_EL:<i> <table|hr>
PAGE_END:<k> starved=<n>
```

or `PAGE_ERROR:<reason>`.

- `spine` and `page` count from 1, as `STATE` reports them; `flow` is the section's, as `STATE`'s
  `flow`. `<i>` numbers the elements from 0, `<j>` the words of a line from 0.
- Coordinates are pixels where the page is drawn, in the frame it is drawn in: the screen as the
  device is held (origin top-left), or, on a `vertical-rl` page, the turned frame its columns are
  drawn in. A line's `x`/`y` is the origin its words are placed from. A word's `x` and `w` are its
  box as drawn, from `TextBlock::wordBox`: the same font, scale and position `TextBlock::render`
  uses. On a vertical line `w` is the word's run down its column.
- `style` holds the word's `EpdFontFamily::Style` bits: 1 bold, 2 italic, 4 underline,
  8 strikethrough, 16 superscript, 32 subscript, 64 small caps.
- `glue=1`: the word continues the one before it with no space between them (a word split into
  styled runs, punctuation attached to a word). It is the stored continues bit, so on word 0 it is
  whatever layout gave the line's first token.
- `align` is the alignment the line stores, its block's (`start`, `end`, `none` or `inherit` would
  show the value a block kept if one ever reached a laid-out line). So the last line of a justified
  paragraph says `justify` although it is drawn ragged, as justified text ends; its words' `x` show
  where they are. `vertical=1` marks a line of a vertical-rl page.
- A table is `PAGE_EL:<i> table` (its cells are not listed), a rule `PAGE_EL:<i> hr`.
- `PAGE_BOX` is the frame of a CSS box (borders and background) on this page, listed before the content it
  frames. `edges` are top, right, bottom and left, each `<width>/<style>` in pixels and `CssBorderStyle`
  (0 unset, 1 none, 2 solid, 3 double, 4 dotted, 5 dashed); a width of 0 draws no edge, as at a page
  break that cuts the box. `shaded=1`: the background is drawn as a light gray.
- `starved` counts the glyph lookups during the dump that the heap had no room for
  (`glyph_miss::starvedCount()`). Such a glyph is measured as missing, so with `starved` above 0
  some `w=` are not what the panel shows: free some heap and ask again before trusting the widths.

The text is written in double quotes:

- printable UTF-8 as it is, with `"` and `\` escaped by a backslash;
- the C0 controls, DEL, the C1 controls and the marks that take no room on the page, U+00AD,
  U+061C, U+200B to U+200F, U+2028 to U+202E, U+2060 to U+2069 and U+FEFF (the bidi controls among
  them), as `\u{XXXX}` (four upper-case hex digits);
- a byte that is not part of a valid UTF-8 sequence as `\x{XX}`.

So an RLM after a Hebrew word reads `text="שלום\u{200F}"`, and the line is plain UTF-8 whatever the
book holds.

Errors: `not in the reader` (another screen is on top, the reader's own menu included), `no page`
(no section loaded, or the page could not be read), `busy` (the section on screen is still being
built, or a page turn is on its way to the panel: wait with `CMD:IDLE`, which waits for both;
`:SCREEN` waits for the turn only), `no memory` (the heap had no 2 KB block for the command's scratch).

How it works: the reader keeps no page in memory between draws, so the command loads the page on
screen from its section file, as a redraw does, and writes it out element by element; nothing it
adds grows with the page (no text is copied per word). It waits for a render pass in flight to end
and holds the next one off while it runs, since the page's words are measured with the reader's
fonts. On a page in an SD-card or TrueType font that is not drawn at that moment, the measuring
loads the glyphs it needs, which can take a moment. Log lines are held back from the wire during the
dump, as on the USB Transfer screen.

```
> CMD:PAGE
< PAGE_START:spine=3/40 page=5/12 flow=horizontal elements=27
< PAGE_LINE:0 x=26 y=47 words=9 align=justify vertical=0
< PAGE_W:0 x=26 w=31 style=0 glue=0 text="The"
< PAGE_W:1 x=63 w=59 style=2 glue=0 text="Anarchy"
...
< PAGE_END:27 starved=0
```

`tools/devctl.py page:<out.txt>` writes the dump to a file and prints a one-line summary.

**Reserved fields.** `TextBlock` already stores display/glyph forms and logical word order
(`lib/Epub/Epub/blocks/TextBlock.h`), though `sendPageWord` in `src/SerialTestApiFiles.cpp` currently
omits them. If `PAGE_W` later exposes `disp="..."` (the drawn form, escaped the same way) and
`lidx=<n>` (its logical index), both will be emitted from `sendPageWord`. A host should ignore
fields it does not know.

### Waiting: `IDLE`

```
CMD:IDLE[:<timeout_ms>][:SCREEN]
```

Reply, once the device is idle: `IDLE:<milliseconds waited>`. If it is not idle within the
timeout (default 10000 ms, at most 600000): `IDLE_TIMEOUT:<what kept it busy>`.
`IDLE_ERROR:...` for a malformed argument, and `IDLE_ERROR:busy` while another `IDLE` waits.
`IDLE_ERROR:press dropped` replaces either answer when a press (`BTN`, `KEY`) failed since
the last `IDLE` answer, during the wait or before it: the press or its release was not taken in.

`IDLE` follows the last command that should change the screen (`BTN`, `TOUCH`, `SWIPE`, `KEY`, `TAP`, an
`ACT` that opens a screen) to its end, so it never answers between the command and its effect. The
device stays busy until the press has been taken in by the input path (and the double-press window
is over), or until the new screen is on top; then until the frame that causes has been drawn. A
press that changes nothing on screen counts as done 1 s after it was taken in.

"Idle" means that for 250 ms in a row none of these was true:

| Reason | What it means |
| --- | --- |
| `transition` | a screen change is queued |
| `input` | a press (or touch) has not been taken in yet, or is waiting out the double-press window |
| `render` | a frame is queued, being drawn, or still being refreshed onto the panel; or the screen is about to change by itself (the reader's page not on the panel yet, a page turn on its way, the page's anti-aliasing still to come); or the frame of the last command's effect is still to come |
| `background` | the screen has work of its own to finish: the reader's chapter builds (the current one and the look-ahead), the pre-render of the next page, image decodes, a step of the TrueType glyph store an idle tick would run (room to make: a reclaim or an index rebuild; or its use counts to take); Home's cover loading |
| `settling` | nothing was busy, but not yet for 250 ms when the timeout came |

With `:SCREEN` it waits only until the screen has settled (everything above but `background`).
That is what you want before a screenshot after a page turn or after opening a book. In the reader
it is the complete page (`PageComplete.h`): the page asked for is on the panel, with its gray when
anti-aliasing is on. A chapter still being laid out behind that page is `background`, so a press
can be sent while it goes on. Borrowed builds on the X3 and X4 draw gray *during* the build between
slices (`BuildPageGray.h`, `Pass::Redraw`), so the page completes before the chapter finishes; only
the X4's *resident* build (`Pass::AtBuildEnd`) waits until the build's end for gray, as does a page
with pictures, which the build's end draws again with them. A full
`CMD:IDLE` in the reader also waits for the look-ahead builds of the next chapters, which start
1.5 s after a page appears and can take tens of seconds on a long book, and for a TrueType glyph store that still
needs room made (a reclaim or an index rebuild, `CMD:TTF`) or still has its use counts to take (their block is
allocated at an idle step, not inside a draw), which the reader does in idle time.

Send `CMD:IDLE` after the command it should wait for; the device handles them in order. While an
`IDLE` is pending, the device still answers other commands. One `IDLE` waits at a time, so each
gets its own reply: a second one sent while the first waits is answered `IDLE_ERROR:busy` at once,
and the first goes on with its own timeout and `:SCREEN` mode. A wait outlives the script that sent
it: after a script stopped during a long `IDLE`, a new `IDLE` is answered `IDLE_ERROR:busy` until
that wait has answered.

**`IDLE:<ms>` is no timing of what it waited for.** It counts from when the device read the `IDLE`
line, and the device reads one command line per loop pass: work that holds the loop before that
is left out. Opening a book whose font family has to be installed first (the "Loading font..."
popup) holds the loop for seconds, so an `IDLE` sent right behind the `ACT` is read only after the
install. A 20.6 s open of a book with a TrueType family not yet installed was answered
`IDLE:3580`. Time an open on the host, from sending `ACT` to the `IDLE` reply:
`tools/devctl.py --log <file>` stamps every line with the host's clock.

```
> CMD:BTN:RIGHT
< BTN_OK
> CMD:IDLE:5000:SCREEN
< IDLE:613
> CMD:SCREENSHOT
```

**The "page complete" stamp.** Every command `IDLE` follows (`BTN`, `TOUCH`, `SWIPE`, `KEY`, `TAP`, an `ACT`
that opens a screen) also starts a `:SCREEN` wait of its own, answered in the log instead of on the line:

```
[INF] [SER] page complete: 913 ms after the press
```

The time runs from when the device read the command (after a press the next command waits for: from when its
release was taken in) to the first loop pass at which the screen had nothing left
to do, without the 250 ms the wait then stays quiet (so the line itself comes 250 ms later). A render pass that
follows the page without a gap counts with it, as it does for `IDLE:SCREEN`: after a page turn that is the
pre-render of the next page (about 65 ms on the X3). A bench reads
it per press without sending an `IDLE` between its presses. A command that follows before the frame was complete
starts the wait again, and that frame gets no stamp; neither does one that is not complete within 60 s. After
an `ACT` the line says `after the screen change`.

### Events: `EVENTS`

```
CMD:EVENTS:ON | CMD:EVENTS:OFF | CMD:EVENTS
```

Reply: `EVENTS_OK:on` / `EVENTS_OK:off`. While events are on, the device prints these lines
unasked (off is the default, so normal logs stay clean):

```
EVT:ACT <screen>                    a different screen is on top
EVT:POPUP <text>                    a popup was drawn
EVT:BUILD_DONE spine=<n> pages=<m>  a chapter (spine item n, 1-based) finished building, with m pages
EVT:TTF_FULL fills=<n>              the TrueType glyph store filled up (n since boot)
EVT:TTF_WIPE ms=<t> wipes=<n>       the glyph store was emptied, in t ms (n since boot)
EVT:TTF_ROOM ms=<t> rooms=<n> dropped=<d>  the glyph store made room (a segment reclaimed or the index rebuilt) in t ms; n and d since boot
EVT:FONT_INSTALLED family=<name> ok=<0|1>  a font download ended, from the Font Manager or the web page
```

Events are a log of what happened, for a script that wants to know a build finished or a popup
appeared without polling `STATE`. They are written when the main loop gets to them, so they can
arrive after a later reply. Events from before `EVENTS:ON` are not replayed.

### Settings: `GET` and `SET`

```
CMD:GET:<key>
CMD:GET:*
CMD:SET:<key>=<value>
```

The keys are the ones the web settings page uses (`GET /api/settings` in
[webserver-endpoints.md](webserver-endpoints.md)), plus `language` (below); `CMD:GET:*` lists every
key the board offers.

Replies:

```
GET:<key>=<value>[ label=<option>]
GET_END:<number of keys>                     (after GET:*)
SET_OK:<key>=<value>[ label=<option>]        the value as stored afterwards
GET_ERROR:unknown key <key>
SET_ERROR:unknown key <key> | out of range <value> | bad value <value>
SET_ERROR:not writable <key> | expected <key>=<value>
SET_ERROR:not saved <key>                    applied, but the settings file was not written
GET_ERROR / SET_ERROR:font families not loaded on this screen <key>   (boot straight into USB Transfer)
```

- Numbers: an on/off setting is `0` or `1` (any non-zero sets it on); a choice is its option
  index, with the option's text as `label`; a slider (`sleepTimeoutMinutes`, ...) is its number.
- A choice can also be set by its label, exactly as `GET` shows it (`CMD:SET:lineSpacing=110%`).
  Labels are in the UI language, so scripts should prefer numbers.
- Text settings are written as they are. Passwords are never sent back: `GET` shows `(hidden)`.
- `SET` does what the web page does after a change: it settles the settings that depend on others,
  then saves to the card at once. Screens pick a change up the next time they read the setting,
  which is usually when they are next opened; a screen already open (the settings list itself) may
  show the old value until then.

```
> CMD:GET:btnDoublePower
< GET:btnDoublePower=6 label=Standby
> CMD:SET:btnDoublePower=0
< SET_OK:btnDoublePower=0 label=Ignorieren
...
> CMD:SET:btnDoublePower=6
< SET_OK:btnDoublePower=6 label=Standby
```

**The UI language** is not a setting (it is kept in `/.crosspoint/language.bin`, and the web
settings page has no row for it), but `GET` and `SET` take it as the key `language`, and `GET:*`
lists it last:

```
GET:language=<code> label=<name>
SET_OK:language=<code> label=<name>
SET_ERROR:bad value <value>
```

- The value is the language's code in any case (`EN`, `de`, `ZH`), its name exactly as the
  language picker shows it (`Deutsch`, `简体中文`), or its index in the build's language list
  (English is 0).
- `SET` makes the switch the language picker makes, saves it, and redraws the screen on display.
  A screen that built its rows when it opened keeps them until it is opened again. It asks no
  download offer: every language but English reads its pack from `/.crosspoint/lang/<code>.cplang`
  ([i18n.md](i18n.md#how-the-strings-reach-the-screen)), and without one the reply names the
  language while the strings stay English. The log says which: `I18N: language pack de active`,
  with `FLP: language 3 built: ...` when the slot was built from the card or `FLP: language 3: the
  slot holds this pack, nothing built` when it was not, and `I18N: language de: no pack on the card`
  otherwise. `FS:PUT` a pack there, then `SET` the language again, to try one without the Font
  Manager.
- Change it back afterwards: the setting persists, and the next session reads it.

```
> CMD:GET:language
< GET:language=EN label=English
> CMD:SET:language=de
< SET_OK:language=DE label=Deutsch
> CMD:SET:language=EN
< SET_OK:language=EN label=English
```

### Dictionary: `ACT:DICT`

```
CMD:ACT:DICT:<word>
```

Looks the word up in the dictionary chosen in the settings, the way the reader's dictionary does
(same cleaning, synonyms and word-form fallbacks), without opening a screen. Reply:

```
DICT:result=<outcome> dict=<dictionary> word=<word>[ headword=<matched entry> bytes=<definition length>]
DICT_ERROR:no word
```

A Latin word the dictionary does not have also gets the "Did you mean" headwords the word screen
would list (`Dictionary::suggest`): up to 8, best first, comma-separated and empty when there are
none; `scanned` counts the index headwords compared (at most 768), `suggest_ms` times the search.

```
DICT:result=not_found dict=<d> word=<w> suggestions=<s1,s2,...> scanned=<n> suggest_ms=<t>
```

A word whose first kept character is Han, kana or Hangul takes the prefix search the word screen
runs on CJK text instead (it searches the `.syn` too, but takes none of the word-form fallbacks: no
stemming, lowercase or elision retries), and the reply gains the search's findings, never
suggestions.

```
DICT:result=<outcome> dict=<d> word=<w>[ headword=<hits[0]> bytes=<n>] run=<run> matched=<codepoints of hits[0]> hits=<h1,h2,h3> entries=<n1,n2,n3> probes=<n> reads=<n> ms=<t>[ exact_ms=<t>]
```

Example, with CC-CEDICT:

```
> CMD:ACT:DICT:大学生活
< DICT:result=found dict=cedict word=大学生活 headword=大学生 bytes=2230 run=大学生活 matched=3 hits=大学生,大学,大 entries=1,2,2 probes=3 reads=36 ms=32 exact_ms=22
```

`run` is the cleaned text searched (at most 12 codepoints). `hits` lists up to three headwords that
are prefixes of the run, longest first; `entries` is each one's number of same-headword entries, at
most 8 (`DictPrefixMatch::MAX_ENTRIES_PER_HIT`); `matched` is the codepoint count of `hits[0]`. On
a miss `matched=0` and `hits` and `entries` are empty. `probes` counts the window scans and the
synonyms followed, `reads` the file reads (a block of sidecar samples, a scan refill). `ms` times
the prefix search, run without an abort check. `exact_ms` times the plain lookup of `hits[0]`, run
after the search so cache warmth favours it, and is sent only on a hit. `bytes` is the length of
the definitions of all the hits, as the word screen shows them.

`<outcome>` is `found`, `not_found`, `low_memory`, `decompress_error`, `read_error`,
`no_dictionary` (none chosen), `open_failed` or `index_failed`. A dictionary used for the first
time builds its index first, which can take several seconds; the device does nothing else meanwhile.
Every lookup, from this command or from the reader, also writes a log line:

```
[209767] [INF] [DICT] Lookup dict=en-de word="house": found headword=house
```

### Touch: `TOUCH` and `SWIPE`

```
CMD:TOUCH:<x>,<y>[:LONG]
CMD:SWIPE:<x1>,<y1>,<x2>,<y2>
```

Reply: `TOUCH_OK` / `SWIPE_OK`; `TOUCH_ERROR:no touch panel` on boards without one (the X3/X4
build does not carry the touch code at all); `TOUCH_ERROR:not on screen <text>` for a malformed
argument or a point off the screen.

Coordinates are screen pixels as the screen is drawn now: origin top-left, x to the right, in the
current orientation (the rotated screenshot shows the same frame). That is the orientation the device is held in: a vertical page is drawn in a turned frame, but a touch is not mapped through it, so give the same coordinates as for any other page. The touch is queued where the
touch controller's own taps and swipes enter, so gestures, list taps and the reader's tap zones read
it as a finger. Make a swipe at least 60 px long, as a finger's would be. `:LONG` is a finger held
past the long-press threshold: the long press fires at once, and the lift after it is a tap unless
something took the long press, as on a real contact. Three limits: screens that watch a finger
while it is still down (a row lighting up under it) do not see an injected touch, outside the
reader taps only work while the "touch controls" setting is on, and an injected contact enters
above the touch driver, so it cannot show a fault in the driver itself.

### CrossPoint's bench commands: `KEY`, `TAP` and `LIGHT`

```
CMD:KEY <CONFIRM|BACK|HOME|NEXT|PREV>
CMD:TAP <fx> <fy> [<ms>]
CMD:LIGHT <percent> [<warmth>]
```

CrossPoint's names for a key press, a touch and the light level (crosspoint-reader#4678), which Justin Mitchell's
camera benches [eink-bench](https://github.com/itsthisjustin/eink-bench) and
[agent-eyes](https://github.com/itsthisjustin/agent-eyes) send, so their scripts drive this firmware unchanged. A
space follows the name, as CrossPoint writes it (`CMD:KEY:NEXT` works too). They answer as CrossPoint does, with the
bare line those tools look for: `KEY_OK` or `KEY_ERR`, `TAP_OK` or `TAP_ERR`, `LIGHT_OK` or `LIGHT_ERR`. The reason
for an `_ERR` goes to the log (`[SER] KEY refused: unknown key LEFT`), and `tools/devctl.py` counts an `_ERR` as a
failure.

- `KEY` presses a mapped button the way a Bluetooth page turner does: `CONFIRM` and `BACK` the buttons of those
  names, `NEXT` and `PREV` the page-turn buttons, which turn the page in the reader and move the selection in a
  list. `HOME` goes to Home, as `ACT:HOME` does. The name in any case. `KEY_ERR` for another name, or while a held
  `BTN:<key>:<ms>` press plays out.
- `TAP` touches the screen at fractions 0..1 of its width and height as it is shown, from the top left (`0.5 0.5`
  is the middle, in any orientation); six decimals count. The point becomes a pixel and goes the way of `TOUCH`. A
  hold of 500 ms or more (the SDK's long-press time) is `TOUCH`'s `:LONG`; a shorter one, or none, is a tap.
  `TAP_ERR` on a board without a touch panel (the X3/X4 build), and for anything but two fractions and an optional
  whole number of milliseconds.
- `LIGHT` sets the frontlight's level, 0 for off, and with a second number the warm share of a warm/cool light, 0
  cool to 100 warm (this fork's addition; the bench tools send the level alone). Not saved: the settings keep the
  reader's own level and warmth, and the next boot restores them. `LIGHT_ERR` on a board without a frontlight, for a
  warmth on a board without a warm light, and for anything but one or two whole numbers from 0 to 100.

### Logging: `LOG`

```
CMD:LOG[:<ERR|INF|DBG|TRC>]          (also ERROR, INFO, DEBUG, TRACE; any case)
```

Reply: `LOG_OK:level=<now> compiled=<most the build has>`, or `LOG_ERROR:unknown level <text>`.

Sets the most verbose log level written to the serial port, for a quieter wire during a test
(`CMD:LOG:ERR`). It cannot go above what the build compiled in (`DBG` for the development build).
The crash-report ring buffer keeps every line regardless, and a few lines the display driver prints
directly (`Wait complete: refresh ...`) are not log lines and stay. A reboot restores the default.

### Power: `SLEEP` and `REBOOT`

```
CMD:SLEEP
CMD:SLEEP:SCREEN[:T=<a>,<b>,<c>][:F=<a>,<b>,<c>,<d>][:BOOK=<path>]
CMD:REBOOT
```

Replies: `SLEEP_OK`, `SLEEP_OK:screen T=<a>,<b>,<c> F=<a>,<b>,<c>,<d>`, `REBOOT_OK`, sent before the device acts.

- `SLEEP` goes to sleep the normal way (sleep screen, progress saved), as a held power key does.
  **Deep sleep switches the USB port off, and only a real button press wakes the device.** Do not
  use it on a device nobody can reach.
- `SLEEP:SCREEN` paints the sleep screen the way `SLEEP` would and stays awake on it, so a camera
  can look at it and the next one follows without a button press. `ACT:HOME` leaves it; the screen
  may have given up the second framebuffer, so end a series with `REBOOT`. `T=` sets the 4-level
  dither thresholds (`quantizeGray4()` in `lib/GfxRenderer/BitmapHelpers.h`, rising, 0..255) and `F=`
  the values fed back to the diffuser for the four levels (rising), for this and every later image
  until the next `T=`/`F=` or a restart, which puts back the panel's own table
  (`HalCapabilities::imageGray4Levels()`; 30,50,140 and 0,85,170,255 on a panel not measured yet). `BOOK=` comes
  last and takes the rest of the line: that book's cover stands in for the last book's for this
  screen, without opening it. Development builds only.
- `REBOOT` restarts to Home the way the firmware's own maintenance restarts do: the reading session
  is closed, no boot screen. On the ESP32-C3 boards the port stays up through it (the boot log
  arrives on it), so nothing has to be reopened; a command sent right behind `REBOOT` is lost with
  the restart and gets no reply.

### CPU clock: `CPU`

```
CMD:CPU
```

`CPU:normal=<MHz> low=<MHz> drops=<n> lifts=<n> low_ms=<ms> up_ms=<ms>`: the clock at work and the one a waiting device
goes down to (`lib/hal/IdleClock.h`), how often it went down since boot, how many refresh waits a `HalPowerManager::Lock`
on another task cut short, the time spent at the low clock, and the time since boot. Two readings give the share between
them. It does not report the clock at that moment, because a command always runs at full speed.

### Idle light sleep: `LSLEEP`

```
CMD:LSLEEP:<seconds>[:<slice ms>[:PLUG]]
CMD:LSLEEP
```

With a host attached the idle loop never light-sleeps, because the device answers the host in no slice.
`LSLEEP:<seconds>` (1 to 1800) lifts that for the time given, so a board on its cable does what it does on battery.
Reply: `LSLEEP:started seconds=<n> slice_ms=<n>`. Close the port then: the first slice starts a second later, and a host
that keeps reading may reset the port and give it up. After the last slice the device unplugs and plugs itself in again
and stays awake for 5 s, so the port comes back. Any input in between works as usual and keeps the chip awake for its
second.

`<slice ms>` (up to 60000) replaces the board's own slice for that time, 0 or nothing keeps it. `:PLUG` leaves the device
asleep when it plugs itself in, as when a cable is put into a sleeping reader; without a host 20 s later it plugs in once
more, awake.

`LSLEEP` alone then answers with what happened in that time, kept until a restart: `LSLEEP:window_ms=... slept_ms=...
awake_ms=... attempts=... slept=... timer=... gpio=... rej_<reason>=... light=<percent, 0 off> taps=... host_after_ms=... slices_to_host=...`.
`awake_ms` is the time between slices while idle, `gpio` the wakes by a key or a touch, the `rej_` fields the passes that
stayed awake and why (`HalPowerManager::LightSleepStats`; `rej_panel`: the panel needs the chip, on the T5S3), `taps` the taps the panel reported, `host_after_ms` the time from a `:PLUG` to the
host's link, -1 for none, and `slices_to_host` the slices slept in that time. `LSLEEP:running` before the end, `LSLEEP:none` if there was no run.

### Panel waveform lab: `LAB`

```
CMD:LAB:LUT:<hex>
CMD:LAB:REG:<hex>
CMD:LAB:CANVAS:<gray>
CMD:LAB:G16:<b1>,<b2>,<b3>:<w1>,<w2>,<w3>:<erase>:<paths>
CMD:LAB:DRAW:<FULL|LUT>:<bg>:<x>,<y>,<w>,<h>,<c>;...
```

Development builds only (`#if SERIAL_TEST_API`). Drives raw panel frames and waveform parameters for
the camera lab (`tools/camera-lab/`):

- `LAB:LUT:<hex>` — loads an external LUT (up to 540 bytes, hex-encoded, in the panel driver's layout)
  for subsequent `LAB:DRAW:LUT` frames. Allocates the LUT buffer on first use. Replies `LAB_OK:lut <bytes>`.
- `LAB:REG:<hex>` — configures raw register writes (up to 64 bytes of `command, length, data...` records,
  such as frame rate, source voltages, or VCOM) sent with every `LAB:DRAW:LUT` frame until the next
  `LAB:REG` (an empty `<hex>` clears them). Replies `LAB_OK:reg <bytes>`, or `LAB_ERROR:registers not taken`
  if the driver does not support `PanelDriver::setLabRegisters()`.
- `LAB:CANVAS:<gray>` — fills the whole borrowed 8-bit canvas (`borrowGray8Canvas()`) with one uniform
  level (`0..255`) and pushes it with `HALF_REFRESH` (`displayGray8Canvas()`). Replies `LAB_OK:<ms>`, or
  `LAB_ERROR:...` if the panel has no 8-bit canvas or refuses the push.
- `LAB:G16:<b1>,<b2>,<b3>:<w1>,<w2>,<w3>:<erase>:<paths>` — overrides a 16-level panel's black doses
  (`b1..b3`, each `1..63`), white doses (`w1..w3`, each `1..63`), fast-turn erase (`0..63`), and level
  paths until the next `LAB:G16` or reboot (`setGray16Calibration()`). `<paths>` is either 16 groups of
  three digits (`0..3`: black dose, white dose, deep `0/1`, level 0 first) or a single 3-digit group
  applied to all 16 levels. Replies `LAB_OK:g16`.
- `LAB:DRAW:<FULL|LUT>:<bg>:<x>,<y>,<w>,<h>,<c>;...` — clears to `<bg>` (`0..3`) and draws semicolon-separated
  rectangles in panel RAM coordinates where each code `<c>` is `RED * 2 + BW`. `FULL` writes the BW plane
  and triggers `FULL_REFRESH`; `LUT` borrows the secondary buffer for the RED plane and calls
  `displayLabFrame()` with the loaded LUT. Replies `LAB_OK:<ms>`.

Malformed arguments or unsupported panel paths reply `LAB_ERROR:<reason>`.

### Motion sensor: `IMU`

```
CMD:IMU
```

Reply: `IMU:ax=<g> ay=<g> az=<g> gx=<dps> gy=<dps> gz=<dps>`, or `IMU_ERROR:<why>` on a board
with no IMU (X4, X4 Pro, T5S3, Murphy) or when the read fails.

One sample from the IMU (X3, Picco), in the frame tilt page turns read: the board profile's mount
correction applied, gyro X the portrait left/right tilt axis and Y the landscape one. A sleeping
IMU is woken for the read and put back to sleep, which holds the loop about 300 ms. Held still,
the acceleration is gravity: read it in each pose to measure how a board's IMU is mounted.

### Bluetooth LE radio: `BLE`

```
CMD:BLE
CMD:BLE:ON
CMD:BLE:OFF
CMD:BLE:YIELD
CMD:BLE:KEYS
```

Available in development builds (`#if SERIAL_TEST_API`) that link a Bluetooth LE host
(`#if FREEINK_CAP_BLE_HID_HOST`, `HalCapabilities::hasBleRadio()` — `[ble_s3]` and `[ble_c3]` in
`platformio.ini`; release and RC builds also link the BLE host for user remotes, but exclude `CMD:BLE`
because `SERIAL_TEST_API` is off). Elsewhere the command does not exist. `ON` asks the
radio's owner (`src/BleRadio.h`) to start it and keep it up whatever the Bluetooth Remote setting says; `OFF` stops it, and a radio the setting wants (on, with a
remote saved) starts again on the next pass. `YIELD` steps it aside as the reader's KOReader sync does when the heap has
no room for both (`BleRadio::yieldForWifi`): it stays off until a Wi-Fi session has come and gone, or for 20 s if none
comes (`result=Yielded`, or `StillStopping` while an earlier stop runs). All of them report its state the way a bare
`CMD:BLE` does:

`BLE:result=<start result> on=0|1 stopping=0|1 linked=0|1 connecting=0|1 bonds=<n> starts=<n> refusals=<n>
last_start=<result> last_stop=<reason> begin_ms=<ms> end_ms=<ms> before=<free>/<largest> after=<free>/<largest>
internal=<free>/<largest> cpu=<MHz> hold=0|1 rej_radio=<n> setting=0|1 swap=0|1 saved=<n> idle=0|1 wifi_paused=0|1
pooled=0|1 pool=<used>/<peak> spills=<n> reclaims=<n>`

`result` is empty unless `ON` asked for a start: `Started`, `AlreadyOn`, `HeapLow`, `HeapInPieces`, `RolledBack`,
`StorageBusy`, `BeginFailed`, `Stopping`, and on the X3/X4 `BufferBusy` (the secondary framebuffer, the radio's pool, is
lent elsewhere) and `PoolFailed` (`src/BleRadioPolicy.h` has the rules); `last_start` is `None` until the
first `ON` after a boot, `last_stop` names why the radio last went down (`Requested`, `IdleNoLink`, `Sleep`,
`ExclusiveStorage`, `RolledBack`, `Unwanted`, `WifiOn`, `Reclaimed`: something needed the X3/X4's pool block back).
`setting` and `swap` are the Bluetooth Remote and Swap Remote Keys settings, `saved` the remotes bonded on the device, `idle` a stop for idleness not yet woken, `wifi_paused` a
wanted radio held off for Wi-Fi: a Wi-Fi screen is open, or the radio stepped aside for a background session. `before`/`after` are internal RAM
around the last `begin()`, `internal` now. `hold` says whether the power manager holds the bus clock for the radio
(`HalPowerManager::setRadioActive`); `cpu` is the clock during the command, always the full one, and `rej_radio` counts the light-sleep
slices the radio declined. On the X3/X4 (`pooled=1`) the controller's and NimBLE's memory is a pool in the secondary
framebuffer (`lib/hal/HalBlePool.h`): `pool` is what is allocated in it now and at most since the radio last started,
`spills` the allocations it could not take (they went to the heap), `reclaims` how often since boot something asked for
the block back (a chapter build, a book opened again, sleep, the Wi-Fi trim) and stopped the radio.

`KEYS` lists the keys taught to the linked remote on the Remote Keys screen (`src/BleRemoteKeyTable.h`), each as its
raw code (`freeink::RawButtonEvent::code()`: report id, byte, value) and the key the SDK read from it, `000000/00` for a
slot nothing was taught to; all of them with no remote linked:

`BLE_KEYS:linked=0|1 presses_only=0|1 fwd=<code>/<key> back=<code>/<key> fwd_hold=<code>/<key> back_hold=<code>/<key>
confirm=<code>/<key> back_button=<code>/<key>`

### A standing lend: `LEND`

```
CMD:LEND
CMD:LEND:STANDING
CMD:LEND:END
CMD:LEND:RETURN
CMD:LEND:RECLAIM
```

The API holds a standing lend of the secondary framebuffer (`HalDisplay::lendSecondaryBufferStanding`, see
[secondary-buffer-management.md](secondary-buffer-management.md)), as the C3's Bluetooth LE radio will. `STANDING` takes
it under the render lock, after syncing the write buffer, and fills the block with a pattern. Whatever needs the block
then asks for it back (a section build, a release, the Wi-Fi trim, ...); the API's callback checks the pattern and ends
the lend. `END` gives it back as the holder would on its own. `RETURN` calls `returnSecondaryBuffer()` as any borrower
would, which must leave a standing lend alone (`LEND_RETURN:0`). `RECLAIM` asks the holder through
`reclaimSecondaryBuffer()` (`LEND_RECLAIM:1` when no lend stands afterwards). Each of them, and a bare `LEND`, then
reports:

`LEND:held=0|1 size=<bytes> reclaims=<n> corrupt=<n> secondary=0|1`

`reclaims` counts the callbacks since boot. `corrupt` counts the bytes found changed when a block came back, which is
something that drew or allocated in a block it had not been lent; it should stay 0. `secondary` is
`hasSecondaryBuffer()`. Errors: `LEND_ERROR:held already`, `LEND_ERROR:none held`, `LEND_ERROR:refused` (a lend is out
already, or the board keeps its secondary: the S3 boards). Development builds only.

### Card errors: `CARDFAULT`

> **This can destroy what is saved on the card. Use a test card, never a reader somebody uses.** Firmware that takes a
> file it could not read for one that is not there starts it anew, and the next save writes the empty one over it. In a
> build without the fixes for this (#1334 for a book's settings, bookmarks, the recent books and the taught remotes; the
> settings and the accounts get theirs after it) one failed read at the wrong moment is enough.

```
CMD:CARDFAULT
CMD:CARDFAULT:<skip>,<fail>
CMD:CARDFAULT:BOOT:<skip>,<fail>
CMD:CARDFAULT:OFF
```

Makes reads of the card fail, to see what the firmware does after a card error. The next `<skip>` reads go through, the
`<fail>` after them fail (`-1`: every one until `OFF`), and then reads work again. A read is one call of SdFat's for one
or more sectors: of a folder, of the FAT, or of a file's data. What SdFat still has in its caches is not read again and
cannot fail. Writes always work.

`BOOT` keeps the two numbers for the next start and counts from the first read after the card is mounted, because the
settings and the accounts load before a command can come. One start uses them up, so a start that crashes on the error
does not meet it again. They survive a restart and a crash, but not a power-off.

Each form answers with

`CARDFAULT:reads=<n> failed=<n> skip=<n> fail=<n> restart=<skip>,<fail>|none`

`reads` counts all reads since the card was mounted, `failed` those that failed since the last `<skip>,<fail>` or start,
`skip` and `fail` what is still to come, and `restart` what is kept for the next start. The first 20 reads that fail are
logged (`CARDFAULT: read <n> since the mount fails (sector <n>, <count>)`). Error: `CARDFAULT_ERROR:...` with the forms.
Development builds only: a release build has neither the command nor the test in SdFat's read
(`scripts/sdfat_patches/0007` and `0008`).

To find the read to fail, compare `reads` before and after the step in question, then repeat the step with a `<skip>`
below the difference:

```sh
python3 tools/devctl.py cmd:CARDFAULT cmd:ACT:READER:/test/book.epub idle:60000 cmd:CARDFAULT
python3 tools/devctl.py cmd:ACT:HOME idle:30000 cmd:CARDFAULT:12,1 cmd:ACT:READER:/test/book.epub idle:60000 \
  cmd:CARDFAULT cmd:CARDFAULT:OFF
```

### Low battery: `BATTSIM`

```
CMD:BATTSIM
CMD:BATTSIM:<percent>[,<millivolts>]
CMD:BATTSIM:OFF
```

Plays a battery for the low battery watch (`src/LowBattery.h`) in place of the board's own, which charges for as long as
the cable of this port is in. It stays until `OFF` or a restart, and is looked at every 2 s instead of every 30 s, so the
first message comes about 4 s after the command and the sleep about 8 s after it. The battery symbol goes on showing the
real one. **A percentage of 2 or less together with 3500 mV or less, or any with 3400 mV or less, puts the device to
sleep**, which ends the USB link until a key wakes it. Without a voltage it only warns.

Each form answers with what is played and what the board reads:

`BATTSIM:played=<percent>,<millivolts>|none board_percent=<n> board_mv=<n> board_charging=<0|1>`

`board_percent` is -1 when the board could not read it, a voltage 0 when it does not know it. Error:
`BATTSIM_ERROR:...` with the forms. Development builds only.

### Heap ballast: `HEAP`

```
CMD:HEAP
CMD:HEAP:HOLD=<bytes>[,<blocks>]
CMD:HEAP:FREE
CMD:HEAP:REFUSE=<decodes>[,<reloads>]
CMD:HEAP:SCREENS=<n>[,<after>]
```

Reply: `HEAP_OK:free=<bytes> largest=<bytes> held=<bytes>` (free heap, its largest block, the ballast
held), `HEAP_OK:refuse decodes=<n> reloads=<n>`, or `HEAP_ERROR:expected HOLD=<bytes>[,<blocks>],
REFUSE=<decodes>[,<reloads>], SCREENS=<n>[,<after>] or FREE`, or `HEAP_ERROR:not all held:...` when the heap could not give
every block (what was taken stays held).

Holds `<bytes>` more of the heap, in `<blocks>` equal blocks (1 to 16 in all, default 1), until
`CMD:HEAP:FREE` gives it all back. Nothing else frees it, so a test can put the device where a short
or broken-up heap takes it, on demand: with enough held, the decode of a page's image is refused and
the reader's memory ladder (`src/activities/reader/ImageMemoryLadder.h`) climbs, one step further
for each step that still leaves too little. Several blocks take several of the heap's free regions,
which shrinks its largest block as well as what is free. Only in builds with the full API.

```sh
python3 tools/devctl.py cmd:HEAP cmd:HEAP:HOLD=24000,4 "cmd:ACT:READER:/test/book.epub@3:1" idle:60000 \
  shot:page.png cmd:HEAP:FREE
```

Free it before you leave the device: held ballast survives every screen until a restart. And take
it once the screen you test is open: code that allocates with a throwing `new` aborts the device when
the heap is short (a book open loads the recent-books list that way), and ballast held across a
screen change can starve it.

`REFUSE` reaches what ballast cannot. With the lent framebuffer as the decoders' arena, their heap
floors are 16 KB, and the ladder's first relief step frees about 15 KB of font memory (X4, four
TrueType families): ballast that makes that step fail leaves the reader no heap to draw with.
`REFUSE=<decodes>` makes the ladder's next `<decodes>` decode steps fail as if the heap had refused
them (the step's font memory is still freed and taken back for real), and `<reloads>` the next
reloads of the TrueType set after its heavy step. `REFUSE=2` shows the heavy step, `REFUSE=3` (more,
for the image lane's tries) the "not enough memory" boxes, `REFUSE=2,1` an accent family left out;
`REFUSE=0` clears them. Test builds only, like `HOLD`.

`SCREENS=<n>` makes the next `<n>` screens find no room, whatever the heap has
(`src/activities/ScreenMemory.h`): the press that would open one shows "Not enough memory" and leaves
the screen as it is. `<after>` screens open first: a book opens through one that looks at the file and
hands over to the reader, so `SCREENS=1,1` refuses the reader. It answers
`HEAP_OK:refuse screens=<n> after=<n>`, and `SCREENS=0` clears it. The boards with PSRAM hardly get there
otherwise. No frame follows a refused screen, so wait for the popup in `STATE`, not with `IDLE`. Test
builds only.

### TrueType fonts: `TTF`

```
CMD:TTF
CMD:TTF:FULL
CMD:TTF:SHAPE:<bcp47>:<text>
```

Reply to `CMD:TTF`, the loaded TrueType families and their glyph store:

```
TTF:families=1 names=NotoSansTC sd=1 log_used=80800 log_size=1835008 slots=512 ring=0 pending=0 renders=540 hits=2210 segments=7 free=5 live_slots=498 draws=1830 fills=0 wipes=1 last_wipe_ms=1312 rooms=2 rebuilds=0 dropped=140 last_room_ms=96 last_install_ms=8120
```

`names` lists the set's families in its order (the body's first, then a book's accent families); `sd=1` when one
reads its outlines from the card; `log_used`/`log_size` the store's log in bytes; `slots` its index slots in use;
`ring=1` while new glyphs are drawn without being stored (the store filled up, or a write failed); `pending=1` while
a wipe waits for the next chapter or book open (idle time leaves it); `renders` and `hits` the glyphs drawn from outlines and read from the store
since the set loaded. `segments` and `free` the log's segments and the ones not live; `live_slots` the index slots
that name a live record (`slots` less the stale ones and the "no glyph" marks); `draws` the glyph draws the store counted as uses (those of a
page's black-and-white pass); it stays 0 until the store keeps use counts: once the log nears full, from the next idle
step or chapter open (from the set's load when the log already is), or from `CMD:TTF:FULL`. `fills`, `wipes` and `last_wipe_ms` count since boot, whichever set was loaded; so do
`rooms` (`makeRoom` calls that did work: a segment reclaimed or the index rebuilt; a wipe counts only in `wipes`,
except a rebuild whose journal is full, which becomes one), `rebuilds`, `dropped` (glyphs
the reclaims dropped), `last_room_ms`, and `last_install_ms`. The last is the most recent install of a set, from its plan to its header;
it is 0 before the first. With no TrueType family loaded the set's fields are replaced by `none`:
`TTF:none fills=0 wipes=0 last_wipe_ms=0 rooms=0 rebuilds=0 dropped=0 last_room_ms=0`.

`CMD:TTF:FULL` makes the store act as if it had just filled up: `TTF_OK:full`, or `TTF_ERROR:no TrueType family
loaded`. New glyphs are drawn without being stored, exactly as when the log runs out, and the next safe point (idle
time, or a chapter or book open) reclaims the oldest segment, so what a full store does can be tested at any size
without reading until it fills. Watch for `EVT:TTF_ROOM`. With fewer than two live segments there is nothing to
reclaim: writes simply resume and no event arrives. Development builds only.

`CMD:TTF:SHAPE:<bcp47>:<text>` shapes one word on the device, to time what a section build repeats. The language is
empty or 1-15 of `A-Za-z0-9-` (`hi`, `bn`; empty selects the script's default language system), the text 1-192 bytes
of UTF-8. With the body family's regular style at the body size it builds the shaping face and one plan, then shapes
the text's first shaped run (from its first Indic or Arabic letter, at most 48 code points; Arabic means the run members of `lib/Utf8/ArabicScripts.h` (AL letters, AL punctuation and marks of U+0600-06FF, U+0750-077F and U+0870-08FF, starting at a letter), with ZWJ and ZWNJ inside it; digits, the Arabic comma, spaces and the number signs end the run and are not shaped; the run is shaped under the Arabic script and reported as `script=Arabic`) and prefetches that run's glyphs:

```
TTF_SHAPE:script=Devanagari cpac=18244 init_us=410 repoint_us=95 plan_us=18300 plan_bytes=3328 shape_us=6200 glyphs=6 width=71 stored=5
```

(An illustration: `cpac` is what the merged Noto Sans Devanagari Regular reserves and `plan_bytes` what its plan holds
on the host (a little less on the device); the timings are not measured.)

`cpac` is the length of the CPac the regular face reads, in either mode: the room the install reserved, which equals
the table for a well-formed font (0 when the face has no filters, as for a font whose layout names no script the
shaper handles);
`init_us` the first `current()` of the shaping face, which builds it; `repoint_us` the `current()` after the
mapping was moved to another flash-mode style's block (forced first, untimed), so it times a real re-point (-1 when
the family has no other style, reads the card, or the mapping did not move); `plan_us` and `plan_bytes` the plan's build and
the heap it holds; `shape_us` the shaping; `glyphs` the run's glyphs and `width` its advance in pixels, from the
compact records a section stores; `stored` how many of the run's distinct glyphs the store then holds, after the
prefetch. Errors: `TTF_ERROR:no TrueType family loaded`, `no Indic or Arabic letter`, `no shaping face`, `plan failed`,
`shape failed`, `no memory`. Every block it makes is freed before the reply, the shaping faces with them.

It measures one plan and one word, not a section (the design's measure-first item 4). The command is for development builds only; the
shaper itself is linked into every build.

### Files on the card: `FS`

```
CMD:FS:LS:<folder>
CMD:FS:RM:<path>
CMD:FS:RMF:<path>
CMD:FS:PUT:<path>:<size>:<crc32hex>
CMD:FS:GET:<path>
CMD:FS:HASH:<path>
CMD:FS:MKDIR:<folder>
CMD:FS:MV:<from>:<to>
```

Every path is a path on the card and starts with `/`. A FAT name cannot hold `:`, so the fields
around one are never in doubt. An unknown verb, or a path that does not start with `/`, gets
`FS_ERROR:expected LS, RM, RMF, PUT, GET, HASH, MKDIR or MV, then :/<path>`; a verb with the wrong
arguments gets `FS_ERROR:expected <its form>`.

`LS` lists a folder, one line an entry, then the count:

```
FS:d 0 epub_2247170459
FS:f 32946 cjk_store_fill.epub
FS_END:2
```

`RM` removes a file, or a folder with everything in it: `FS_OK:removed <path>`. Errors: `FS_ERROR:protected
<path>`, `FS_ERROR:not found <path>`, `FS_ERROR:not a folder <path>`, `FS_ERROR:could not remove <path>`.

`RMF` is `RM` without the protection below: it also removes a dot-named item (`/.crossink`, even `/.crosspoint` with
the settings and the credential stores in it), a system folder and a credential store, for a test that must clean up
what it made there. It still refuses the root, and any path with a segment spelled like an 8.3 alias (`FS_ERROR:protected
<path>`), which might remove another entry than the one it names. Nothing asks twice: name the path exactly.

`PUT` uploads a file, from any screen:

```
> CMD:FS:PUT:/test/fonts/NotoSansHebrew.ttf:41380:5d1e09f3
< FS_PUT_READY:2048
> <2048 bytes>
< FS_PUT_ACK:2048
> <2048 bytes>
< FS_PUT_ACK:4096
  ...
> <the last 420 bytes>
< FS_PUT_ACK:41380
< FS_OK:put /test/fonts/NotoSansHebrew.ttf 41380
```

- `<size>` is decimal, up to 4294967295 (what a FAT32 file holds); `<crc32hex>` is the file's zlib
  CRC32 (Python's `zlib.crc32`) in 1 to 8 hex digits.
- Before the host sends a byte the path is checked, as for `RM`: `FS_ERROR:protected <path>` (a
  credential store, a dot-named item, an 8.3 alias), `FS_ERROR:no parent folder <path>` (make it
  with `MKDIR` first), `FS_ERROR:is a folder <path>`, `FS_ERROR:no memory <path>` (no 2 KB block on
  the heap for the command's scratch), `FS_ERROR:could not create <path>`.
- Then `FS_PUT_READY:<chunk>`. The host sends the file in pieces of `<chunk>` bytes, the last one
  shorter, and waits for `FS_PUT_ACK:<bytes so far>` after each: the device writes the piece to the
  card before it answers. Take the size from the reply rather than assuming it. It is 2048, half the
  device's USB receive queue (4096 bytes): the receive interrupt drops whatever the queue cannot
  hold, without a sign, so a piece as large as the queue would lose any byte that came with it (a
  CRLF a host adds, a retry, a second program on the port) and the upload would only end in a CRC
  mismatch. Never send ahead of the acknowledgement. An empty file is sent as no piece at all:
  `FS_PUT_READY`, then `FS_OK` straight away.
- The data goes to `<path>.part`. At `<size>` bytes the CRC32 decides: on a match the `.part`
  takes the place of the file at `<path>`, if one is there, the way every transfer of the firmware
  replaces a file (`lib/FsHelpers/FileReplace.h`: the old file steps aside as `<path>.old` and goes
  only once the new one is in place), and the reply is `FS_OK:put <path> <size>`. Otherwise the
  `.part` is removed and the reply is `FS_ERROR:crc mismatch <path>`; the old file is untouched.
- `FS_ERROR:timeout <path>`: no byte came for 5 s. `FS_ERROR:no space <path>`: the card is full.
  `FS_ERROR:write failed <path>`: a write failed with room left. `FS_ERROR:could not replace
  <path>`: the old file could not be set aside; when an earlier replace left `<path>.old` behind,
  every later `PUT` to that path answers this until `FS:RM` removes the `.old` (the device log names
  it). Each removes the `.part`.
- While it receives, log lines are held back from the wire, as on the USB Transfer screen, and the
  main loop does nothing else: no button is read until the upload ends. The size has no limit but
  the card; allow about a second per 100 to 250 KB (see Speed below).

`GET` downloads one, a piece at a time, each acknowledged by the host:

```
> CMD:FS:GET:/test/fonts/NotoSansHebrew.ttf
< FS_GET_START:41380:5d1e09f3:2048
< <2048 bytes>
> 0x06
< <2048 bytes>
> 0x06
  ...
< <the last 420 bytes>
> 0x06
< FS_GET_END
```

- `FS_GET_START:<size>:<crc32hex>:<piece>`, then the file in pieces of `<piece>` bytes (2048), the
  last one shorter. After each piece the device waits for one byte from the host: `0x06` (ACK, the
  transfer protocol's) sends the next, any other byte cancels (`FS_ERROR:cancelled <path>`), and
  none for 15 s ends it (`FS_ERROR:transfer stalled <path>`). An empty file is `FS_GET_START` and
  `FS_GET_END` with nothing between.
- Check what arrives against the size and the CRC. A piece that does not arrive whole within a few
  seconds lost bytes on the way: cancel, read up to the device's `FS_ERROR:cancelled`, and ask
  again (`tools/devctl.py get:...:<retries>` does).
- Why it is paced: an unpaced stream lost data no side could see. On the X4, a host that stopped
  reading for half a second once a megabyte lost whole 64-byte USB packets at every pause, and an
  ordinary host 2 downloads in 14, while the device's writes had all returned their full count and
  it sent `FS_GET_END` as if every byte had gone. It happened on the USB Transfer screen too, with
  its 1 s TX timeout; `SCREENSHOT`'s 48 KB fit the host's buffers and showed no loss. The transfer
  protocol's download is paced the same way for the same reason. With one piece in flight, the
  device's TX buffer never fills and the host is never more than a piece behind. To check it on a
  device, download a file of a few MB with the host pausing, several times, and compare:
  `python3 tools/devctl.py --read-pause 0.5 get:/test/r4m.bin:/tmp/r4m.bin hash:/test/r4m.bin=/tmp/r4m.bin`
  (after a `put:` of the same file).
- The device reads the file once for its CRC32 before it starts, so a large file takes a moment to
  answer. A read that fails halfway still sends the rest of the promised bytes, as zeros, and then
  `FS_ERROR:read failed <path>` instead of `FS_GET_END`.
- Errors before the data: `FS_ERROR:protected <path>` (the same rules as `RM`: the credential stores
  never leave the device), `FS_ERROR:not found <path>`, `FS_ERROR:not a file <path>`,
  `FS_ERROR:no memory <path>`, `FS_ERROR:read failed <path>`.
- While the bytes go out, log lines are held back and the screen is not redrawn (the display driver
  prints a line of its own after a refresh, which would land in the data), so a download of several
  megabytes freezes the screen for as long as it takes.

`HASH` checks a file without reading it back: `FS_HASH:<crc32hex> <size> <path>`, or the errors of
`GET`. It reads the whole file, at the card's speed.

`PUT`, `GET`, `HASH` and `PAGE` each take a 2 KB block from the heap for the length of the command
and give it back when it ends, so between commands they hold nothing and the heap figures of a
development build are those of a build without them.

`MKDIR` makes a folder and any folders above it that are missing: `FS_OK:mkdir <folder>`, also when
it is there already. `FS_ERROR:not a folder <path>` when a file has that name, `FS_ERROR:protected
<path>`, `FS_ERROR:could not create <path>`.

`MV` renames or moves a file or a folder: `FS_OK:moved <from> <to>`. Errors: `FS_ERROR:protected
<path>` (either side, the same rules as `RM`), `FS_ERROR:not found <from>`, `FS_ERROR:exists <to>`
(nothing is replaced; FAT compares names without case, so a rename that only changes the case is
refused too), `FS_ERROR:no parent folder <to>`, `FS_ERROR:into itself <to>` (a folder onto itself
or into its own subtree), `FS_ERROR:could not move <from>`.

**Speed.** Both directions move one 2 KB piece at a time, each acknowledged, and
`tools/devctl.py` prints the rate it got. On the X4 an upload of 1 MB ran at about 210 KB/s (10 KB
at about 100 KB/s), and on the X3 at 239 to 259 KB/s, close to the USB Transfer screen's 119 to 170
KB/s. A paced download of 4 MB ran at 370 to 390 KB/s on the X4 (about 320 KB/s with the host pausing
its reads), and of 1 MB at 435 to 494 KB/s on the X3; unpaced it had run at 500 to 740 KB/s. A
download starts after the CRC pass, which reads the file at the card's speed (1.15 s for 1 MB on the
X4, 3.8 s for 4 MB on the X3).

All of them work while the reader runs, without the USB Transfer screen and the restart that leaving it costs:
deleting a book's section cache (`/.crosspoint/epub_<hash>/spines/...`) forces a cold build of a chapter, a font
folder under `/.crosspoint/fonts` can be looked at or removed between runs, and the web bundle, test fonts and
dictionaries go onto the card with `PUT`. Hidden folders can be reached; the credential stores (`wifi.json`,
`opds.json`, `koreader.json`), a dot-named item itself (`/.crosspoint` cannot be removed or moved) and any path
spelled with an 8.3 alias are refused (`lib/FsHelpers/ProtectedPaths.h`), but for `RMF`'s removal. Removing, replacing or moving what an
open book is using is not guarded: do it from Home.
`PUT`, `RM` and `MV` change the card and nothing else, as a computer with the card in its reader does: what the reader
keeps for a book at that path (its place, its laid-out chapters, its thumbnails) stays, where the USB Transfer screen
clears it. For a book opened as new, remove its cache folder too, or open it with `ACT:READER:FIRST:`. On the USB Transfer screen a command line is at most 127 bytes.
Development builds only.

### The web bundle: `WEB`

```
CMD:WEB             which bundle this build expects, and whether it is installed
CMD:WEB:INSTALL     install it from the card's top folder
```

Replies:

- `CMD:WEB` gives `WEB:state=<installed|missing|stale> asset=<web-hash.bin> release=<tag> onCard=<0|1>`.
  `release` is `""` on a build that is not published. `onCard` says whether `/<asset>` is on the card.
- `CMD:WEB:INSTALL` gives `WEB_OK`, or `WEB_ERROR:<reason>`, with the setup page's texts
  (`no bundle file on the SD card`, `the file is not the bundle for this firmware`, ...).

The install is the setup page's "card" source (`src/network/WebAssets.h`). The file must be this
build's bundle: same size and SHA-256. On success the device deletes the card copy; a wrong file
stays on the card. The install blocks the loop for the read and the unpacking, about a second.

With the USB Transfer screen's `W` message this installs the pages without Wi-Fi. The web flasher
does it after a flash, in this order:

1. `CMD:WEB`, to learn the asset name.
2. `CMD:ACT:USB_TRANSFER`.
3. `W` with `/<asset>`.
4. `CMD:WEB:INSTALL`.
5. `CMD:ACT:HOME`, which restarts the device.

```
> CMD:WEB
< WEB:state=missing asset=web-9748f943a3a6.bin release=2.51 onCard=0
> CMD:WEB:INSTALL
< WEB_ERROR:no bundle file on the SD card
```

### Other: `BOOTLOG`, `VERSION`, `HELP`

- `CMD:BOOTLOG` prints the boot summary again (for a monitor attached after boot) as log lines,
  then `BOOTLOG_OK`.
- `CMD:VERSION` says which build is running, in one line:

  ```
  > CMD:VERSION
  < VERSION:version=2.55-dev+master commit=5f5cd0417 sdk="FreeInk 4f1c7ba6" board=xteink_x3 slot=app1 boot=5f03c1d2
  ```

  `version` is what the device shows in Settings, which in a development build names only the branch. `commit` is
  the commit the build was made from, ending in `-dirty` when tracked files differed from it, and `unknown` when the
  tree had no Git. `sdk` is the display SDK and its commit. `board` is the board found at boot, and `slot` is the app
  partition that booted (`app0` or `app1`, and `app` on the Picco's stock table). `boot` is `STATE`'s boot number.
- `CMD:HELP` replies `HELP:` and the names of the commands this build has (see
  [Which builds have it](#which-builds-have-it)).

## The USB Transfer screen

File Transfer > USB Transfer (`CMD:ACT:USB_TRANSFER`) speaks a binary file-transfer protocol on the
same port (`tools/serial_transfer.py`, compatible with MicroReader's tools). While it is up:

- It still answers `CMD:` lines between transfer messages (the build's set, lines up to 127 bytes), so a
  script can check it with `CMD:STATE` and leave it with `CMD:BTN:BACK` or `CMD:ACT:HOME`. A
  transfer message starts with `CMND` or `EPUB`; a line starting with `CMD:` is told apart by its
  first four bytes.
- Leaving it always restarts the device to Home (by design: a clean start is the simplest way back
  from what the transfer screen turns off). So does opening any other screen from it.
- Log lines are held back from the wire so they cannot corrupt a transfer; replies still come.
- `tools/serial_transfer.py` opens the port with DTR/RTS deasserted, which resets an ESP32-C3. The
  screen arms the restart to come straight back to itself, so the tool's reset lands on the
  transfer screen again after about 2 s. `tools/devctl.py` does not reset the device.
- That arm survives any reset short of a power loss while the screen is up: a flash, or a reset of
  the board, lands on the transfer screen again, not on Home. Check `CMD:STATE` after flashing.
- A boot straight back into it skips SD-font discovery (the screen uses built-in UI fonts). The card's
  font families are not listed then, so `GET` and `SET` of `fontFamily` answer
  `font families not loaded on this screen`; leave the screen first.
- Run one tool at a time. A typical sequence: `devctl.py cmd:ACT:USB_TRANSFER`, then
  `serial_transfer.py ls /test` (or `put`, `get`, ...), then `devctl.py cmd:BTN:BACK`.

The Wi-Fi file server (File Transfer > Join network / Hotspot / Calibre) frees the screen memory
while it runs, so `SCREENSHOT` answers `framebuffer released` there; `STATE` and `BTN` work, and
leaving it with Back restarts the device to Home.

## Safety notes

The commands act on a real device with a real user's books and settings:

- **`SET` changes the user's settings and saves them.** `GET` the value first and set it back when
  you are done.
- **Opening a book changes its reading position.** The reader saves where it is, and a
  `@<spine>:<page>` open saves that page at once. Test with books kept for testing (a `/test`
  folder), not the user's own.
- **A book under `/test/` is a test book** in builds with the full API (in any case: `/TEST/` is
  the same folder on FAT, and the file browser opens it so): opening it records it neither in the
  recent books (Home, the library's Recent tab) nor in the reading stats. Both keep a fixed number
  of books (100 each: `RecentBooksFile::kSlotCount = 100`), and a test run that opened its books
  used to push the user's own out of them. The rest is as for any book: its position is saved in its
  cache, `state.json` names it as the book last open, and any per-book setting changed on it persists
  in `overrides.bin` inside the book's cache directory (which is written for `/test/` books too;
  `SerialTestApi::isTestBook`).
- **Presses do what the user configured.** A double press of Power may be bound to sleep, a long
  Confirm to a sync. Check the binding with `GET` first, or bind it to something harmless for the
  test and restore it.
- **`CARDFAULT` can cost what is saved on the card.** Only with a test card, see its [warning](#card-errors-cardfault).
- **Navigate closed-loop.** Menus change length (a "Bookmarked pages" row appears only with
  bookmarks); take a screenshot or a `STATE` before every `CONFIRM`, rather than counting presses.
- **`SLEEP` and `BTN:POWER:LONG` end the session** until someone presses a button.
- **A dictionary index build** (the first lookup in a dictionary) holds the device for seconds.

## A worked session with tools/devctl.py

`tools/devctl.py` sends commands, waits for their replies, decodes screenshots, and logs everything
the device prints. Steps run in order and the run stops at the first failure:

```sh
python3 tools/devctl.py --log run.log \
  cmd:ACT:HOME idle:30000 \
  "cmd:ACT:READER:/test/The Anarchy - Dalrymple, William.epub@20:5" idle:60000:SCREEN \
  state check:spine=20/40 check:page=5/.* shot:page.png \
  cmd:BTN:RIGHT idle:5000:SCREEN state check:page=6/.* \
  cmd:ACT:HOME idle:30000
```

```
ACT_OK
IDLE:2268
ACT_OK
IDLE:2458
STATE:activity=EpubReader stack="" book="/test/The Anarchy - Dalrymple, William.epub" spine=20/40 page=5/40 ...
check spine='20/40' ~ /20/40/: ok
check page='5/40' ~ /5/.*/: ok
screenshot -> page.png
...
```

Steps: `cmd:<TEXT>` (send `CMD:<TEXT>`, fail on an error reply; `GET:*`, `FS:LS:` and `PAGE` print every line
of their reply), `state` and `check:<key>=<regex>` (test a field of the last `STATE`), `idle[:<ms>[:SCREEN]]`,
`shot:<file.png>`, `wait:<seconds>`, `expect:<regex>:<seconds>` (wait for a log line), `select:<regex>[:<n>]` (press
Down, waiting for each press to land, until the selected row's label matches; at most n presses, 40 by default),
`page:<out.txt>` (the `PAGE` dump into a file, with a one-line summary; it fails when the dump is not whole: an
element or a word missing, out of order or garbled, as bytes lost on the link would leave it), `put:<local>:<remote>`
and `get:<remote>:<local>[:<retries>]` (a file each way, checked by its size and CRC32; the rate is printed; a `get:`
that fails says how many bytes came and with which CRC, cancels, and tries again up to `<retries>` times),
`hash:<remote>[=<local>]` (with a local file, fail unless size and CRC32 match), `mkdir:<remote>`, `mv:<from>:<to>`,
`restart-ok` (the next restart is expected). A
card path starts with `/` and holds no `:`, so `put:` splits at its last `:` and `get:` at its first (and at a
trailing `:<digits>`, the retry count), and a local path may carry a drive letter (`put:C:/books/a.epub:/test/a.epub`);
`hash:` splits at the first `=`.
A step takes only a reply to its own command: a line starting with the command's name and `_` or `:`, or
`CMD_ERROR`. It waits as long as the device may take: 20 s for the device to read the command (a loop pass can be held
up by long work), and on top what the command itself may take (an `IDLE` its own timeout, `FS:GET`, `FS:HASH` and
`ACT:DICT` 300 s for a file read through, `ACT:READER:COLD` and `FIRST` as long for their removals, `SCREENSHOT` 5 s). Replies carry no tag that ties them to their command: a
reply that comes after its step stopped waiting can be taken by the first command of its name, if it arrives just as
that command is sent (lines that arrived before are dropped then). So when a command gets no reply while the port stays
open, the run stops (`LINK UNSYNCED: ...`, exit 1), `--keep-going` or not, and so it does on `IDLE_ERROR:busy`, whose
earlier wait still has its answer to come. Every step is checked before the port is opened: a misspelt step or a malformed number, path or regular
expression anywhere in the run ends it as `BAD STEP <n>` with nothing sent. A malformed reply fails its step, or stops the run when it leaves bytes of
unknown length on the line or an exchange it cannot finish (a `SCREENSHOT_START`, `FS_GET_START` or `FS_PUT_READY` it
cannot read). A step that failed with any other error reply does not stop a `--keep-going` run, and nor does a
reply lost because the port went away meanwhile (the cable pulled, deep sleep): devctl reopens the port and drops what
it had read from the old one. A reset that keeps the port (any reset on the ESP32-C3) with a reply outstanding across
it stops the run, as any missing reply does. A run that stopped on a missing reply can leave that reply still to come: let the device answer, or
restart it, before the next run. The `LINK UNSYNCED` message says what came instead, since each points somewhere else:
`the port stayed silent` (a device asleep, busy or restarting), `N other lines came, none of them a reply`, or `a reply
glued to the end of a cut line came instead: '...'` (firmware older than the cut-line fix, which left a log line
unfinished while no host read the port and wrote the reply straight after it). One silent command is not proof the
device is down: a second command, or the raw output, tells a busy port from a dead one.

**Restarts.** A device that crashes in the middle of a run comes back on Home and answers on; on the ESP32-C3 the port
does not even close, so an `IDLE` sent after the crash would pass. `devctl.py` therefore remembers the `boot=` number,
asks `VERSION` for it again after every `idle` step and at the end of the run, and stops with `DEVICE RESTARTED`,
`--keep-going` or not, when it changed or when the device printed a crash or boot ROM line (`Guru Meditation Error`,
`abort() was called`, `Rebooting...`, `ESP-ROM:`, `rst:0x`). `cmd:REBOOT`, `cmd:SLEEP` and a held `POWER` may restart
it. Where another step does, as leaving the USB Transfer screen or the Wi-Fi file server, put `restart-ok` before it.
Firmware without `boot=` is watched only by those lines.

`--script FILE` reads one step per line (`#` comments), `--keep-going` runs all steps and reports every failure,
`--rotate` overrides the screenshot rotation, `--read-pause S` makes `get:` stop reading for S seconds after every MB, as a
slow host would (a test of the pacing above). Paths may be given as Git Bash writes them (`/c/tmp/page.png`); output is
UTF-8 whatever the console, and the port is closed without resetting the device even when a step fails. A script
file makes a reusable regression check:

```
# settings round trip: the binding is restored at the end
cmd:GET:btnDoublePower
cmd:SET:btnDoublePower=0
cmd:BTN:POWER:DOUBLE
idle
state
check:activity=Home
cmd:SET:btnDoublePower=6
```

`select:` reaches a row by its label instead of counting presses: presses sent back to back reach a list faster than
it redraws, and it lands further down than asked. Opening the Font Manager from the Reader settings:

```sh
python3 tools/devctl.py cmd:ACT:SETTINGS:READER idle:20000 "select:Font Manager" cmd:BTN:CONFIRM idle:60000:SCREEN
```

For a long session, capture the full log separately as well (one reader of the port at a time:
`devctl.py --log` already records every line it sees).

## Adding a command

The code is in four sources that share `src/SerialTestApiInternal.h`:

| Source | Commands |
|---|---|
| `src/SerialTestApi.cpp` | `STATE`, `IDLE`, `EVENTS`, `SCREENSHOT`, `VERSION`, `HELP`; the reply helpers, the command table, `service()` |
| `src/SerialTestApiDevice.cpp` | `BTN`, `ACT`, `TOUCH`, `SWIPE`, `KEY`, `TAP`, `LIGHT`, `SLEEP`, `REBOOT`, `GET`, `SET`, `LOG`, `BOOTLOG`, `WEB` |
| `src/SerialTestApiFiles.cpp` | `PAGE`, `FS` |
| `src/SerialTestApiLab.cpp` | `LSLEEP`, `HEAP`, `TTF`, `LAB`, `IMU`, `BLE`, `CPU`, `LEND`, `CARDFAULT`, `BATTSIM` |

The argument grammar is in `src/util/SerialCommandGrammar.*` so it can be tested on the host
(`test/serial_command_grammar`).

1. Write a handler `void cmdName(std::string_view arg)` in the source it belongs to, declare it in
   `SerialTestApiInternal.h` and add it to the `kCommands` table in `SerialTestApi.cpp`. `arg` is the text
   after `CMD:NAME:` (or after `CMD:NAME `, the bench commands' form).
2. Parse anything beyond a keyword in `SerialCommandGrammar`, with a host test for it.
3. Reply with exactly one line through `reply()` / `replyf()`, with a prefix of its own
   (`NAME_OK...`) and `NAME_ERROR:<reason>` for every failure. Write only from the main loop
   (handlers and `service()` run there); code on other tasks records what it saw in a probe
   (`notePopup()` and friends) and `service()` reports it.
4. Reuse the route the UI takes (an `ActivityManager::goTo*()`, `playTap()` for a key, the
   settings rows) rather than a shortcut, so a test exercises what users run.
5. Keep it cheap: no heap held between commands, nothing on the hot path. Put it inside
   `#if SERIAL_TEST_API` so release builds do not carry it (see
   [Which builds have it](#which-builds-have-it)); a probe the UI calls gets an empty inline twin in
   `SerialTestApi.h` for builds without the flag.
6. Start every reply line with the command's name and `_` or `:`: that is how `tools/devctl.py` tells a reply
   from a log line or a line of another command. A reply under another word goes in its `OTHER_REPLIES`.
   Document the command on this page.

For what a screen reports in `STATE`, override `Activity::appendDebugState()` and write each pair
with `SerialCommandGrammar::appendField()`. For work `IDLE` should wait for, override
`Activity::hasPendingScreenWork()` (the screen is about to change) or
`Activity::hasPendingBackgroundWork()` (work of its own that does not change the screen). The
waiting rules themselves are in `src/util/IdleGate.h`, tested in `test/idle_gate`.
