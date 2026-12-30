#!/usr/bin/env python3
"""Drive the reader over USB serial with the serial test API (docs/serial-test-api.md).

    tools/devctl.py [--port P] [--log FILE] [--rotate DEG] STEP...
    tools/devctl.py [--port P] --script steps.txt

Steps run in order; the run stops at the first failed step and exits non-zero (--keep-going runs
them all and exits non-zero if any failed).

  cmd:<TEXT>            send "CMD:<TEXT>", wait for its reply line, print it
                        (fails on a *_ERROR / *_TIMEOUT reply; no reply at all stops the run, see below)
  state                 CMD:STATE, print the reply and remember its fields for `check:`
  check:<key>=<regex>   the last STATE's <key> must match <regex> (re.fullmatch)
  idle[:<ms>[:SCREEN]]  CMD:IDLE..., wait for IDLE / IDLE_TIMEOUT (a timeout fails the step)
  shot:<file.png>       CMD:SCREENSHOT, decode the 1-bit frame, rotate it, save it
  wait:<seconds>        read (and log) the device's output for a while
  expect:<regex>:<sec>  read until an output line matches (re.search), fail otherwise
  select:<regex>[:<n>]  press Down, waiting for each, until STATE's label matches (re.fullmatch); at most n
                        presses (default 40). The label is checked first, so a row already selected takes none.
  page:<out.txt>        CMD:PAGE, write the reader's page dump (its PAGE_ lines) to the file, print a summary;
                        fails when the dump is not whole (a line or a word missing, out of order or garbled)
  put:<local>:<remote>  upload a file (CMD:FS:PUT), checked by its CRC32
  get:<remote>:<local>[:<n>]  download a file (CMD:FS:GET), acknowledging each piece, checked by its size and
                        CRC32; after a failure, tried again up to n times (default 0)
  restart-ok            the device may restart from here on (once): see "Restarts" below
  hash:<remote>[=<local>]  CMD:FS:HASH; with a local file, fail unless both size and CRC32 match it
  mkdir:<remote>        CMD:FS:MKDIR (with the folders above it)
  mv:<from>:<to>        CMD:FS:MV (rename or move on the card)

Card paths (<remote>) start with '/' and hold no ':' (FAT names cannot), so a local path may carry a
drive letter: put:C:/books/a.epub:/test/a.epub splits at its last ':', get:/test/a.epub:C:/tmp/a.epub
at its first. hash: splits at the first '=', so a card path with '=' in it cannot be compared there
(use cmd:FS:HASH:<path>). Local paths may be given as Git Bash writes them (/c/tmp/a.epub).

A step takes only a reply to its own command: a line that starts with the command's name and '_' or ':'
(BTN_OK, STATE:..., IDLE_TIMEOUT:...), or CMD_ERROR; log lines are skipped. A command waits as long as
the device may take to answer it: 20 s for the device to read it (a loop pass can be held up by long
work), and on top what the command itself may take (an IDLE its own timeout, an FS:GET or FS:HASH or
ACT:DICT a file read through). A command that got no reply while the port stayed open ends the run,
--keep-going or not: the device may still answer, and replies carry no tag, so that late reply can be
taken by the first command of its name if it arrives just as that command is sent (lines that arrived
before are dropped then). IDLE_ERROR:busy ends the run too: a wait from before the run is still running,
and its answer is still to come. A step that failed with any other error reply does not end the run
under --keep-going. A run
that stopped for a missing reply may leave that reply still to come: let the device answer, or restart
it, before the next run.

Every step is checked before the port is opened: a misspelt step, a malformed number, path or regular expression
ends the run with BAD STEP and nothing is sent.

Restarts: a device that crashes comes back on Home and answers the next commands as if nothing had happened; on the
ESP32-C3 the port does not even close. So a run remembers the boot= number of VERSION and asks again after every idle
step and at the end. When it changed, or the device printed a crash or boot ROM line, the run stops with DEVICE
RESTARTED, --keep-going or not. REBOOT, SLEEP and a long POWER press may restart it. Where a step restarts it another
way (leaving USB Transfer or the Wi-Fi file server does), put restart-ok before that step. Firmware without boot= is
not watched by number, only by those lines once it has answered.

A --script file holds one step per line; blank lines and lines starting with # are skipped.
Every line the device prints goes to --log with a timestamp. Needs pyserial, and Pillow for shot:.

The port is opened with the default DTR/RTS lines, which does not reset an ESP32-C3 (unlike
tools/serial_transfer.py, which deasserts them), and closed with RTS dropped before DTR, which does
not either (a plain close on Windows does). When the port goes away (the cable is pulled, the device
goes into deep sleep), the reader reopens it, drops what it had read from the old one, and carries on:
a step whose reply was lost that way just fails. A command (or a piece of a put:, or a get:'s
acknowledgement) whose write fails that way is not sent again, since the device may have taken it: its
step fails with DELIVERY UNCERTAIN, and the next step uses the reopened port. On the ESP32-C3 a restart
(CMD:REBOOT) or a reset from the host keeps the port: a reply outstanding across it never comes, and the
run stops LINK UNSYNCED.
"""
import argparse
import hashlib
import hmac
import math
import os
import re
import select
import socket
import sys
import time
import zlib

try:
    import serial  # pyserial
except ImportError:
    sys.exit("pyserial is required: pip install pyserial")

