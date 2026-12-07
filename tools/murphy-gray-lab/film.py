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

`report` finds the panel without a calibration: among the blocks of pixels that changed, the one whose change came
in one burst. Each frame's progress is how far it has gone from the old picture to the new one over those pixels, so
a dim frame or a faint change still times cleanly; its residual is how far it lies off that path (a flash, a
crossfade's overlap). The change timing, the contact sheet and the idea of filming the refresh come from eink-bench's
turn.py by Justin Mitchell (https://github.com/itsthisjustin/eink-bench), with his permission.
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

from PIL import Image, ImageChops, ImageDraw, ImageFilter, ImageStat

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
    """Luma of every frame, softened over 3x3 pixels. JPEG decodes straight to a fraction of its size, which costs a
    fraction of the time; the blur takes most of the sensor's per-pixel noise and keeps glyph-sized detail."""
    images = []
    for entry in film["frames"]:
        image = Image.open(folder / entry["file"])
        image.draft("L", (image.width // reduce, image.height // reduce))
        images.append(image.convert("L").filter(ImageFilter.BoxBlur(1)))
    return images


def frame_noise(images):
    """Mean per-pixel difference between neighbouring frames of a still scene."""
    pairs = list(zip(images, images[1:]))
    return statistics.mean(ImageStat.Stat(ImageChops.difference(a, b)).mean[0] for a, b in pairs)


def average(images):
    result = images[0]
    for index, image in enumerate(images[1:], start=2):
        result = Image.blend(result, image, 1 / index)
    return result


def rest_frames(rows_or_images, times):
    """The frames at rest before the command, or else the last few, where the panel has settled. Only the later
    half of those before the command: the camera's own level still settled by about 1 % in the first half second
    of the X4 Pro's film (a white card beside the device, 2026-12-07)."""
    before = [item for t, item in zip(times, rows_or_images) if t < 0]
    before = before[len(before) // 2 :]
    return before if len(before) >= 3 else list(rows_or_images)[-6:]


def binary(image, threshold):
    return image.point(lambda value: 255 if value > threshold else 0)


def connected_blocks(mask, cell=16, reach=2):
    """Boxes around the connected blocks of changed pixels, on a grid of cells, largest first, with their cell
    counts. A cell counts when a twentieth of it changed; cells up to `reach` apart join one block, so a page's
    paragraphs, a gap of a line or two between them, stay one block."""
    columns, lines = -(-mask.width // cell), -(-mask.height // cell)
    density = mask.resize((columns, lines), Image.Resampling.BOX).tobytes()
    active = {i for i, value in enumerate(density) if value > 255 // 20}
    found, seen = [], set()
    for start in sorted(active):
        if start in seen:
            continue
        seen.add(start)
        stack, members = [start], []
        while stack:
            index = stack.pop()
            members.append(index)
            y, x = divmod(index, columns)
            for dy in range(-reach, reach + 1):
                for dx in range(-reach, reach + 1):
                    other = (y + dy) * columns + x + dx
                    if 0 <= y + dy < lines and 0 <= x + dx < columns and other in active and other not in seen:
                        seen.add(other)
                        stack.append(other)
        ys, xs = zip(*(divmod(index, columns) for index in members))
        found.append((len(members), (min(xs) * cell, min(ys) * cell, min(mask.width, (max(xs) + 1) * cell),
                                     min(mask.height, (max(ys) + 1) * cell))))  # fmt: skip
    return sorted(found, reverse=True)


def burst(images, times, mask, box, window_ms=500):
    """The largest share of a block's frame-to-frame change that falls inside one window of `window_ms`. A
    refresh does most of its changing at once; a hand or a shadow moving beside the stand spreads its change over
    the film. On the X4 Pro's first film a person at the frame's edge changed more pixels than the page did
    (2026-12-07), so the size of a block cannot tell which one the panel is."""
    crop_mask = mask.crop(box)
    activity = [ImageStat.Stat(ImageChops.difference(a.crop(box), b.crop(box)), crop_mask).mean[0]
                for a, b in zip(images, images[1:])]  # fmt: skip
    # Sensor noise changes every frame a little: taken out, so a long film does not dilute a short refresh.
    floor = statistics.median(activity)
    activity = [max(0.0, value - floor) for value in activity]
    total = sum(activity)
    if total <= 0:
        return 0.0
    best, left = 0.0, 0
    running = 0.0
    for right, value in enumerate(activity):
        running += value
        while times[right + 1] - times[left + 1] > window_ms:
            running -= activity[left]
            left += 1
        best = max(best, running / total)
    return best


def analyse(images, times, box_mask=None):
    """Per frame: how far it has gone from the first frame to the last (progress, 0 to 1, over the pixels that end
    up different), how far it lies off that straight path (residual, mean levels: the in-between states, ghosts and
    flashes) and its mean level over the pixels that changed. The thresholds come from the noise of frames at rest:
    those before the command, or else the last few, where the panel has settled.

    A dim frame was what broke a fixed threshold: at 30 fps the X4 Pro's white read about 60 and a glyph changed by
    10-30 levels, so the pixels over a fixed swing of 24 were mostly noise at glyph edges (2026-12-07). Progress
    sums every changed pixel's move, so it stays clear of the noise however dim the frame is."""
    rest = rest_frames(images, times)
    noise = frame_noise(rest)
    # The old and the new picture, each averaged over three frames: the frames just before the command, and the last.
    before_frames = [image for t, image in zip(times, images) if t < 0][-3:] or images[:1]
    first, last = average(before_frames), average(images[-3:])
    net = binary(ImageChops.difference(first, last), max(4, 6 * noise))
    low, high = first, first
    for image in images[1:]:
        low, high = ImageChops.darker(low, image), ImageChops.lighter(high, image)
    swing = binary(ImageChops.subtract(high, low), max(8, 12 * noise))
    candidates = []
    if box_mask is None:
        mask = ImageChops.lighter(net, swing)
        blocks = connected_blocks(mask.filter(ImageFilter.MinFilter(3)))  # a lone pixel over the threshold is noise
        if not blocks:
            return None
        # The panel is the block whose change came in one burst; blocks under a tenth of the largest are specks.
        blocks = [block for block in blocks if block[0] >= max(4, blocks[0][0] // 10)][:5]
        candidates = sorted(((burst(images, times, mask, box), box) for _, box in blocks), reverse=True)
        box_mask = Image.new("L", mask.size, 0)
        box_mask.paste(255, candidates[0][1])
        mask = ImageChops.multiply(mask, box_mask)
    else:
        mask = box_mask
    net = ImageChops.multiply(net, box_mask)
    region = box_mask
    flat_mask, flat_net = mask.tobytes(), net.tobytes()
    where = [i for i, value in enumerate(flat_mask) if value]
    moving = [i for i, value in enumerate(flat_net) if value]
    if not where:
        return None
    before, after = first.tobytes(), last.tobytes()
    delta = {i: after[i] - before[i] for i in moving}
    scale = sum(d * d for d in delta.values())
    rows = []
    for t, image in zip(times, images):
        data = image.tobytes()
        progress = sum((data[i] - before[i]) * d for i, d in delta.items()) / scale if scale else 0.0
        residual = statistics.mean(abs(data[i] - before[i] - progress * delta.get(i, 0)) for i in where)
        mean = statistics.mean(data[i] for i in where)
        rows.append({"t_ms": t, "mean": round(mean, 2), "progress": round(progress, 3), "residual": round(residual, 2)})
    return {"rows": rows, "noise": noise, "area": len(where) / len(flat_mask), "net_area": len(moving) / len(flat_mask),
            "bounds": region.getbbox(), "candidates": candidates}  # fmt: skip


def change_window(rows, times, threshold=None):
    """Indices of the first frame that left the old picture and of the first from which the new one held, and the
    thresholds used. A film with no net change (a flash back to the same page) is timed on its residual alone."""
    rest = rest_frames(rows, times)
    step = threshold or max(0.05, 3 * max(abs(row["progress"]) for row in rest))
    off = max(1.0, 3 * max(row["residual"] for row in rest))
    moved = [i for i, row in enumerate(rows) if abs(row["progress"]) > step or row["residual"] > off]
    if not moved:
        return None
    unsettled = [i for i, row in enumerate(rows) if abs(1 - row["progress"]) > step or row["residual"] > off]
    if all(row["progress"] == 0.0 for row in rows):
        unsettled = moved
    end = min(len(rows) - 1, unsettled[-1] + 1) if unsettled else moved[0]
    return moved[0], end, step, off


def crossing(rows, start, share):
    """When progress first reached `share` from the change's start on, between frames, or None."""
    for previous, row in zip(rows[max(0, start - 1) :], rows[start:]):
        if row["progress"] >= share > previous["progress"]:
            fraction = (share - previous["progress"]) / (row["progress"] - previous["progress"])
            return previous["t_ms"] + fraction * (row["t_ms"] - previous["t_ms"])
    return None


def report(args):
    folder = FILMS / args.name
    film = json.loads((folder / "film.json").read_text())
    reduce = args.reduce
    images = load_frames(folder, film, reduce)
    times = [entry["t_ms"] for entry in film["frames"]]
    if len(images) < 8:
        raise SystemExit("too few frames")
    box_mask = None
    if args.box:
        x0, y0, x1, y1 = (round(int(v) / reduce) for v in args.box.split(","))
        box_mask = Image.new("L", images[0].size, 0)
        box_mask.paste(255, (x0, y0, x1, y1))
    result = analyse(images, times, box_mask)
    if result is None or result["area"] < 0.0005:
        raise SystemExit("nothing changed during the film (give --box to measure a region anyway)")
    rows = result["rows"]
    window = change_window(rows, times, args.threshold)
    if window is None:
        raise SystemExit("no frame left the first one's picture by more than the noise")
    start, end, step, off = window
    # A flash: the panel goes darker (or lighter) than both where it began and where it ended.
    ends = (rows[0]["mean"], rows[-1]["mean"])
    darkest = min(rows[start : end + 1], key=lambda row: row["mean"])
    lightest = max(rows[start : end + 1], key=lambda row: row["mean"])
    dip = min(ends) - darkest["mean"]
    rise = lightest["mean"] - max(ends)
    summary = {
        "frames": len(rows), "fps": film.get("fps_measured"), "changed_area": round(result["area"], 4),
        "net_area": round(result["net_area"], 4), "noise": round(result["noise"], 2), "progress_threshold": round(step, 3),
        "residual_threshold": round(off, 2), "start_ms": rows[start]["t_ms"], "settled_ms": rows[end]["t_ms"],
        "mean_before": ends[0], "mean_after": ends[1], "darkest": darkest, "lightest": lightest,
        "flash_dark": round(dip, 2), "flash_light": round(rise, 2),
        "region": [v * reduce for v in result["bounds"]],
        "most_off": max(rows[start : end + 1], key=lambda row: row["residual"]),
    }  # fmt: skip
    (folder / "report.json").write_text(json.dumps({"summary": summary, "rows": rows}, indent=1))
    period = 1000 / film["fps_measured"] if film.get("fps_measured") else 0
    command = f"CMD:{film['command']}" if film.get("command") else "the first frame"
    print(f"{args.name}: {len(rows)} frames, {period:.0f} ms apart; {100 * result['area']:.1f} % of the frame changed, "
          f"{100 * result['net_area']:.1f} % for good; noise {result['noise']:.2f} levels a pixel")
    scale = reduce
    for k, (score, box) in enumerate(result["candidates"]):
        print(f"  {'measured' if k == 0 else 'left out'}: frame box {tuple(v * scale for v in box)}, "
              f"{100 * score:.0f} % of its change within 500 ms")
    print(f"  changing from {rows[start]['t_ms']:.0f} ms to {rows[end]['t_ms']:.0f} ms after {command} "
          f"({rows[end]['t_ms'] - rows[start]['t_ms']:.0f} ms, each end within one frame; thresholds: progress "
          f"{100 * step:.0f} %, residual {off:.1f})")
    marks = {share: crossing(rows, max(0, start - 1), share) for share in (0.1, 0.5, 0.9)}
    summary["progress_ms"] = {f"{round(100 * share)}%": None if t is None else round(t) for share, t in marks.items()}
    (folder / "report.json").write_text(json.dumps({"summary": summary, "rows": rows}, indent=1))
    if all(t is not None for t in marks.values()):
        print(f"  10 % of the change at {marks[0.1]:.0f} ms, 50 % at {marks[0.5]:.0f} ms, 90 % at {marks[0.9]:.0f} ms "
              f"(between frames)")
    print(f"  mean {ends[0]:.1f} before, {ends[1]:.1f} after; darkest {darkest['mean']:.1f} at {darkest['t_ms']:.0f} ms "
          f"({dip:+.1f} below both ends), lightest {lightest['mean']:.1f} at {lightest['t_ms']:.0f} ms ({rise:+.1f} above)")
    for row in rows[max(0, start - 1) : min(len(rows), end + 2)]:
        print(f"  t={row['t_ms']:7.0f}  mean={row['mean']:6.1f}  progress={100 * row['progress']:6.1f} %  "
              f"residual={row['residual']:5.1f}")
    for t, line in film.get("lines", []):
        if any(key in line for key in ("refresh", "Wait complete", "_OK", "_ERROR", "Entering", "page complete")):
            print(f"  device {t:6d} ms: {line}")
    selected = list(range(max(0, start - 1), min(len(rows), end + 2)))
    if len(selected) > args.sheet_max:
        step_k = len(selected) / args.sheet_max
        selected = [selected[round(i * step_k)] for i in range(args.sheet_max)]
    bounds = result["bounds"]
    crops = [images[i].crop(bounds) for i in selected]
    # One stretch for every tile, from all of them together: a stretch per tile would lift a dark flash to look
    # like the frames around it.
    histogram = [sum(counts) for counts in zip(*(crop.histogram() for crop in crops))]
    total, low, high, seen = sum(histogram), 0, 255, 0
    for level, count in enumerate(histogram):
        seen += count
        if seen <= total // 100:
            low = level
        if seen >= total - total // 100:
            high = level
            break
    span = max(1, high - low)
    crops = [crop.point(lambda v: max(0, min(255, (v - low) * 255 // span))) for crop in crops]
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
    rep.add_argument("--threshold", type=float, help="share of the change (0-1) that counts as moved (default: noise)")
    rep.add_argument("--reduce", type=int, default=2, choices=(1, 2, 4, 8), help="decode frames at 1/N size")
    rep.add_argument("--sheet-max", type=int, default=48)
    args = parser.parse_args()
    return record(args) if args.step == "record" else report(args)


if __name__ == "__main__":
    sys.exit(main())
