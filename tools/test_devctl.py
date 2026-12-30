#!/usr/bin/env python3
"""Host tests of tools/devctl.py against a model of the device's port: no pyserial and no device needed. They cover
what a run does when the port goes away between or during steps, which reply a step takes, how long it waits for
it, and that a reply still to come ends the run. Run by ctest (test/devctl)."""
import hashlib
import hmac
import importlib
import importlib.util
import io
import os
import socket
import sys
import tempfile
import threading
import time
import types
import unittest
from contextlib import redirect_stdout


class PortGone(Exception):
    """pyserial's SerialException, as a port that went away raises it on a write."""


class FakeDevice:
    """The device behind the port. `answers` maps a command (the text after CMD:) to the lines it answers with, in
    order: a line at once, or (seconds, line) for one that comes that much later; bytes go out as they are (a
    screenshot's frame). Every opening of the port is a FakePort; output goes to the newest one, as the device's USB
    port is one."""

    def __init__(self, answers):
        self.answers = answers
        self.opened = []
        self.received = []  # (port number, command) for every CMD: line the device took
        self.after_command = None  # called with the port once a command is answered
        self.later = []  # (due time, line) still to come
        self.first_open_fails = False  # the first port opened goes away at its first write

    def deliver(self):
        """The lines that are due, in turn, to the port open now."""
        now = time.time()
        while self.later and self.later[0][0] <= now:
            out = self.later.pop(0)[1]
            self.opened[-1].incoming += out if isinstance(out, bytes) else (out + "\n").encode()

    def open(self):
        port = FakePort(self, len(self.opened))
        port.fail_write = self.first_open_fails and not self.opened
        self.opened.append(port)
        return port

    def take(self, port, data):
        port.partial += data
        while b"\n" in port.partial:
            line, port.partial = port.partial.split(b"\n", 1)
            text = line.decode().rstrip("\r")
            if not text.startswith("CMD:"):
                continue  # the blank line devctl writes after opening the port
            command = text[len("CMD:"):]
            self.received.append((port.number, command))
            for answer in self.answers.get(command, ()):
                delay, line = answer if isinstance(answer, tuple) else (0, answer)
                # The device answers its commands in turn: a line waits for the ones due before it.
                due = max([time.time() + delay] + [d for d, _ in self.later])
                self.later.append((due, line))
            self.deliver()
            if self.after_command:
                self.after_command(port)


class FakePort:
    def __init__(self, device, number):
        self.device = device
        self.number = number
        self.is_open = True
        self.lines = {"rts": True, "dtr": True}
        self.incoming = bytearray()
        self.partial = b""
        self.gone = False  # the device rebooted: every call fails, as on a port that went away
        self.fail_write = False  # it goes away during the next write

    def _set_line(self, name, value):
        if self.gone:
            raise PortGone(f"could not set {name}: [Errno 5] Input/output error")
        self.lines[name] = value

    rts = property(lambda self: self.lines["rts"], lambda self, value: self._set_line("rts", value))
    dtr = property(lambda self: self.lines["dtr"], lambda self, value: self._set_line("dtr", value))

    @property
    def in_waiting(self):
        if self.gone:
            raise OSError(5, "Input/output error")  # pyserial's in_waiting lets the ioctl's error through
        self.device.deliver()
        return len(self.incoming)

    def read(self, size):
        if self.gone:
            raise PortGone("device reports readiness to read but returned no data")
        self.device.deliver()
        if not self.incoming:
            time.sleep(0.01)  # the port's read timeout, shortened
            return b""
        data = bytes(self.incoming[:size])
        del self.incoming[:size]
        return data

    def write(self, data):
        if self.gone or self.fail_write:
            self.gone = True
            raise PortGone("write failed: [Errno 5] Input/output error")
        self.device.take(self, bytes(data))
        return len(data)

    def reset_input_buffer(self):
        self.incoming.clear()

    def close(self):
        self.is_open = False


class Harness:
    device = None


class ConsoleText(io.StringIO):
    def reconfigure(self, **_kwargs):
        pass  # main() sets the console's encoding


def load_devctl():
    """tools/devctl.py with the model in pyserial's place. The fake `serial` module is in sys.modules only while
    devctl imports it (devctl keeps its own reference), so nothing else that runs in this process sees it."""
    fake_serial = types.ModuleType("serial")
    fake_serial.SerialException = PortGone
    fake_serial.Serial = lambda *args, **kwargs: Harness.device.open()
    saved = {name: sys.modules.get(name) for name in ("serial", "devctl")}
    folder = os.path.dirname(os.path.abspath(__file__))
    sys.modules["serial"] = fake_serial
    sys.path.insert(0, folder)
    try:
        return importlib.import_module("devctl")
    finally:
        sys.path.remove(folder)
        for name, module in saved.items():
            if module is None:
                sys.modules.pop(name, None)
            else:
                sys.modules[name] = module