# A reply to CMD:<NAME>... starts with NAME and '_' or ':' (BTN_OK, STATE:..., IDLE_TIMEOUT:..., GET_END:...; see
# docs/serial-test-api.md), or is CMD_ERROR (an unknown command). These commands also answer under another word: SWIPE's
# errors are TOUCH_ERROR (no panel, not on screen), and ACT:DICT answers DICT:result=... or DICT_ERROR.
OTHER_REPLIES = {"SWIPE": ("TOUCH_",), "ACT": ("DICT:", "DICT_")}
# Seconds the device may take to read a command and answer it, when the command itself takes no time: a loop pass
# can be held up by long work (a font install held one for 20.6 s). A several-line reply waits this long for each line.
REPLY_TIMEOUT = 20
# CMD:IDLE's timeout on the device when it names none, and the longest it takes, in ms (SerialTestApi.cpp).
IDLE_DEFAULT_MS = 10000
IDLE_MAX_MS = 600000
# CMD:SCREENSHOT is answered within this many seconds once the device has read it: the frame, or SCREENSHOT_ERROR:busy
# when the display stayed busy (ScreenshotUtil's 5 s).
SCREENSHOT_WAIT = 5
# A stream (a frame, an FS:GET piece) that the host stops taking, or acknowledging, is given up by the device after
# this many seconds, with an error line (SerialTestApiFiles.cpp kStreamStallMs).
DEVICE_STREAM_STALL = 15
# Commands that answer with several lines, and the line that ends them.
MULTI_LINE = {"GET:*": re.compile(r"^GET_END"), "FS:LS:": re.compile(r"^FS_END"), "PAGE": re.compile(r"^PAGE_END")}
# A file the device reads through for its CRC32 before it answers (FS:GET, FS:HASH): seconds a megabyte, and then
# some.
FILE_READ_TIMEOUT = 300
# FS:GET sends a piece only once the host has acknowledged the one before (the transfer protocol's ACK byte); any
# other byte cancels. A piece the device has ready arrives in milliseconds, so one still short after this many
# seconds lost bytes on the way.
GET_ACK = b"\x06"
GET_CANCEL = b"\x18"
GET_PIECE_IDLE = 5
# Seconds to give a port that went away (the cable pulled, deep sleep) before it is opened again.
REOPEN_PAUSE = 1.0
# Stopping a run on a new boot number or on a crash line, and checking every step before the first is sent, follow
# scripts/device_control.py of crosspoint-reader PR #3510 (Sung-jin Brian Hong / @serialx); the code here is our own.
# What a crash and the boot ROM print, each a line of its own (a log line starts with its "[<ms>]").
RESTART_LINE = re.compile(r"Guru Meditation Error|abort\(\) was called|Rebooting\.\.\.|ESP-ROM:|rst:0x")
# Commands that restart the device, or put it to sleep, which ends in a boot.
RESTARTS = re.compile(r"\s*(REBOOT|SLEEP|BTN:POWER:(LONG|\d+))\s*")
# Telling the host how to turn a frame is PR #3510's idea too (its SCREENSHOT_META line; here it is in STATE).
# How a frame, sent in the panel's own orientation, is turned upright (PIL's degrees) for STATE's orientation=.
ROTATIONS = {"portrait": -90, "portrait_inverted": 90, "landscape_cw": 180, "landscape_ccw": 0}
DEFAULT_ROTATION = -90  # firmware whose STATE has no orientation=


class DeliveryUncertain(Exception):
    """A write failed because the port went away. The port is open again, but whether the device took the bytes is
    unknown, so what was being written is not sent again: a press or a file write must not happen twice."""


class LinkUnsynced(Exception):
    """A reply is still to come while the port stayed open: it timed out here, or the device said a wait from before
    is still running. Replies carry no tag: should it arrive just as the next command of its name is sent, that
    command would take it, so the run cannot go on."""


class DeviceRestarted(LinkUnsynced):
    """The device restarted, or crashed, where the run did not expect it: the screen the next step is meant for is
    gone. A LinkUnsynced, since a reply outstanding across the restart never comes."""


def failed(line):
    """Whether a reply reports a failure: its type, the text before the first ':', ends in _ERROR or _TIMEOUT
    (BTN_ERROR:..., IDLE_TIMEOUT:..., CMD_ERROR:...), or in _ERR, as CrossPoint's bench commands answer (KEY_ERR).
    Only the type: a book title or a file name in the body may hold those words."""
    return line.split(":", 1)[0].endswith(("_ERROR", "_ERR", "_TIMEOUT"))


def command_name(text):
    """The name of CMD:<text>: the text up to ':' or, as CrossPoint's bench commands write it (KEY NEXT), a space.
    The device trims the text, so this does too."""
    return re.split(r"[:\s]", text.strip(), maxsplit=1)[0]


def reply_prefixes(text):
    """What a reply to CMD:<text> starts with (see OTHER_REPLIES)."""
    name = command_name(text)
    return (f"{name}_", f"{name}:", "CMD_ERROR") + OTHER_REPLIES.get(name, ())


def reply_timeout(text):
    """Seconds to wait for the reply to CMD:<text>: what the command may take on the device, and REPLY_TIMEOUT on top
    for the device to read it. The device trims the text, so this does too."""
    name, _, arg = text.strip().partition(":")
    if name == "IDLE":
        first = arg.split(":")[0]
        ms = int(first) if re.fullmatch(r"\+?[0-9]+", first) else IDLE_DEFAULT_MS
        return min(ms, IDLE_MAX_MS) / 1000 + REPLY_TIMEOUT
    if name == "SCREENSHOT":
        return SCREENSHOT_WAIT + REPLY_TIMEOUT
    # A file read through: FS:GET and FS:HASH for its CRC32, ACT:DICT a dictionary's index built on its first lookup.
    # ACT:READER:COLD and FIRST remove a file per laid-out chapter, before they answer.
    if (name == "FS" and arg.startswith(("GET:", "HASH:"))) or (name == "ACT" and arg.startswith(("DICT:", "READER:COLD:", "READER:FIRST:"))):
        return FILE_READ_TIMEOUT + REPLY_TIMEOUT
    return REPLY_TIMEOUT


def native_path(path):
    """A Git Bash path (/c/tmp/x.png) as Windows' Python opens it (C:/tmp/x.png); others as they are."""
    match = re.match(r"^/([a-zA-Z])/(.*)$", path)
    return f"{match.group(1).upper()}:/{match.group(2)}" if os.name == "nt" and match else path


def split_fields(text):
    """key=value pairs of a STATE line; values in double quotes may hold spaces (\\ escapes)."""
    fields = {}
    i, n = 0, len(text)
    while i < n:
        while i < n and text[i] == " ":
            i += 1
        if i >= n:
            break
        eq = text.find("=", i)
        if eq < 0:
            break
        key = text[i:eq]
        i = eq + 1
        value = []
        if i < n and text[i] == '"':
            i += 1
            while i < n and text[i] != '"':
                if text[i] == "\\" and i + 1 < n:
                    i += 1
                value.append(text[i])
                i += 1
            i += 1
        else:
            while i < n and text[i] != " ":
                value.append(text[i])
                i += 1
        fields[key] = "".join(value)
    return fields


