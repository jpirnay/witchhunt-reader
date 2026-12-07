#!/usr/bin/env python3
"""Film a refresh on the stand: every camera frame for a few seconds, with a device command sent once the camera
is rolling, then when the panel started and stopped changing and whether it flashed.

  film.py record <name> [--command TEXT] [--port P] [--seconds S] [--size WxH] [--fps F]
  film.py report <name> [--box x0,y0,x1,y1] [--threshold T]

`record` writes <shots>/films/<name>/: the frames as camera JPEGs and film.json with each frame's time from the
command, the command's reply and the device lines that came during the film. `report` measures the panel's change
and writes report.json and sheet.png (the frames that changed, with their times) beside them.

Frame times are the camera driver's buffer timestamps (CLOCK_MONOTONIC, the clock time.monotonic() reads), so they
are measured from the moment the command left the host, not from when Python got round to a frame. A frame's
timestamp is taken as it arrives, so the light in it was gathered up to a frame period earlier.

The change timing, the per-frame differences from the first and the last frame and the contact sheet follow
eink-bench's turn.py by Justin Mitchell (https://github.com/itsthisjustin/eink-bench), with his permission.
Where turn.py reads a fixed box of the frame, `report` reads the pixels that changed during the film, so it needs
no calibration and works at any framing and capture size.
"""
import argparse
import fcntl
import json
import mmap
import os
import select
import statistics
import struct
import sys
import threading
import time
from fractions import Fraction
from pathlib import Path

from PIL import Image, ImageChops, ImageDraw, ImageStat

import cam

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import devctl  # noqa: E402

FILMS = cam.SHOTS / "films"

# From linux/videodev2.h on x86_64 (struct v4l2_buffer is 88 bytes there, its timestamp at 24, sequence at 56,
# memory at 60, the mmap offset at 64 and length at 72).
VIDIOC_S_FMT = 0xC0D05605
VIDIOC_S_PARM = 0xC0CC5616
VIDIOC_REQBUFS = 0xC0145608
VIDIOC_QUERYBUF = 0xC0585609
VIDIOC_QBUF = 0xC058560F
VIDIOC_DQBUF = 0xC0585611
VIDIOC_STREAMON = 0x40045612
VIDIOC_STREAMOFF = 0x40045613
BUF_TYPE_VIDEO_CAPTURE = 1
MEMORY_MMAP = 1
FIELD_NONE = 1
PIX_FMT_MJPEG = 0x47504A4D
BUF_FLAG_TIMESTAMP_MASK = 0xE000
BUF_FLAG_TIMESTAMP_MONOTONIC = 0x2000
BUFFERS = 6
MAX_SECONDS = 30

# The 20MP U3 runs MJPEG at 1920x1080 and 30 fps. Its stills take exposure 3300, which the 7.5 fps raw frame allows;
# at 30 fps the frame time caps it.
FILM_SIZE = (1920, 1080)
FILM_FPS = 30


