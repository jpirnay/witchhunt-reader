"""The stem fitter's reference (docs/design/stem-fitter.md): the algorithm lib/EpdFont/ttf/TtfStemFit.cpp runs, in
Python integers. The C++ must match it point for point; gen_golden.py turns its output into the host test's golden
hashes (test/ttf_rasterizer/stem_fit_golden.h).

Integer arithmetic only. `//` only on non-negative operands; `>>` and `& ~63` floor on negatives, as in C++20.
"""

# Section 2.0 of the design: constants.
SLOPE = 14  # a vector runs along the axis when |dv| >= 14 * (|du| - 1) and |dv| > |du|
MIN_LEN = 64  # shortest segment, along
MAX_DRIFT = 64  # widest a segment may wander, across
MIN_OVERLAP = 48  # two segments make a stem when they face each other along at least this
DUP = 8  # two stems whose edges both agree this closely are one stroke
BLUE_REACH = 64  # a line moves an edge at most this far
XH_BIAS = 40  # a top line's row is (line + 40) & ~63, FreeType's x-height threshold
EDGE = 8  # a flat edge this near the glyph's own top or bottom may become a single
NEAR = 16  # a single this near an item's edge is not added
THIN_MIN = 48  # a stroke under a pixel keeps its width, but at least this: one clean gray row in AA
SOFT_LO, SOFT_HI = 22, 42  # a width's fraction below 22/64 is dropped, from 42/64 it is a whole pixel
STD_DIV, STD_MAX = 6, 32  # a stem within min(std // 6, 32) of the standard width takes it
TIE = 3  # stems of one glyph whose widths differ by at most this get one fitted width
GAP_KEEP, MIN_GAP = 16, 64  # facing stems at least 16 apart stay at least a pixel apart
MAX_SEGS, MAX_ITEMS = 96, 48  # table sizes, per axis
COORD_MAX = 30000  # a glyph with a coordinate beyond this either way is not fitted
FIT_MAX_PPEM = 3072  # no fitting above 48 px per em
STRENGTH_MAX = 1 << 30  # the baseline's: never dropped


