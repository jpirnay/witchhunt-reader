#!/usr/bin/env python3
"""Aim the stand's camera: a live picture in the browser with what helps to place a board and focus on it.

  LAB_BOARD=<board> aim.py [--lock] [--device /dev/video0] [--size 1600x1200] [--fps 27.5] [--port 8770]

Open http://127.0.0.1:8770/ and move the stand or turn the lens ring while watching it. Over the picture:

- a cross at the frame's centre and lines at its thirds;
- the panel's outline from the board's last `film.py calibrate` at this size (LAB_BOARD picks the board), to put a
  board back where it stood; none when there is no calibration;
- in each ninth of the frame its sharpness and the best it reached since the last Reset: turn the ring until the
  ninths over the panel peak. Sharpness is the spread of a Laplacian over the ninth, so it needs detail on the
  screen (text, not a blank page), and it only compares the same scene: move the stand, then Reset. Ninths over the
  panel that peak at different ring positions mean the camera looks at the panel at a slant;
- the share of clipped pixels: above a few percent the white page is lost to the exposure.

It reads the camera directly (V4L2, as film.py), not through PipeWire. It leaves the camera's settings as the last
program set them; --lock sets the measurement settings first (cam.lock: exposure, gain, white balance, autofocus off),
so the picture is the one film.py and cam.py see. Ctrl-C ends it and frees the camera for the other scripts.
"""
import argparse
import io
import json
import statistics
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

from PIL import Image, ImageDraw, ImageFilter, ImageFont, ImageStat

import cam
import film

# The Laplacian, offset so that its negative half survives the 8-bit result. Clipping at the extremes only flattens
# the strongest edges, which a sharper focus still raises around them.
LAPLACIAN = ImageFilter.Kernel((3, 3), (0, 1, 0, 1, -4, 1, 0, 1, 0), scale=1, offset=128)
PREVIEW_WIDTH = 1200
CLIPPED = 250


def sharpness(laplacian, box=None):
    """The spread of a Laplacian image over `box` (the whole image without one)."""
    return ImageStat.Stat(laplacian.crop(box) if box else laplacian).stddev[0]