devctl = load_devctl()
devctl.REOPEN_PAUSE = 0
devctl.REPLY_TIMEOUT = 0.3  # the device reads a command and answers it within this, here
LATE = 0.6  # a reply that comes after the host gave up on it


def connect(device):
    Harness.device = device
    return devctl.Device("/dev/fake")


def run(port, steps):
    out = io.StringIO()
    with redirect_stdout(out):
        ok = devctl.run(port, steps, rotate=0, keep_going=True)
    return ok, out.getvalue()


def main(arguments):
    """devctl's main(): its exit status, and what it printed."""
    out, argv = ConsoleText(), sys.argv
    sys.argv = ["devctl.py", "--port", "/dev/fake", *arguments]
    try:
        with redirect_stdout(out):
            devctl.main()
    except SystemExit as stop:
        return stop.code, out.getvalue()
    finally:
        sys.argv = argv


class PortGoesAway(unittest.TestCase):
    def test_a_write_the_port_lost_fails_its_step_and_is_not_sent_again(self):
        device = FakeDevice({"BTN:RIGHT": ["BTN_OK"], "STATE": ["STATE:activity=Home"]})
        port = connect(device)
        device.opened[0].fail_write = True  # the device restarts while the command is written
        ok, out = run(port, ["cmd:BTN:RIGHT", "state"])
        self.assertFalse(ok)
        self.assertIn("DELIVERY UNCERTAIN: CMD:BTN:RIGHT (port reopened, not resent)", out)
        self.assertIn("step failed: cmd:BTN:RIGHT", out)
        # The next step runs on the reopened port, and the press is not replayed there.
        self.assertEqual(device.received, [(1, "STATE")])
        self.assertIn("STATE:activity=Home", out)
        self.assertNotIn("step failed: state", out)

    def test_a_port_lost_between_steps_is_reopened_before_the_next_command(self):
        device = FakeDevice({"BTN:RIGHT": ["BTN_OK"], "STATE": ["STATE:activity=Home"]})
        port = connect(device)
        ok, _ = run(port, ["cmd:BTN:RIGHT"])
        self.assertTrue(ok)
        device.opened[0].gone = True  # the device went away while the host was between steps
        ok, out = run(port, ["state"])
        self.assertTrue(ok, out)
        self.assertEqual(device.received, [(0, "BTN:RIGHT"), (1, "STATE")])

    def test_an_upload_whose_piece_is_lost_is_not_sent_again(self):
        with tempfile.TemporaryDirectory() as folder:
            local = os.path.join(folder, "a.bin")
            with open(local, "wb") as f:
                f.write(b"hello")  # CRC32 3610a686
            device = FakeDevice({"FS:PUT:/test/a.bin:5:3610a686": ["FS_PUT_READY:4096"]})
            port = connect(device)
            device.after_command = lambda p: setattr(p, "fail_write", True)  # gone before the piece
            ok, out = run(port, [f"put:{local}:/test/a.bin"])
        self.assertFalse(ok)
        self.assertIn("DELIVERY UNCERTAIN: FS:PUT:/test/a.bin, the piece at byte 0 (port reopened, not resent)", out)
        self.assertEqual(device.received, [(0, "FS:PUT:/test/a.bin:5:3610a686")])


    def test_a_reply_lost_to_a_restart_fails_its_step_and_the_run_goes_on(self):
        device = FakeDevice({"STATE": ["STATE:activity=Home"]})
        port = connect(device)

        def restart(p):  # the device restarts right after it took the press, before it answers
            device.after_command = None
            p.gone = True

        device.after_command = restart
        ok, out = run(port, ["cmd:BTN:RIGHT", "state"])
        self.assertFalse(ok)
        self.assertIn("NO REPLY to BTN:RIGHT (the port went away)", out)
        self.assertNotIn("LINK UNSYNCED", out)
        self.assertEqual(device.received, [(0, "BTN:RIGHT"), (1, "STATE")])
        self.assertNotIn("step failed: state", out)


