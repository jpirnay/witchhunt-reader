#!/usr/bin/env python3
"""Regenerate the JPEG decoder test fixtures.

Run from anywhere:  python3 generate_fixtures.py
Requires Pillow.  The committed .jpg / .pgm outputs are what the tests read; this
script exists so the fixtures are reproducible and their provenance is documented.

Fixtures:
  odd_420.jpg        Baseline 4:2:0 colour JPEG with ODD width & height (35x53).
                     Guards the floor-vs-ceil descale-width bug: at 1/2 DCT scale
                     TJpgDec emits floor(35/2)=17 columns, and the BMP converter's
                     MCU-row completion check must agree or it writes zero rows.
  contrast_420.jpg   Baseline 4:2:0 colour JPEG, sharp black shapes on white (96x64).
                     The hard edges make the IDCT overshoot past [0,255]; guards the
                     grayscale BYTECLIP fix (without it the overshoot wraps mod 256).
  contrast_420.gray.pgm  Reference grayscale decode of contrast_420.jpg (Pillow),
                     used as the golden image for the clamp test.
    progressive_420.jpg Progressive 4:2:0 JPEG with broad tonal regions. Its
                                         first DC scan is sufficient for a recognizable preview.
  progressive_tall.jpg   Progressive, 16x2712 (339 DC rows) with a vertical gradient.
                     Guards the RowScaler::mapCoordinate 32-bit overflow: scaled to a
                     540-row thumbnail, `outputIndex * (sourceSize-1) << 16` wrapped from
                     output row 194 on, and every row after it was emitted from the last
                     decoded row. 339 DC rows is what a real 2708px-tall cover produces.
  progressive_wide.jpg   Progressive, 1920x16 (240 DC columns) with a horizontal gradient.
                     Same overflow on the COLUMN axis: at 382 output columns it wrapped
                     from column 275 on.
  progressive_tall_3200.jpg  Progressive, 64x3200, a vertical gradient. A cover only the 1/8
                     decode fits for is resized from it whatever its size: taller than the
                     3072 rows the baseline path takes, it must still convert.
  progressive_wide_8000.jpg  Progressive, 8000x16, a horizontal gradient. The 1/8 workspace grows
                     with the width; this one's is past the 4 KB the framebuffer converter
                     takes without a heap floor.
  thin_lines_gray.jpg    Baseline grayscale, 600x32, white with a 1-px black vertical
                     line every 7 px (x = 3, 10, 17, ...). Downscaled to 420 wide, the
                     residual 0.7 scale runs at 1/1 DCT, and nearest-neighbour sampling
                     never lands on ~30% of the lines -- they vanish. Guards the area-
                     average downscale in JpegToFramebufferConverter (epub_pipeline test).
  prog_full_420.jpg      Progressive 4:2:0 colour, 203x141 (not a multiple of the 16-px MCU),
                     libjpeg's successive-approximation scan script (DC and AC refinement
                     scans, per-scan optimised Huffman tables). prog_full_420.y.pgm is its
                     exact luma, decoded by libjpeg in YCbCr mode: the reference for the
                     full progressive decoder (ProgressiveJpeg) at every 1/2^n scale.
  prog_full_420_base.jpg The same picture as prog_full_420.jpg encoded BASELINE: through the
                     thumbnail converter both must come out alike (JpegToBmpConverter test).
  prog_full_gray.jpg     The same script on a one-component (grayscale) frame, 157x99, where
                     every scan is non-interleaved. Reference: prog_full_gray.y.pgm.
  prog_full_444_rst.jpg  4:4:4, 150x90, restart marker every 3 blocks/MCUs, so every scan
                     crosses restart boundaries inside and between bands.
  prog_full_420_base_rst.jpg  prog_full_420_base.jpg's picture, baseline, restart marker every 3
                     MCUs: with 13 MCUs a row, restarts fall inside rows and, every third row,
                     exactly on a row boundary -- where a parked TJpgDec decode resumes.
  busy_444_base.jpg, busy_422_base.jpg  The same picture baseline at 4:4:4 (150x90) and 4:2:2
                     (117x61): TJpgDec's 1x1 and 2x1 colour MCUs, part-filled at the right and
                     bottom edges (pinned decode, JpegDecoderTest).
  thin_lines_prog.jpg    thin_lines_gray.jpg's picture as a progressive JPEG (libjpeg script).
                     Through JpegToFramebufferConverter it must keep every line: the DC-only
                     preview it replaced shows 1/8 resolution, where they all blur away.
  thin_hlines_gray.jpg   The same, transposed (32x600, horizontal lines): lines in the last
                     row of an MCU row need the carry across MCU rows, not just blocks.
  thin_lines_gray_h2v2.jpg   thin_lines_gray.jpg with its frame header declaring a 2x2 sampling
                     factor (0x22) for its one component, the entropy-coded data unchanged: a
                     one-component scan is non-interleaved (T.81 A.2.2), one block an MCU whatever
                     the factor, so it is the same picture (asserted below). Taken as a 2x2 MCU,
                     75 x 4 blocks read as 38 x 2 MCUs of four ran past the data (JDR_FMT1), as a
                     real book's 2048x231 chapter divider did.
  thin_lines_gray_noeoi.jpg  thin_lines_gray.jpg without its final EOI marker: TJpgDec's 16-bit
                     look-ahead ran off the end and its last MCUs failed (JDR_INP).
  ramp_420_480.jpg   Baseline 4:2:0, 480x32, a grey ramp from black to white across. Drawn at 1:1
                     for the B/W plane its MCU row is an 18-row dither band, 8,640 bytes: over the
                     flat 8 KB the converter once allowed, which sent it to the 4-level Bayer
                     (epub_pipeline JpegDownscaleTest).
  thin_lines_gray_tbl1.jpg   thin_lines_gray.jpg with its Huffman tables relabelled 1 and its scan
                     selecting table 1 (the same picture, asserted below). TJpgDec took table 0
                     for the first component whatever the scan said: JDR_FMT1.
  contrast_420_tbl_swapped.jpg  contrast_420.jpg with tables 0 and 1 swapped and the scan selecting
                     1 for luma, 0 for chroma: the old decoder read luma with the chroma tables.
  thin_lines_gray_h1v2.jpg   thin_lines_gray.jpg declaring 1x2 (0x12), as ImageMagick's
                     `-sampling-factor 1x2` writes a gray file: TJpgDec refused any factor but
                     0x11, 0x22 and 0x21 (JDR_FMT3, a placeholder) though it plays no part.
  busy_gray.jpg      Baseline grayscale, 64x48 (8 x 6 blocks), busy_picture's content.
  busy_gray_h2v2.jpg busy_gray.jpg declaring 0x22 the same way. Its blocks fill 4 x 3 MCUs of four
                     exactly, so a 2x2 MCU decoded without an error, the blocks out of place.
  prog_420_dc_first.jpg  prog_full_420.jpg with its DC first scan (Al = 1) and its DC refinement merged
                     into one DC scan at Al = 0, every other scan as it was: DC complete in the first
                     scan, as in the real covers measured, where libjpeg's script completes it 55-80%
                     into the file. The same coefficients, so prog_full_420.y.pgm is its reference
                     (asserted below). A 1/8 decode reads it only to the end of that scan.

  prog_420_dc_al2.jpg    prog_full_420.jpg with its DC first scan at Al = 2 and the refinements 2 -> 1 and 1 -> 0
                     where the DC refinement was: a first DC scan that loses two bits, so a 1/8 decode that
                     takes only the first DC scan (decodeResized, at Al <= 1) must read on to Al = 0 here.
                     Same coefficients as prog_full_420.jpg (asserted below).

  prog_420_chroma_first.jpg  prog_full_420.jpg with its DC first scan split into a chroma-only DC first scan
                     (Cb and Cr) and then a luma one, both at Al = 1, as a jpegtran scan script can order them.
                     The first scan touches no luma, so a decode records none for it: the 1/8 resize
                     (firstDcScanOnly) must read on to the luma scan. Same coefficients (asserted below).

Progressive cases from the Free-Ink SDK decoder's test matrix (freeink-sdk c51246c8,
libs/assets/ProgressiveJpeg/test/host/run.py), each with its libjpeg luma as the reference
(<name>.y.pgm), checked like prog_full_*:
  prog_422_rst.jpg       4:2:2 (MCU 16x8), 117x61, restart marker every 3 MCUs.
  prog_420_rst_row.jpg   4:2:0, 133x77, restart marker at every MCU row.
  prog_gray_rst.jpg      Grayscale, 101x63, restart marker every 5 blocks.
  prog_tiny_9x5.jpg      4:2:0, 9x5: smaller than one MCU.
Hostile headers (review 2026-11-30); libjpeg refuses both, and each sent the interleaved DC loop past
its band, writing past the decoder's workspace:
  prog_gray_dupscan.jpg  prog_full_gray.jpg declaring 4x4 sampling, its first scan naming the one
                     component twice (Ns = 2): an interleaved scan of a one-component frame.
  prog_444_double_sof.jpg  prog_full_444_rst.jpg's picture, progressive 4:4:4 without restart markers
                     (they stopped the decode before it overran), with a second SOF2 after the first,
                     luma at 4x4: the geometry comes from the first frame header, the scans read the
                     second.
  prog_noisy_420_index.jpg  Progressive 4:2:0, 400x300 of uniform random noise (about 123 KB): its index
                     scan polls for input every 32 KB, which no other fixture is large enough to reach. A
                     decode parked mid-index must keep polling there when it resumes (ImageParkTest).
"""
import io
import os
from PIL import Image, ImageDraw