def ninths(size):
    """The frame's nine cells, row by row, as (x0, y0, x1, y1)."""
    width, height = size
    xs = [width * k // 3 for k in range(4)]
    ys = [height * k // 3 for k in range(4)]
    return [(xs[c], ys[r], xs[c + 1], ys[r + 1]) for r in range(3) for c in range(3)]


def clipped_share(gray):
    histogram = gray.histogram()
    return sum(histogram[CLIPPED:]) / max(1, sum(histogram))


def saved_outline(size):
    """The panel's corners from film.py's calibration at this frame size, or None."""
    path = film.calibration_path(size)
    if not path.exists():
        return None
    corners = json.loads(path.read_text()).get("corners")
    return [tuple(point) for point in corners] if corners and len(corners) == 4 else None


def rating(value, best):
    """The colour of a sharpness against the best seen: green near the peak, red far below it."""
    if best <= 0:
        return (200, 200, 200)
    share = value / best
    return (60, 220, 90) if share >= 0.95 else (240, 200, 40) if share >= 0.8 else (240, 70, 60)


class Aim:
    """The newest annotated frame as JPEG, and the best sharpness per ninth since the last reset."""

    def __init__(self, size):
        self.size = size
        self.cells = ninths(size)
        self.best = [0.0] * len(self.cells)
        self.outline = saved_outline(size)
        self.jpeg = b""
        self.status = ""
        self.ready = threading.Condition()
        self.sequence = 0
        try:
            self.font = ImageFont.load_default(size=22)
        except TypeError:  # Pillow before 10.1
            self.font = ImageFont.load_default()

    def reset(self):
        self.best = [0.0] * len(self.cells)

    def take(self, data):
        gray = Image.open(io.BytesIO(data)).convert("L")
        laplacian = gray.filter(LAPLACIAN)
        values = [sharpness(laplacian, box) for box in self.cells]
        self.best = [max(b, v) for b, v in zip(self.best, values)]
        clipped = clipped_share(gray)
        scale = PREVIEW_WIDTH / gray.width
        preview = gray.resize((PREVIEW_WIDTH, round(gray.height * scale))).convert("RGB")
        draw = ImageDraw.Draw(preview)
        width, height = preview.size
        for k in (1, 2):
            draw.line([(width * k / 3, 0), (width * k / 3, height)], fill=(90, 90, 90))
            draw.line([(0, height * k / 3), (width, height * k / 3)], fill=(90, 90, 90))
        cx, cy = width / 2, height / 2
        draw.line([(cx - 30, cy), (cx + 30, cy)], fill=(255, 220, 0), width=2)
        draw.line([(cx, cy - 30), (cx, cy + 30)], fill=(255, 220, 0), width=2)
        if self.outline:
            points = [(x * scale, y * scale) for x, y in self.outline]
            draw.line(points + points[:1], fill=(60, 220, 90), width=2)
        for (x0, y0, _, _), value, best in zip(self.cells, values, self.best):
            text = f"{value:.1f} / {best:.1f}"
            at = (x0 * scale + 10, y0 * scale + 10)
            draw.rectangle(draw.textbbox(at, text, font=self.font), fill=(0, 0, 0))
            draw.text(at, text, fill=rating(value, best), font=self.font)
        self.status = (f"sharpness now / best per ninth; centre {values[4]:.1f} (best {self.best[4]:.1f}); "
                       f"clipped {clipped * 100:.1f} %; outline: "
                       f"{'film.py calibration' if self.outline else 'none at this size'}")  # fmt: skip
        out = io.BytesIO()
        preview.save(out, "JPEG", quality=80)
        with self.ready:
            self.jpeg = out.getvalue()
            self.sequence += 1
            self.ready.notify_all()

    def wait(self, after, timeout=5):
        with self.ready:
            self.ready.wait_for(lambda: self.sequence != after, timeout)
            return self.sequence, self.jpeg


PAGE = b"""<!doctype html><meta charset="utf-8"><title>Aim the camera</title>
<style>body{margin:0;background:#111;color:#ddd;font:15px sans-serif}img{display:block;max-width:100%;
max-height:calc(100vh - 3em);margin:auto}p{margin:.6em 1em}button{font:inherit}</style>
<img src="/stream.mjpg"><p><button id="reset">Reset best</button> <span id="status"></span></p>
<script>
const status = document.getElementById('status');
document.getElementById('reset').onclick = () =>
  fetch('/reset', {method: 'POST', headers: {'Content-Type': 'application/json'}, body: '{}'});
setInterval(async () => { try { status.textContent = await (await fetch('/status')).text(); } catch {} }, 500);
</script>"""


def serve(aim, port):
    class Handler(BaseHTTPRequestHandler):
        def local(self):
            # Only pages from this machine, so another site cannot reach the viewer through the browser.
            if self.headers.get("Host", "").partition(":")[0] in ("localhost", "127.0.0.1"):
                return True
            self.send_error(403)
            return False

        def do_GET(self):
            if not self.local():
                return
            if self.path == "/":
                self.reply("text/html", PAGE)
            elif self.path == "/status":
                self.reply("text/plain; charset=utf-8", aim.status.encode())
            elif self.path == "/stream.mjpg":
                self.send_response(200)
                self.send_header("Content-Type", "multipart/x-mixed-replace; boundary=frame")
                self.send_header("Cache-Control", "no-store")
                self.end_headers()
                seen = -1
                try:
                    while True:
                        seen, jpeg = aim.wait(seen)
                        if jpeg:
                            self.wfile.write(b"--frame\r\nContent-Type: image/jpeg\r\nContent-Length: "
                                             + str(len(jpeg)).encode() + b"\r\n\r\n" + jpeg + b"\r\n")  # fmt: skip
                except (BrokenPipeError, ConnectionResetError):
                    pass
            else:
                self.send_error(404)

        def do_POST(self):
            if not self.local():
                return
            # A JSON body cannot be sent across sites without the browser asking this server first.
            if self.path != "/reset" or self.headers.get_content_type() != "application/json":
                self.send_error(404)
                return
            aim.reset()
            self.reply("text/plain", b"ok")

        def reply(self, mime, data):
            self.send_response(200)
            self.send_header("Content-Type", mime)
            self.send_header("Content-Length", str(len(data)))
            self.send_header("Cache-Control", "no-store")
            self.end_headers()
            self.wfile.write(data)

        def log_request(self, code="-", size="-"):
            pass

    server = ThreadingHTTPServer(("127.0.0.1", port), Handler)
    server.daemon_threads = True
    threading.Thread(target=server.serve_forever, daemon=True).start()
    return server


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--device", default="/dev/video0")
    parser.add_argument("--size", type=film.size_arg, default=film.FILM_SIZE, help="frame size, WxH")
    parser.add_argument("--fps", type=float, default=film.FILM_FPS)
    parser.add_argument("--port", type=int, default=8770)
    parser.add_argument("--lock", action="store_true", help="set the measurement exposure, gain and white balance")
    args = parser.parse_args()
    if args.lock:
        print(f"exposure locked at {cam.lock(args.device, cam.EXPOSURE, cam.GAIN)}, gain {cam.GAIN}", flush=True)
    stream = film.Stream(args.device, args.size, args.fps)
    try:
        aim = Aim(stream.size)
        server = serve(aim, args.port)
        print(f"{cam._NAME or args.device}: {stream.size[0]}x{stream.size[1]} at {stream.fps:.1f} fps; "
              f"open http://127.0.0.1:{server.server_port}/ (Ctrl-C ends and frees the camera)", flush=True)
        took = []
        while True:
            frame = stream.next()
            if frame is None:
                raise SystemExit("the camera stopped sending frames")
            # Only the newest frame is worth the work: the rest queued while the last one was drawn.
            while (newer := stream.next(timeout=0)) is not None:
                frame = newer
            start = time.monotonic()
            aim.take(frame[2])
            took.append(time.monotonic() - start)
            if len(took) == 50:
                print(f"drawing takes {statistics.mean(took) * 1000:.0f} ms a picture", flush=True)
                took.clear()
    except KeyboardInterrupt:
        pass
    finally:
        stream.close()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