class RepliesAreTheirCommands(unittest.TestCase):
    def test_a_line_of_another_command_is_not_taken(self):
        device = FakeDevice({"ACT:HOME": ["IDLE:123", "EVT:ACT Home", "ACT_OK"]})
        port = connect(device)
        ok, out = run(port, ["cmd:ACT:HOME"])
        self.assertTrue(ok, out)
        self.assertIn("ACT_OK", out)
        self.assertNotIn("IDLE:123", out)

    def test_no_reply_with_the_port_open_ends_the_run_even_with_keep_going(self):
        # The reply comes late, while the next command would wait: it must not pass for that one's.
        device = FakeDevice({"STATE": [(LATE, "STATE:activity=Old")]})
        port = connect(device)
        ok, out = run(port, ["state", "state", "check:activity=Old"])
        self.assertFalse(ok)
        self.assertIn("LINK UNSYNCED: no reply to CMD:STATE within 0.3 s", out)
        self.assertEqual(device.received, [(0, "STATE")], "the run stopped before the next command")
        self.assertNotIn("check activity", out)

    def test_no_reply_from_a_silent_port_says_so(self):
        device = FakeDevice({})
        ok, out = run(connect(device), ["state"])
        self.assertFalse(ok)
        self.assertIn("no reply to CMD:STATE within 0.3 s: the port stayed silent", out)

    def test_no_reply_among_log_lines_counts_them(self):
        device = FakeDevice({"STATE": ["[1181628] [INF] [MEM] Free: 190092 bytes", "[1181629] [INF] [SER] armed"]})
        ok, out = run(connect(device), ["state"])
        self.assertFalse(ok)
        self.assertIn("no reply to CMD:STATE within 0.3 s: 2 other lines came, none of them a reply", out)

    def test_a_reply_glued_to_a_cut_line_is_named_not_taken(self):
        # Firmware before the cut-line fix: a log line given up part way while no host read the port, and the reply
        # written straight after it. The reply is not at the start of a line, so it is not taken; the message says so.
        device = FakeDevice({"STATE": ["[1181628] [INF] [MEM] Free: 19STATE:activity=Home"]})
        ok, out = run(connect(device), ["state"])
        self.assertFalse(ok)
        self.assertIn("a reply glued to the end of a cut line came instead: "
                      "'[1181628] [INF] [MEM] Free: 19STATE:activity=Home'", out)

    def test_an_error_reply_does_not_end_the_run(self):
        device = FakeDevice({"NOPE": ["CMD_ERROR:unknown command NOPE"], "STATE": ["STATE:activity=Home"]})
        port = connect(device)
        ok, out = run(port, ["cmd:NOPE", "state"])
        self.assertFalse(ok)
        self.assertIn("step failed: cmd:NOPE", out)
        self.assertIn("STATE:activity=Home", out)
        self.assertNotIn("LINK UNSYNCED", out)

    def test_idle_busy_ends_the_run(self):
        # A wait from before the run still runs: its answer is still to come, and could pass for the next IDLE's.
        device = FakeDevice({"IDLE": ["IDLE_ERROR:busy"], "STATE": ["STATE:activity=Home"]})
        port = connect(device)
        ok, out = run(port, ["idle", "state"])
        self.assertFalse(ok)
        self.assertIn("LINK UNSYNCED: IDLE_ERROR:busy", out)
        self.assertEqual(device.received, [(0, "IDLE")])

    def test_a_screenshot_sent_as_cmd_reads_its_frame_off_the_line(self):
        frame = bytes([0x0A, 0xFF])  # a newline byte among the pixels
        device = FakeDevice({"SCREENSHOT": ["SCREENSHOT_START:8:2:2", frame, "SCREENSHOT_END"],
                             "STATE": ["STATE:activity=Home"]})
        port = connect(device)
        ok, out = run(port, ["cmd:SCREENSHOT", "state"])
        self.assertTrue(ok, out)
        self.assertIn("SCREENSHOT_END (not saved", out)
        self.assertIn("STATE:activity=Home", out)

    def test_an_unknown_command_is_answered_by_cmd_error(self):
        device = FakeDevice({"NOPE": ["CMD_ERROR:unknown command NOPE"]})
        port = connect(device)
        ok, out = run(port, ["cmd:NOPE"])
        self.assertFalse(ok)
        self.assertIn("CMD_ERROR:unknown command NOPE", out)

    def test_replies_under_another_word_are_still_their_commands(self):
        device = FakeDevice({
            "SWIPE:1,2,3,4": ["TOUCH_ERROR:no touch panel"],
            "ACT:DICT:word": ["DICT:result=found dict=x word=word"],
        })
        port = connect(device)
        ok, out = run(port, ["cmd:SWIPE:1,2,3,4", "cmd:ACT:DICT:word"])
        self.assertIn("TOUCH_ERROR:no touch panel", out)
        self.assertIn("DICT:result=found", out)
        self.assertNotIn("NO REPLY", out)

    def test_bench_commands_written_with_a_space_take_their_bare_replies(self):
        # CrossPoint's names (CMD:KEY NEXT) answer a bare KEY_OK, or KEY_ERR for a failure.
        device = FakeDevice({"KEY NEXT": ["KEY_OK"], "TAP 0.5 0.5": ["TAP_ERR"], "STATE": ["STATE:activity=Home"]})
        port = connect(device)
        ok, out = run(port, ["cmd:KEY NEXT", "cmd:TAP 0.5 0.5", "state"])
        self.assertFalse(ok)
        self.assertIn("step failed: cmd:TAP 0.5 0.5", out)
        self.assertNotIn("step failed: cmd:KEY NEXT", out)
        self.assertNotIn("NO REPLY", out)
        self.assertIn("STATE:activity=Home", out)

    def test_a_log_line_with_error_in_it_does_not_end_a_listing(self):
        device = FakeDevice({"GET:*": ["GET:a=1", "[123] [ERR] [SD] READ_ERROR on sector 7", "GET:b=2", "GET_END:2"]})
        port = connect(device)
        ok, out = run(port, ["cmd:GET:*"])
        self.assertTrue(ok, out)
        self.assertIn("GET:b=2", out)
        self.assertIn("GET_END:2", out)