PAGE_LINE_FORMS = {
    "PAGE_LINE": re.compile(r"(\d+) x=-?\d+ y=-?\d+ words=(\d+) align=\w+ vertical=[01]( .*)?"),
    "PAGE_W": re.compile(r'(\d+) x=-?\d+ w=-?\d+ style=\d+ glue=[01] text="(?:[^"\\]|\\.)*"( .*)?'),
    "PAGE_IMAGE": re.compile(r"(\d+) x=-?\d+ y=-?\d+ w=-?\d+ h=-?\d+"),
    "PAGE_EL": re.compile(r"(\d+) \w+"),
    "PAGE_BOX": re.compile(r"(\d+) x=-?\d+ y=-?\d+ w=\d+ h=\d+ edges=\d+/\d+(?:,\d+/\d+){3} shaded=[01]"),
}


def check_page(lines):
    """None when a CMD:PAGE dump is whole, else what is wrong with it. The dump has no checksum, but its shape gives a
    lost packet away: every element numbered in turn, a line's words all there and numbered, PAGE_END's count."""
    start = re.fullmatch(r"PAGE_START:spine=\S+ page=\S+ flow=\S+ elements=(\d+)", lines[0])
    if not start:
        return f"bad first line {lines[0]!r}"
    elements = int(start.group(1))
    element = 0
    words_left = 0
    word = 0
    for line in lines[1:-1]:
        kind, _, rest = line.partition(":")
        form = PAGE_LINE_FORMS.get(kind)
        match = form.fullmatch(rest) if form else None
        if not match:
            return f"garbled line {line[:60]!r}"
        if kind == "PAGE_W":
            if words_left == 0 or int(match.group(1)) != word:
                return f"word out of place in element {element - 1}: {line[:60]!r}"
            word += 1
            words_left -= 1
            continue
        if words_left:
            return f"element {element - 1} lacks {words_left} words"
        if int(match.group(1)) != element:
            return f"element {match.group(1)} where {element} was due"
        element += 1
        if kind == "PAGE_LINE":
            words_left = int(match.group(2))
            word = 0
    if words_left:
        return f"element {element - 1} lacks {words_left} words"
    end = re.fullmatch(r"PAGE_END:(\d+)( .*)?", lines[-1])
    if not end or int(end.group(1)) != elements or element != elements:
        return f"{element} elements of {elements}, ended by {lines[-1]!r}"
    return None


NET_PORT = 8135
# The reader's last line before it leaves Wi-Fi for the memory a chapter takes; it comes back by itself. 1: a CMD:IDLE
# runs, and is answered then. 0: it had answered every command it took, so one without an answer is sent again.
NET_ASIDE = re.compile(r"NET_ASIDE:([01])")
NET_KEY_FILE = os.path.join(os.path.expanduser("~"), ".config", "witch-reader", "net-test.key")


class NetPort:
    """The network test port (docs/serial-test-api.md, "Over the network") with the few methods of pyserial's port that
    Device uses. A connection that ends raises OSError, as a USB port that goes away does."""

    def __init__(self, address, key, timeout=0.2):
        host, _, number = address.partition(":")
        self.sock = socket.create_connection((host, int(number or NET_PORT)), timeout=5)
        self.buf = b""
        self.is_open = True
        self.rts = self.dtr = False  # Device.close() lowers them; there are no such lines here
        try:
            self.sock.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
            hello = self._line().split()
            if len(hello) != 2 or hello[0] != "NET_HELLO:1":
                sys.exit(f"{address} is not a reader's network test port: it said {' '.join(hello)!r}")
            answer = hmac.new(key, hello[1].encode(), hashlib.sha256).hexdigest()
            self.sock.sendall(f"AUTH:{answer}\n".encode())
            verdict = self._line()
        except OSError:
            self.close()
            raise
        if verdict != "AUTH_OK":
            sys.exit(f"{address} refused the key ({verdict})")
        self.sock.settimeout(timeout)

    def _line(self):
        """One line of the login; nothing behind it is read ahead."""
        line = b""
        while not line.endswith(b"\n"):
            byte = self.sock.recv(1)
            if not byte:
                raise OSError("the reader closed the connection")
            line += byte
        return line.decode("ascii", errors="replace").strip()

    def _fill(self, wait):
        """False once the connection has ended and there are bytes from before that: those come first."""
        if not select.select([self.sock], [], [], wait)[0]:
            return True
        try:
            data = self.sock.recv(65536)
        except OSError:
            if self.buf:
                return False
            raise
        if not data and self.buf:
            return False
        if not data:
            raise OSError("the reader closed the connection")
        self.buf += data
        return True

    @property
    def in_waiting(self):
        if not self.buf:
            self._fill(0)
        return len(self.buf)

    def read(self, size):
        """Up to `size` bytes: all of them, or what has come within the timeout."""
        deadline = time.monotonic() + self.sock.gettimeout()
        while len(self.buf) < size and (left := deadline - time.monotonic()) > 0 and self._fill(left):
            pass
        data, self.buf = self.buf[:size], self.buf[size:]
        return data

    def write(self, data):
        self.sock.sendall(data)

    def reset_input_buffer(self):
        self.buf = b""

    def close(self):
        self.is_open = False
        self.sock.close()