class Stream:
    """MJPEG frames from a V4L2 camera through mmap buffers: (driver timestamp in seconds, sequence, JPEG bytes)."""

    def __init__(self, device, size, fps):
        self.fd = os.open(device, os.O_RDWR | os.O_NONBLOCK)
        self.maps = []
        try:
            self._start(size, fps)
        except OSError:
            self.close()
            raise

    def _start(self, size, fps):
        fmt = bytearray(208)
        struct.pack_into("<I", fmt, 0, BUF_TYPE_VIDEO_CAPTURE)
        struct.pack_into("<IIII", fmt, 8, size[0], size[1], PIX_FMT_MJPEG, FIELD_NONE)
        fcntl.ioctl(self.fd, VIDIOC_S_FMT, fmt)
        width, height, pixel_format = struct.unpack_from("<III", fmt, 8)
        if pixel_format != PIX_FMT_MJPEG:
            raise SystemExit("the camera offers no MJPEG")
        self.size = (width, height)
        parm = bytearray(204)
        period = 1 / Fraction(fps).limit_denominator(1000)
        struct.pack_into("<I", parm, 0, BUF_TYPE_VIDEO_CAPTURE)
        struct.pack_into("<II", parm, 12, period.numerator, period.denominator)
        fcntl.ioctl(self.fd, VIDIOC_S_PARM, parm)
        numerator, denominator = struct.unpack_from("<II", parm, 12)
        self.fps = denominator / numerator if numerator else 0.0
        request = bytearray(20)
        struct.pack_into("<III", request, 0, BUFFERS, BUF_TYPE_VIDEO_CAPTURE, MEMORY_MMAP)
        fcntl.ioctl(self.fd, VIDIOC_REQBUFS, request)
        for index in range(struct.unpack_from("<I", request, 0)[0]):
            buffer = self._buffer(index)
            fcntl.ioctl(self.fd, VIDIOC_QUERYBUF, buffer)
            offset, length = struct.unpack_from("<I", buffer, 64)[0], struct.unpack_from("<I", buffer, 72)[0]
            self.maps.append(mmap.mmap(self.fd, length, mmap.MAP_SHARED, mmap.PROT_READ | mmap.PROT_WRITE,
                                       offset=offset))  # fmt: skip
            fcntl.ioctl(self.fd, VIDIOC_QBUF, self._buffer(index))
        fcntl.ioctl(self.fd, VIDIOC_STREAMON, struct.pack("<i", BUF_TYPE_VIDEO_CAPTURE))

    @staticmethod
    def _buffer(index=0):
        buffer = bytearray(88)
        struct.pack_into("<II", buffer, 0, index, BUF_TYPE_VIDEO_CAPTURE)
        struct.pack_into("<I", buffer, 60, MEMORY_MMAP)
        return buffer

    def next(self, timeout=2.0):
        """The next frame, or None if none came within `timeout` seconds."""
        if not select.select([self.fd], [], [], timeout)[0]:
            return None
        buffer = self._buffer()
        fcntl.ioctl(self.fd, VIDIOC_DQBUF, buffer)
        index = struct.unpack_from("<I", buffer, 0)[0]
        used, flags = struct.unpack_from("<II", buffer, 8)
        seconds, micros = struct.unpack_from("<qq", buffer, 24)
        sequence = struct.unpack_from("<I", buffer, 56)[0]
        if flags & BUF_FLAG_TIMESTAMP_MASK != BUF_FLAG_TIMESTAMP_MONOTONIC:
            raise SystemExit(f"the camera's timestamps are not CLOCK_MONOTONIC (flags {flags:#x})")
        data = bytes(self.maps[index][:used])
        fcntl.ioctl(self.fd, VIDIOC_QBUF, self._buffer(index))
        return seconds + micros / 1e6, sequence, data

    def close(self):
        try:
            fcntl.ioctl(self.fd, VIDIOC_STREAMOFF, struct.pack("<i", BUF_TYPE_VIDEO_CAPTURE))
        except OSError:
            pass  # never started
        for area in self.maps:
            area.close()
        os.close(self.fd)