class MalformedInputFailsCleanly(unittest.TestCase):
    def test_a_bad_step_anywhere_ends_the_run_before_the_port_is_opened(self):
        good = ["cmd:BTN:RIGHT", "state", "check:activity=Home", "idle", "idle:SCREEN", "idle:5000", "idle:5000:SCREEN",
                "wait:0.5", "expect:a:b:3", "select:Font.*:9", "shot:a.png", "page:a.txt", "restart-ok",
                "put:C:/a.epub:/test/a.epub", "get:/test/a:C:/a:2", "hash:/a=b", "hash:/a", "mkdir:/a", "mv:/a:/b"]
        self.assertEqual([devctl.step_error(step) for step in good], [None] * len(good))
        bad = ["wait:soon", "wait:inf", "wait:nan", "wait:-1", "expect:ready:soon", "expect:([:1", "check:activity=([",
               "check:activity", "select:([", "sate", "state:x", "cmd:", "shot:", "page:", "idle:soon", "idle:5:SCREN",
               "put:a:b", "get:a:b", "hash:a", "mkdir:a", "mv:/a:b"]
        Harness.device = FakeDevice({"STATE": ["STATE:activity=Home"]})
        for step in bad:
            code, out = main(["state", step])
            self.assertEqual(code, "nothing was sent", step)
            self.assertIn("BAD STEP 2:", out)
        self.assertEqual(Harness.device.opened, [])

    def test_a_malformed_screenshot_start_stops_the_run(self):
        # The frame of unknown length that follows cannot be read off the line.
        device = FakeDevice({"SCREENSHOT": ["SCREENSHOT_START:800:x:48000"], "STATE": ["STATE:activity=Home"]})
        port = connect(device)
        ok, out = run(port, ["cmd:SCREENSHOT", "state"])
        self.assertFalse(ok)
        self.assertIn("LINK UNSYNCED: malformed 'SCREENSHOT_START:800:x:48000'", out)
        self.assertEqual(device.received, [(0, "SCREENSHOT")])

    def test_a_malformed_upload_answer_stops_the_run(self):
        with tempfile.TemporaryDirectory() as folder:
            local = os.path.join(folder, "a.bin")
            with open(local, "wb") as f:
                f.write(b"hello")
            device = FakeDevice({"FS:PUT:/test/a.bin:5:3610a686": ["FS_PUT_READY:lots"]})
            port = connect(device)
            ok, out = run(port, [f"put:{local}:/test/a.bin", "state"])
        self.assertFalse(ok)
        self.assertIn("LINK UNSYNCED: malformed 'FS_PUT_READY:lots'", out)
        self.assertEqual(len(device.received), 1)

    def test_a_malformed_download_start_stops_the_run(self):
        # As the device does: the first raw piece follows the line at once, and an answer to a cancel would come
        # straight after its last byte, with no line break before it.
        device = FakeDevice({"FS:GET:/test/a.bin": ["FS_GET_START:zz", b"\x00\x01\x02piece"],
                             "STATE": ["STATE:activity=Home"]})
        port = connect(device)
        started = time.time()
        with tempfile.TemporaryDirectory() as folder:
            ok, out = run(port, [f"get:/test/a.bin:{os.path.join(folder, 'a.bin')}", "state"])
        self.assertFalse(ok)
        self.assertIn("LINK UNSYNCED: malformed 'FS_GET_START:zz'", out)
        self.assertEqual(len(device.received), 1, "the run stopped before STATE")
        self.assertLess(time.time() - started, 5, "at once, not after a wait for an answer")

    def test_a_malformed_hash_answer_fails_its_step(self):
        device = FakeDevice({"FS:HASH:/test/a.bin": ["FS_HASH:nothex"], "STATE": ["STATE:activity=Home"]})
        port = connect(device)
        ok, out = run(port, ["hash:/test/a.bin=/dev/null", "state"])
        self.assertFalse(ok)
        self.assertIn("HASH FAILED: expected FS_HASH:<crc32hex> <size> <path>", out)
        self.assertIn("STATE:activity=Home", out)