HERE = os.path.dirname(os.path.abspath(__file__))

def save_baseline_420(im, path, quality=85):
    # subsampling=2 -> 4:2:0; progressive omitted -> baseline (SOF0).
    im.convert("RGB").save(path, "JPEG", quality=quality, subsampling=2,
                           progressive=False, optimize=False)

# --- odd_420.jpg : odd dimensions, some low-frequency content ---
W, H = 35, 53
im = Image.new("RGB", (W, H), (255, 255, 255))
d = ImageDraw.Draw(im)
for y in range(H):           # vertical gradient
    g = int(255 * y / (H - 1))
    d.line([(0, y), (W, y)], fill=(g, g // 2, 255 - g))
d.rectangle([8, 12, 26, 40], fill=(0, 0, 0))
save_baseline_420(im, os.path.join(HERE, "odd_420.jpg"))

# --- contrast_420.jpg : sharp high-contrast edges (Gibbs overshoot) ---
W, H = 96, 64
im = Image.new("RGB", (W, H), (255, 255, 255))
d = ImageDraw.Draw(im)
d.rectangle([20, 16, 44, 48], fill=(0, 0, 0))     # solid black block
for i in range(6):                                 # thin black bars (max AC energy)
    x = 56 + i * 6
    d.rectangle([x, 8, x + 2, 56], fill=(0, 0, 0))
save_baseline_420(im, os.path.join(HERE, "contrast_420.jpg"))

# golden grayscale decode (reference decoder)
ref = Image.open(os.path.join(HERE, "contrast_420.jpg")).convert("L")
ref.save(os.path.join(HERE, "contrast_420.gray.pgm"))

# --- progressive_420.jpg : low-frequency regions survive a 1/8 decode ---
W, H = 96, 64
im = Image.new("RGB", (W, H), (255, 255, 255))
d = ImageDraw.Draw(im)
for x in range(W // 2):
    g = int(255 * x / (W // 2 - 1))
    d.line([(x, 0), (x, H - 1)], fill=(g, g, g))
d.rectangle([W // 2, 0, W - 1, H // 2 - 1], fill=(0, 0, 0))
d.rectangle([W // 2, H // 2, W - 1, H - 1], fill=(255, 255, 255))
im.save(os.path.join(HERE, "progressive_420.jpg"), "JPEG", quality=92,
        subsampling=2, progressive=True, optimize=False)

# --- progressive_tall.jpg / progressive_wide.jpg : mapCoordinate overflow guards ---
# Narrow/short on the other axis so the DC block count that matters is large while the
# committed file stays a few KB. Smooth gradients keep every DC block distinct, which is
# what makes "this row repeats the previous one" detectable.
def save_progressive(im, name):
    im.convert("RGB").save(os.path.join(HERE, name), "JPEG", quality=92,
                           subsampling=2, progressive=True, optimize=False)

W, H = 16, 2712                                   # 339 DC rows, as a 2708px cover produces
im = Image.new("L", (W, H))
d = ImageDraw.Draw(im)
for y in range(H):
    d.line([(0, y), (W, y)], fill=int(255 * y / (H - 1)))
save_progressive(im, "progressive_tall.jpg")

W, H = 1920, 16                                   # 240 DC columns
im = Image.new("L", (W, H))
d = ImageDraw.Draw(im)
for x in range(W):
    d.line([(x, 0), (x, H - 1)], fill=int(255 * x / (W - 1)))
save_progressive(im, "progressive_wide.jpg")

W, H = 64, 3200                                   # taller than the baseline path's 3072 rows
im = Image.new("L", (W, H))
d = ImageDraw.Draw(im)
for y in range(H):
    d.line([(0, y), (W, y)], fill=int(255 * y / (H - 1)))
save_progressive(im, "progressive_tall_3200.jpg")

W, H = 8000, 16                                   # a 1/8 workspace well over 4 KB
im = Image.new("L", (W, H))
d = ImageDraw.Draw(im)
for x in range(W):
    d.line([(x, 0), (x, H - 1)], fill=int(255 * x / (W - 1)))
save_progressive(im, "progressive_wide_8000.jpg")

# --- thin_lines_gray.jpg : 1-px strokes a point-sampling downscale drops ---
W, H = 600, 32
im = Image.new("L", (W, H), 255)
d = ImageDraw.Draw(im)
for x in range(3, W, 7):
    d.line([(x, 0), (x, H - 1)], fill=0)
im.save(os.path.join(HERE, "thin_lines_gray.jpg"), "JPEG", quality=95, progressive=False, optimize=False)
im.save(os.path.join(HERE, "thin_lines_prog.jpg"), "JPEG", quality=95, progressive=True, optimize=True)
im.transpose(Image.Transpose.TRANSPOSE).save(os.path.join(HERE, "thin_hlines_gray.jpg"), "JPEG", quality=95,
                                             progressive=False, optimize=False)

# --- prog_full_*.jpg : full progressive decode references ---
def busy_picture(w, h, mode="RGB"):
    """Hard edges, 1-px strokes, text, a gradient and noise: every frequency gets used."""
    import random
    rnd = random.Random(7)
    im = Image.new("RGB", (w, h), (250, 248, 240))
    d = ImageDraw.Draw(im)
    for x in range(w):
        d.line([(x, h * 2 // 3), (x, h - 1)], fill=(x * 255 // w, 90, 255 - x * 255 // w))
    for i in range(12):
        x0, y0 = rnd.randrange(w), rnd.randrange(h * 2 // 3)
        d.rectangle([x0, y0, x0 + rnd.randrange(8, 40), y0 + rnd.randrange(4, 24)],
                    outline=(0, 0, 0), fill=(rnd.randrange(256), rnd.randrange(256), rnd.randrange(256)))
    for x in range(3, w, 7):
        d.line([(x, 0), (x, h // 4)], fill=(0, 0, 0))
    d.text((6, h // 3), "Real alibi period 14:00", fill=(0, 0, 0))
    px = im.load()
    for _ in range(w * h // 20):
        x, y = rnd.randrange(w), rnd.randrange(h)
        px[x, y] = tuple(rnd.randrange(256) for _ in range(3))
    return im.convert(mode)

def save_reference(jpg, pgm):
    ref = Image.open(os.path.join(HERE, jpg))
    if ref.mode != "L":
        ref.draft("YCbCr", ref.size)  # libjpeg's own luma, no RGB round trip
        ref = ref.getchannel(0)
    ref.save(os.path.join(HERE, pgm))

busy_picture(203, 141).save(os.path.join(HERE, "prog_full_420.jpg"), "JPEG", quality=90, subsampling=2,
                             progressive=True, optimize=True)
save_reference("prog_full_420.jpg", "prog_full_420.y.pgm")
busy_picture(203, 141).save(os.path.join(HERE, "prog_full_420_base.jpg"), "JPEG", quality=90, subsampling=2,
                             progressive=False, optimize=False)
busy_picture(203, 141).save(os.path.join(HERE, "prog_full_420_base_rst.jpg"), "JPEG", quality=90, subsampling=2,
                             progressive=False, optimize=False, restart_marker_blocks=3)
busy_picture(150, 90).save(os.path.join(HERE, "busy_444_base.jpg"), "JPEG", quality=85, subsampling=0,
                            progressive=False, optimize=False)
busy_picture(117, 61).save(os.path.join(HERE, "busy_422_base.jpg"), "JPEG", quality=85, subsampling=1,
                            progressive=False, optimize=False)
busy_picture(157, 99, "L").save(os.path.join(HERE, "prog_full_gray.jpg"), "JPEG", quality=90,
                                 progressive=True, optimize=True)
save_reference("prog_full_gray.jpg", "prog_full_gray.y.pgm")
busy_picture(150, 90).save(os.path.join(HERE, "prog_full_444_rst.jpg"), "JPEG", quality=85, subsampling=0,
                            progressive=True, optimize=True, restart_marker_blocks=3)
save_reference("prog_full_444_rst.jpg", "prog_full_444_rst.y.pgm")

# --- the Free-Ink SDK test matrix (see the docstring) ---
busy_picture(117, 61).save(os.path.join(HERE, "prog_422_rst.jpg"), "JPEG", quality=85, subsampling=1,
                           progressive=True, optimize=True, restart_marker_blocks=3)
save_reference("prog_422_rst.jpg", "prog_422_rst.y.pgm")
busy_picture(133, 77).save(os.path.join(HERE, "prog_420_rst_row.jpg"), "JPEG", quality=85, subsampling=2,
                           progressive=True, optimize=True, restart_marker_rows=1)
save_reference("prog_420_rst_row.jpg", "prog_420_rst_row.y.pgm")
busy_picture(101, 63, "L").save(os.path.join(HERE, "prog_gray_rst.jpg"), "JPEG", quality=85, progressive=True,
                                optimize=True, restart_marker_blocks=5)
save_reference("prog_gray_rst.jpg", "prog_gray_rst.y.pgm")
# Soft content: busy_picture saturates nearly every pixel at this size, and the scaled references
# are derived from libjpeg's clamped pixels, which are then no longer the blocks' content.
tiny = Image.new("RGB", (9, 5))
for y in range(5):
    for x in range(9):
        tiny.putpixel((x, y), (60 + 15 * x, 90 + 20 * y, 200 - 10 * x))
ImageDraw.Draw(tiny).rectangle([3, 1, 5, 3], fill=(40, 40, 40))
tiny.save(os.path.join(HERE, "prog_tiny_9x5.jpg"), "JPEG", quality=85, subsampling=2, progressive=True,
          optimize=True)
save_reference("prog_tiny_9x5.jpg", "prog_tiny_9x5.y.pgm")


# --- prog_420_dc_first.jpg: the DC scans of prog_full_420.jpg merged into one at Al = 0 ---
def jpeg_segments(data):
    """[(marker, bytes)] after SOI; an SOS carries its entropy-coded data up to the next marker."""
    out, i = [], 2
    while i < len(data):
        marker = data[i + 1]
        if marker == 0xD9:
            out.append((marker, data[i:i + 2]))
            break
        end = i + 2 + ((data[i + 2] << 8) | data[i + 3])
        if marker == 0xDA:
            while not (data[end] == 0xFF and data[end + 1] != 0x00 and not 0xD0 <= data[end + 1] <= 0xD7):
                end += 1
        out.append((marker, data[i:end]))
        i = end
    return out


class EntropyReader:
    """Bits of entropy-coded data, FF 00 unstuffed."""

    def __init__(self, data):
        self.data, self.pos, self.acc, self.left = data, 0, 0, 0

    def bit(self):
        if self.left == 0:
            self.acc = self.data[self.pos]
            self.pos += 2 if self.acc == 0xFF else 1
            self.left = 8
        self.left -= 1
        return (self.acc >> self.left) & 1

    def bits(self, count):
        value = 0
        for _ in range(count):
            value = (value << 1) | self.bit()
        return value

    def symbol(self, table):
        code, length = 0, 0
        while (length, code) not in table:
            assert length < 16, "not a code of the table"
            code, length = (code << 1) | self.bit(), length + 1
        return table[(length, code)]


class EntropyWriter:
    """Bits into entropy-coded data, 0xFF stuffed, padded with ones."""

    def __init__(self):
        self.out, self.acc, self.count = bytearray(), 0, 0

    def bits(self, value, count):
        for k in range(count - 1, -1, -1):
            self.acc, self.count = (self.acc << 1) | ((value >> k) & 1), self.count + 1
            if self.count == 8:
                self.out += bytes([0xFF, 0x00]) if self.acc == 0xFF else bytes([self.acc])
                self.acc, self.count = 0, 0

    def data(self):
        while self.count:
            self.bits(1, 1)
        return bytes(self.out)


def canonical_codes(counts, symbols):
    """A Huffman table as {(length, code): symbol} and {symbol: (code, length)}."""
    decode, encode, code, k = {}, {}, 0, 0
    for length in range(1, 17):
        for _ in range(counts[length - 1]):
            decode[(length, code)] = symbols[k]
            encode[symbols[k]] = (code, length)
            code, k = code + 1, k + 1
        code <<= 1
    return decode, encode


# T.81 Annex K.3 DC tables: every size category of an 8-bit frame.
K3_LUMA_DC = ([0, 1, 5, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0], list(range(12)))
K3_CHROMA_DC = ([0, 3, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0], list(range(12)))


def read_dc_scans(data):
    """(segments, comps, mcus, order, first, refine, dc): the file's interleaved DC first scan (Al = 1)
    and DC refinement (Al = 0), and the DC coefficients they hold, in scan order. No restart markers."""
    segments = jpeg_segments(data)
    dc_tables, comps, size, first, refine = {}, None, None, None, None
    for index, (marker, seg) in enumerate(segments):
        assert marker != 0xDD, "restart markers are not handled"
        if marker == 0xC2:
            size = ((seg[5] << 8) | seg[6], (seg[7] << 8) | seg[8])
            comps = [(seg[10 + 3 * k], seg[11 + 3 * k] >> 4, seg[11 + 3 * k] & 15) for k in range(seg[9])]
        elif marker == 0xC4:
            p, end = 4, 2 + ((seg[2] << 8) | seg[3])
            while p < end:
                counts = list(seg[p + 1:p + 17])
                if seg[p] >> 4 == 0:
                    dc_tables[seg[p] & 15] = canonical_codes(counts, list(seg[p + 17:p + 17 + sum(counts)]))[0]
                p += 17 + sum(counts)
        elif marker == 0xDA:
            n, header_end = seg[4], 2 + ((seg[2] << 8) | seg[3])
            ss, ah, al = seg[5 + 2 * n], seg[7 + 2 * n] >> 4, seg[7 + 2 * n] & 15
            if ss == 0 and ah == 0:
                assert first is None and n == len(comps) and al == 1, "one interleaved DC first scan at Al = 1"
                tables = {seg[5 + 2 * k]: dc_tables[seg[6 + 2 * k] >> 4] for k in range(n)}
                first = (index, tables, seg[header_end:])
            elif ss == 0:
                assert refine is None and n == len(comps) and al == 0, "one interleaved DC refinement to Al = 0"
                refine = (index, seg[header_end:])
    height, width = size
    hmax, vmax = max(c[1] for c in comps), max(c[2] for c in comps)
    mcus = -(-width // (8 * hmax)) * -(-height // (8 * vmax))
    order = [c[0] for c in comps for _ in range(c[1] * c[2])]  # the component of each block of an MCU

    reader, pred, dc = EntropyReader(first[2]), {c[0]: 0 for c in comps}, []
    for _ in range(mcus):
        for cid in order:
            category = reader.symbol(first[1][cid])
            diff = reader.bits(category)
            if category and diff < 1 << (category - 1):
                diff -= (1 << category) - 1
            pred[cid] += diff
            dc.append(pred[cid])
    reader = EntropyReader(refine[1])
    dc = [(value << 1) | reader.bit() for value in dc]
    return segments, comps, mcus, order, first, refine, dc


def dc_first_scan(comps, mcus, order, dc, al):
    """A DC first scan at `al` of `dc` (full-precision values) with the K.3 DC tables: (DHT, SOS + data)."""
    k3 = [K3_LUMA_DC, K3_CHROMA_DC]
    encoders = {cid: canonical_codes(*k3[min(k, 1)])[1] for k, (cid, _, _) in enumerate(comps)}
    writer, pred = EntropyWriter(), {c[0]: 0 for c in comps}
    values = iter(dc)
    for _ in range(mcus):
        for cid in order:
            value = next(values) >> al
            diff, pred[cid] = value - pred[cid], value
            category = abs(diff).bit_length()
            writer.bits(*encoders[cid][category])
            writer.bits(diff if diff >= 0 else diff - 1, category)

    tables = b"".join(bytes([k]) + bytes(t[0]) + bytes(t[1]) for k, t in enumerate(k3[:min(len(comps), 2)]))
    dht = bytes([0xFF, 0xC4]) + (2 + len(tables)).to_bytes(2, "big") + tables
    return dht, dc_sos(comps, 0, al) + writer.data()


def dc_sos(comps, ah, al):
    header = bytes([len(comps)]) + b"".join(bytes([cid, min(k, 1) << 4]) for k, (cid, _, _) in enumerate(comps))
    return bytes([0xFF, 0xDA]) + (5 + len(header)).to_bytes(2, "big") + header + bytes([0, 0, (ah << 4) | al])


def dc_refinement(comps, mcus, order, dc, ah, al):
    """A DC refinement scan Ah -> Al: bit `al` of every block's DC value, MCU by MCU."""
    writer = EntropyWriter()
    values = iter(dc)
    for _ in range(mcus):
        for _ in order:
            writer.bits((next(values) >> al) & 1, 1)
    return dc_sos(comps, ah, al) + writer.data()


def rebuilt(data, segments, replacements):
    """The file with the segments at the given indexes replaced (a list of byte strings each)."""
    out = bytearray(data[:2])
    for index, (_, seg) in enumerate(segments):
        out += b"".join(replacements[index]) if index in replacements else seg
    return bytes(out)


def merge_dc_scans(data):
    """The file with its interleaved DC first scan (Al = 1) and DC refinement (Al = 0) as one
    interleaved DC scan at Al = 0, with the K.3 DC tables."""
    segments, comps, mcus, order, first, refine, dc = read_dc_scans(data)
    dht, scan = dc_first_scan(comps, mcus, order, dc, 0)
    return rebuilt(data, segments, {first[0]: [dht, scan], refine[0]: []})


def split_dc_scans(data):
    """The file with its DC scans as a first scan at Al = 2 and two refinements, 2 -> 1 and 1 -> 0, where
    the DC refinement was: the first DC scan loses two bits, which a 1/8 decode must not stop at."""
    segments, comps, mcus, order, first, refine, dc = read_dc_scans(data)
    dht, scan = dc_first_scan(comps, mcus, order, dc, 2)
    return rebuilt(data, segments, {first[0]: [dht, scan],
                                    refine[0]: [dc_refinement(comps, mcus, order, dc, 2, 1),
                                                dc_refinement(comps, mcus, order, dc, 1, 0)]})


def chroma_first_dc_scans(data):
    """The file with its interleaved DC first scan (Al = 1) split in two, as a jpegtran scan script can order
    them: a DC first scan of the chroma alone (Cb and Cr interleaved), then one of luma alone (non-interleaved,
    in raster order), both at Al = 1 with the K.3 DC tables. The interleaved DC refinement and every other scan
    stay as they were."""
    segments, comps, mcus, order, first, refine, dc = read_dc_scans(data)
    sof = next(seg for marker, seg in segments if marker == 0xC2)
    height, width = (sof[5] << 8) | sof[6], (sof[7] << 8) | sof[8]
    hmax, vmax = max(c[1] for c in comps), max(c[2] for c in comps)
    mcu_cols = -(-width // (8 * hmax))
    luma, chroma = comps[0], comps[1:]
    assert all(h == 1 and v == 1 for _, h, v in chroma), "one block of each chroma component an MCU"
    # Every block's full-precision DC value by component, block row and block column (dc is in MCU order).
    grid, values = {cid: {} for cid, _, _ in comps}, iter(dc)
    for m in range(mcus):
        my, mx = divmod(m, mcu_cols)
        for cid, h, v in comps:
            for b in range(h * v):
                by, bx = divmod(b, h)
                grid[cid][(my * v + by, mx * h + bx)] = next(values)
    luma_code, chroma_code = canonical_codes(*K3_LUMA_DC)[1], canonical_codes(*K3_CHROMA_DC)[1]

    def put(writer, code, diff):
        category = abs(diff).bit_length()
        writer.bits(*code[category])
        writer.bits(diff if diff >= 0 else diff - 1, category)

    def sos(selectors):  # [(component id, DC table)]: a DC first scan at Al = 1
        header = bytes([len(selectors)]) + b"".join(bytes([cid, table << 4]) for cid, table in selectors)
        return bytes([0xFF, 0xDA]) + (5 + len(header)).to_bytes(2, "big") + header + bytes([0, 0, 1])

    writer, pred = EntropyWriter(), {cid: 0 for cid, _, _ in chroma}
    for m in range(mcus):
        my, mx = divmod(m, mcu_cols)
        for cid, _, _ in chroma:
            value = grid[cid][(my, mx)] >> 1
            put(writer, chroma_code, value - pred[cid])
            pred[cid] = value
    chroma_scan = sos([(cid, 1) for cid, _, _ in chroma]) + writer.data()

    # A non-interleaved scan covers the component's own blocks: ceil(width / 8) x ceil(height / 8) for luma.
    writer, pred = EntropyWriter(), 0
    for row in range(-(-height // 8)):
        for col in range(-(-width // 8)):
            value = grid[luma[0]][(row, col)] >> 1
            put(writer, luma_code, value - pred)
            pred = value
    luma_scan = sos([(luma[0], 0)]) + writer.data()

    tables = b"".join(bytes([k]) + bytes(t[0]) + bytes(t[1]) for k, t in enumerate((K3_LUMA_DC, K3_CHROMA_DC)))
    dht = bytes([0xFF, 0xC4]) + (2 + len(tables)).to_bytes(2, "big") + tables
    return rebuilt(data, segments, {first[0]: [dht, chroma_scan, luma_scan]})


with open(os.path.join(HERE, "prog_full_420.jpg"), "rb") as f:
    merged = merge_dc_scans(f.read())
with open(os.path.join(HERE, "prog_420_dc_first.jpg"), "wb") as f:
    f.write(merged)
# The same coefficients: libjpeg decodes the same picture, so prog_full_420.y.pgm is the reference.
assert (Image.open(os.path.join(HERE, "prog_420_dc_first.jpg")).convert("RGB").tobytes() ==
        Image.open(os.path.join(HERE, "prog_full_420.jpg")).convert("RGB").tobytes())

with open(os.path.join(HERE, "prog_420_dc_al2.jpg"), "wb") as f:
    f.write(split_dc_scans(open(os.path.join(HERE, "prog_full_420.jpg"), "rb").read()))
assert (Image.open(os.path.join(HERE, "prog_420_dc_al2.jpg")).convert("RGB").tobytes() ==
        Image.open(os.path.join(HERE, "prog_full_420.jpg")).convert("RGB").tobytes())

with open(os.path.join(HERE, "prog_420_chroma_first.jpg"), "wb") as f:
    f.write(chroma_first_dc_scans(open(os.path.join(HERE, "prog_full_420.jpg"), "rb").read()))
assert (Image.open(os.path.join(HERE, "prog_420_chroma_first.jpg")).convert("RGB").tobytes() ==
        Image.open(os.path.join(HERE, "prog_full_420.jpg")).convert("RGB").tobytes())


# --- thin_lines_gray_h2v2.jpg / busy_gray_h2v2.jpg: a one-component frame declaring a sampling factor ---
def with_declared_sampling(data, factor):
    """The baseline one-component file with its frame header declaring `factor` for that component. The
    component then spans the whole picture (H = Hmax, V = Vmax) and its scan stays non-interleaved, so the
    entropy-coded data needs no change."""
    segments = jpeg_segments(data)
    index, sof = next((k, seg) for k, (marker, seg) in enumerate(segments) if marker == 0xC0)
    assert sof[9] == 1 and sof[11] == 0x11, "a one-component frame sampled 1x1"
    return rebuilt(data, segments, {index: [sof[:11] + bytes([factor]) + sof[12:]]})


busy_picture(64, 48, "L").save(os.path.join(HERE, "busy_gray.jpg"), "JPEG", quality=90, progressive=False,
                                optimize=False)
for plain, declared, factor in (("thin_lines_gray.jpg", "thin_lines_gray_h2v2.jpg", 0x22),
                                ("busy_gray.jpg", "busy_gray_h2v2.jpg", 0x22),
                                ("thin_lines_gray.jpg", "thin_lines_gray_h1v2.jpg", 0x12)):
    with open(os.path.join(HERE, plain), "rb") as f:
        patched = with_declared_sampling(f.read(), factor)
    with open(os.path.join(HERE, declared), "wb") as f:
        f.write(patched)
    # libjpeg reads the same picture from it.
    assert (Image.open(os.path.join(HERE, declared)).tobytes() ==
            Image.open(os.path.join(HERE, plain)).tobytes())

# --- thin_lines_gray_noeoi.jpg: a complete file whose EOI is missing ---
with open(os.path.join(HERE, "thin_lines_gray.jpg"), "rb") as f:
    whole = f.read()
assert whole.endswith(b"\xFF\xD9")
with open(os.path.join(HERE, "thin_lines_gray_noeoi.jpg"), "wb") as f:
    f.write(whole[:-2])


# --- ramp_420_480.jpg: a B/W decode at 1:1 whose dither band is over 8 KB ---
ramp = Image.new("L", (480, 32))
ImageDraw.Draw(ramp)
for x in range(480):
    for y in range(32):
        ramp.putpixel((x, y), x * 255 // 479)
save_baseline_420(ramp, os.path.join(HERE, "ramp_420_480.jpg"), quality=90)


# --- thin_lines_gray_tbl1.jpg / contrast_420_tbl_swapped.jpg: the Huffman tables the scan selects ---
def with_huffman_ids(data, ids, selectors):
    """The baseline file with every DHT table's id mapped through `ids` (old -> new, both classes) and the
    scan's table selectors (DC << 4 | AC, one per component) set to `selectors`. The coded data is unchanged."""
    segments = jpeg_segments(data)
    replaced = {}
    for index, (marker, seg) in enumerate(segments):
        seg = bytearray(seg)
        if marker == 0xC4:
            p, end = 4, 2 + ((seg[2] << 8) | seg[3])
            while p < end:
                seg[p] = (seg[p] & 0xF0) | ids[seg[p] & 0x0F]
                p += 17 + sum(seg[p + 1:p + 17])
            replaced[index] = [bytes(seg)]
        elif marker == 0xDA:
            assert seg[4] == len(selectors), "one selector per component of the scan"
            for k, selector in enumerate(selectors):
                seg[6 + 2 * k] = selector
            replaced[index] = [bytes(seg)]
    return rebuilt(data, segments, replaced)


for plain, relabelled, ids, selectors in (("thin_lines_gray.jpg", "thin_lines_gray_tbl1.jpg", {0: 1}, [0x11]),
                                          ("contrast_420.jpg", "contrast_420_tbl_swapped.jpg", {0: 1, 1: 0},
                                           [0x11, 0x00, 0x00])):
    with open(os.path.join(HERE, plain), "rb") as f:
        data = with_huffman_ids(f.read(), ids, selectors)
    with open(os.path.join(HERE, relabelled), "wb") as f:
        f.write(data)
    # libjpeg reads the same picture from it.
    assert (Image.open(os.path.join(HERE, relabelled)).tobytes() ==
            Image.open(os.path.join(HERE, plain)).tobytes())


# --- prog_gray_dupscan.jpg / prog_444_double_sof.jpg: hostile frame and scan headers ---
def with_frame_sampling(segments, index, comp, factor):
    """The SOF2 at `index` with component `comp` (0-based) declaring `factor`."""
    sof = bytearray(segments[index][1])
    sof[11 + 3 * comp] = factor
    return bytes(sof)


with open(os.path.join(HERE, "prog_full_gray.jpg"), "rb") as f:
    gray = f.read()
segments = jpeg_segments(gray)
sof_index = next(k for k, (marker, _) in enumerate(segments) if marker == 0xC2)
sos_index = next(k for k, (marker, _) in enumerate(segments) if marker == 0xDA)
sos = segments[sos_index][1]
assert sos[4] == 1, "a one-component scan"
length, cs, tables = (sos[2] << 8) | sos[3], sos[5], sos[6]
# Ns = 2 naming the same component twice; Ss, Se, Ah/Al and the entropy-coded data as they were.
twice = bytes([0xFF, 0xDA]) + (length + 2).to_bytes(2, "big") + bytes([2, cs, tables, cs, tables]) + sos[7:]
with open(os.path.join(HERE, "prog_gray_dupscan.jpg"), "wb") as f:
    f.write(rebuilt(gray, segments, {sof_index: [with_frame_sampling(segments, sof_index, 0, 0x44)],
                                     sos_index: [twice]}))

colour_file = io.BytesIO()
busy_picture(150, 90).save(colour_file, "JPEG", quality=85, subsampling=0, progressive=True, optimize=True)
colour = colour_file.getvalue()
segments = jpeg_segments(colour)
sof_index = next(k for k, (marker, _) in enumerate(segments) if marker == 0xC2)
with open(os.path.join(HERE, "prog_444_double_sof.jpg"), "wb") as f:
    f.write(rebuilt(colour, segments, {sof_index: [segments[sof_index][1],
                                                   with_frame_sampling(segments, sof_index, 0, 0x44)]}))

print("Fixtures written to", HERE)
for f in sorted(os.listdir(HERE)):
    if f.endswith((".jpg", ".pgm")):
        print(" ", f, os.path.getsize(os.path.join(HERE, f)), "bytes")

# --- prog_noisy_420_index.jpg: large enough for the index scan's 32 KB input poll ---
def save_noisy_index_fixture():
    import random
    rnd = random.Random(11)
    w, h = 400, 300
    im = Image.new("RGB", (w, h))
    px = im.load()
    for y in range(h):
        for x in range(w):
            px[x, y] = (rnd.randrange(256), rnd.randrange(256), rnd.randrange(256))
    im.save(os.path.join(HERE, "prog_noisy_420_index.jpg"), "JPEG", quality=95, subsampling=2,
            progressive=True, optimize=True)

save_noisy_index_fixture()
