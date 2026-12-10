#!/usr/bin/env python3
"""The SSD1677's RAM ping-pong, read back (#1067): does the controller keep RED, the plane a FAST diffs against, as the
frame on the glass by itself? Drives the reader over USB serial (tools/devctl.py) and reads both controller planes
with CMD:EPD after each step (docs/serial-test-api.md). Needs a dev build on an X4 (`default`) or on a Picco with an
SSD1677 panel (`picco`).

    tools/plane_check.py --port COM5 --book local.epub [--mode check|negative|trust] [--log FILE]
    tools/plane_check.py --port COM5 --once [--mode check|negative|trust]

The book goes to the card under a new name each run (/test/plane-check-<time>.epub), so none of its chapters is laid
out yet and a turn into the next one runs a build, and it is removed at the end (its cache folder stays). Pick one
whose first chapters are short. --once reads the planes of what is on the glass now, after steps taken by hand (Book Search, which needs typed
text, is not driven here).

Steps, each followed by CMD:EPD:
  home      Home
  open      the book at spine item 1
  turns     five page turns forward (FAST)
  popup     the reader bars opened and closed
  aa        Text Anti-Aliasing on, two turns (a gray pass and its cleanup), the setting put back
  chapter   turns until the next spine item: a build, with its popup, the secondary lent or released
  lend      a standing lend (CMD:LEND:STANDING), a turn under it, the lend ended
  dark      Dark Mode on, two turns, Dark Mode put back (inverted frames)
  wake      the sleep screen (CMD:SLEEP:SCREEN: an absolute gray frame, not tracked; read as `sleep`), then Home

Modes:
  check     ping-pong on: as the boot left it (on every X4 seen so far), or turned on first where it reads off (a
            Picco whose OTP leaves it off). Where the firmware knows the frame on the glass, RED must hold it after
            every step.
  negative  ping-pong cleared first (CMD:EPD:PINGPONG:OFF). The firmware still writes RED itself, so the glass stays
            clean, but a FAST given the host's previous frame leaves RED one frame behind: some step must show RED
            differing from the glass, or the read-back cannot see a stale RED and proves nothing.
  trust     ping-pong on as for check, then CMD:EPD:TRUST:ON: the firmware stops writing RED and treats the panel as the
            X3's. The rule of check. The read-back sees RAM, not ink: watch the glass as well.

A run reads the planes once before it starts (`start`) and ends with trust off and ping-pong as that read found it;
restart the device if it breaks off before. It changes the settings it uses (Text Anti-Aliasing, Dark Mode) and puts
them back.
"""
import argparse
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))  # tools/, for devctl
import devctl  # noqa: E402

FRAME_BYTES = 48000  # one plane of an 800x480 panel: the X4's, the Picco's
SETTLE_MS = 60000  # CMD:IDLE's wait after a step: a chapter build included


class StepFailed(Exception):
    pass


class Session:
    def __init__(self, device):
        self.device = device

    def cmd(self, text):
        reply = self.device.command(text)
        if not reply or devctl.failed(reply):
            raise StepFailed(f"CMD:{text}: {reply or 'no reply'}")
        return reply

    def idle(self):
        if not self.cmd(f"IDLE:{SETTLE_MS}").startswith("IDLE:"):
            raise StepFailed("CMD:IDLE: unexpected reply")

    def state(self):
        return devctl.split_fields(self.cmd("STATE")[len("STATE:"):])

    def turn(self, count=1):
        for _ in range(count):
            self.cmd("BTN:RIGHT")
            self.idle()

    def setting(self, key):
        return devctl.split_fields(self.cmd(f"GET:{key}")[len("GET:"):]).get(key)

    def planes(self):
        reply = self.cmd("EPD")
        if not reply.startswith("EPD_PLANES:"):
            raise StepFailed(f"CMD:EPD: {reply}")
        return devctl.split_fields(reply[len("EPD_PLANES:"):])


def step_home(s, book):
    s.cmd("ACT:HOME")
    s.idle()


def step_open(s, book):
    s.cmd(f"ACT:READER:{book}@1:1")
    s.idle()


def step_turns(s, book):
    s.turn(5)


def step_popup(s, book):
    s.cmd("BTN:CONFIRM")
    s.idle()
    s.cmd("BTN:BACK")
    s.idle()


def with_setting(s, key, value, body):
    before = s.setting(key)
    s.cmd(f"SET:{key}={value}")
    s.idle()
    try:
        body()
    finally:
        if before is not None:
            s.cmd(f"SET:{key}={before}")
            s.idle()


def step_aa(s, book):
    with_setting(s, "textAntiAliasing", 1, lambda: s.turn(2))


def step_chapter(s, book):
    spine = s.state().get("spine", "")
    for _ in range(200):
        s.turn()
        if s.state().get("spine", "") != spine:
            return
    raise StepFailed(f"still in spine item {spine} after 200 turns: pick a book with shorter chapters")


def step_lend(s, book):
    s.cmd("LEND:STANDING")
    s.turn()
    reply = s.cmd("LEND")
    if "held=1" in reply:  # the turn did not take it back
        s.cmd("LEND:END")
    s.idle()


def step_dark(s, book):
    with_setting(s, "darkMode", 1, lambda: s.turn(2))