class SecondAuditList(unittest.TestCase):
    def test_a_reply_wait_ends_at_once_when_the_port_is_reopened(self):
        device = FakeDevice({"STATE": ["STATE:activity=Home"]})
        port = connect(device)

        def unplug(p):  # the cable comes out right after the device took the IDLE
            device.after_command = None
            p.gone = True

        device.after_command = unplug
        started = time.monotonic()
        ok, out = run(port, ["cmd:IDLE:30000", "state"])
        self.assertLess(time.monotonic() - started, 5, "not the 30 s the IDLE asked for")
        self.assertIn("NO REPLY to IDLE:30000 (the port went away)", out)
        self.assertIn("STATE:activity=Home", out)

    def test_wait_reads_on_across_a_reopen(self):
        device = FakeDevice({"STATE": ["STATE:activity=Home"]})
        port = connect(device)
        device.opened[0].gone = True
        started = time.monotonic()
        ok, out = run(port, ["wait:0.5", "state"])
        self.assertTrue(ok, out)
        self.assertGreaterEqual(time.monotonic() - started, 0.5)
        self.assertEqual(device.received, [(1, "STATE")])

    def test_a_port_that_goes_away_while_being_opened_is_closed(self):
        device = FakeDevice({})
        device.first_open_fails = True
        connect(device)
        self.assertEqual(len(device.opened), 2)
        self.assertFalse(device.opened[0].is_open, "its handle must not leak")
        self.assertTrue(device.opened[1].is_open)

    def test_error_words_in_a_reply_body_do_not_fail_it(self):
        device = FakeDevice({
            "STATE": ['STATE:activity=EpubReader book="/test/NETWORK_ERROR.epub" chapter=LOGIN_TIMEOUT'],
            "FS:LS:/test": ["FS:f 3 A_ERROR.txt", "FS:f 4 b.txt", "FS_END:2"],
        })
        port = connect(device)
        ok, out = run(port, ["cmd:STATE", "cmd:FS:LS:/test"])
        self.assertTrue(ok, out)
        self.assertIn("FS:f 4 b.txt", out)
        self.assertIn("FS_END:2", out)

    def test_a_failed_state_step_leaves_no_fields_for_check(self):
        device = FakeDevice({"STATE": ["STATE:activity=Home"]})

        def break_state(p):  # the second STATE fails
            device.after_command = None
            device.answers["STATE"] = ["CMD_ERROR:unknown command STATE"]

        device.after_command = break_state
        port = connect(device)
        ok, out = run(port, ["state", "state", "check:activity=Home"])
        self.assertFalse(ok)
        self.assertIn("check activity=None", out)

    @unittest.skipUnless(importlib.util.find_spec("PIL"), "needs Pillow, as shot: does")
    def test_a_screenshot_into_a_missing_folder_fails_its_step(self):
        device = FakeDevice({"SCREENSHOT": ["SCREENSHOT_START:8:2:2", bytes([0x0A, 0xFF]), "SCREENSHOT_END"],
                             "STATE": ["STATE:activity=Home"]})
        port = connect(device)
        with tempfile.TemporaryDirectory() as folder:
            ok, out = run(port, [f"shot:{os.path.join(folder, 'missing', 'x.png')}", "state"])
        self.assertFalse(ok)
        self.assertIn("SCREENSHOT FAILED: cannot save", out)
        self.assertIn("STATE:activity=Home", out)

    def test_deadlines_do_not_follow_the_wall_clock(self):
        # A wall clock set back or forward mid-run (NTP) must not end a wait early or stretch it.
        class WallClockTrap:
            monotonic = staticmethod(time.monotonic)
            sleep = staticmethod(time.sleep)

            @staticmethod
            def time():
                raise AssertionError("devctl read the wall clock")

        device = FakeDevice({"STATE": ["STATE:activity=Home"]})
        port = connect(device)
        saved, devctl.time = devctl.time, WallClockTrap
        try:
            ok, out = run(port, ["state"])
        finally:
            devctl.time = saved
        self.assertTrue(ok, out)

    def test_a_press_count_takes_ascii_digits_only(self):
        device = FakeDevice({"STATE": ["STATE:activity=Home sel=0 label=Home"]})
        port = connect(device)
        ok, out = run(port, ["select:Home:²"])  # a superscript two is a digit to str.isdigit(), not to int()
        self.assertTrue(ok, out)
        self.assertIn("selected 'Home' after 0 presses", out)


class ClosingThePort(unittest.TestCase):
    def test_a_port_that_went_away_closes_without_an_error(self):
        # The device slept at the end of the run: the close must not turn a passing run into a traceback.
        port = connect(FakeDevice({}))
        port.ser.gone = True
        port.close()
        self.assertFalse(port.ser.is_open)

    def test_the_close_drops_rts_before_dtr(self):
        port = connect(FakeDevice({}))
        port.close()
        self.assertEqual(port.ser.lines, {"rts": False, "dtr": False})


class TheModelStaysInTheseTests(unittest.TestCase):
    def test_the_fake_serial_module_is_not_left_in_sys_modules(self):
        self.assertIsNot(sys.modules.get("serial"), devctl.serial)
        self.assertNotIn("devctl", sys.modules)


def version(boot):
    return f"VERSION:version=2.59 sdk=\"FreeInk 1\" slot=app1 boot={boot}"