class Device:
    def __init__(self, port, log_path=None, net_key=None):
        self.port = port
        self.net_key = net_key  # for a port of the form tcp:<address>[:<port>]
        self.log = open(log_path, "a", encoding="utf-8", errors="replace") if log_path else None
        self.t0 = time.monotonic()
        self.buf = b""
        self.read_pause = 0.0  # --read-pause: seconds get: waits after every MB, as a slow host would
        self.expected = ()  # what a reply to the command sent last starts with (reply_prefixes)
        self.sent = ""  # the command sent last, for messages
        # Lines skipped while waiting for that command's reply, and the first of them holding a reply prefix after its
        # start: what a no-reply message reports, so a silent port reads differently from a reply glued to a cut line.
        self.skipped = 0
        self.glued = None
        self.reopens = 0  # times the port was opened again
        self.reopens_at_send = 0  # self.reopens when the command was sent last
        self.aside = False  # the reader has said that it leaves Wi-Fi for a while, and the connection still stands
        self.boot = None  # the device's boot= number, once it has told; "" for firmware that has none
        self.restart_ok = False  # a restart is expected: the next new boot number is taken as it comes
        self.restart_line = None  # the first crash or boot ROM line since the device first answered
        self.ser = self._open()

    def saw(self, line):
        """`line` came from the device. A crash or boot line counts once the device has answered: before that it may
        be left over from a boot that nobody read the port in."""
        self.note(line)
        self.aside = self.aside or NET_ASIDE.fullmatch(line) is not None
        if self.boot is not None and not self.restart_ok and self.restart_line is None and RESTART_LINE.match(line):
            self.restart_line = line

    def check_restart_line(self):
        if self.restart_line is not None:
            line, self.restart_line = self.restart_line, None
            raise DeviceRestarted(f"it printed {line!r}")

    def learn_boot(self, reply):
        """Takes the boot= of a STATE or VERSION reply; raises DeviceRestarted when it is not the one known."""
        boot = split_fields(reply.partition(":")[2]).get("boot", "")
        known, self.boot = self.boot, boot
        if known is None or boot == known:
            return
        if self.restart_ok:
            self.restart_ok = False
            return
        raise DeviceRestarted(f"its boot number went from {known or 'none'} to {boot or 'none'}")

    def check_boot(self):
        """Asks for the boot number (VERSION: every build has it, and it waits for no drawing). A port that went away
        meanwhile is open again afterwards, and the next check tells."""
        try:
            if self.command("VERSION") is not None and self.boot is None:
                self.boot = ""  # CMD_ERROR: firmware from before VERSION
        except DeliveryUncertain:
            pass

    def note(self, line):
        if self.log:
            self.log.write(f"[{time.monotonic() - self.t0:8.2f}] {line}\n")
            self.log.flush()

    def _open(self):
        for _ in range(60):
            s = None
            try:
                if self.port.startswith("tcp:"):
                    return NetPort(self.port[4:], self.net_key)
                s = serial.Serial(self.port, 115200, timeout=0.2)
                s.write(b"\r\n")  # C3 USB-CDC output waits until the host has written something
                return s
            except (serial.SerialException, OSError):
                if s is not None:  # opened, but the port went away again: close it, or its handle leaks
                    try:
                        s.close()
                    except (serial.SerialException, OSError):
                        pass
                time.sleep(0.5)
        sys.exit(f"cannot open {self.port}")

    def close(self):
        # RTS goes low before DTR: a plain close on Windows drops DTR first, and the ESP32-C3's USB serial unit
        # takes RTS high with DTR low as a reset request (esptool's), so every run restarted the device to Home.
        if self.ser.is_open:
            try:
                self.ser.rts = False
                self.ser.dtr = False
            except (serial.SerialException, OSError):
                pass  # the port went away: no line left to reset the device with
        self.ser.close()

    def _reopen(self):
        """The port went away (unplugged, deep sleep, re-enumeration): open it again. What was read from the old port
        and not used yet is dropped: the device behind it answers nothing sent before."""
        try:
            self.close()
        except Exception:
            pass
        time.sleep(REOPEN_PAUSE)
        self.ser = self._open()
        self.reopens += 1
        self.aside = False
        self.buf = b""
        try:
            self.ser.reset_input_buffer()
        except (serial.SerialException, OSError):
            pass

    def _read(self, size):
        try:
            return self.ser.read(size)
        except (serial.SerialException, OSError):
            self._reopen()
            return b""

    def _write(self, data, what):
        """Write `data`. When the port has gone away, reopen it and raise DeliveryUncertain naming `what`: the step
        fails, and the next one goes to the reopened port."""
        try:
            self.ser.write(data)
        except (serial.SerialException, OSError):
            self._reopen()
            raise DeliveryUncertain(what) from None

    def _read_some(self):
        """What has arrived, or the next byte within the port's timeout. A read of a fixed size waits out the whole
        timeout for bytes that are not coming, which an upload paid on every chunk's acknowledgement."""
        try:
            waiting = self.ser.in_waiting
        except (serial.SerialException, OSError):
            waiting = 0
        return self._read(min(max(waiting, 1), 65536))

    def read_line(self, deadline, since=None):
        """The next line, or None at `deadline`. With `since` (a count of self.reopens) also None as soon as the port
        has been reopened after it: a reply to a command sent over the old port cannot come any more. Without it
        (wait:, expect:) reading goes on across a reopen."""
        while time.monotonic() < deadline:
            if since is not None and self.reopens != since:
                return None
            nl = self.buf.find(b"\n")
            if nl >= 0:
                line, self.buf = self.buf[:nl], self.buf[nl + 1:]
                text = line.decode("utf-8", errors="replace").rstrip("\r")
                self.saw(text)
                if self.aside:
                    self._follow_aside()
                return text
            self.buf += self._read_some()
        return None

    def read_exact(self, size, deadline, since=None):
        """`size` bytes, or fewer at `deadline`, or as soon as the port has been reopened after `since`."""
        while len(self.buf) < size and time.monotonic() < deadline:
            if since is not None and self.reopens != since:
                break
            self.buf += self._read(min(65536, size - len(self.buf)))
        data, self.buf = self.buf[:size], self.buf[size:]
        return data

    def read_bulk(self, size, idle):
        """`size` raw bytes; gives up when none come for `idle` seconds. Gathered in a bytearray: a payload of
        megabytes added to a bytes object piece by piece is copied over and over."""
        out = bytearray(self.buf[:size])
        self.buf = self.buf[size:]
        deadline = time.monotonic() + idle
        while len(out) < size and time.monotonic() < deadline:
            piece = self._read(min(65536, size - len(out)))
            if piece:
                out += piece
                deadline = time.monotonic() + idle
        return bytes(out)

    def is_reply(self, line):
        """Whether `line` answers the command sent last: not a log line, nor a late reply to an earlier command."""
        return line.startswith(self.expected)

    def skip(self, line):
        """`line` came while a reply was awaited and is not it."""
        self.skipped += 1
        if self.glued is None and any(line.find(prefix) > 0 for prefix in self.expected):
            self.glued = line

    def no_reply_reason(self):
        """What came instead of the reply: told apart because each points somewhere else. A silent port is a device
        that is asleep, busy or rebooting; a reply prefix inside a line is a reply joined to a line the device left
        unfinished while no host read the port (firmware before the cut-line fix)."""
        if self.glued is not None:
            return f"a reply glued to the end of a cut line came instead: {self.glued!r}"
        if self.skipped:
            return f"{self.skipped} other line{'s' if self.skipped != 1 else ''} came, none of them a reply"
        return "the port stayed silent"

    def no_reply(self, waited):
        """Nothing answered the command sent last within `waited` seconds. Raises LinkUnsynced when the port stayed
        open meanwhile; returns None when it was reopened, since the reply went with the old port."""
        if self.reopens == self.reopens_at_send:
            raise LinkUnsynced(f"no reply to CMD:{self.sent} within {waited:g} s: {self.no_reply_reason()}")
        return None

    def reply(self, timeout):
        """The next reply line to the command sent last; other lines are skipped. After `timeout` seconds: see
        no_reply()."""
        deadline = time.monotonic() + timeout
        while (line := self.read_line(deadline, since=self.reopens_at_send)) is not None:
            if self.is_reply(line):
                return line
            self.skip(line)
        return self.no_reply(timeout)

    def drain(self):
        """Log and drop the complete lines already received. Hygiene only: they are log lines, since every reply
        was waited for (or the run stopped). A partial line is kept. A port that went away since the last step is
        opened again here, so the next command goes to the live one."""
        try:
            waiting = self.ser.in_waiting
        except (serial.SerialException, OSError):
            self._reopen()
            waiting = 0
        if waiting:
            self.buf += self._read(waiting)
        self._saw_lines()
        if self.aside:
            self._follow_aside()

    def _saw_lines(self):
        while (nl := self.buf.find(b"\n")) >= 0:
            line, self.buf = self.buf[:nl], self.buf[nl + 1:]
            self.saw(line.decode("utf-8", errors="replace").rstrip("\r"))

    def _follow_aside(self):
        """The reader leaves Wi-Fi for a while: takes in its last log lines, and connects again once it is back. Its end
        of the connection may get lost with the radio, so that is waited for only briefly."""
        opened = self.reopens
        until = time.monotonic() + 1
        while self.reopens == opened and time.monotonic() < until:
            self.buf += self._read_some()
            self._saw_lines()
        if self.reopens == opened:
            self._reopen()

    def send(self, text):
        self.drain()
        self.note(f">>> CMD:{text}")
        self.expected = reply_prefixes(text)
        self.sent = text
        self.skipped = 0
        self.glued = None
        self.reopens_at_send = self.reopens
        if RESTARTS.fullmatch(text):
            self.restart_ok = True
        self._write(("CMD:" + text + "\n").encode(), f"CMD:{text}")

    def command(self, text, until=None, lines=None):
        """Send a command; return its reply line (the terminator of a several-line reply). It waits reply_timeout()
        for the reply, and for each further line of a several-line one; then see no_reply(). With `until`, the reply
        lines before the terminator go to `lines`."""
        self.send(text)
        wait = reply_timeout(text)
        deadline = time.monotonic() + wait
        since = self.reopens_at_send
        while (line := self.read_line(deadline, since=since)) is not None:
            if line == "NET_ASIDE:1" and command_name(text) == "IDLE":
                since = None
            elif NET_ASIDE.fullmatch(line):
                self.send(text)
                since = self.reopens_at_send
                deadline = time.monotonic() + wait
                continue
            if not self.is_reply(line):
                self.skip(line)  # a log line, or a reply glued to one
                self.check_restart_line()  # the reply will not come
                continue
            if line == "IDLE_ERROR:busy":
                raise LinkUnsynced("IDLE_ERROR:busy: a wait from before this run is still running, and its answer is "
                                   "still to come")
            if line.startswith(("STATE:", "VERSION:")):
                self.learn_boot(line)
            if until is None or until.match(line) or failed(line):
                return line
            if lines is not None:
                lines.append(line)
            wait = REPLY_TIMEOUT  # for the next line of the listing
            deadline = time.monotonic() + wait
        return self.no_reply(wait)

    def screenshot(self, path, rotate):
        """CMD:SCREENSHOT into `path` (read and dropped when None). Returns None, or what went wrong. A frame that
        stops short leaves the rest of it, and its last line, still to come on an open port: see no_reply().
        `rotate` None turns the frame upright as STATE says the device is held."""
        if path is not None and rotate is None:
            state = self.command("STATE")
            if state is None:
                return "no reply to STATE (the port went away)"
            held = split_fields(state.partition(":")[2]).get("orientation")
            rotate = ROTATIONS.get(held, DEFAULT_ROTATION)
        self.send("SCREENSHOT")
        wait = reply_timeout("SCREENSHOT")
        line = self.reply(wait)
        if line is None:
            return "no reply (the port went away)"
        if not line.startswith("SCREENSHOT_START:"):
            return line  # SCREENSHOT_ERROR:..., or CMD_ERROR
        start = re.fullmatch(r"SCREENSHOT_START:(\d+):(\d+):(\d+)", line)
        if not start:
            raise LinkUnsynced(f"malformed {line!r}: a frame of unknown length follows")
        w, h, size = (int(group) for group in start.groups())
        data = self.read_exact(size, time.monotonic() + DEVICE_STREAM_STALL + REPLY_TIMEOUT, since=self.reopens_at_send)
        if len(data) != size:
            self.no_reply(DEVICE_STREAM_STALL + REPLY_TIMEOUT)
            return f"short frame: {len(data)} of {size} bytes (the port went away)"
        end = self.reply(REPLY_TIMEOUT)
        if end is None:
            return "no SCREENSHOT_END (the port went away)"
        if end != "SCREENSHOT_END":
            return end
        if path is None:
            return None
        from PIL import Image  # only shot: needs Pillow

        try:
            image = Image.frombytes("1", (w, h), data)
        except ValueError:
            return f"a frame of {size} bytes does not fill {w}x{h}"
        if rotate:
            image = image.rotate(rotate, expand=True)
        try:
            image.save(path)
        except OSError as error:  # a folder that is not there, no room: the link itself is fine
            return f"cannot save {path}: {error}"
        return None

    def page(self, path):
        """CMD:PAGE into `path`, one PAGE_ line a line. Returns None, or what went wrong."""
        self.send("PAGE")
        lines = []
        # Each line within REPLY_TIMEOUT of the one before: a dump of a dense page is long, a stalled one is not.
        while (line := self.reply(REPLY_TIMEOUT)) is not None:
            if line.startswith("CMD_ERROR"):
                return line
            lines.append(line)
            if line.startswith(("PAGE_END", "PAGE_ERROR")):
                break
        if not lines:
            return "no reply (the port went away)"
        if lines[-1].startswith("PAGE_ERROR"):
            return lines[-1]
        if not lines[-1].startswith("PAGE_END"):
            return f"no PAGE_END after {len(lines)} lines (the port went away)"
        with open(path, "w", encoding="utf-8", newline="\n") as f:
            f.write("\n".join(lines) + "\n")
        damage = check_page(lines)
        if damage:
            return f"the dump is not whole ({damage}; bytes lost on the link?), written to {path} as it came"
        start = split_fields(lines[0][len("PAGE_START:"):])
        text_lines = sum(line.startswith("PAGE_LINE:") for line in lines)
        words = sum(line.startswith("PAGE_W:") for line in lines)
        images = sum(line.startswith("PAGE_IMAGE:") for line in lines)
        boxes = sum(line.startswith("PAGE_BOX:") for line in lines)
        print(f"page spine={start.get('spine')} page={start.get('page')} flow={start.get('flow')}: "
              f"{start.get('elements')} elements ({text_lines} lines, {images} images, {boxes} boxes), {words} words "
              f"-> {path}")
        return None

    def put(self, local, remote):
        """CMD:FS:PUT: the file in the chunks the device asks for, each acknowledged before the next."""
        with open(local, "rb") as f:
            data = f.read()
        crc = zlib.crc32(data) & 0xFFFFFFFF
        self.send(f"FS:PUT:{remote}:{len(data)}:{crc:08x}")
        started = time.monotonic()
        line = self.reply(REPLY_TIMEOUT)
        if not line or not line.startswith("FS_PUT_READY:"):
            return line or "no reply"
        ready = re.fullmatch(r"FS_PUT_READY:([1-9]\d*)", line)
        if not ready:
            raise LinkUnsynced(f"malformed {line!r}: the device waits for an upload whose pieces cannot be sized")
        chunk = int(ready.group(1))
        sent = 0
        while sent < len(data):
            piece = data[sent:sent + chunk]
            self._write(piece, f"FS:PUT:{remote}, the piece at byte {sent}")
            sent += len(piece)
            ack = self.reply(REPLY_TIMEOUT)
            if ack != f"FS_PUT_ACK:{sent}":
                return ack or f"no FS_PUT_ACK:{sent}"
        done = self.reply(REPLY_TIMEOUT)
        if not done or not done.startswith("FS_OK:put"):
            return done or "no FS_OK"
        seconds = time.monotonic() - started
        print(f"{done} ({len(data) / 1024 / max(seconds, 0.001):.0f} KB/s)")
        return None

    def get(self, remote, local, retries=0):
        """CMD:FS:GET into `local`, written only when its size and CRC32 match what the device announced; after a
        failure, tried again up to `retries` times."""
        for attempt in range(retries + 1):
            error = self._get_once(remote, local)
            # Only a damaged transfer is worth repeating; the device's own refusals (not found, protected, no
            # memory, ...) come back the same every time.
            if error is None or attempt == retries or error.startswith("FS_ERROR:") and "stalled" not in error:
                return error
            print(f"GET {remote}: {error}; trying again ({attempt + 1} of {retries})")
        return None

    def _get_once(self, remote, local):
        self.send(f"FS:GET:{remote}")
        line = self.reply(reply_timeout(f"FS:GET:{remote}"))
        if not line or not line.startswith("FS_GET_START:"):
            return line or "no reply"
        start = re.fullmatch(r"FS_GET_START:(\d+):([0-9a-fA-F]{1,8}):([1-9]\d*)", line)
        if not start:
            # The first piece follows at once, raw, of a size this line was to give; its answer would come straight
            # after its last byte, not on a line of its own.
            raise LinkUnsynced(f"malformed {line!r}: a piece of unknown length follows")
        size, crc, piece = int(start.group(1)), int(start.group(2), 16), int(start.group(3))
        started = time.monotonic()
        data = bytearray()
        next_pause = 1 << 20
        while len(data) < size:
            want = min(piece, size - len(data))
            got = self.read_bulk(want, GET_PIECE_IDLE)
            data += got
            if len(got) < want:
                return self._abandon_get(f"short piece at byte {len(data) - len(got)}: {len(got)} of {want} bytes "
                                         f"({len(data)} of {size} received)", got)
            # The device sends the next piece only now.
            self._write(GET_ACK, f"FS:GET:{remote}, the acknowledgement of byte {len(data)}")
            if self.read_pause and len(data) >= next_pause:
                time.sleep(self.read_pause)  # a slow host, for testing: the next piece waits in the host's buffer
                next_pause += 1 << 20
        end = self.reply(REPLY_TIMEOUT)
        mine = zlib.crc32(data) & 0xFFFFFFFF
        if end != "FS_GET_END":
            return f"{end or 'no FS_GET_END'} (received {len(data)} of {size} bytes, crc {mine:08x})"
        if mine != crc:
            return f"crc mismatch: received {len(data)} of {size} bytes, crc {mine:08x}, the device sent {crc:08x}"
        with open(local, "wb") as f:
            f.write(data)
        seconds = time.monotonic() - started
        print(f"{remote} -> {local}: {size} bytes, crc {crc:08x} ({size / 1024 / max(seconds, 0.001):.0f} KB/s)")
        return None

    def _abandon_get(self, reason, piece):
        """A piece came up short. If the device stopped with an error, it is in the piece; otherwise it waits for an
        acknowledgement that will not come: cancel, and read up to its answer, so the next command starts clean."""
        at = piece.find(b"FS_ERROR:")
        if at >= 0:
            told = piece[at:].split(b"\n", 1)[0].decode("utf-8", errors="replace").rstrip("\r")
            self.note(told)
            return f"{reason}; the device said {told}"
        self._write(GET_CANCEL, "the FS:GET cancel")
        # The device reads the cancel once it has sent the piece, or gives the stream up after its own stall.
        answer = self.reply(DEVICE_STREAM_STALL + REPLY_TIMEOUT)
        return f"{reason}; cancelled ({answer or 'no answer'})"

    def hash(self, remote, local=None):
        """CMD:FS:HASH, compared with `local` when given."""
        self.send(f"FS:HASH:{remote}")
        line = self.reply(reply_timeout(f"FS:HASH:{remote}"))
        print(line if line else f"NO REPLY to FS:HASH:{remote}")
        if not line or not line.startswith("FS_HASH:"):
            return line or "no reply"
        hashed = re.match(r"FS_HASH:([0-9a-f]{8}) (\d+)( |$)", line)
        if not hashed:
            return f"expected FS_HASH:<crc32hex> <size> <path>, got {line!r}"
        crc, size = hashed.group(1), int(hashed.group(2))
        if local is None:
            return None
        with open(local, "rb") as f:
            data = f.read()
        mine = f"{zlib.crc32(data) & 0xFFFFFFFF:08x}"
        if (crc, size) != (mine, len(data)):
            return f"differs from {local}: crc {mine}, {len(data)} bytes"
        print(f"matches {local}")
        return None


