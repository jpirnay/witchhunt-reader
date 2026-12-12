#!/usr/bin/env python3
"""Does the X4's SSD1677 keep its previous-frame plane (RED) as the frame on the glass by itself, with RAM ping-pong
on, so that the firmware could stop writing it and give up the second framebuffer as the X3 does? A test that can
answer no as well as yes: the X4 on the camera stand, a `default` build with the plane diagnostics (CMD:EPD).

    tools/camera-lab/x4_pingpong.py --port /dev/serial/by-id/...X4... --book odyssey.epub [--out DIR] [--arms ...]

Each arm sets the panel up one way and runs the same steps:

  today       ping-pong on, the trust off (EPD:TRUST:OFF): the driver writes RED from the host's frame around every
              FAST and the reader plans as for an X4 whose RED the host loads, as before the kept-plane baseline
  trust       ping-pong on, the trust on (EPD:TRUST:ON, what a kept-plane build boots with): RED is left to the
              controller where the facade knows it current, and the reader treats the X4 as the X3
  fault       ping-pong off and still no RED writes (EPD:TRUST:FORCE): nothing keeps RED, so the glass has to go
              wrong. If it does not, the suite cannot see what it is looking for and its pass means nothing.
  hostwrites  ping-pong off, the driver writing RED (today's code on a panel whose bit is off): clean glass, RED
              one frame behind in the read-back

The steps:

  blocks      full-frame FASTs drawn with CMD:LAB:DRAW:FAST, a black block moving over 8 cells of a white frame,
              then a white block over a black one, then FASTs between HALF and FULL refreshes. Both planes are read
              after each and compared with the frames as computed here. One photograph after each run: the cells the
              block left must be as clean as the panel.
  lut         (ping-pong on only) a refresh through a custom LUT that drives nothing (the one-pass text frame's
              0xCC sequence): does ping-pong move the planes after it too?
  text        reader pages, 7 FAST turns in a row with Text Anti-Aliasing off, Fast (one-pass) and Two pass, and in
              Dark Mode. The pages are screenshotted on a first walk; the measured walk takes no screenshot (one
              drops the pre-rendered page). A photograph after the last turn, and one after a HALF of the same page:
              how much of each older page still shows where the page is white.
  paths       the reader bars opened and closed, a chapter crossing while the next chapter is still being laid out,
              a standing lend with a turn under it, the sleep screen and Home: the read-back after each and
              photographs.
  freed       the second framebuffer given back to the heap (EPD:BUFFER:FREE) and 10 turns without it: heap, refresh
              modes, read-back, a photograph.
  idle        a page left for 40 s (the CPU at 10 MHz, the panel's rails down), then a turn.
  reboot      a restart: ping-pong and the trust as the boot leaves them; trust on, three turns, read-back.
  session     (today and trust) three chapter crossings on a fresh copy with the owner's Text Anti-Aliasing: how
              the builds took the buffer, how many FASTs became HALFs, page times, the lowest heap.

Writes DIR/report.json, DIR/report.md (the verdict), the photographs and screenshots, and the device log. Changes
Text Anti-Aliasing, Dark Mode and the refresh frequency and puts them back; uploads the book to /test/pp/ and removes it
and its caches at the end. Ping-pong and trust are put back as the boot leaves them (a restart does that as well).
"""
import argparse
import io
import json
import os
import re
import sys
import threading
import time
from pathlib import Path

os.environ.setdefault("LAB_BOARD", "x4")
HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))  # tools/, for devctl
sys.path.insert(0, str(HERE))
import numpy as np  # noqa: E402
from PIL import Image  # noqa: E402

import cam  # noqa: E402
import devctl  # noqa: E402
import film  # noqa: E402
import glass  # noqa: E402
import x4lab  # noqa: E402