class Restarts(unittest.TestCase):
    """A device that restarts behind an open port (the ESP32-C3) answers on, from Home."""

    def device(self, **answers):
        return FakeDevice({"VERSION": [version("aa")], "IDLE": ["IDLE:300"], "BTN:RIGHT": ["BTN_OK"], **answers})

    def restart_after(self, device, command, boot="bb", printed=()):
        def after(port):
            if device.received[-1][1] == command:
                device.answers["VERSION"] = [version(boot)]
                port.incoming += "".join(line + "\n" for line in printed).encode()
        device.after_command = after

    def sent(self, device):
        return [command for _, command in device.received]

    def test_an_idle_answered_by_the_next_boot_stops_the_run(self):
        Harness.device = device = self.device()
        self.restart_after(device, "BTN:RIGHT")
        code, out = main(["--keep-going", "cmd:BTN:RIGHT", "idle", "cmd:BTN:RIGHT"])
        self.assertEqual(code, 1)
        self.assertIn("DEVICE RESTARTED: its boot number went from aa to bb", out)
        self.assertEqual(self.sent(device), ["VERSION", "BTN:RIGHT", "IDLE", "VERSION"])

    def test_a_restart_in_the_last_step_fails_the_run(self):
        Harness.device = device = self.device()
        self.restart_after(device, "BTN:RIGHT")
        code, out = main(["cmd:BTN:RIGHT"])
        self.assertEqual(code, 1)
        self.assertIn("DEVICE RESTARTED", out)

    def test_a_state_of_another_boot_stops_the_run(self):
        Harness.device = device = self.device(STATE=["STATE:activity=Home boot=bb"])
        code, out = main(["state", "check:activity=Home"])
        self.assertEqual(code, 1)
        self.assertIn("DEVICE RESTARTED", out)
        self.assertNotIn("check activity", out)

    def test_the_same_boot_passes(self):
        Harness.device = device = self.device(STATE=["STATE:activity=Home boot=aa"])
        code, out = main(["cmd:BTN:RIGHT", "idle", "state"])
        self.assertEqual(code, 0, out)

    def test_a_crash_line_ends_the_wait_for_a_reply(self):
        Harness.device = device = self.device(STATE=["Guru Meditation Error: Core  0 panic'ed (Load access fault)."])
        code, out = main(["state"])
        self.assertEqual(code, 1)
        self.assertIn("DEVICE RESTARTED: it printed \"Guru Meditation Error", out)

    def test_a_crash_line_during_a_wait_stops_the_run(self):
        Harness.device = device = self.device()
        self.restart_after(device, "BTN:RIGHT", boot="aa", printed=["abort() was called at PC 0x4038a0f3 on core 0"])
        code, out = main(["cmd:BTN:RIGHT", "wait:0.1", "cmd:BTN:RIGHT"])
        self.assertEqual(code, 1)
        self.assertIn("it printed 'abort() was called", out)
        self.assertEqual(self.sent(device).count("BTN:RIGHT"), 1)

    def test_lines_of_an_older_boot_and_log_lines_are_no_restart(self):
        # The C3 holds output back until a host writes: the ROM line of the last boot comes with the first reply.
        Harness.device = device = self.device(VERSION=["ESP-ROM:esp32c3-api1-20210207", version("aa")],
                                              IDLE=["[12] [INF] [X] Rebooting... said a log line", "IDLE:300"])
        device.after_command = lambda _port: device.answers.update(VERSION=[version("aa")])
        code, out = main(["idle"])
        self.assertEqual(code, 0, out)

    def test_an_expected_restart_is_taken_once(self):
        for first in (["cmd:REBOOT"], ["restart-ok", "cmd:BTN:RIGHT"]):
            Harness.device = device = self.device(REBOOT=["REBOOT_OK"])
            self.restart_after(device, first[-1][4:], printed=["ESP-ROM:esp32c3-api1-20210207", "rst:0xc"])
            code, out = main([*first, "wait:0.1", "idle"])
            self.assertEqual(code, 0, out)
            Harness.device = device = self.device(REBOOT=["REBOOT_OK"])
            boots = iter(["bb", "cc"])

            def after(_port, device=device, boots=boots, restarts=first[-1][4:]):
                if device.received[-1][1] == restarts:
                    device.answers["VERSION"] = [version(next(boots))]
            device.after_command = after
            device.answers["ACT:HOME"] = ["ACT_OK"]
            code, out = main([*first, "idle", "cmd:ACT:HOME", "idle"])
            self.assertEqual(code, 0, out)
            device.answers["VERSION"] = [version("dd")]

    def test_a_second_restart_is_not_expected(self):
        Harness.device = device = self.device(REBOOT=["REBOOT_OK"])

        def after(_port):
            boot = {"REBOOT": "bb", "BTN:RIGHT": "cc"}.get(device.received[-1][1])
            if boot:
                device.answers["VERSION"] = [version(boot)]
        device.after_command = after
        code, out = main(["cmd:REBOOT", "idle", "cmd:BTN:RIGHT", "idle"])
        self.assertEqual(code, 1)
        self.assertIn("its boot number went from bb to cc", out)

    def test_nothing_is_asked_right_behind_a_reboot(self):
        Harness.device = device = self.device(REBOOT=["REBOOT_OK"])
        code, out = main(["cmd:REBOOT"])
        self.assertEqual(code, 0, out)
        self.assertEqual(self.sent(device), ["VERSION", "REBOOT"])

    def test_firmware_without_a_boot_number_runs_as_before(self):
        for answer in ("VERSION:version=2.50 slot=app0", "CMD_ERROR:unknown command VERSION"):
            Harness.device = device = self.device(VERSION=[answer])
            code, out = main(["idle", "idle"])
            self.assertEqual(code, 0, out)
            self.assertEqual(self.sent(device), ["VERSION", "IDLE", "IDLE"])