def max_stem(ppem):
    return max(ppem // 4, 192)


def min_stem(ppem):
    return max(ppem // 64, 16)


def tol(ppem):
    return min(ppem // 40, 32)


def rnd(v):
    return (v + 32) & ~63


def orientation(pts, ends):
    """+1: TrueType (area < 0), -1: PostScript, 0: none. The engine's orientation() for coordinates under 2^15."""
    area = 0
    start = 0
    for end in ends:
        for i in range(start, end + 1):
            p = end if i == start else i - 1
            area += (pts[i][1] - pts[p][1]) * (pts[i][0] + pts[p][0])
        start = end + 1
    return 1 if area < 0 else (-1 if area > 0 else 0)


def segments(pts, ends, axis, tt):
    """2.3: runs of the control polygon along the axis, as [pos, vmin, vmax, pol, used]; None past MAX_SEGS."""
    a, b = axis, 1 - axis
    segs = []
    start_c = 0
    for end in ends:
        idx = list(range(start_c, end + 1))
        start_c = end + 1
        n = len(idx)
        if n < 2:
            continue

        def cls(k):
            i, j = idx[k], idx[(k + 1) % n]
            du = pts[j][a] - pts[i][a]
            dv = pts[j][b] - pts[i][b]
            if du == 0 and dv == 0:
                return None
            if dv != 0 and abs(dv) >= SLOPE * (abs(du) - 1) and abs(dv) > abs(du):
                return 1 if dv > 0 else -1
            return 0

        classes = [cls(k) for k in range(n)]
        prev = None
        for k in range(n - 1, -1, -1):
            if classes[k] is not None:
                prev = classes[k]
                break
        if prev is None:
            continue
        start = None
        for k in range(n):
            c = classes[k]
            if c is None:
                continue
            if c != prev:
                start = k
                break
            prev = c
        if start is None:
            continue

        run = 0
        umin = umax = vmin = vmax = 0

        def close():
            if run != 0 and vmax - vmin >= MIN_LEN and umax - umin <= MAX_DRIFT:
                pol = 1 if (axis == 0 and (run > 0) == tt) or (axis == 1 and (run < 0) == tt) else -1
                segs.append([(umin + umax) >> 1, vmin, vmax, pol, False])

        for step in range(n):
            k = (start + step) % n
            c = classes[k]
            if c is None:
                continue
            i, j = idx[k], idx[(k + 1) % n]
            if c != run:
                close()
                run = c
                if c != 0:
                    umin = umax = pts[i][a]
                    vmin = vmax = pts[i][b]
            if run != 0:
                umin, umax = min(umin, pts[j][a]), max(umax, pts[j][a])
                vmin, vmax = min(vmin, pts[j][b]), max(vmax, pts[j][b])
        close()
        if len(segs) > MAX_SEGS:
            return None
    return segs


def stems(segs, ppem):
    """2.4: mutually nearest segments of opposite polarity, as dicts; marks the segments used."""
    lo_w, hi_w = min_stem(ppem), max_stem(ppem)
    best = []
    for i, (pi, vi0, vi1, oi, _) in enumerate(segs):
        choice = None
        for j, (pj, vj0, vj1, oj, _) in enumerate(segs):
            if oj == oi:
                continue
            d = (pj - pi) * oi
            if not lo_w <= d <= hi_w:
                continue
            ov = min(vi1, vj1) - max(vi0, vj0)
            if ov < MIN_OVERLAP:
                continue
            key = (d, -ov, j)
            if choice is None or key < choice[0]:
                choice = (key, j, ov)
        best.append(choice)
    out = []
    for i, s in enumerate(segs):
        if s[3] != 1 or best[i] is None:
            continue
        j = best[i][1]
        if best[j] is None or best[j][1] != i:
            continue
        t = segs[j]
        out.append(dict(lo=s[0], hi=t[0], vmin=min(s[1], t[1]), vmax=max(s[2], t[2]), strength=best[i][2],
                        single=False, baseline=False))
        s[4] = True
        t[4] = True
    return out


def select(raw):
    """2.5: strongest first; a stem overlapping a kept one merges into it when both edges agree, else goes."""
    order = sorted(range(len(raw)), key=lambda k: (-raw[k]["strength"], raw[k]["lo"], raw[k]["hi"]))
    kept = []
    for k in order:
        s = raw[k]
        t = next((t for t in kept if s["lo"] < t["hi"] and t["lo"] < s["hi"]), None)
        if t is None:
            kept.append(dict(s))
        elif abs(s["lo"] - t["lo"]) <= DUP and abs(s["hi"] - t["hi"]) <= DUP:
            t["vmin"] = min(t["vmin"], s["vmin"])
            t["vmax"] = max(t["vmax"], s["vmax"])
            t["strength"] += s["strength"]
    return sorted(kept, key=lambda s: s["lo"])


def fitted(w):
    """2.7: a stroke under a pixel keeps its width (at least THIN_MIN); above, the fraction is dropped below
    SOFT_LO, made a whole pixel from SOFT_HI, and kept between (one gray column in AA)."""
    if w < 64:
        return max(w, THIN_MIN)
    f = w & 63
    if f < SOFT_LO:
        return w - f
    if f >= SOFT_HI:
        return w - f + 64
    return w


def fit_axis(pts, ends, axis, tt, ppem, std, lines):
    """Fits one axis in place. Returns why the axis is left alone, or None. `lines`: (position, top, row)."""
    segs = segments(pts, ends, axis, tt)
    if segs is None:
        return "segment overflow"
    if not segs:
        return "no segments"
    items = select(stems(segs, ppem))
    us = [p[axis] for p in pts]
    umin, umax = min(us), max(us)
    T = tol(ppem)
    if axis == 1:  # 2.6
        for pos, vmin, vmax, pol, used in segs:
            if used:
                continue
            want = (pol == 1 and pos - umin <= EDGE) or (pol == -1 and umax - pos <= EDGE) or any(
                ((top and pol == -1) or (not top and pol == 1)) and abs(pos - lp) <= T for lp, top, _ in lines)
            if want and not any(s["lo"] - NEAR <= pos <= s["hi"] + NEAR for s in items):
                if len(items) == MAX_ITEMS:
                    return "item overflow"
                items.append(dict(lo=pos, hi=pos, vmin=vmin, vmax=vmax, strength=vmax - vmin, single=True,
                                  baseline=False))
        if not any(s["lo"] - NEAR <= 0 <= s["hi"] + NEAR for s in items):
            if len(items) == MAX_ITEMS:
                return "item overflow"
            items.append(dict(lo=0, hi=0, vmin=0, vmax=0, strength=STRENGTH_MAX, single=True, baseline=True))
        items.sort(key=lambda s: (s["lo"], s["hi"]))
        # One single per place: a single at the previous item's high edge goes.
        items = [s for k, s in enumerate(items) if k == 0 or not (s["lo"] == s["hi"] == items[k - 1]["hi"])]
    if not items:
        return "no items"

    # 2.7 widths
    for k, s in enumerate(items):
        w = s["hi"] - s["lo"]
        if w > 0 and std > 0 and abs(w - std) <= min(std // STD_DIV, STD_MAX):
            w = std
        s["w"] = w
        W = 0
        if w != 0:
            W = fitted(w)
            for m in range(k):
                if items[m]["w"] > 0 and abs(items[m]["w"] - w) <= TIE:
                    W = items[m]["W"]
                    break
        s["W"] = W
        s["foot"] = (W + 63) & ~63

    # 2.8 places: a stem's low edge on the grid (its fraction, if any, the gray column above or right of it), or its
    # top edge on a top line's row.
    for s in items:
        lo, hi, foot = s["lo"], s["hi"], s["foot"]
        s["ideal"], s["side"] = rnd(lo), 0
        if axis == 1:
            for lp, top, row in lines:
                if top and abs(hi - lp) <= T:
                    if abs(row - hi) <= BLUE_REACH:
                        s["ideal"], s["side"] = row - foot, 1
                        break
                elif not top and abs(lo - lp) <= T:
                    s["ideal"] = rnd(lp)
                    break

    # 2.9 crowding
    live = list(items)
    while True:
        gaps = []
        for s, t in zip(live, live[1:]):
            g = t["lo"] - s["hi"]
            facing = s["lo"] != s["hi"] and t["lo"] != t["hi"] and min(s["vmax"], t["vmax"]) - max(s["vmin"], t["vmin"]) > 0
            gaps.append(MIN_GAP if facing and g >= GAP_KEEP else 0)
        n = len(live)
        q = [0] * n
        p = [0] * n
        q[n - 1] = live[n - 1]["ideal"]
        for k in range(n - 2, -1, -1):
            q[k] = min(live[k]["ideal"], q[k + 1] - live[k]["foot"] - gaps[k])
        p[0] = live[0]["ideal"]
        for k in range(1, n):
            p[k] = max(live[k]["ideal"], p[k - 1] + live[k - 1]["foot"] + gaps[k - 1])
        if not any(p[k] > q[k] for k in range(n)):
            break
        bad = [k for k in range(n) if p[k] > q[k] and not live[k]["baseline"]]
        if not bad:
            return "crowding: only the baseline conflicts"
        del live[min(bad, key=lambda k: (live[k]["strength"], k))]

    # 2.10 knots and pins
    knots = []
    for s in live:
        lo2 = s["ideal"] + (s["foot"] - s["W"] if s["side"] else 0)
        knots.append((s["lo"], lo2))
        if s["hi"] != s["lo"]:
            knots.append((s["hi"], lo2 + s["W"]))
    o0, f0 = knots[0]
    if umin < o0:
        t = None
        if axis == 1:
            for lp, top, _ in lines:
                if not top and abs(umin - lp) <= T:
                    t = min(rnd(lp), f0)
        if t is None:
            t = min(umin, f0 - ((o0 - umin) >> 1))
        knots.insert(0, (umin, t))
    o1, f1 = knots[-1]
    if umax > o1:
        t = None
        if axis == 1:
            for lp, top, row in lines:
                if top and abs(umax - lp) <= T:
                    t = max(row, f1)
        if t is None:
            t = max(umax, f1 + ((umax - o1) >> 1))
        knots.append((umax, t))
    # Origins non-decreasing: two stems that touch (crossing strokes drawn as separate contours) share one.
    for (oa, fa), (ob, fb) in zip(knots, knots[1:]):
        if not (oa <= ob and fa <= fb):
            return "knots out of order"
    # Spans past 2^15 would overflow the C++'s 32-bit interpolation; a glyph within 255 px never has one.
    if knots[-1][0] - knots[0][0] > 32767 or knots[-1][1] - knots[0][1] > 32767:
        return "span"

    # 2.11 one monotone piecewise-linear map, every point
    os_ = [k[0] for k in knots]
    for pt in pts:
        u = pt[axis]
        if u <= os_[0]:
            v = u + knots[0][1] - knots[0][0]
        elif u >= os_[-1]:
            v = u + knots[-1][1] - knots[-1][0]
        else:
            k = 1
            while not (os_[k - 1] < u <= os_[k]):
                k += 1
            num = (u - os_[k - 1]) * (knots[k][1] - knots[k - 1][1])
            den = os_[k] - os_[k - 1]
            v = knots[k - 1][1] + (2 * num + den) // (2 * den)
        pt[axis] = v
    return None


def mul_fix(a, b):
    """FT_MulFix: a * b / 65536, rounded half away from zero."""
    ab = a * b
    return (ab + 0x8000 - (1 if ab < 0 else 0)) >> 16


def strongest_width(pts, ends, ppem, axis):
    """The width of the outline's strongest stem on the axis (the first on ties), 0 when it has none."""
    o = orientation(pts, ends)
    if o == 0:
        return 0
    segs = segments([list(p) for p in pts], ends, axis, o > 0)
    if not segs:
        return 0
    raw = stems(segs, ppem)
    if not raw:
        return 0
    strongest = max(raw, key=lambda s: s["strength"])  # max() keeps the first on ties
    return strongest["hi"] - strongest["lo"]


def references(o_pts, o_ends, ppem):
    """2.12, from the outline of 'o' at the size (None when the face has none): the standard widths (x, y), the
    strongest stem of each axis, the first on ties; and the top of 'o'."""
    std = [0, 0]
    if not o_pts:
        return std, 0
    o_top = max(p[1] for p in o_pts)
    for axis in (0, 1):
        std[axis] = strongest_width(o_pts, o_ends, ppem, axis)
    return std, o_top


# 2.13: the shaped scripts. Per script, FreeType's autofit data (afblue.dat, afscript.h): the characters whose tops make
# its top line, whether only their flat tops count, and per axis the characters a standard width is measured on (the
# first the face maps; else the first of the line's).
SCRIPTS = {
    "deva": dict(line=[0x915, 0x928, 0x92E, 0x909, 0x91B, 0x91F, 0x920, 0x921], flat=True,  # the headline
                 std=([0x920, 0x935, 0x91F], [0x920, 0x935, 0x91F])),
    "beng": dict(line=[0x985, 0x9A1, 0x9A4, 0x9A8, 0x9AC, 0x9AD, 0x9B2, 0x995], flat=True,  # the headline
                 std=([0x9E6, 0x9EA], [0x9E6, 0x9EA])),
    # No top line: the join runs on the baseline. The y width from tatweel, the join stroke itself: lam's is thicker.
    "arab": dict(line=[], flat=False, std=([0x644, 0x62D], [0x640])),
    "mymr": dict(line=[0x1001, 0x1002, 0x1004, 0x1012, 0x101D, 0x1065, 0x104A, 0x104B], flat=False,
                 std=([0x101D, 0x1004, 0x1002], [0x101D, 0x1004, 0x1002])),
}


def flat_top(pts, ends):
    """The highest top edge among the outline's flat runs along x (2.3's segments on the y axis), None if none."""
    o = orientation(pts, ends)
    if o == 0:
        return None
    segs = segments([list(p) for p in pts], ends, 1, o > 0)
    tops = [s[0] for s in segs or [] if s[3] == -1]
    return max(tops) if tops else None


def script_references(script, outlines, ppem):
    """2.13: a shaped script's standard widths and lines at the size. `outlines` maps each of the script's characters
    the face has to its outline (as drawn: emboldened when the style is). Returns (std, lines, top): the lines as
    lines_for() gives them, the baseline and the top line; `top` the top line as (position, row), or None."""
    spec = SCRIPTS[script]
    std = [0, 0]
    for axis in (0, 1):
        chars = [c for c in spec["std"][axis] if c in outlines] or [c for c in spec["line"] if c in outlines]
        if chars:
            pts, ends = outlines[chars[0]]
            std[axis] = strongest_width(pts, ends, ppem, axis)
    tops = []
    for c in spec["line"]:
        if c in outlines:
            pts, ends = outlines[c]
            t = flat_top(pts, ends) if spec["flat"] else (max(p[1] for p in pts) if pts else None)
            if t is not None:
                tops.append(t)
    lines = [(0, False, 0)]
    top = None
    if tops:
        tops.sort()
        line = tops[len(tops) // 2]  # FreeType's median: flats[num_flats / 2] after a sort
        top = (line, (line + XH_BIAS) & ~63)
        lines.append((line, True, top[1]))
    return std, lines, top


def fit_mark(pts, ppem, top):
    """2.13: a glyph wholly above the script's top line (a vowel sign or a mark over the headline) moves with the line,
    as a whole: GPOS placed it against the base's unfitted top, which the line moves by the same amount. True when the
    glyph is one; then nothing else is fitted."""
    if top is None or not pts or ppem > FIT_MAX_PPEM:
        return False
    line, row = top
    if min(p[1] for p in pts) < line - tol(ppem):
        return False
    for p in pts:
        p[1] += row - line
    return True


def lines_for(x_height, cap_height, scale16_16, o_top):
    """The baseline, then OS/2's x-height and cap height lines (font units > 0), as (position, top, row). The
    x-height line's row comes from the top of 'o' when that is within a pixel of it (FreeType decides the row from
    the round letters' overshoot) and the row is in the line's own reach, so 'o' and 'x' go to the same one."""
    lines = [(0, False, 0)]
    if x_height > 0:
        lp = mul_fix(x_height, scale16_16)
        row = (o_top + XH_BIAS) & ~63
        if o_top <= 0 or abs(o_top - lp) > 64 or abs(row - lp) > BLUE_REACH:
            row = (lp + XH_BIAS) & ~63
        lines.append((lp, True, row))
    if cap_height > 0:
        lp = mul_fix(cap_height, scale16_16)
        lines.append((lp, True, (lp + XH_BIAS) & ~63))
    return lines


def fit(pts, ends, ppem, std, lines, fit_x=True):
    """Fits a glyph's outline: `pts` (lists of [x, y], 26.6, at the glyph's origin) in place. x first, then y,
    which sees the fitted x. Returns why each axis was left alone (None for a fitted axis), or a reason for both."""
    if not pts or ppem > FIT_MAX_PPEM or any(abs(c) > COORD_MAX for p in pts for c in p):
        return "gate"
    o = orientation(pts, ends)
    if o == 0:
        return "no orientation"
    return [fit_axis(pts, ends, 0, o > 0, ppem, std[0], lines) if fit_x else "x not fitted",
            fit_axis(pts, ends, 1, o > 0, ppem, std[1], lines)]
