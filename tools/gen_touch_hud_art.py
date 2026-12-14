"""Draws the touch HUD's buttons from scratch and writes them as PNG (RGBA, straight alpha), 4x the size they are shown at on the
1200 x 800 reference screen. Pure Python (no image library): shapes are signed distances, antialiased over one pixel.

    python tools/gen_touch_hud_art.py <output folder>

Style: dark translucent glass with a light rim that fades from the upper left, a soft sheen at the top, a soft shadow under the
shape; white icons with a top-to-bottom gradient and a drop shadow. Monochrome: white, black and greys only (the user's choice). Every control has a rest and a pressed picture (nitro also an empty one), named <control>_<state>.png.
"""
import math
import struct
import sys
import zlib
from pathlib import Path

# Rest pictures are drawn a little see-through (the game shows through them); pressed ones are fully opaque so a touch is plain to see.
REST_ALPHA = 0.75
SAVE_ALPHA = 1.0     # set per picture by main()

# ----------------------------------------------------------------------------------------------------------------------- canvas
class Canvas:
    def __init__(self, w, h):
        self.w, self.h = w, h
        self.px = [[0.0, 0.0, 0.0, 0.0] for _ in range(w * h)]   # premultiplied RGBA, 0..1

    def paint(self, dist, color, box=None, aa=1.0):
        """Paints where dist(x, y) < 0 (antialiased over `aa` pixels) with color(x, y) -> (r, g, b, a) straight alpha."""
        x0, y0, x1, y1 = box if box else (0, 0, self.w, self.h)
        x0, y0 = max(0, int(x0)), max(0, int(y0))
        x1, y1 = min(self.w, int(math.ceil(x1))), min(self.h, int(math.ceil(y1)))
        for y in range(y0, y1):
            py = y + 0.5
            row = y * self.w
            for x in range(x0, x1):
                px = x + 0.5
                d = dist(px, py)
                cov = 0.5 - d / aa
                if cov <= 0.0:
                    continue
                if cov > 1.0:
                    cov = 1.0
                r, g, b, a = color(px, py)
                a *= cov
                if a <= 0.0:
                    continue
                p = self.px[row + x]
                k = 1.0 - a
                p[0] = r * a + p[0] * k
                p[1] = g * a + p[1] * k
                p[2] = b * a + p[2] * k
                p[3] = a + p[3] * k

    def save(self, path):
        scale = SAVE_ALPHA
        raw = bytearray()
        for y in range(self.h):
            raw.append(0)
            for x in range(self.w):
                r, g, b, a = self.px[y * self.w + x]
                if a > 0.0:
                    r, g, b = r / a, g / a, b / a
                raw += bytes((clamp8(r), clamp8(g), clamp8(b), clamp8(a * scale)))

        def chunk(kind, body):
            return struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body) & 0xFFFFFFFF)

        png = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", self.w, self.h, 8, 6, 0, 0, 0))
        png += chunk(b"IDAT", zlib.compress(bytes(raw), 9)) + chunk(b"IEND", b"")
        Path(path).write_bytes(png)


def clamp8(v):
    return 0 if v <= 0 else 255 if v >= 1 else int(v * 255 + 0.5)


def clamp(v, a=0.0, b=1.0):
    return a if v < a else b if v > b else v


def mix(a, b, t):
    return tuple(a[i] + (b[i] - a[i]) * t for i in range(len(a)))


def hexc(s, alpha=1.0):
    s = s.lstrip("#")
    return (int(s[0:2], 16) / 255, int(s[2:4], 16) / 255, int(s[4:6], 16) / 255, alpha)


# ----------------------------------------------------------------------------------------------------------------------- shapes
def circle(cx, cy, r):
    return lambda x, y: math.hypot(x - cx, y - cy) - r


def ring(cx, cy, r, half_width):
    return lambda x, y: abs(math.hypot(x - cx, y - cy) - r) - half_width


def round_rect(cx, cy, hw, hh, rad):
    def d(x, y):
        qx, qy = abs(x - cx) - hw + rad, abs(y - cy) - hh + rad
        return math.hypot(max(qx, 0.0), max(qy, 0.0)) + min(max(qx, qy), 0.0) - rad
    return d