FILE_STEPS = ("put", "get", "hash", "mkdir", "mv")
STEP_KINDS = FILE_STEPS + ("cmd", "state", "check", "idle", "shot", "wait", "expect", "select", "page", "restart-ok")


def parse_file_step(kind, rest):
    """(what is wrong or None, the step's parts) of a put:, get:, hash:, mkdir: or mv:. A card path starts with '/' and
    holds no ':', so the step splits where a local path's drive letter cannot confuse it (see the module doc)."""
    if kind == "put":
        local, _, remote = rest.rpartition(":")
        ok = local and remote.startswith("/")
        return (None if ok else "expected put:<local>:/<remote>"), (local, remote)
    if kind == "get":
        remote, _, local = rest.partition(":")
        # A trailing ":<n>" is the retry count; a Windows file name cannot hold ':', so it cannot be part of the path.
        retries = 0
        head, _, tail = local.rpartition(":")
        if head and re.fullmatch(r"[0-9]+", tail):
            local, retries = head, int(tail)
        ok = remote.startswith("/") and local
        return (None if ok else "expected get:/<remote>:<local>[:<retries>]"), (remote, local, retries)
    if kind == "hash":
        remote, _, local = rest.partition("=")
        return (None if remote.startswith("/") else "expected hash:/<remote>[=<local>]"), (remote, local)
    if kind == "mkdir":
        return (None if rest.startswith("/") else "expected mkdir:/<remote>"), (rest,)
    source, _, target = rest.partition(":")
    ok = source.startswith("/") and target.startswith("/")
    return (None if ok else "expected mv:/<from>:/<to>"), (source, target)