def record(args):
    if args.seconds > MAX_SECONDS:
        raise SystemExit(f"at most {MAX_SECONDS} s")
    folder = FILMS / args.name
    folder.mkdir(parents=True, exist_ok=True)
    for old in folder.glob("*.jpg"):
        old.unlink()
    device = None
    if args.command:
        if not args.port:
            raise SystemExit("--command needs --port (or MURPHY_PORT)")
        device = devctl.Device(args.port)
    exposure = cam.lock(args.device, args.exposure, args.gain)
    stream = Stream(args.device, args.size, args.fps)
    frames, failure = [], []
    sent_at = [None]  # when the command left, shared with the capture thread: a gap after it is a real loss
    stop = threading.Event()

    def capture():
        # Its own thread, so a command waiting for its reply does not hold frames back until the buffers run out.
        # The 20MP U3 sends one frame, pauses about 1.5 s and only then streams at its rate (2026-12-07): frames
        # before such a gap are dropped, so the film and its frames at rest start where the stream runs steadily.
        gap = 3 / stream.fps if stream.fps else 1.0
        try:
            while not stop.is_set():
                frame = stream.next()
                if frame is None:
                    failure.append("no frame for 2 s")
                    return
                stamp, sequence, data = frame
                if frames and stamp - frames[-1][0] > gap and sent_at[0] is None:
                    for _, _, old in frames:
                        (folder / old).unlink()
                    frames.clear()
                name = f"{len(frames):05d}.jpg"
                (folder / name).write_bytes(data)
                frames.append((stamp, sequence, name))
        except (OSError, SystemExit) as error:  # a thread drops SystemExit without a word
            failure.append(str(error))

    worker = threading.Thread(target=capture, daemon=True)
    worker.start()
    command, reply, lines = None, None, []
    try:
        # Frames before the command show the panel at rest: `report` takes its noise floor from them.
        deadline = time.monotonic() + 10
        while (not frames or frames[-1][0] - frames[0][0] < args.pre) and not failure and time.monotonic() < deadline:
            time.sleep(0.01)
        if failure or not frames:
            raise SystemExit(f"the camera did not start: {failure or 'no frame within 10 s'}")
        start = frames[0][0]
        if device is not None:
            command = args.command[4:] if args.command.startswith("CMD:") else args.command
            device.drain()
            sent_at[0] = time.monotonic()
            try:
                reply = device.command(command)
            except (devctl.DeliveryUncertain, devctl.LinkUnsynced) as error:
                reply = f"{type(error).__name__}: {error}"  # the film goes on: what the panel did still counts
            if reply is None:
                reply = "no reply (the port went away and was opened again)"
            lines.append((round((time.monotonic() - sent_at[0]) * 1000), reply))
        end = (sent_at[0] if sent_at[0] is not None else start) + args.seconds
        while time.monotonic() < end and not failure:
            if device is not None:
                line = device.read_line(min(end, time.monotonic() + 0.1))
                if line is not None:
                    lines.append((round((time.monotonic() - sent_at[0]) * 1000), line))
            else:
                time.sleep(0.05)
    finally:
        stop.set()
        worker.join(timeout=5)
        stream.close()
        if device is not None:
            device.close()
    if failure:
        print(f"capture stopped early: {failure[0]}", file=sys.stderr)
    zero = sent_at[0] if sent_at[0] is not None else frames[0][0]
    skipped = sum(b[1] - a[1] - 1 for a, b in zip(frames, frames[1:]))
    span = frames[-1][0] - frames[0][0]
    measured = (len(frames) - 1) / span if span > 0 else 0.0
    film = {
        "size": list(stream.size), "fps_asked": args.fps, "fps_granted": round(stream.fps, 2),
        "fps_measured": round(measured, 2), "frames_skipped": skipped, "exposure": exposure, "gain": args.gain,
        "camera": cam._NAME, "command": command, "reply": reply, "lines": lines,
        "frames": [{"file": name, "t_ms": round((stamp - zero) * 1000, 1), "sequence": sequence}
                   for stamp, sequence, name in frames],
    }  # fmt: skip
    (folder / "film.json").write_text(json.dumps(film, indent=1))
    print(f"{folder}: {len(frames)} frames at {measured:.1f} fps ({stream.size[0]}x{stream.size[1]}, asked "
          f"{args.fps:g}, granted {stream.fps:g}), {skipped} skipped by the driver, exposure {exposure}")
    if command:
        print(f"CMD:{command} -> {reply}")
    return 1 if failure else 0