def outline(dist, half_width):
    return lambda x, y: abs(dist(x, y)) - half_width


def segment(ax, ay, bx, by, half_width):
    vx, vy = bx - ax, by - ay
    vv = vx * vx + vy * vy

    def d(x, y):
        t = clamp(((x - ax) * vx + (y - ay) * vy) / vv)
        return math.hypot(x - ax - t * vx, y - ay - t * vy) - half_width
    return d


def union(*fns):
    return lambda x, y: min(f(x, y) for f in fns)


def subtract(a, b):
    return lambda x, y: max(a(x, y), -b(x, y))


def shifted(fn, dx, dy):
    return lambda x, y: fn(x - dx, y - dy)


def solid(c):
    return lambda x, y: c


def vertical(top, bottom, y0, y1):
    return lambda x, y: mix(top, bottom, clamp((y - y0) / (y1 - y0)))


def diagonal(a, b, x0, y0, x1, y1):
    """Gradient along the line from (x0, y0) (colour a) to (x1, y1) (colour b)."""
    vx, vy = x1 - x0, y1 - y0
    vv = vx * vx + vy * vy
    return lambda x, y: mix(a, b, clamp(((x - x0) * vx + (y - y0) * vy) / vv))


def radial(inner, outer, cx, cy, r):
    return lambda x, y: mix(inner, outer, clamp(math.hypot(x - cx, y - cy) / r))


WHITE = (1.0, 1.0, 1.0)


def soft_shadow(cv, shape, spread, alpha, dy=0.0):
    """A dark halo around a shape: alpha falls off over `spread` pixels outside it."""
    s = shifted(shape, 0, dy)

    def color(x, y):
        d = s(x, y)
        if shape(x, y) < 0.0:          # under the shape itself: nothing (its own fill decides how see-through it is)
            return (0, 0, 0, 0.0)
        return (0, 0, 0, alpha * clamp(1.0 - max(0.0, d) / spread) ** 2)
    cv.paint(lambda x, y: s(x, y) - spread, color, aa=1.0)


def glow(cv, shape, spread, color, alpha):
    """A coloured halo outside a shape."""
    cv.paint(lambda x, y: shape(x, y) - spread,
             lambda x, y: color[:3] + ((alpha * clamp(1.0 - shape(x, y) / spread) ** 1.6) if shape(x, y) > 0.0 else 0.0,))


def mesh(cv, shape, period, alpha, color=(1, 1, 1)):
    """A fine diamond mesh (carbon-fibre-like texture) inside a shape."""
    def col(x, y):
        u = abs(((x + y) / period) % 1.0 - 0.5)
        v = abs(((x - y) / period) % 1.0 - 0.5)
        line = clamp((max(u, v) - 0.40) / 0.10)
        return color + (alpha * line,)
    cv.paint(shape, col)


def ticks(cv, cx, cy, r0, r1, count, half_width, color, start=0.0):
    """Short radial marks between radius r0 and r1 (an instrument dial)."""
    marks = []
    for i in range(count):
        a = start + 2 * math.pi * i / count
        ca, sa = math.cos(a), math.sin(a)
        marks.append(segment(cx + ca * r0, cy + sa * r0, cx + ca * r1, cy + sa * r1, half_width))
    cv.paint(union(*marks), solid(color))