def file_step(device, kind, rest):
    """page:, put:, get:, hash:, mkdir:, mv:. Returns None, or what went wrong."""
    if kind == "page":
        return device.page(native_path(rest))
    error, parts = parse_file_step(kind, rest)
    if error:
        return error
    if kind == "put":
        return device.put(native_path(parts[0]), parts[1])
    if kind == "get":
        return device.get(parts[0], native_path(parts[1]), parts[2])
    if kind == "hash":
        return device.hash(parts[0], native_path(parts[1]) if parts[1] else None)
    command = f"FS:MKDIR:{parts[0]}" if kind == "mkdir" else f"FS:MV:{parts[0]}:{parts[1]}"
    reply = device.command(command)
    print(reply if reply else f"NO REPLY to {command}")
    return None if reply and reply.startswith("FS_OK:") else (reply or "no reply")


def run(device, steps, rotate, keep_going=False, watch_boot=False):
    """Runs the steps. With `watch_boot` the boot number is asked for before the first step that sends something,
    after every idle step and at the end (see "Restarts" in the module doc)."""
    state = {}
    all_ok = True
    for number, step in enumerate(steps, 1):
        kind = step.partition(":")[0]
        try:
            if watch_boot and device.boot is None and kind not in ("wait", "expect", "restart-ok"):
                device.check_boot()
            ok, state = run_step(device, step, rotate, state)
            # Not after a command that restarts it: one sent right behind REBOOT gets no reply.
            if watch_boot and device.boot and (kind == "idle" or (number == len(steps) and not device.restart_ok)):
                device.check_boot()
            device.check_restart_line()
        except DeliveryUncertain as error:
            # Not sent again: the device may have taken it before the port went away, and a press or a file write
            # must not happen twice.
            print(f"DELIVERY UNCERTAIN: {error} (port reopened, not resent)")
            ok = False
        except DeviceRestarted as error:
            # --keep-going or not: the steps to come are meant for a screen that is gone.
            print(f"DEVICE RESTARTED: {error} (expected? put a restart-ok step before it)")
            print(f"step failed: {step}")
            return False
        except LinkUnsynced as error:
            # --keep-going or not: a reply still to come could be taken by the next command of its name.
            print(f"LINK UNSYNCED: {error}; a late reply could be taken by the next command of its name, so the run "
                  f"stops")
            print(f"step failed: {step}")
            return False
        if not ok:
            print(f"step failed: {step}")
            all_ok = False
            if not keep_going:
                return False
    return all_ok


