"""What is on the panel's glass, read from photographs: how much of an older page still shows through the one drawn.

Works in panel RAM pixels (800x480 on the X4), where a raw CMD:SCREENSHOT lies as well. A photograph is brought there
through the marks' perspective (film.find_panel) and then, page by page of text, by the small shifts that lay it on
the screenshot: the 20MP camera's lens bends the panel by more than a stroke's width. Only needs numpy and Pillow.

Levels are shares of the panel's own black-to-white range in the same light (a photograph of a white and of a black
panel), so 0 is white, 1 is black, and a ghost of 0.05 is 5 % of that range.
"""
import numpy as np

CLEAR = 4  # panel pixels kept between the page's own ink and any pixel a ghost is read from


def box(a, radius):
    """Mean over a (2 * radius + 1) square, edges repeated."""
    for axis in (0, 1):
        n = a.shape[axis]
        pad = [(0, 0), (0, 0)]
        pad[axis] = (radius + 1, radius)
        c = np.cumsum(np.pad(a, pad, mode="edge"), axis=axis, dtype=np.float64)
        w = 2 * radius + 1
        c = (np.take(c, np.arange(w, n + w), axis=axis) - np.take(c, np.arange(0, n), axis=axis)) / w
        a = c
    return a


def blur(a, sigma):
    """Gaussian, edges repeated."""
    r = max(1, int(np.ceil(3 * sigma)))
    k = np.exp(-0.5 * (np.arange(-r, r + 1) / sigma) ** 2)
    k /= k.sum()
    for axis in (0, 1):
        pad = [(0, 0), (0, 0)]
        pad[axis] = (r, r)
        p = np.pad(a, pad, mode="edge")
        a = sum(w * np.take(p, np.arange(i, i + a.shape[axis]), axis=axis) for i, w in enumerate(k))
    return a


def grow(mask, radius):
    """The mask and every pixel within `radius` of it (a square)."""
    return box(mask.astype(np.float64), radius) > 1e-9


def bilinear(image, u, v):
    h, w = image.shape
    u = np.clip(u, 0, w - 1.001)
    v = np.clip(v, 0, h - 1.001)
    x, y = u.astype(int), v.astype(int)
    fx, fy = u - x, v - y
    return ((image[y, x] * (1 - fx) + image[y, x + 1] * fx) * (1 - fy)
            + (image[y + 1, x] * (1 - fx) + image[y + 1, x + 1] * fx) * fy)  # fmt: skip