# ----------------------------------------------------------------------------------------------------------------------- pieces
def glass_disc(cv, cx, cy, r, pressed, accent=None, dark=0.34, veil=1.0):
    """The base of every round control: soft shadow, dark tinted glass lighter towards the rim, a sheen on top, a light rim that fades
    from the upper left, a thin dark line inside the rim. `accent` tints the rim (and the glow when pressed); `veil` scales the white fill
    (the large steering pads keep the road visible through them)."""
    body = circle(cx, cy, r)
    hue = accent[:3] if accent else WHITE
    soft_shadow(cv, body, r * 0.12, 0.35, dy=r * 0.04)
    if pressed:
        glow(cv, body, r * 0.30, hue, 0.80)
    cv.paint(body, solid((0.04, 0.05, 0.07, dark + (0.10 if pressed else 0.0))))
    lo, hi = (0.26 * veil, 0.46 * veil) if pressed else (0.05 * veil, 0.15 * veil)
    cv.paint(body, radial(WHITE + (lo,), WHITE + (hi,), cx, cy, r))
    if pressed:
        cv.paint(body, radial(hue + (0.42,), hue + (0.10,), cx, cy, r))
    mesh(cv, circle(cx, cy, r * 0.97), r * 0.075, 0.07 if pressed else 0.05)
    cv.paint(ring(cx, cy, r * 0.74, max(0.8, r * 0.006)), solid(hue + (0.40 if pressed else 0.16,)))
    ticks(cv, cx, cy, r * 0.70, r * 0.78, 4, max(0.8, r * 0.008), hue + (0.75 if pressed else 0.32,), start=-math.pi / 2)
    # Sheen: an ellipse over the upper part, white fading downwards.
    sheen = lambda x, y: math.hypot((x - cx) / (r * 0.86), (y - (cy - r * 0.42)) / (r * 0.52)) * r * 0.6 - r * 0.6
    cv.paint(lambda x, y: max(sheen(x, y), body(x, y) + r * 0.04), vertical(WHITE + (0.16 if pressed else 0.10,), WHITE + (0.0,), cy - r, cy))
    rim_w = max(1.5, r * 0.026)
    cv.paint(ring(cx, cy, r - r * 0.05, rim_w * 0.6), solid((0, 0, 0, 0.30)))
    top = hue + (1.0 if pressed else 0.85,)
    bottom = hue + (0.80 if pressed else 0.22,)
    cv.paint(ring(cx, cy, r - rim_w, rim_w * (1.5 if pressed else 1.0)), diagonal(top, bottom, cx - r * 0.7, cy - r * 0.7, cx + r * 0.7, cy + r * 0.7))
    # A hairline of light just inside the rim at the top (the glass edge catching the light).
    cv.paint(lambda x, y: max(ring(cx, cy, r * 0.93, max(0.6, r * 0.004))(x, y), y - cy + r * 0.35), solid((1, 1, 1, 0.55 if pressed else 0.30)))


def icon(cv, shape, top=(1, 1, 1, 0.96), bottom=(0.80, 0.84, 0.89, 0.96), y0=0.0, y1=1.0, shadow=3.0):
    """A white icon with a gradient and a drop shadow."""
    cv.paint(shifted(shape, shadow * 0.6, shadow), solid((0, 0, 0, 0.38)), aa=shadow * 1.4)
    cv.paint(shape, vertical(top, bottom, y0, y1))


def chevron(cx, cy, w, h, t, left, doubled):
    """One or two chevron strokes (rounded) in a w x h box centred on (cx, cy), pointing right (or left)."""
    strokes = []
    n = 2 if doubled else 1
    span = w * 0.42 if doubled else 0.0
    head = (w - span) - 2 * t
    x_start = cx - w / 2 + t
    for k in range(n):
        x0 = x_start + k * span
        x1 = x0 + head
        if left:
            x0, x1 = 2 * cx - x0, 2 * cx - x1
        strokes.append(segment(x0, cy - h / 2 + t, x1, cy, t))
        strokes.append(segment(x1, cy, x0, cy + h / 2 - t, t))
    return union(*strokes)


# ----------------------------------------------------------------------------------------------------------------------- controls
def convex(points):
    """Signed distance to a convex polygon (negative inside); exact on the edges, approximate near the corners."""
    cx = sum(p[0] for p in points) / len(points)
    cy = sum(p[1] for p in points) / len(points)
    edges = []
    for i, (ax, ay) in enumerate(points):
        bx, by = points[(i + 1) % len(points)]
        nx, ny = by - ay, -(bx - ax)
        ln = math.hypot(nx, ny)
        nx, ny = nx / ln, ny / ln
        if (cx - ax) * nx + (cy - ay) * ny > 0:      # make the normal point outwards
            nx, ny = -nx, -ny
        edges.append((ax, ay, nx, ny))
    return lambda x, y: max((x - ax) * nx + (y - ay) * ny for ax, ay, nx, ny in edges)