def step_error(step):
    """What is wrong with a step's own text, or None. Every step is checked before the first one runs, so a typo in
    the last does not show only once the others have run."""
    kind, _, rest = step.partition(":")

    def bad_seconds(text):
        try:
            value = float(text)
        except ValueError:
            return True
        return not (math.isfinite(value) and value >= 0)  # inf would wait for ever

    def bad_pattern(text):
        try:
            re.compile(text)
        except re.error:
            return True
        return False

    if kind not in STEP_KINDS:
        return f"unknown step {step!r}"
    if kind in ("state", "restart-ok") and step != kind:
        return f"{kind} takes nothing after it, got {step!r}"
    if kind in ("cmd", "shot", "page") and not rest.strip():
        return f"{kind}: needs {'a command' if kind == 'cmd' else 'a file to write'}"
    if kind == "idle" and not re.fullmatch(r"idle(:\d+)?(:SCREEN)?", step):
        return f"expected idle[:<ms>[:SCREEN]], got {step!r}"
    if kind == "check" and not rest.partition("=")[1]:
        return f"expected check:<key>=<regex>, got {step!r}"
    if kind in FILE_STEPS:
        return parse_file_step(kind, rest)[0]
    if kind == "wait" and bad_seconds(rest):
        return f"wait:<seconds> takes a number of seconds, got {rest!r}"
    if kind == "expect":
        pattern, _, seconds = rest.rpartition(":")
        if bad_seconds(seconds):
            return f"expect:<regex>:<seconds> takes a number of seconds, got {seconds!r}"
        if bad_pattern(pattern):
            return f"expect: {pattern!r} is no regular expression"
    if kind == "check" and bad_pattern(rest.partition("=")[2]):
        return f"check: {rest.partition('=')[2]!r} is no regular expression"
    if kind == "select" and bad_pattern(rest.partition(":")[0]):
        return f"select: {rest.partition(':')[0]!r} is no regular expression"
    return None