W, H, WB = 800, 480, 100
FRAME = W * H // 8
ARMS = {
    "today": ("TRUST:OFF", "PINGPONG:ON"),
    "trust": ("PINGPONG:ON", "TRUST:ON"),
    "fault": ("PINGPONG:OFF", "TRUST:FORCE"),
    "hostwrites": ("TRUST:OFF", "PINGPONG:OFF"),
}
# Per arm, the steps it runs: the fault arm only as long as it takes to show the failure.
PLAN = {
    "today": ("blocks", "lut", "text", "paths", "freed", "session"),
    "trust": ("blocks", "lut", "text", "paths", "freed", "idle", "session", "reboot"),
    "fault": ("blocks", "text0"),
    "hostwrites": ("blocks", "text0"),
}
CELLS = [(60 + 180 * (i % 4), 60 + 220 * (i // 4), 140, 140) for i in range(8)]
TEXT_SPINE, TEXT_PAGE, TURNS = 9, 3, 7
STATUS_ROWS = 40  # the status bar, along the panel's long edge the reader puts it on: masked out of the text fits
GHOST_MARGIN = 0.03  # trust may leave this much more of an older page than today's code, as a share of black
FAULT_FLOOR = 0.3  # the forced fault must leave at least this much, or the suite cannot see a stale RED


class Stop(Exception):
    pass


def fnv(frame):
    h = 2166136261
    for b in frame:
        h = ((h ^ b) * 16777619) & 0xFFFFFFFF
    return f"{h:08x}"


def lab_frame(background, rects, plane="bw"):
    """A LAB:DRAW frame as the firmware fills it (lab::fill): bit set = white; code bit 0 is BW, bit 1 is RED."""
    bit = 1 if plane == "bw" else 2
    img = np.full((H, W), bool(background & bit))
    for x, y, w, h, code in rects:
        img[y : y + h, x : x + w] = bool(code & bit)
    return np.packbits(img, axis=1).tobytes()


class Camera:
    """The stand's camera, streaming; still() averages frames whose light came after it was asked."""

    def __init__(self, exposure, gain):
        cam.lock("/dev/video0", exposure, gain)
        self.stream = film.Stream("/dev/video0", film.FILM_SIZE, film.FILM_FPS)
        self.frames, self.stop, self.fail = [], False, None
        self.lock = threading.Lock()
        self.thread = threading.Thread(target=self._run, daemon=True)
        self.thread.start()

    def _run(self):
        while not self.stop:
            f = self.stream.next()
            if f is None:
                self.fail = "no frame"
                continue
            with self.lock:
                self.frames = (self.frames + [f])[-40:]

    def still(self, count=10, settle=0.4):
        since = time.monotonic() + settle
        period = 1 / (self.stream.fps or 25)
        end = since + 15
        while time.monotonic() < end:
            with self.lock:
                fresh = [f for f in self.frames if f[0] - period >= since]
            if len(fresh) >= count:
                return np.mean([np.asarray(Image.open(io.BytesIO(f[2])).convert("L"), np.float64)
                                for f in fresh[:count]], axis=0)  # fmt: skip
            time.sleep(0.05)
        raise Stop(f"camera: no fresh frames ({self.fail})")

    def close(self):
        self.stop = True
        self.thread.join(3)
        self.stream.close()


class Suite:
    def __init__(self, args):
        self.args = args
        self.out = Path(args.out)
        self.out.mkdir(parents=True, exist_ok=False)
        self.lines = []
        self.d = devctl.Device(args.port, str(self.out / "device.log"))
        self.d.note = self._note(self.d.note)
        self.cam = Camera(args.exposure, args.gain)
        self.report = {"started": time.strftime("%Y-%m-%d %H:%M:%S"), "arms": {}, "checks": []}
        self.settings_before = {}
        self.panel = None
        self.white = self.black = None
        self.books = []

    def _note(self, inner):
        def note(line):
            self.lines.append((time.monotonic(), line))
            inner(line)

        return note

    # ---- device -------------------------------------------------------------------------------------------------

    def say(self, *a):
        print(time.strftime("%H:%M:%S"), *a, flush=True)

    def cmd(self, text, ok=None):
        r = self.d.command(text)
        if r is None or devctl.failed(r) or (ok and not re.search(ok, r)):
            raise Stop(f"CMD:{text} -> {r}")
        return r

    def idle(self, ms=90000):
        self.cmd(f"IDLE:{ms}:SCREEN")
        self.cmd(f"IDLE:{ms}")

    def pump(self, seconds, pattern=None, since=None):
        """Reads the device's lines for up to `seconds`; with `pattern`, until a line after `since` matches it."""
        since = len(self.lines) if since is None else since
        end = time.monotonic() + seconds
        while time.monotonic() < end:
            if pattern and any(re.search(pattern, l) for _, l in self.lines[since:]):
                return True
            self.d.read_line(min(end, time.monotonic() + 0.2))
        return bool(pattern and any(re.search(pattern, l) for _, l in self.lines[since:]))

    def state(self):
        return devctl.split_fields(self.cmd("STATE")[len("STATE:") :])

    def need(self, activity):
        s = self.state()
        if s.get("activity") != activity:
            raise Stop(f"on {s.get('activity')}, wanted {activity}: {s}")
        return s

    def btn(self, key):
        self.cmd(f"BTN:{key}")
        self.idle()

    def set(self, key, value):
        if key not in self.settings_before:
            self.settings_before[key] = devctl.split_fields(self.cmd(f"GET:{key}")[4:]).get(key)
            (self.out / "settings-before.json").write_text(json.dumps(self.settings_before))
        self.cmd(f"SET:{key}={value}")
        self.idle()

    def planes(self, frame=None, previous=None):
        """Both planes read back. With `frame` (bytes as the panel holds them), RED and BW are also compared with it
        and with `previous` here, not only with what the firmware tracks."""
        p = devctl.split_fields(self.cmd("EPD", ok="^EPD_PLANES:")[len("EPD_PLANES:") :])
        if frame is not None:
            want = fnv(frame)
            p["redIsFrame"] = p["red"] == want
            p["bwIsFrame"] = p["bw"] == want
            if previous is not None:
                p["bwIsPrevious"] = p["bw"] == fnv(previous)
                p["redIsPrevious"] = p["red"] == fnv(previous)
        return p

    def shot(self, name):
        path = self.out / f"{name}.png"
        for _ in range(3):
            try:
                r = self.d.screenshot(str(path), 0)
            except devctl.LinkUnsynced as e:
                # Seen once in 60-odd frames (2026-12-11): SCREENSHOT_START, then none of the 48,000 bytes, the device
                # answering everything after. The frame's bytes that did come are dropped and the link checked.
                r = str(e)
                self.pump(5)
                self.d.buf = b""
                self.d.drain()
                self.need(self.state().get("activity"))
            if r is None:
                return ~np.asarray(Image.open(path).convert("1"))
            self.say("screenshot", name, r)
            time.sleep(0.5)
        raise Stop(f"screenshot {name}: {r}")

    def photo(self, name):
        self.idle()
        a = self.cam.still()
        Image.fromarray(np.clip(a * 256, 0, 65535).astype(np.uint16)).save(self.out / f"{name}.png")
        return a

    def check(self, ok, what, **data):
        self.report["checks"].append({"ok": bool(ok), "what": what, **data})
        self.say("PASS" if ok else "FAIL", what, json.dumps(data, default=str)[:300])

    def arm(self, name):
        replies = [self.cmd(f"EPD:{c}") for c in ARMS[name]]
        p = self.planes()
        want_pp = "0" if name in ("fault", "hostwrites") else "1"
        want_trust = "1" if name in ("trust", "fault") else "0"
        if p.get("pp") != want_pp or p.get("trust") != want_trust:
            raise Stop(f"arm {name}: {replies} -> pp={p.get('pp')} trust={p.get('trust')}")
        # A Dark Mode change reaches the panel with the next screen drawn: an inverted Home turns every lab frame over.
        if p.get("inverted") != "0":
            raise Stop("the panel is inverted (Dark Mode left on a screen): go to a screen drawn with it off first")
        self.say("arm", name, replies)

    def lab(self, mode, background, rects):
        body = ";".join(f"{x},{y},{w},{h},{c}" for x, y, w, h, c in rects)
        self.cmd(f"LAB:DRAW:{mode}:{background}:{body}", ok="^LAB_OK")

    # ---- calibration --------------------------------------------------------------------------------------------

    def calibrate(self):
        self.cmd("LAB:DRAW:FULL:1:", ok="^LAB_OK")
        white = self.cam.still(count=16, settle=1.0)
        self.cmd("LAB:DRAW:FULL:1:" + film.mark_rectangles(), ok="^LAB_OK")
        marks = self.cam.still(count=16, settle=1.0)
        self.cmd("LAB:DRAW:FULL:0:", ok="^LAB_OK")
        black = self.cam.still(count=16, settle=1.0)
        to8 = lambda a: Image.fromarray(np.clip(a, 0, 255).astype(np.uint8))  # noqa: E731
        fit = film.find_panel(to8(white), to8(marks))
        self.panel = glass.Panel(fit["coefficients"])
        for name, a in (("cal-white", white), ("cal-marks", marks), ("cal-black", black)):
            to8(a).save(self.out / f"{name}.png")
        self.white_photo, self.black_photo = white, black
        self.report["calibration"] = {"marks": fit["marks"], "miss_px": fit["miss_px"]}
        self.say("panel found; orientation mark", fit["miss_px"], "px off")

    def dark(self, photo):
        p = self.panel
        return glass.darkness(p.flat(photo), p.flat(self.white_photo), p.flat(self.black_photo))

    def settle_on(self, photo, ink, inverted=False):
        try:
            left = self.panel.settle(photo, ink, rounds=2 if self.panel.dx.any() else 4, inverted=inverted)
        except ValueError as e:
            raise Stop(str(e)) from e
        if left[1] > 0.6:
            raise Stop(f"the photograph does not lie on the page: {left} panel px left")
        return left

    # ---- steps --------------------------------------------------------------------------------------------------

    def step_blocks(self, arm):
        out = {}
        for name, background, block in (("black-on-white", 1, 0), ("white-on-black", 0, 1)):
            self.lab("FULL", background, [])
            prev = lab_frame(background, [])
            reads = []
            for i, cell in enumerate(CELLS):
                rects = [(*cell, block)]
                self.lab("FAST", background, rects)
                frame = lab_frame(background, rects)
                p = self.planes(frame, prev)
                reads.append({k: p.get(k) for k in ("redIsFrame", "bwIsFrame", "bwIsPrevious", "redIsPrevious", "pp",
                                                     "trust", "redShown", "bwShown")})  # fmt: skip
                prev = frame
            photo = self.photo(f"{arm}-blocks-{name}")
            d = self.dark(photo)
            sign = 1 if background == 1 else -1
            inner = lambda c: d[c[1] + 14 : c[1] + c[3] - 14, c[0] + 14 : c[0] + c[2] - 14]  # noqa: E731
            ring = np.ones((H, W), bool)
            for x, y, w, h in CELLS:
                ring[max(0, y - 20) : y + h + 20, max(0, x - 20) : x + w + 20] = False
            ring[:12], ring[-12:], ring[:, :12], ring[:, -12:] = False, False, False, False
            paper = float(np.median(d[ring]))
            block_level = sign * (float(np.median(inner(CELLS[-1]))) - paper)
            trail = [round(sign * (float(np.median(inner(c))) - paper) / max(block_level, 0.2), 4) for c in CELLS[:-1]]
            out[name] = {"reads": reads, "trail": trail, "trail_max": max(trail), "block_level": round(block_level, 3)}
            self.say(arm, name, "trail per cell", trail, "RED = frame after", sum(r["redIsFrame"] for r in reads),
                     "of", len(reads))  # fmt: skip
        # FASTs between the refreshes that write both planes (HALF and FULL are display mode 1).
        sequence = ["HALF", "FAST", "FAST", "FULL", "FAST", "HALF", "FAST", "FAST"]
        prev, reads = None, []
        for i, mode in enumerate(sequence):
            rects = [(*CELLS[i], 0)]
            self.lab(mode, 1, rects)
            frame = lab_frame(1, rects)
            p = self.planes(frame, prev)
            reads.append({"mode": mode, **{k: p.get(k) for k in ("redIsFrame", "bwIsFrame", "bwIsPrevious")}})
            prev = frame
        out["between-clean"] = {"reads": reads}
        self.photo(f"{arm}-blocks-between-clean")
        # Assumption S1677 "mode 2 drives only pixels whose BW and RED differ": a FAST of the frame RED holds.
        self.lab("FULL", 1, [])
        self.lab("FAST", 1, [(*CELLS[0], 0)])
        self.lab("FAST", 1, [])
        p = self.planes(lab_frame(1, []))
        d = self.dark(self.photo(f"{arm}-blocks-back-to-white"))
        c = CELLS[0]
        left = float(np.median(d[c[1] + 14 : c[1] + c[3] - 14, c[0] + 14 : c[0] + c[2] - 14]))
        out["back-to-white"] = {"block_left": round(left, 3), "redIsFrame": p.get("redIsFrame")}
        self.say(arm, "a FAST back to the white frame leaves", round(left, 3), "of the block")
        self.lab("FULL", 1, [])
        return out

    def step_lut(self, arm):
        """A custom-LUT refresh that drives nothing. Planes as written: BW from code bit 0, RED from bit 1."""
        self.cmd("LAB:LUT:" + x4lab.lut_hex([x4lab.RESTROW] * 4), ok="^LAB_OK")
        rects = [(*CELLS[1], 1), (*CELLS[2], 2)]
        bw, red = lab_frame(3, rects, "bw"), lab_frame(3, rects, "red")
        self.lab("LUT", 3, rects)
        p = self.planes()
        out = {"bw_is_written_bw": p["bw"] == fnv(bw), "red_is_written_red": p["red"] == fnv(red),
               "red_is_written_bw": p["red"] == fnv(bw), "bw_is_written_red": p["bw"] == fnv(red)}  # fmt: skip
        out["reading"] = ("swapped" if out["red_is_written_bw"] and out["bw_is_written_red"]
                          else "copied" if out["red_is_written_bw"] and out["bw_is_written_bw"]
                          else "left as written" if out["bw_is_written_bw"] and out["red_is_written_red"]
                          else "other")  # fmt: skip
        self.say(arm, "custom LUT: planes", out["reading"])
        self.lab("FULL", 1, [])
        return out

    def open_at(self, book, spine, page, settle=True):
        self.cmd(f"ACT:READER:{book}@{spine}:{page}")
        if settle:
            self.idle()
        else:  # the page on screen, the look-ahead build left running
            self.cmd("IDLE:90000:SCREEN")
        s = self.need("EpubReader")
        if not s["spine"].startswith(f"{spine}/") or not s["page"].startswith(f"{page}/"):
            raise Stop(f"opened at {s['spine']} {s['page']}, wanted {spine}:{page}")
        return s

    def text_run(self, arm, label, book):
        """The pages' ink from a first walk, then the measured walk."""
        self.open_at(book, TEXT_SPINE, TEXT_PAGE)
        inks = []
        for k in range(TURNS + 1):
            inks.append(self.shot(f"{arm}-{label}-page{k}"))
            if k < TURNS:
                self.btn("RIGHT")
        self.open_at(book, TEXT_SPINE, TEXT_PAGE)
        self.cmd("EPD:CLEAN", ok="EPD_CLEAN:ok")
        self.idle()
        m = len(self.lines)
        for _ in range(TURNS):
            self.btn("RIGHT")
        s = self.need("EpubReader")
        if not s["page"].startswith(f"{TEXT_PAGE + TURNS}/"):
            raise Stop(f"walk ended on page {s['page']}")
        p = self.planes()
        modes = [re.search(r"mode=(\w+)", l).group(1) for _, l in self.lines[m:] if "displayBuffer mode=" in l]
        onepass = sum("One-pass AA (composed)" in l for _, l in self.lines[m:])
        fast = self.photo(f"{arm}-{label}-turned")
        last = self.shot(f"{arm}-{label}-turned-shot")
        same = int((last != inks[-1]).sum())
        inverted = label == "dark"
        if inverted:  # the screenshot is the inverted frame, as the glass shows it: the text is its light pixels
            inks = [~ink for ink in inks]
        self.cmd("EPD:CLEAN", ok="EPD_CLEAN:ok")
        clean = self.photo(f"{arm}-{label}-clean")
        page = inks[-1]
        skip = np.zeros((H, W), bool)
        skip[-STATUS_ROWS:] = True
        settle = self.settle_on(clean, page, inverted)
        older = inks[-2::-1]
        fits = {}
        for name, photo in (("turned", fast), ("clean", clean)):
            d = self.dark(photo)
            fits[name] = {"ink": round(glass.ink_level(d, page, inverted), 3),
                          "older": [[round(v, 4), round(e, 4)] for v, e in glass.fit_ghost(d, page, older,
                                                                                         inverted=inverted,
                                                                                         skip=skip)]}  # fmt: skip
        net = [round(a[0] - b[0], 4) for a, b in zip(fits["turned"]["older"], fits["clean"]["older"])]
        out = {"planes": {k: p.get(k) for k in ("redShown", "bwShown", "pp", "trust", "secondary", "inverted")},
               "modes": modes, "onepass": onepass, "last_page_differs_px": same, "settle_px": settle, "fits": fits,
               "ghost_by_age": net}  # fmt: skip
        self.say(arm, label, "modes", modes, "one-pass", onepass, "RED vs glass", p.get("redShown"),
                 "ghost by age (newest first)", net)  # fmt: skip
        return out

    def step_text(self, arm, book, labels=("aa0", "aa1", "aa2", "dark")):
        out = {}
        self.set("refreshFrequencyPages", 60)
        for label in labels:
            self.set("textAntiAliasing", {"aa0": 0, "aa1": 1, "aa2": 2, "dark": 0}[label])
            self.set("darkMode", 1 if label == "dark" else 0)
            out[label] = self.text_run(arm, label, book)
        self.set("darkMode", 0)
        return out

    def step_paths(self, arm, book):
        out = {}
        self.set("textAntiAliasing", 0)
        self.open_at(book, TEXT_SPINE, TEXT_PAGE)
        under = self.shot(f"{arm}-paths-page")
        self.btn("CONFIRM")
        if self.state().get("bars") != "live":
            raise Stop("the reader bars did not open")
        bars = self.shot(f"{arm}-paths-bars")
        self.btn("BACK")
        self.need("EpubReader")
        p = self.planes()
        photo = self.photo(f"{arm}-paths-bars-closed")
        self.settle_on(photo, under)
        d = self.dark(photo)
        skip = np.zeros((H, W), bool)
        skip[-STATUS_ROWS:] = True
        out["bars"] = {"redShown": p.get("redShown"), "ghost": glass.fit_ghost(d, under, [bars & ~under], skip=skip)}
        # A crossing while the next chapter is still being laid out (build-through), as #1067's.
        m = len(self.lines)
        s, n = self.cross(book, 7)
        p = self.planes()
        photo = self.photo(f"{arm}-paths-crossed")
        landed = self.shot(f"{arm}-paths-crossed-shot")
        logs = [l for _, l in self.lines[m:]]
        out["crossing"] = {"at": [s["spine"], s["page"]], "redShown": p.get("redShown"),
                           "through": sum("through page turns" in l for l in logs),
                           "modes": [re.search(r"mode=(\w+)", l).group(1) for l in logs if "displayBuffer mode=" in l],
                           "halfNoBaseline": sum("no diff baseline" in l for l in logs)}  # fmt: skip
        # The pages shown on the way, from the now cached chapters, newest first.
        here_spine, here_page = int(s["spine"].split("/")[0]), int(s["page"].split("/")[0])
        older = []
        for back in range(1, 6):
            sp, pg = here_spine, here_page - back
            if pg < 1:
                sp, pg = 7, n + pg
            self.open_at(book, sp, pg)
            older.append(self.shot(f"{arm}-paths-crossed-older{back}"))
        self.settle_on(photo, landed)
        d = self.dark(photo)
        out["crossing"]["ghost_by_age"] = [round(v, 4) for v, _ in glass.fit_ghost(d, landed, older, skip=skip)]
        self.say(arm, "crossing", out["crossing"])
        # A standing lend with a turn under it.
        self.open_at(book, TEXT_SPINE, TEXT_PAGE)
        before = self.shot(f"{arm}-paths-lend-before")
        self.open_at(book, TEXT_SPINE, TEXT_PAGE)
        self.cmd("LEND:STANDING", ok="held=1")
        self.btn("RIGHT")
        if "held=1" in self.cmd("LEND"):
            self.cmd("LEND:END")
        self.idle()
        p = self.planes()
        photo = self.photo(f"{arm}-paths-lend")
        after = self.shot(f"{arm}-paths-lend-shot")
        self.settle_on(photo, after)
        d = self.dark(photo)
        out["lend"] = {"redShown": p.get("redShown"), "ghost": glass.fit_ghost(d, after, [before], skip=skip)}
        # The sleep screen, then Home.
        self.cmd("SLEEP:SCREEN")
        self.idle()
        p_sleep = self.planes()
        sleep = self.shot(f"{arm}-paths-sleep")
        self.cmd("ACT:HOME")
        self.idle()
        self.need("Home")
        p = self.planes()
        photo = self.photo(f"{arm}-paths-home")
        home = self.shot(f"{arm}-paths-home-shot")
        d = self.dark(photo)
        out["sleep"] = {"sleep_redShown": p_sleep.get("redShown"), "home_redShown": p.get("redShown"),
                        "ghost_of_sleep_on_home": glass.fit_ghost(d, home, [sleep & ~home])}  # fmt: skip
        self.say(arm, "paths", {k: v for k, v in out.items() if k != "crossing"})
        return out

    def cross(self, book, spine):
        """From two pages before the end of `spine`, five turns a second apart into the next spine item, which is
        laid out while they come (phase B of the #1083 runs). Returns the STATE after, and the chapter's pages."""
        self.open_at(book, spine, 1, settle=False)
        self.pump(3)
        n = int(self.need("EpubReader")["page"].split("/")[1].rstrip("~"))
        m = len(self.lines)
        self.cmd(f"ACT:READER:{book}@{spine}:{max(1, n - 2)}")
        if not self.pump(25, r"SCT\] Page 0 processed", since=m):
            self.say("the next chapter's build was not seen starting")
        for _ in range(5):
            self.cmd("BTN:RIGHT")
            self.pump(1.0)
        self.idle()
        s = self.need("EpubReader")
        if not s["spine"].startswith(f"{spine + 1}/"):
            raise Stop(f"crossing from spine {spine} ended at {s['spine']} {s['page']}")
        return s, n

    def heap(self):
        r = devctl.split_fields(self.cmd("HEAP", ok="^HEAP_OK")[len("HEAP_OK:") :])
        return int(r["free"]), int(r["largest"])

    def step_freed(self, arm, book):
        self.set("textAntiAliasing", 0)
        self.open_at(book, TEXT_SPINE, TEXT_PAGE)
        before = self.heap()
        r = self.cmd("EPD:BUFFER:FREE", ok="ok=1 secondary=0")
        freed = self.heap()
        m = len(self.lines)
        pages = []
        for i in range(10):
            pages.append(self.shot(f"{arm}-freed-page{i}") if i >= 8 else None)
            self.btn("RIGHT")
        p = self.planes()
        s = self.state()
        photo = self.photo(f"{arm}-freed-turned")
        last = self.shot(f"{arm}-freed-turned-shot")
        logs = [l for _, l in self.lines[m:]]
        back = self.cmd("EPD:BUFFER:BACK", ok="ok=1 secondary=1")
        self.settle_on(photo, last)
        d = self.dark(photo)
        skip = np.zeros((H, W), bool)
        skip[-STATUS_ROWS:] = True
        out = {"heap_before": before, "heap_freed": freed, "free_reply": r, "back_reply": back,
               "secondary_during": p.get("secondary"), "redWrite": p.get("redWrite"), "bwWrite": p.get("bwWrite"),
               "modes": [re.search(r"mode=(\w+)", l).group(1) for l in logs if "displayBuffer mode=" in l],
               "page_ms": [int(x) for x in re.findall(r"page complete: (\d+) ms after the press", "\n".join(logs))],
               "ghost_by_age": [round(v, 4) for v, _ in glass.fit_ghost(d, last, [pages[9], pages[8]], skip=skip)],
               "state_heap": s.get("heap")}  # fmt: skip
        self.say(arm, "freed", out)
        return out

    def step_idle(self, arm, book):
        self.set("textAntiAliasing", 0)
        self.open_at(book, TEXT_SPINE, TEXT_PAGE)
        before = self.shot(f"{arm}-idle-before")
        self.open_at(book, TEXT_SPINE, TEXT_PAGE)
        time.sleep(40)
        self.btn("RIGHT")
        p = self.planes()
        photo = self.photo(f"{arm}-idle-turned")
        after = self.shot(f"{arm}-idle-turned-shot")
        self.settle_on(photo, after)
        skip = np.zeros((H, W), bool)
        skip[-STATUS_ROWS:] = True
        out = {"redShown": p.get("redShown"), "ghost": glass.fit_ghost(self.dark(photo), after, [before], skip=skip)}
        self.say(arm, "idle", out)
        return out

    def step_reboot(self, arm, book):
        m = len(self.lines)
        self.cmd("REBOOT")
        self.pump(20, "RAM ping-pong", since=m)
        self.pump(5)
        self.idle()
        self.cmd("LOG:DBG")
        p = self.planes()
        boot = {"pp": p.get("pp"), "trust": p.get("trust")}
        line = [l for _, l in self.lines[m:] if "RAM ping-pong" in l]
        self.arm("trust")
        self.set("textAntiAliasing", 0)
        self.open_at(book, TEXT_SPINE, TEXT_PAGE)
        reads = []
        for _ in range(3):
            self.btn("RIGHT")
            reads.append(self.planes().get("redShown"))
        out = {"after_restart": boot, "redShown": reads, "boot_line": line[-1][-160:] if line else None}
        self.say(arm, "reboot", out)
        return out

    def step_session(self, arm):
        book = self.upload(f"session-{arm}")
        self.set("textAntiAliasing", int(self.settings_before.get("textAntiAliasing") or 1))
        m = len(self.lines)
        lows = []
        for spine in (7, 8, 9):
            self.cross(book, spine)
            for _ in range(5):
                self.btn("RIGHT")
            st = self.state()
            lows.append((int(st["heap"]), int(st["maxblock"])))
        logs = [l for _, l in self.lines[m:]]
        count = lambda p: sum(bool(re.search(p, l)) for l in logs)  # noqa: E731
        lowest = [int(x) for x in re.findall(r"(\d+) lowest", "\n".join(logs))]
        out = {"INCR_RELEASED": count("INCR_RELEASED"), "INCR_RESIDENT": count("INCR_RESIDENT"),
               "lent_B": count("Background-B: borrowed secondary"), "build_through": count("through page turns"),
               "half_no_baseline": count("no diff baseline"), "fast": count("displayBuffer mode=FAST"),
               "half": count("displayBuffer mode=HALF"), "onepass": count("One-pass AA \\(composed\\)"),
               "page_ms": [int(x) for x in re.findall(r"page complete: (\d+) ms after the press", "\n".join(logs))],
               "prerender_lowest_min": min(lowest) if lowest else None, "state_heap_maxblock": lows}  # fmt: skip
        ms = sorted(out["page_ms"])
        out["page_ms_median"] = ms[len(ms) // 2] if ms else None
        self.say(arm, "session", {k: v for k, v in out.items() if k != "page_ms"})
        return out

    def upload(self, name):
        remote = f"/test/pp/{name}-{time.strftime('%H%M%S')}.epub"
        self.d.command("FS:MKDIR:/test/pp")
        err = self.d.put(str(self.args.book), remote)
        if err:
            raise Stop(f"upload {remote}: {err}")
        self.books.append(remote)
        return remote

    # ---- run ----------------------------------------------------------------------------------------------------

    def run(self):
        self.cmd("LOG:DBG")
        self.need("Home")
        m = len(self.lines)
        self.d.command("BOOTLOG")
        self.report["bootlog_pingpong"] = [l[-160:] for _, l in self.lines[m:] if "ping-pong" in l]
        v = self.cmd("VERSION")
        p = self.planes()
        self.report["device"] = {"version": v, "boot_pp": p.get("pp"), "boot_trust": p.get("trust")}
        if p.get("pp") != "1":
            raise Stop("ping-pong reads off at boot: this X4 cannot carry the claim")
        self.calibrate()
        for arm in self.args.arms:
            self.arm(arm)
            book = self.upload(arm)
            results = self.report["arms"].setdefault(arm, {})
            for step in PLAN[arm]:
                self.say("==", arm, step)
                if step == "blocks":
                    results["blocks"] = self.step_blocks(arm)
                elif step == "lut":
                    results["lut"] = self.step_lut(arm)
                elif step == "text":
                    results["text"] = self.step_text(arm, book)
                elif step == "text0":
                    results["text"] = self.step_text(arm, book, labels=("aa0",))
                elif step == "paths":
                    results["paths"] = self.step_paths(arm, book)
                elif step == "freed":
                    results["freed"] = self.step_freed(arm, book)
                elif step == "idle":
                    results["idle"] = self.step_idle(arm, book)
                elif step == "session":
                    results["session"] = self.step_session(arm)
                elif step == "reboot":
                    results["reboot"] = self.step_reboot(arm, book)
                self.save()
            self.set("darkMode", 0)
            self.cmd("ACT:HOME")
            self.idle()
            self.arm("today")
            self.lab("FULL", 1, [])  # whatever an arm left on the glass
            self.cmd("ACT:HOME")
            self.idle()

    def save(self):
        (self.out / "report.json").write_text(json.dumps(self.report, indent=1, default=str))

    def tidy(self):
        # Settings first: Dark Mode reaches the panel with the next screen drawn, which is Home's below.
        for key, value in self.settings_before.items():
            if value is not None:
                self.say("restore", key, self.d.command(f"SET:{key}={value}"))
        for text in ("EPD:TRUST:OFF", "EPD:PINGPONG:ON", "EPD:BUFFER:BACK", "ACT:HOME", "IDLE:60000"):
            try:
                self.say(text, self.d.command(text))
            except Exception as e:  # noqa: BLE001 - every step is tried
                self.say("TIDY FAILED", text, e)
        for book in self.books:
            self.say("remove", book, self.d.command(f"FS:RM:{book}"))
            self.say("remove cache", self.d.command(f"FS:RM:/.crosspoint/epub_{cache_hash(book)}"))
        self.d.command("IDLE:60000")

    def close(self):
        self.cam.close()
        self.d.close()


def cache_hash(path):
    """std::hash<std::string> of libstdc++ on a 32-bit target (murmur2, seed 0xc70f6907), as the cache folder name."""
    data = path.encode()
    m, h = 0x5BD1E995, (0xC70F6907 ^ len(data)) & 0xFFFFFFFF
    i = 0
    while len(data) - i >= 4:
        k = int.from_bytes(data[i : i + 4], "little")
        k = (k * m) & 0xFFFFFFFF
        k ^= k >> 24
        k = (k * m) & 0xFFFFFFFF
        h = ((h * m) & 0xFFFFFFFF) ^ k
        i += 4
    rest = data[i:]
    if len(rest) == 3:
        h ^= rest[2] << 16
    if len(rest) >= 2:
        h ^= rest[1] << 8
    if rest:
        h ^= rest[0]
        h = (h * m) & 0xFFFFFFFF
    h ^= h >> 13
    h = (h * m) & 0xFFFFFFFF
    h ^= h >> 15
    return h


def verdict(report):
    """The answers, from report.json: each a line with what decided it."""
    arms, lines, ok = report["arms"], [], {}

    def blocks_red(arm):
        reads = [r for name in ("black-on-white", "white-on-black") for r in arms[arm]["blocks"][name]["reads"]]
        return sum(bool(r["redIsFrame"]) for r in reads), len(reads)

    def trail(arm):
        b = arms[arm]["blocks"]
        return max(b["black-on-white"]["trail_max"], b["white-on-black"]["trail_max"])

    def text_ghost(arm, label):
        t = arms.get(arm, {}).get("text", {}).get(label)
        return t["ghost_by_age"][0] if t else None

    if "trust" in arms and "blocks" in arms["trust"]:
        n, of = blocks_red("trust")
        ok["red"] = n == of
        lines.append(f"Trust: RED read back as the frame just shown after {n} of {of} FASTs that wrote no RED.")
    if "fault" in arms and "blocks" in arms["fault"]:
        n, of = blocks_red("fault")
        ok["control_red"] = n < of
        lines.append(f"Fault control: RED was the frame just shown after {n} of {of} FASTs (must be fewer than all).")
        ok["control_glass"] = trail("fault") >= FAULT_FLOOR
        lines.append(f"Fault control: the block's trail is {trail('fault'):.2f} of its own darkness "
                     f"(must be at least {FAULT_FLOOR}).")  # fmt: skip
    if "trust" in arms and "today" in arms:
        t, d = trail("trust"), trail("today")
        ok["glass_blocks"] = t <= d + GHOST_MARGIN
        lines.append(f"Blocks: trail {t:.3f} with trust, {d:.3f} today (at most {GHOST_MARGIN} more).")
        for label in ("aa0", "aa1", "aa2", "dark"):
            g_t, g_d = text_ghost("trust", label), text_ghost("today", label)
            if g_t is None or g_d is None:
                continue
            ok[f"glass_{label}"] = g_t <= g_d + GHOST_MARGIN
            lines.append(f"Text {label}: the page before shows {g_t:.3f} with trust, {g_d:.3f} today.")
    if "today" in arms and "blocks" in arms["today"]:
        reads = [r for name in ("black-on-white", "white-on-black") for r in arms["today"]["blocks"][name]["reads"]]
        lines.append(f"Today: after {sum(bool(r['bwIsPrevious']) for r in reads)} of {len(reads)} FASTs BW held the "
                     f"frame before, after {sum(bool(r['bwIsFrame']) for r in reads)} the frame shown "
                     f"(a swap of the planes, or a copy into RED).")  # fmt: skip
    if "hostwrites" in arms and "blocks" in arms["hostwrites"]:
        reads = [r for name in ("black-on-white", "white-on-black") for r in arms["hostwrites"]["blocks"][name]["reads"]]
        lines.append(f"Ping-pong off, RED written by the host: RED held the frame before after "
                     f"{sum(bool(r['redIsPrevious']) for r in reads)} of {len(reads)} FASTs; block trail "
                     f"{trail('hostwrites'):.3f}.")  # fmt: skip
    for arm in arms:
        lut = arms[arm].get("lut")
        if lut:
            lines.append(f"{arm}: after a custom-LUT refresh (0xCC) the planes were {lut['reading']}.")
        back = arms[arm].get("blocks", {}).get("back-to-white")
        if back:
            lines.append(f"{arm}: a FAST back to the frame RED holds left {back['block_left']:.2f} of the block.")
    if "fault" in arms and text_ghost("fault", "aa0") is not None:
        lines.append(f"Fault control, text: the page before shows {text_ghost('fault', 'aa0'):.3f}.")
    every = all(ok.values()) if ok else False
    controls = ok.get("control_red", False) and ok.get("control_glass", False)
    answer = ("CONFIRMED" if every and controls else "CONTRADICTED" if controls and not every
              else "NOT ANSWERED (the fault control did not fail, so this run could not see a stale RED)")  # fmt: skip
    return answer, lines, ok


def write_report(out, report):
    answer, lines, ok = verdict(report)
    report["verdict"] = {"answer": answer, "lines": lines, "checks": ok}
    (out / "report.json").write_text(json.dumps(report, indent=1, default=str))
    md = [f"# X4 RAM ping-pong: {answer}", "", *[f"- {line}" for line in lines], ""]
    (out / "report.md").write_text("\n".join(md))
    print("\n".join(md))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--port", required=True)
    ap.add_argument("--book", required=True, type=Path)
    ap.add_argument("--out", default=f"pingpong-{time.strftime('%Y%m%d-%H%M%S')}")
    ap.add_argument("--arms", nargs="+", default=["today", "trust", "fault", "hostwrites"], choices=list(ARMS))
    ap.add_argument("--exposure", type=int, default=900)
    ap.add_argument("--gain", type=int, default=255)
    ap.add_argument("--report-only", action="store_true", help="write the verdict again from OUT/report.json")
    args = ap.parse_args()
    if args.report_only:
        out = Path(args.out)
        write_report(out, json.loads((out / "report.json").read_text()))
        return 0
    suite = Suite(args)
    try:
        suite.run()
        return 0
    except (Stop, devctl.LinkUnsynced) as e:
        suite.say("STOP", e)
        suite.report["stopped"] = str(e)
        return 1
    finally:
        try:
            suite.tidy()
        finally:
            suite.save()
            write_report(suite.out, suite.report)
            suite.close()


if __name__ == "__main__":
    sys.exit(main())