def polygon(points):
    """Exact signed distance to any simple polygon (negative inside), concave ones included."""
    n = len(points)

    def d(x, y):
        best = (x - points[0][0]) ** 2 + (y - points[0][1]) ** 2
        sign = 1.0
        j = n - 1
        for i in range(n):
            ax, ay = points[i]
            bx, by = points[j]
            ex, ey = bx - ax, by - ay
            wx, wy = x - ax, y - ay
            t = clamp((wx * ex + wy * ey) / (ex * ex + ey * ey))
            qx, qy = wx - ex * t, wy - ey * t
            best = min(best, qx * qx + qy * qy)
            c1, c2, c3 = y >= ay, y < by, ex * wy > ey * wx
            if (c1 and c2 and c3) or (not c1 and not c2 and not c3):
                sign = -sign
            j = i
        return sign * math.sqrt(best)
    return d


def sharp_chevron(x0, y0, w, h, t, left):
    """A filled chevron ">" (or "<") in the box (x0, y0, w, h), `t` thick across, as one polygon (so its inner bevel has no seam)."""
    pts = [(x0, y0), (x0 + t, y0), (x0 + w, y0 + h / 2), (x0 + t, y0 + h), (x0, y0 + h), (x0 + w - t, y0 + h / 2)]
    if left:
        pts = [(2 * x0 + w - px, py) for px, py in reversed(pts)]
    shape = polygon(pts)
    return lambda x, y: shape(x, y) - t * 0.03


def steer_pad(path, pressed):
    """Frosted glass: almost clear in the middle, lighter towards the rim, a thin inner ring, a rim that shines most at the top, a soft
    crescent of light just inside the top of the rim. Pressed: brighter all over with a white halo."""
    s = 512
    cv = Canvas(s, s)
    cx = cy = s / 2
    r = s / 2 - s * 0.07
    body = circle(cx, cy, r)
    soft_shadow(cv, body, r * 0.06, 0.22, dy=r * 0.02)
    if pressed:
        glow(cv, body, r * 0.20, (1, 1, 1), 0.60)
    cv.paint(body, solid((0.02, 0.03, 0.05, 0.14 if pressed else 0.10)))
    k = 2.6 if pressed else 1.0

    def frost(x, y):
        t = clamp(math.hypot(x - cx, y - cy) / r)
        a = 0.035 + 0.05 * t + 0.14 * t ** 6
        return (1, 1, 1, min(1.0, a * k))
    cv.paint(body, frost)
    mesh(cv, circle(cx, cy, r * 0.97), r * 0.06, 0.06 if pressed else 0.035)
    cv.paint(ring(cx, cy, r * 0.80, s * 0.0035), solid((1, 1, 1, 0.30 if pressed else 0.12)))
    ticks(cv, cx, cy, r * 0.76, r * 0.84, 12, s * 0.003, (1, 1, 1, 0.45 if pressed else 0.16), start=-math.pi / 2)
    # Crescent of light under the top of the rim.
    crescent = lambda x, y: max(abs(math.hypot(x - cx, y - cy) - r * 0.92) - r * 0.05, (y - cy) / 1.0 + r * 0.15)
    cv.paint(crescent, vertical((1, 1, 1, 0.22 * k), (1, 1, 1, 0.0), cy - r, cy - r * 0.15))
    rim = ring(cx, cy, r - s * 0.006, s * 0.006)
    cv.paint(rim, lambda x, y: (1, 1, 1, (0.95 if pressed else 0.72) * (0.25 + 0.75 * clamp((cy + r * 0.2 - y) / (1.2 * r)))))
    cv.save(path)