def run_step(device, step, rotate, state):
    """One step. Returns whether it passed, and the STATE fields `check:` reads from then on."""
    kind, _, rest = step.partition(":")
    ok = True
    if kind == "cmd" and rest.strip().split(":")[0] == "SCREENSHOT":
        # The frame's bytes follow the first line: read them, so they do not stay on the line (shot: saves them).
        error = device.screenshot(None, rotate)
        print("SCREENSHOT_END (not saved: shot:<file.png> saves it)" if error is None else error)
        ok = error is None
    elif kind == "cmd":
        until = next((end for start, end in MULTI_LINE.items() if rest.strip().startswith(start)), None)
        lines = []
        reply = device.command(rest, until=until, lines=lines)
        for line in lines:
            print(line)
        print(reply if reply else f"NO REPLY to {rest} (the port went away)")
        ok = bool(reply) and not failed(reply)
    elif kind == "state":
        state = {}  # a check: after a failed state step must not pass on the fields of an older one
        reply = device.command("STATE")
        print(reply if reply else "NO REPLY to STATE (the port went away)")
        ok = bool(reply) and reply.startswith("STATE:")
        if ok:
            state = split_fields(reply[len("STATE:"):])
    elif kind == "check":
        key, _, pattern = rest.partition("=")
        value = state.get(key)
        ok = value is not None and re.fullmatch(pattern, value) is not None
        print(f"check {key}={value!r} ~ /{pattern}/: {'ok' if ok else 'FAILED'}")
    elif kind == "idle":
        reply = device.command("IDLE" + (":" + rest if rest else ""))
        print(reply if reply else "NO REPLY to IDLE (the port went away)")
        ok = bool(reply) and reply.startswith("IDLE:")
    elif kind == "shot":
        path = native_path(rest)
        error = device.screenshot(path, rotate)
        print(f"screenshot -> {path}" if error is None else f"SCREENSHOT FAILED: {error}")
        ok = error is None
    elif kind == "select":
        pattern, _, most = rest.partition(":")
        presses = int(most) if re.fullmatch(r"[0-9]+", most) else 40
        ok = False
        for press in range(presses + 1):
            reply = device.command("STATE")
            fields = split_fields(reply[len("STATE:"):]) if reply and reply.startswith("STATE:") else {}
            if re.fullmatch(pattern, fields.get("label", "")):
                state = fields
                ok = True
                print(f"selected {fields.get('label')!r} after {press} presses")
                break
            if press == presses:
                break
            # One press at a time: presses sent back to back reach the list faster than it redraws, and it
            # moves further than asked.
            device.command("BTN:DOWN")
            device.command("IDLE:5000")
        if not ok:
            print(f"NOT SELECTED: {pattern} (last label {fields.get('label')!r})")
    elif kind in ("page", "put", "get", "hash", "mkdir", "mv"):
        error = file_step(device, kind, rest)
        if error:
            print(f"{kind.upper()} FAILED: {error}")
        ok = error is None
    elif kind == "restart-ok":
        device.restart_ok = True
    elif kind == "wait":
        end = time.monotonic() + float(rest)
        while device.read_line(end) is not None:
            pass
    elif kind == "expect":
        pattern, _, seconds = rest.rpartition(":")
        end = time.monotonic() + float(seconds)
        found = None
        while (line := device.read_line(end)) is not None:
            if re.search(pattern, line):
                found = line
                break
        print(f"matched: {found}" if found else f"NOT SEEN: {pattern}")
        ok = found is not None
    else:
        print(f"unknown step {step!r}")
        ok = False
    return ok, state


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--port", default="/dev/ttyACM0",
                    help="the reader's serial port, or tcp:<address> for the network test port")
    ap.add_argument("--key", default=NET_KEY_FILE,
                    help="the file with the network test port's key (default: %(default)s)")
    ap.add_argument("--log", default=None, help="append the device's output here, timestamped")
    ap.add_argument("--rotate", type=int, default=None,
                    help="rotate screenshots by this many degrees (default: upright, by STATE's orientation; "
                         "0 keeps the panel's native frame)")
    ap.add_argument("--script", default=None, help="read steps from this file, one per line")
    ap.add_argument("--keep-going", action="store_true", help="run every step even after one failed")
    ap.add_argument("--read-pause", type=float, default=0.0,
                    help="get: stops reading this many seconds after every MB, as a slow host would (a test of the "
                         "device's pacing)")
    ap.add_argument("steps", nargs="*")
    args = ap.parse_args()

    steps = list(args.steps)
    if args.script:
        with open(args.script, encoding="utf-8") as f:
            steps += [s.strip() for s in f if s.strip() and not s.lstrip().startswith("#")]
    if not steps:
        ap.error("no steps given")
    # Labels, chapter titles and popups may be in any script: a console's code page must not stop the run.
    sys.stdout.reconfigure(encoding="utf-8", errors="replace")
    bad = [(number, error) for number, step in enumerate(steps, 1) if (error := step_error(step))]
    for number, error in bad:
        print(f"BAD STEP {number}: {error}")
    if bad:
        sys.exit("nothing was sent")

    net_key = None
    if args.port.startswith("tcp:"):
        try:
            with open(native_path(args.key), encoding="ascii") as f:
                net_key = f.readline().strip().encode()
        except OSError as e:
            sys.exit(f"no key for the network test port: {e}")
    device = Device(args.port, native_path(args.log) if args.log else None, net_key)
    device.read_pause = args.read_pause
    try:
        ok = run(device, steps, args.rotate, args.keep_going, watch_boot=True)
    finally:
        # Whatever went wrong, the port closes RTS before DTR: an exception that closed it plainly would reset the
        # device (see close()).
        device.close()
    sys.exit(0 if ok else 1)


if __name__ == "__main__":
    main()