class ScreenshotsComeUpright(unittest.TestCase):
    def test_the_frame_is_turned_as_state_says(self):
        try:
            from PIL import Image
        except ImportError:
            self.skipTest("needs Pillow")
        frame = bytes([0x80, 0x00])  # 8x2, the top left pixel white
        corners = {"landscape_ccw": (0, 0), "landscape_cw": (7, 1), "portrait": (1, 0), "portrait_inverted": (0, 7)}
        with tempfile.TemporaryDirectory() as folder:
            path = os.path.join(folder, "a.png")
            for held, corner in list(corners.items()) + [(None, corners["portrait"])]:
                state = "STATE:activity=Home" + (f" orientation={held}" if held else "")
                device = FakeDevice({"STATE": [state], "SCREENSHOT": ["SCREENSHOT_START:8:2:2", frame,
                                                                      "SCREENSHOT_END"]})
                self.assertIsNone(connect(device).screenshot(path, None))
                with Image.open(path) as image:
                    self.assertEqual(image.size, (8, 2) if corner in ((0, 0), (7, 1)) else (2, 8), held)
                    white = [(x, y) for y in range(image.height) for x in range(image.width) if image.getpixel((x, y))]
                self.assertEqual(white, [corner], held)


class WaitsAsLongAsTheDevice(unittest.TestCase):
    def test_the_reply_timeout_covers_what_the_command_takes_on_the_device(self):
        read = devctl.REPLY_TIMEOUT  # for the device to read the command
        cases = {
            "STATE": read,
            "IDLE": 10 + read,  # the device's default
            "IDLE:SCREEN": 10 + read,
            "IDLE:30000": 30 + read,
            " IDLE:30000 ": 30 + read,  # the device trims the text
            "IDLE:5000:SCREEN": 5 + read,
            "IDLE:+2000": 2 + read,
            "IDLE:9999999": 600 + read,  # the device's longest
            "SCREENSHOT": devctl.SCREENSHOT_WAIT + read,
            "FS:HASH:/test/a.epub": devctl.FILE_READ_TIMEOUT + read,
            "FS:GET:/test/a.epub": devctl.FILE_READ_TIMEOUT + read,
            "ACT:DICT:word": devctl.FILE_READ_TIMEOUT + read,
            "ACT:READER:COLD:/test/a.epub": devctl.FILE_READ_TIMEOUT + read,
            "ACT:READER:FIRST:/test/a.epub": devctl.FILE_READ_TIMEOUT + read,
            "ACT:READER:/test/a.epub": read,
        }
        for text, seconds in cases.items():
            self.assertAlmostEqual(devctl.reply_timeout(text), seconds, msg=text)

    def test_an_idle_written_with_a_space_waits_for_its_own_timeout(self):
        # cmd: IDLE:1000 used to wait only the plain reply timeout, as its text did not start with IDLE.
        device = FakeDevice({" IDLE:1000": [(LATE, "IDLE:600")]})
        port = connect(device)
        ok, out = run(port, ["cmd: IDLE:1000"])
        self.assertTrue(ok, out)
        self.assertIn("IDLE:600", out)


class NetworkReader:
    """A reader's network test port: greets, checks the key, then answers each CMD: line. `sessions` says for each
    connection in turn what it does; a connection ends when its list of replies does."""

    KEY = b"0123456789abcdef-test"

    def __init__(self, sessions):
        self.sessions = sessions
        self.greeting = [b""] * len(sessions)  # what else each connection starts with
        self.received = []
        self.listener = socket.create_server(("127.0.0.1", 0))
        self.port = "tcp:127.0.0.1:%d" % self.listener.getsockname()[1]
        self.thread = threading.Thread(target=self.serve, daemon=True)
        self.thread.start()

    def serve(self):
        for number, replies in enumerate(self.sessions):
            connection, _ = self.listener.accept()
            with connection, connection.makefile("rb") as lines:
                nonce = os.urandom(16).hex()
                connection.sendall(f"NET_HELLO:1 {nonce}\n".encode())
                answer = lines.readline().decode().strip()
                if answer != "AUTH:" + hmac.new(self.KEY, nonce.encode(), hashlib.sha256).hexdigest():
                    connection.sendall(b"AUTH_ERROR\n")
                    continue
                # A log line and the reply to nothing yet come in one piece with the verdict.
                connection.sendall(b"AUTH_OK\n[1] [INF] [NETTEST] logged in\n" + self.greeting[number])
                for reply in replies:
                    line = lines.readline().decode().strip()
                    while line and not line.startswith("CMD:"):
                        line = lines.readline().decode().strip()
                    if not line:
                        break
                    self.received.append(line[4:])
                    connection.sendall(reply if isinstance(reply, bytes) else (reply + "\n").encode())

    def close(self):
        self.listener.close()