def steer_chevron(path, left, pressed):
    """Sharp, bold chevrons: a light gradient body, a brighter inner face (a bevel), a drop shadow. Pressed: two chevrons, the leading one
    bright with a halo and the trailing one fainter (motion)."""
    w, h = 240, 288
    cv = Canvas(w, h)
    t = w * 0.20
    ch_h, ch_w = h * 0.66, w * 0.46
    y0 = (h - ch_h) / 2
    shapes = []
    if pressed:
        gap = w * 0.24
        lead_x = (w - ch_w - gap) / 2 + gap
        trail_x = (w - ch_w - gap) / 2
        if left:
            lead_x, trail_x = trail_x, lead_x
        shapes = [(sharp_chevron(trail_x, y0, ch_w, ch_h, t, left), 0.55), (sharp_chevron(lead_x, y0, ch_w, ch_h, t, left), 1.0)]
    else:
        shapes = [(sharp_chevron((w - ch_w) / 2, y0, ch_w, ch_h, t, left), 1.0)]
    for shape, alpha in shapes:
        cv.paint(shifted(shape, 3, 5), solid((0, 0, 0, 0.42 * alpha)), aa=6)
        if pressed and alpha == 1.0:
            glow(cv, shape, h * 0.16, (1, 1, 1), 0.85)
        cv.paint(lambda x, y, sh=shape: sh(x, y) - 2.0, solid((0.05, 0.07, 0.10, 0.55 * alpha)))       # dark outline: reads on bright roads
        cv.paint(shape, vertical((0.86, 0.89, 0.93, alpha), (0.62, 0.67, 0.74, alpha), y0, y0 + ch_h))
        inner = lambda x, y, sh=shape: sh(x, y) + t * 0.14
        cv.paint(inner, vertical((1, 1, 1, alpha), (0.84, 0.88, 0.93, alpha), y0, y0 + ch_h))
        # Specular line along the upper arm.
        spec = lambda x, y, sh=shape: max(abs(sh(x, y) + t * 0.30) - 1.2, y - (y0 + ch_h * 0.42))
        cv.paint(spec, solid((1, 1, 1, 0.85 * alpha)))
    cv.save(path)


def plate(cv, cx, cy, hw, hh, rad, pressed, rim_top, rim_bottom, accent):
    body = round_rect(cx, cy, hw, hh, rad)
    soft_shadow(cv, body, hw * 0.16, 0.40, dy=hh * 0.03)
    if pressed:
        glow(cv, body, hw * 0.38, accent, 0.85)
    cv.paint(body, vertical((0.16, 0.18, 0.22, 0.72), (0.05, 0.06, 0.08, 0.82), cy - hh, cy + hh))
    if pressed:
        cv.paint(body, vertical(accent[:3] + (0.28,), accent[:3] + (0.55,), cy - hh, cy + hh))
    mesh(cv, round_rect(cx, cy, hw * 0.94, hh * 0.96, rad * 0.9), hw * 0.16, 0.06 if pressed else 0.045)
    # An inner hairline frame, like a machined edge.
    cv.paint(outline(round_rect(cx, cy, hw * 0.80, hh * 0.88, rad * 0.7), max(0.7, hw * 0.008)), solid((1, 1, 1, 0.22 if pressed else 0.10)))
    sheen = round_rect(cx, cy - hh * 0.55, hw * 0.86, hh * 0.40, rad * 0.8)
    cv.paint(lambda x, y: max(sheen(x, y), body(x, y) + 3), vertical(WHITE + (0.14,), WHITE + (0.0,), cy - hh, cy - hh * 0.1))
    rim_w = max(2.0, hw * 0.045)
    cv.paint(outline(round_rect(cx, cy, hw - rim_w * 1.6, hh - rim_w * 1.6, rad * 0.85), rim_w * 0.5), solid((0, 0, 0, 0.30)))
    cv.paint(outline(round_rect(cx, cy, hw - rim_w, hh - rim_w, rad), rim_w * (1.5 if pressed else 1.0)), vertical(rim_top, rim_bottom, cy - hh, cy + hh))
    cv.paint(lambda x, y: max(outline(round_rect(cx, cy, hw - rim_w * 2.6, hh - rim_w * 2.6, rad * 0.8), max(0.6, hw * 0.006))(x, y), y - cy + hh * 0.55),
             solid((1, 1, 1, 0.55 if pressed else 0.28)))
    return body