class Panel:
    """The panel's place in the camera's picture."""

    def __init__(self, coefficients, width=800, height=480):
        self.c, self.w, self.h = coefficients, width, height
        self.y, self.x = np.mgrid[0:height, 0:width].astype(np.float64)
        self.dx = np.zeros_like(self.x)
        self.dy = np.zeros_like(self.x)

    def flat(self, photo):
        """The photograph (a 2-D array) in panel pixels."""
        a, b, c, d, e, f, g, h = self.c
        x, y = self.x + self.dx + 0.5, self.y + self.dy + 0.5
        k = g * x + h * y + 1
        return bilinear(photo, (a * x + b * y + c) / k - 0.5, (d * x + e * y + f) / k - 0.5)

    def _basis(self, x, y):
        x, y = x / self.w * 2 - 1, y / self.h * 2 - 1
        return np.stack([x**i * y**j for i in range(4) for j in range(4 - i)], axis=-1)

    def settle(self, photo, ink, tile=80, reach=6, rounds=4, inverted=False):
        """Moves the mapping so that the photograph of a page lies on its screenshot (`ink`: True where black, light
        on the glass when `inverted`). Returns what is left, in panel pixels: the median and the 90th percentile of the
        tiles' last shifts."""
        template = blur(ink.astype(np.float64), 1.0)
        left = None
        for n in range(rounds):
            seen = self.flat(photo) if inverted else -self.flat(photo)
            spots, shifts, weights = [], [], []
            r = reach if n == 0 else max(3, reach // 2)
            for y0 in range(r, self.h - tile - r + 1, tile // 2):
                for x0 in range(r, self.w - tile - r + 1, tile // 2):
                    t = template[y0 : y0 + tile, x0 : x0 + tile]
                    if (t > 0.3).mean() < 0.03:
                        continue  # too little ink to place
                    t = t - t.mean()
                    score = np.empty((2 * r + 1, 2 * r + 1))
                    for j in range(-r, r + 1):
                        for i in range(-r, r + 1):
                            s = seen[y0 + j : y0 + j + tile, x0 + i : x0 + i + tile]
                            s = s - s.mean()
                            score[j + r, i + r] = (s * t).sum() / np.sqrt((s * s).sum() * (t * t).sum() + 1e-9)
                    j, i = np.unravel_index(score.argmax(), score.shape)
                    if score[j, i] < 0.5 or not (0 < j < 2 * r and 0 < i < 2 * r):
                        continue
                    top = score[j, i]
                    sub = lambda lo, hi: 0.5 * (lo - hi) / (lo - 2 * top + hi - 1e-12)  # noqa: E731
                    spots.append((x0 + tile / 2, y0 + tile / 2))
                    shifts.append((i - r + sub(score[j, i - 1], score[j, i + 1]),
                                   j - r + sub(score[j - 1, i], score[j + 1, i])))  # fmt: skip
                    weights.append(top)
            if len(spots) < 20:
                raise ValueError(f"only {len(spots)} places on the page could be matched with its photograph")
            spots, shifts, weights = np.array(spots), np.array(shifts), np.array(weights)
            left = np.hypot(*shifts.T)
            basis = self._basis(spots[:, 0], spots[:, 1]) * weights[:, None]
            whole = self._basis(self.x, self.y)
            fit = np.linalg.lstsq(basis, shifts * weights[:, None], rcond=None)[0]
            # The fit is a move in panel pixels of where each panel pixel is looked up.
            self.dx += whole @ fit[:, 0]
            self.dy += whole @ fit[:, 1]
        return float(np.median(left)), float(np.percentile(left, 90))


def darkness(flat, white, black):
    """0 on the panel's white, 1 on its black, from photographs of both in the same light (all in panel pixels)."""
    w, b = box(white, 6), box(black, 6)
    return (w - flat) / np.maximum(w - b, 5)


def fit_ghost(dark, page, older, sigma=1.1, tile=48, inverted=False, skip=None):
    """How dark the ink of each older page still is where the page now shown is white: a share of the panel's range,
    0 when nothing is left and 1 when the old ink is as black as the day it was drawn. `older` are screenshots' ink
    (True where black), newest first; they are fitted together, so ink the pages share is not counted twice. In Dark
    Mode (`inverted`) the ink is white on black. `skip` masks pixels out (the status bar).

    Returns [(share, standard error)] for each, the error from the spread over the panel's tiles."""
    value = 1 - dark if inverted else dark
    ok = ~grow(page, CLEAR)
    if skip is not None:
        ok &= ~skip
    ok[:3], ok[-3:], ok[:, :3], ok[:, -3:] = False, False, False, False
    shapes = [blur(o.astype(np.float64), sigma) for o in older]
    h, w = page.shape
    normal, right = [], []
    for y0 in range(0, h, tile):
        for x0 in range(0, w, tile):
            cut = np.s_[y0 : y0 + tile, x0 : x0 + tile]
            m = ok[cut]
            if m.sum() < 200:
                continue
            columns = np.stack([s[cut][m] for s in shapes], axis=1)
            y = value[cut][m]
            # Each tile keeps its own paper white: light falls off across the panel.
            columns = columns - columns.mean(axis=0)
            y = y - y.mean()
            normal.append(columns.T @ columns)
            right.append(columns.T @ y)
    normal, right = np.array(normal), np.array(right)
    ridge = np.eye(len(older)) * 1e-6

    def solve(index):
        return np.linalg.solve(normal[index].sum(axis=0) + ridge, right[index].sum(axis=0))

    best = solve(np.arange(len(normal)))
    rng = np.random.default_rng(1)
    spread = np.std([solve(rng.integers(0, len(normal), len(normal))) for _ in range(200)], axis=0)
    return [(float(b), float(s)) for b, s in zip(best, spread)]


def ink_level(dark, page, inverted=False, sigma=1.1):
    """The page's own ink on the same scale (near 1), the yardstick for fit_ghost: what old ink would read if none of
    it had gone."""
    value = 1 - dark if inverted else dark
    shape = blur(page.astype(np.float64), sigma)
    far = ~grow(page, CLEAR + 4)
    near = grow(page, 2)
    value = value - value[far].mean()
    return float((value[near] * shape[near]).sum() / (shape[near] ** 2).sum())