def load_frames(folder, film, reduce):
    """Luma of every frame. JPEG decodes straight to a fraction of its size, which costs a fraction of the time."""
    images = []
    for entry in film["frames"]:
        image = Image.open(folder / entry["file"])
        image.draft("L", (image.width // reduce, image.height // reduce))
        images.append(image.convert("L"))
    return images


def changed_mask(images, threshold):
    """The pixels whose level moved by more than `threshold` at some point in the film: the part of the panel
    the refresh touched. Gentle blurring first, so single noisy pixels do not count."""
    low, high = images[0], images[0]
    for image in images[1:]:
        low, high = ImageChops.darker(low, image), ImageChops.lighter(high, image)
    spread = ImageChops.subtract(high, low)
    return spread.point(lambda value: 255 if value > threshold else 0)


def report(args):
    folder = FILMS / args.name
    film = json.loads((folder / "film.json").read_text())
    reduce = args.reduce
    images = load_frames(folder, film, reduce)
    times = [entry["t_ms"] for entry in film["frames"]]
    if len(images) < 3:
        raise SystemExit("too few frames")
    if args.box:
        x0, y0, x1, y1 = (round(int(v) / reduce) for v in args.box.split(","))
        images = [image.crop((x0, y0, x1, y1)) for image in images]
        mask = Image.new("L", images[0].size, 255)
    else:
        mask = changed_mask(images, args.mask_threshold)
    area = ImageStat.Stat(mask).mean[0] / 255
    if area < 0.001:
        raise SystemExit("nothing changed during the film (give --box to measure a region anyway)")
    bounds = mask.getbbox()
    first, last = images[0], images[-1]
    rows = []
    for t, image in zip(times, images):
        mean = ImageStat.Stat(image, mask).mean[0]
        from_first = ImageStat.Stat(ImageChops.difference(image, first), mask).mean[0]
        to_last = ImageStat.Stat(ImageChops.difference(image, last), mask).mean[0]
        rows.append({"t_ms": t, "mean": round(mean, 2), "from_first": round(from_first, 2), "to_last": round(to_last, 2)})
    # The noise floor: how much frames differ from the first while the panel is still at rest, before the command.
    rest = [row["from_first"] for row in rows[1:] if row["t_ms"] < 0]
    noise = max(rest) if rest else None
    threshold = args.threshold if args.threshold else max(1.5, 3 * noise) if noise is not None else 1.5
    changing = [i for i, row in enumerate(rows) if row["from_first"] > threshold]
    settling = [i for i, row in enumerate(rows) if row["to_last"] > threshold]
    if not changing:
        raise SystemExit(f"no frame differs from the first by more than {threshold:.2f}")
    start, end = changing[0], (settling[-1] + 1 if settling else changing[0])
    end = min(end, len(rows) - 1)
    # A flash: the panel goes darker (or lighter) than both where it began and where it ended.
    ends = (rows[0]["mean"], rows[-1]["mean"])
    darkest = min(rows[start : end + 1], key=lambda row: row["mean"])
    lightest = max(rows[start : end + 1], key=lambda row: row["mean"])
    dip = min(ends) - darkest["mean"]
    rise = lightest["mean"] - max(ends)
    summary = {
        "frames": len(rows), "fps": film.get("fps_measured"), "changed_area": round(area, 4), "threshold": round(threshold, 2),
        "noise": None if noise is None else round(noise, 2), "start_ms": rows[start]["t_ms"],
        "settled_ms": rows[end]["t_ms"], "mean_before": ends[0], "mean_after": ends[1],
        "darkest": darkest, "lightest": lightest, "flash_dark": round(dip, 2), "flash_light": round(rise, 2),
    }  # fmt: skip
    (folder / "report.json").write_text(json.dumps({"summary": summary, "rows": rows}, indent=1))
    period = 1000 / film["fps_measured"] if film.get("fps_measured") else 0
    command = f"CMD:{film['command']}" if film.get("command") else "the first frame"
    print(f"{args.name}: {len(rows)} frames, {period:.0f} ms apart; {100 * area:.1f} % of the frame changed; "
          f"threshold {threshold:.2f}" + (f" (noise at rest {noise:.2f})" if noise is not None else " (no frames at rest)"))
    print(f"  changing from {rows[start]['t_ms']:.0f} ms to {rows[end]['t_ms']:.0f} ms after {command} "
          f"({rows[end]['t_ms'] - rows[start]['t_ms']:.0f} ms, each end within one frame)")
    print(f"  mean {ends[0]:.1f} before, {ends[1]:.1f} after; darkest {darkest['mean']:.1f} at {darkest['t_ms']:.0f} ms "
          f"({dip:+.1f} below both ends), lightest {lightest['mean']:.1f} at {lightest['t_ms']:.0f} ms ({rise:+.1f} above)")
    for row in rows[max(0, start - 1) : min(len(rows), end + 2)]:
        print(f"  t={row['t_ms']:7.0f}  mean={row['mean']:6.1f}  from-first={row['from_first']:5.1f}  "
              f"to-last={row['to_last']:5.1f}")
    for t, line in film.get("lines", []):
        if any(key in line for key in ("refresh", "Wait complete", "_OK", "_ERROR", "Entering")):
            print(f"  device {t:6d} ms: {line}")
    selected = list(range(max(0, start - 1), min(len(rows), end + 2)))
    if len(selected) > args.sheet_max:
        step = len(selected) / args.sheet_max
        selected = [selected[round(i * step)] for i in range(args.sheet_max)]
    crops = [images[i].crop(bounds) for i in selected]
    tile_w = 200
    tile_h = max(1, round(tile_w * crops[0].height / crops[0].width))
    columns = 8
    sheet = Image.new("L", (columns * (tile_w + 4), ((len(crops) + columns - 1) // columns) * (tile_h + 18)), 255)
    draw = ImageDraw.Draw(sheet)
    for k, (i, crop) in enumerate(zip(selected, crops)):
        x, y = (k % columns) * (tile_w + 4), (k // columns) * (tile_h + 18)
        sheet.paste(crop.resize((tile_w, tile_h)), (x, y + 16))
        draw.text((x + 2, y + 2), f"{rows[i]['t_ms']:.0f} ms", fill=0)
    sheet.save(folder / "sheet.png")
    print(f"  {folder / 'sheet.png'}")
    return 0


def size_arg(text):
    width, height = text.lower().split("x")
    return int(width), int(height)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--device", default="/dev/video0")
    steps = parser.add_subparsers(dest="step", required=True)
    rec = steps.add_parser("record", help="film the panel, sending a command once the camera rolls")
    rec.add_argument("name")
    rec.add_argument("--command", help="sent as CMD:<command> (the prefix may be given or left out)")
    rec.add_argument("--port", default=os.environ.get("MURPHY_PORT"))
    rec.add_argument("--seconds", type=float, default=3.0, help="filmed after the command")
    rec.add_argument("--pre", type=float, default=0.5, help="seconds filmed before the command")
    rec.add_argument("--size", type=size_arg, default=FILM_SIZE)
    rec.add_argument("--fps", type=float, default=FILM_FPS)
    rec.add_argument("--exposure", type=int, default=cam.EXPOSURE)
    rec.add_argument("--gain", type=int, default=cam.GAIN)
    rep = steps.add_parser("report", help="when the panel changed, and the frames that show it")
    rep.add_argument("name")
    rep.add_argument("--box", help="x0,y0,x1,y1 in frame pixels, instead of the pixels that changed")
    rep.add_argument("--threshold", type=float, help="mean difference that counts as changed (default from noise)")
    rep.add_argument("--mask-threshold", type=int, default=24, help="level swing that puts a pixel in the region")
    rep.add_argument("--reduce", type=int, default=2, choices=(1, 2, 4, 8), help="decode frames at 1/N size")
    rep.add_argument("--sheet-max", type=int, default=48)
    args = parser.parse_args()
    return record(args) if args.step == "record" else report(args)


if __name__ == "__main__":
    sys.exit(main())