def gas(path, pressed):
    w, h = 224, 368                                       # 4x of about 50 x 82 plus the shadow margin
    cv = Canvas(w, h)
    cx, cy, hw, hh = w / 2, h / 2, w * 0.40, h * 0.44
    amber = WHITE + (1.0,)          # monochrome (the user's choice): white accents only
    plate(cv, cx, cy, hw, hh, hw * 0.42, pressed, (1, 1, 1, 1.0), (0.55, 0.58, 0.62, 0.95 if pressed else 0.75), amber)
    # Grip: six slots, white fading to grey, the lowest shorter.
    bars = []
    for i in range(6):
        y = cy - hh * 0.62 + i * hh * 0.245
        half = hw * (0.50 if i < 5 else 0.36)
        bars.append(segment(cx - half, y, cx + half, y, h * 0.018))
    icon(cv, union(*bars), top=(1, 1, 1, 0.92), bottom=(0.78, 0.80, 0.84, 0.85), y0=cy - hh, y1=cy + hh, shadow=3)
    # Amber chevron at the top: "forward".
    cv.paint(segment(cx - hw * 0.28, cy - hh * 0.74, cx, cy - hh * 0.86, h * 0.014), solid(amber[:3] + (0.95,)))
    cv.paint(segment(cx, cy - hh * 0.86, cx + hw * 0.28, cy - hh * 0.74, h * 0.014), solid(amber[:3] + (0.95,)))
    cv.save(path)


def brake(path, pressed):
    w, h = 272, 256                                       # 4x of about 57 x 53 plus the shadow margin
    cv = Canvas(w, h)
    cx, cy, hw, hh = w / 2, h / 2, w * 0.42, h * 0.40
    red = WHITE + (1.0,)            # monochrome
    rim_top = (red[:3] + (1.0,)) if pressed else (1, 1, 1, 0.85)
    rim_bottom = (red[:3] + (0.70,)) if pressed else (1, 1, 1, 0.25)
    plate(cv, cx, cy, hw, hh, hw * 0.28, pressed, rim_top, rim_bottom, red)
    bars = [segment(cx - hw * 0.55, cy + (i - 1) * hh * 0.42, cx + hw * 0.55, cy + (i - 1) * hh * 0.42, h * 0.024) for i in range(3)]
    icon(cv, union(*bars), top=(1, 1, 1, 0.92), bottom=(0.78, 0.80, 0.84, 0.85), y0=cy - hh, y1=cy + hh, shadow=3)
    cv.save(path)


def bottle_solid(cx, cy, s):
    """A nitro bottle silhouette (body, shoulder, neck, valve bar) with a lightning bolt cut out of the body."""
    body = round_rect(cx, cy + s * 0.10, s * 0.21, s * 0.30, s * 0.11)
    shoulder = round_rect(cx, cy - s * 0.17, s * 0.13, s * 0.06, s * 0.05)
    neck = round_rect(cx, cy - s * 0.26, s * 0.065, s * 0.07, s * 0.02)
    valve = round_rect(cx, cy - s * 0.34, s * 0.15, s * 0.028, s * 0.02)
    shape = union(body, shoulder, neck, valve)
    bolt = union(convex([(cx + s * 0.06, cy - s * 0.10), (cx - s * 0.10, cy + s * 0.14), (cx - s * 0.005, cy + s * 0.14), (cx + s * 0.035, cy - s * 0.10)]),
                 convex([(cx + s * 0.005, cy + s * 0.08), (cx + s * 0.10, cy + s * 0.08), (cx - s * 0.06, cy + s * 0.33), (cx - s * 0.03, cy + s * 0.08)]))
    return subtract(shape, bolt)


def charge_ring(cx, cy, radius, half_width, segments, fill=0.78):
    """A ring cut into `segments` arcs (the nitro charge)."""
    step = 2 * math.pi / segments

    def d(x, y):
        dist_ring = abs(math.hypot(x - cx, y - cy) - radius) - half_width
        a = math.atan2(y - cy, x - cx) + math.pi / 2
        local = (a / step) % 1.0 - 0.5
        along = abs(local) * step * radius - 0.5 * fill * step * radius
        return max(dist_ring, along)
    return d