class NetworkPort(unittest.TestCase):
    def reader(self, sessions):
        reader = NetworkReader(sessions)
        self.addCleanup(reader.close)
        return reader

    def test_commands_and_replies_go_over_the_network(self):
        reader = self.reader([["VERSION:version=x boot=1", "STATE:activity=Home boot=1"]])
        device = devctl.Device(reader.port, None, reader.KEY)
        self.addCleanup(device.close)
        self.assertEqual(device.command("VERSION"), "VERSION:version=x boot=1")
        self.assertEqual(device.command("STATE"), "STATE:activity=Home boot=1")
        self.assertEqual(reader.received, ["VERSION", "STATE"])

    def test_a_wrong_key_ends_the_run(self):
        reader = self.reader([[]])
        with self.assertRaises(SystemExit) as end:
            devctl.Device(reader.port, None, b"another key altogether")
        self.assertIn("refused the key", str(end.exception))

    def test_a_connection_that_ends_is_made_again(self):
        reader = self.reader([["VERSION:version=x boot=1"], ["VERSION:version=x boot=1"]])
        pause, devctl.REOPEN_PAUSE = devctl.REOPEN_PAUSE, 0.05
        self.addCleanup(setattr, devctl, "REOPEN_PAUSE", pause)
        device = devctl.Device(reader.port, None, reader.KEY)
        self.addCleanup(device.close)
        self.assertEqual(device.command("VERSION"), "VERSION:version=x boot=1")
        reader_gone = time.monotonic() + 2
        while device.reopens == 0 and time.monotonic() < reader_gone:
            device.drain()
        self.assertEqual(device.reopens, 1)
        self.assertEqual(device.command("VERSION"), "VERSION:version=x boot=1")

    def quick(self):
        pause, devctl.REOPEN_PAUSE = devctl.REOPEN_PAUSE, 0.05
        self.addCleanup(setattr, devctl, "REOPEN_PAUSE", pause)

    def test_an_idle_outlasts_a_reader_that_steps_aside(self):
        self.quick()
        reader = self.reader([[b"[2] [INF] [ERS] a chapter\nNET_ASIDE:1\n[3] [INF] [ERS] more\n"], [b"BTN_OK\n"]])
        reader.greeting = [b"", b"IDLE:7000\n"]
        device = devctl.Device(reader.port, None, reader.KEY)
        self.addCleanup(device.close)
        self.assertEqual(device.command("IDLE:8000"), "IDLE:7000")
        self.assertEqual(device.command("BTN:RIGHT"), "BTN_OK")

    def test_a_command_the_reader_did_not_take_is_sent_again(self):
        self.quick()
        for text, answer in (("IDLE:8000", "IDLE:900"), ("BTN:RIGHT", "BTN_OK")):
            with self.subTest(text):
                reader = self.reader([[b"NET_ASIDE:0\n"], [answer]])
                device = devctl.Device(reader.port, None, reader.KEY)
                self.addCleanup(device.close)
                self.assertEqual(device.command(text), answer)
                self.assertEqual(reader.received, [text, text])

    def test_the_next_command_waits_for_a_reader_that_stepped_aside(self):
        self.quick()
        reader = self.reader([[b"BTN_OK\nNET_ASIDE:0\n"], [b"IDLE:300\n"]])
        device = devctl.Device(reader.port, None, reader.KEY)
        self.addCleanup(device.close)
        self.assertEqual(device.command("BTN:RIGHT"), "BTN_OK")
        self.assertEqual(device.command("IDLE"), "IDLE:300")
        self.assertEqual(reader.received, ["BTN:RIGHT", "IDLE"])

    def test_an_idle_ends_with_a_connection_that_just_breaks(self):
        self.quick()
        reader = self.reader([[b"[2] [INF] [ERS] a chapter\n"], []])
        reader.greeting = [b"", b"IDLE:7000\n"]
        device = devctl.Device(reader.port, None, reader.KEY)
        self.addCleanup(device.close)
        self.assertIsNone(device.command("IDLE:8000"))


if __name__ == "__main__":
    unittest.main(verbosity=2)