def step_sleep(s, book):
    s.cmd("SLEEP:SCREEN")
    s.idle()
    on_sleep_screen = s.planes()
    s.cmd("ACT:HOME")
    s.idle()
    return [("sleep", on_sleep_screen)]


# Each step may return read-backs taken on the way; the one after it carries its name.
STEPS = [("home", step_home), ("open", step_open), ("turns", step_turns), ("popup", step_popup), ("aa", step_aa),
         ("chapter", step_chapter), ("lend", step_lend), ("dark", step_dark), ("wake", step_sleep)]


def judge(mode, p):
    """What is wrong with one read-back, or None. A frame the firmware does not track is reported, not judged."""
    if p.get("bytes") != str(FRAME_BYTES):
        return f"a plane read gave {p.get('bytes')} bytes, not {FRAME_BYTES}"
    if mode == "negative" or p.get("shown") == "none":
        return None
    if p.get("redShown") != "0":
        return f"RED differs from the frame on the glass in {p.get('redShown')} bytes"
    return None


def show(name, p, problem):
    fields = " ".join(f"{k}={p.get(k)}" for k in ("redShown", "bwShown", "redWrite", "bwWrite", "pp", "trust",
                                                    "current", "secondary", "inverted", "frames", "ms"))
    same = "red=bw" if p.get("red") == p.get("bw") else "red!=bw"
    verdict = "untracked" if p.get("shown") == "none" else ("FAIL: " + problem if problem else "ok")
    print(f"{name:8} {same:7} {fields}  {verdict}")


def prepare(s, mode, start):
    """Sets the panel up for the mode, from the read-back taken first; returns what went wrong, or None."""
    if mode == "negative":
        reply = s.cmd("EPD:PINGPONG:OFF")
        return None if "ok=1" in reply and "pp=0" in reply else f"ping-pong not cleared: {reply}"
    if start.get("pp") != "1":
        reply = s.cmd("EPD:PINGPONG:ON")
        print(f"ping-pong read off; turned on: {reply}")
        if "ok=1" not in reply or "pp=1" not in reply:
            return f"ping-pong not set: {reply}"
    if mode == "trust":
        reply = s.cmd("EPD:TRUST:ON")
        return None if "trust=1" in reply else f"no trust: {reply}"
    return None


def tidy(s, remote, boot_pp):
    """Trust off, ping-pong as the run found it, Home, the book off the card; each tried whatever the last did."""
    pingpong = "EPD:PINGPONG:ON" if boot_pp else "EPD:PINGPONG:OFF"
    for text in ("EPD:TRUST:OFF", pingpong, "ACT:HOME", f"IDLE:{SETTLE_MS}", f"FS:RM:{remote}"):
        try:
            print(s.cmd(text))
        except StepFailed as error:
            print(f"TIDY FAILED: {error}; restart the device, and remove {remote} if it is still there")


def run(s, mode, book):
    results = []
    for name, step in STEPS:
        for checkpoint, p in (step(s, book) or []) + [(name, s.planes())]:
            results.append((checkpoint, p))
            show(checkpoint, p, judge(mode, p))
    failed = [name for name, p in results if judge(mode, p)]
    if mode == "negative":
        stale = [name for name, p in results if p.get("redShown") not in ("0", "-", None)]
        print(f"steps with RED behind the glass: {', '.join(stale) or 'none'}")
        if not stale:
            print("NEGATIVE CONTROL FAILED: the read-back never saw a stale RED with ping-pong off")
            return False
    if failed:
        print(f"FAILED: {', '.join(failed)}")
        return False
    print("passed" + ("; now look at the glass" if mode == "trust" else ""))
    return True


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--port", required=True)
    ap.add_argument("--log", default=None, help="append the device's output here, timestamped")
    ap.add_argument("--mode", choices=("check", "negative", "trust"), default="check")
    ap.add_argument("--book", help="a local EPUB, uploaded under a new name for this run")
    ap.add_argument("--once", action="store_true", help="only read the planes of what is on the glass now")
    args = ap.parse_args()
    if not args.once and not args.book:
        ap.error("--book is needed unless --once")

    device = devctl.Device(args.port, args.log)
    s = Session(device)
    try:
        if args.once:
            p = s.planes()
            problem = judge(args.mode, p)
            show("once", p, problem)
            return 1 if problem else 0
        remote = f"/test/plane-check-{time.strftime('%Y%m%d-%H%M%S')}.epub"
        error = device.put(devctl.native_path(args.book), remote)
        if error:
            print(f"upload failed: {error}")
            return 1
        boot_pp = True
        try:
            start = s.planes()
            boot_pp = start.get("pp") == "1"
            print("before the mode is set:")
            show("start", start, judge(args.mode, start) if args.mode == "check" else None)
            problem = prepare(s, args.mode, start)
            if problem:
                print(problem)
                return 1
            return 0 if run(s, args.mode, remote) else 1
        except StepFailed as error:
            print(f"STEP FAILED: {error}")
            return 1
        finally:
            tidy(s, remote, boot_pp)
    except StepFailed as error:
        print(f"STEP FAILED: {error}")
        return 1
    finally:
        device.close()


if __name__ == "__main__":
    sys.exit(main())