def nitro(path, state):
    """A round glass button with a solid nitro bottle (white gradient, lightning bolt cut out). No charge ring: the game already shows
    the nitro gauge. Pressed: the glass lights up with a white halo. Empty: dimmed and grey."""
    s = 360
    cv = Canvas(s, s)
    cx = cy = s / 2
    r = s / 2 - s * 0.10
    empty, pressed = state == "empty", state == "pressed"
    glass_disc(cv, cx, cy, r, pressed, dark=0.40 if empty else 0.34)
    icon_shape = bottle_solid(cx, cy + r * 0.02, r * 1.05)
    if empty:
        icon(cv, icon_shape, top=(0.70, 0.73, 0.77, 0.50), bottom=(0.50, 0.53, 0.57, 0.50), y0=cy - r * 0.4, y1=cy + r * 0.4, shadow=2)
    else:
        icon(cv, icon_shape, top=(1, 1, 1, 1), bottom=(0.80, 0.84, 0.89, 1), y0=cy - r * 0.4, y1=cy + r * 0.45, shadow=4)
    cv.save(path)


def rotated(fn, cx, cy, angle):
    """The shape `fn` turned by `angle` radians about (cx, cy)."""
    c, sn = math.cos(-angle), math.sin(-angle)
    return lambda x, y: fn(cx + (x - cx) * c - (y - cy) * sn, cy + (x - cx) * sn + (y - cy) * c)


def handbrake(path, pressed):
    """A handbrake lever seen at an angle (built after the reference video's control, drawn from scratch): the handle as the upper arm with
    an inset panel, a ratchet hook on the inner edge, a long wedge as the lower arm coming back to the left; flat light-silver faces with a
    darker extruded edge under them (depth), a bright bevel on the upper edges and a hairline outline. Behind it a faint ring with a band of
    small dots along its lower right. Rest is a little see-through; pressed turns white and glows."""
    w, h = 400, 320
    cv = Canvas(w, h)
    P = lambda fx, fy: (w * fx, h * fy)

    # Faint ring behind, with a halftone band on its lower right.
    dcx, dcy, r = w * 0.58, h * 0.54, h * 0.43
    disc = circle(dcx, dcy, r)
    if pressed:
        glow(cv, disc, r * 0.16, (1, 1, 1), 0.45)
    cv.paint(disc, solid((0.02, 0.03, 0.05, 0.10 if pressed else 0.06)))
    cv.paint(disc, lambda x, y: (1, 1, 1, (0.30 if pressed else 0.10) * clamp(math.hypot(x - dcx, y - dcy) / r) ** 5))

    def dots(x, y):
        rr = math.hypot(x - dcx, y - dcy)
        ang = math.degrees(math.atan2(y - dcy, x - dcx))      # 0 = right, 90 = down
        if rr < r * 0.78 or rr > r * 0.97 or not (5.0 < ang < 120.0):
            return 1.0
        pitch = r * 0.05
        size = pitch * (0.10 + 0.18 * clamp(1.0 - abs(ang - 60.0) / 60.0))   # dots grow towards the middle of the band
        gx, gy = (x / pitch) % 1.0 - 0.5, (y / pitch) % 1.0 - 0.5
        return math.hypot(gx, gy) * pitch - size
    cv.paint(dots, solid((1, 1, 1, 0.42 if pressed else 0.26)))
    cv.paint(ring(dcx, dcy, r - 1.0, 1.0), lambda x, y: (1, 1, 1, (0.85 if pressed else 0.45) * (0.3 + 0.7 * clamp((dcy + r * 0.3 - y) / (1.3 * r)))))

    # The lever outline (one concave polygon): handle at the upper left, apex at the right, wedge back to the lower left, ratchet hook inside.
    outline_pts = [P(0.07, 0.22), P(0.19, 0.13), P(0.84, 0.47), P(0.88, 0.55), P(0.84, 0.62), P(0.13, 0.86), P(0.12, 0.80),
                   P(0.50, 0.62), P(0.56, 0.55), P(0.47, 0.51), P(0.41, 0.53), P(0.37, 0.46), P(0.12, 0.34)]
    base = polygon(outline_pts)
    lever = lambda x, y: base(x, y) - 1.0
    depth = shifted(lever, w * 0.010, h * 0.022)

    face_top, face_bottom = ((1, 1, 1, 1.0), (0.93, 0.95, 0.97, 1.0)) if pressed else ((0.93, 0.95, 0.97, 0.88), (0.74, 0.78, 0.83, 0.84))
    cv.paint(shifted(lever, 4, 8), solid((0, 0, 0, 0.28)), aa=10)                      # soft shadow on the road
    if pressed:
        glow(cv, lever, h * 0.10, (1, 1, 1), 0.80)
    cv.paint(depth, solid((0.36, 0.39, 0.44, 0.90)))                                  # the extruded edge (depth)
    cv.paint(lambda x, y: lever(x, y) - 1.2, solid((0.10, 0.12, 0.15, 0.55)))           # hairline outline
    cv.paint(lever, vertical(face_top, face_bottom, h * 0.12, h * 0.88))
    # Bevel: a bright line just inside the upper edges.
    bevel = lambda x, y: max(abs(lever(x, y) + 2.2) - 1.1, y - h * 0.62)
    cv.paint(bevel, solid((1, 1, 1, 0.95 if pressed else 0.75)))
    # The handle's inset panel: a slimmer quad along the handle, outlined darker with a lighter inside.
    panel = convex([P(0.15, 0.23), P(0.21, 0.19), P(0.40, 0.30), P(0.35, 0.36)])
    cv.paint(lambda x, y: abs(panel(x, y)) - 1.1, solid((0.30, 0.33, 0.38, 0.75)))
    cv.paint(lambda x, y: panel(x, y) + 1.5, vertical((1, 1, 1, 0.40 if pressed else 0.22), (1, 1, 1, 0.05), h * 0.19, h * 0.36))
    # The handle's end cap: a small step across the arm.
    cap = segment(P(0.105, 0.30)[0], P(0.105, 0.30)[1], P(0.165, 0.16)[0], P(0.165, 0.16)[1], 1.1)
    cv.paint(cap, solid((0.30, 0.33, 0.38, 0.75)))
    cv.save(path)


def pause(path, pressed, resume):
    s = 256
    cv = Canvas(s, s)
    r = s / 2 - s * 0.10
    glass_disc(cv, s / 2, s / 2, r, pressed)
    cx, cy = s / 2, s / 2
    if resume:
        # A rounded triangle pointing right.
        a, b, c = (cx - r * 0.22, cy - r * 0.34), (cx + r * 0.36, cy), (cx - r * 0.22, cy + r * 0.34)
        def tri(x, y):
            def edge(p, q):
                ex, ey = q[0] - p[0], q[1] - p[1]
                return ((x - p[0]) * ey - (y - p[1]) * ex) / math.hypot(ex, ey)
            return max(edge(a, b), edge(b, c), edge(c, a)) - s * 0.012
        sym = tri
    else:
        sym = union(round_rect(cx - r * 0.17, cy, r * 0.085, r * 0.33, r * 0.04), round_rect(cx + r * 0.17, cy, r * 0.085, r * 0.33, r * 0.04))
    icon(cv, sym, y0=cy - r * 0.4, y1=cy + r * 0.4, shadow=3)
    cv.save(path)


def main():
    out = Path(sys.argv[1] if len(sys.argv) > 1 else "touch_hud_art")
    out.mkdir(parents=True, exist_ok=True)
    jobs = []
    for st in ("rest", "pressed"):
        p = st == "pressed"
        jobs += [
            (f"steer_pad_{st}.png", lambda f, p=p: steer_pad(f, p)),
            (f"steer_left_{st}.png", lambda f, p=p: steer_chevron(f, True, p)),
            (f"steer_right_{st}.png", lambda f, p=p: steer_chevron(f, False, p)),
            (f"gas_{st}.png", lambda f, p=p: gas(f, p)),
            (f"brake_{st}.png", lambda f, p=p: brake(f, p)),
            (f"handbrake_{st}.png", lambda f, p=p: handbrake(f, p)),
            (f"pause_{st}.png", lambda f, p=p: pause(f, p, False)),
            (f"resume_{st}.png", lambda f, p=p: pause(f, p, True)),
        ]
    jobs += [("nitro_rest.png", lambda f: nitro(f, "rest")), ("nitro_pressed.png", lambda f: nitro(f, "pressed")),
             ("nitro_empty.png", lambda f: nitro(f, "empty"))]
    global SAVE_ALPHA
    for name, job in jobs:
        SAVE_ALPHA = 1.0 if "_pressed" in name else REST_ALPHA
        job(out / name)
        print(name)


if __name__ == "__main__":
    main()
