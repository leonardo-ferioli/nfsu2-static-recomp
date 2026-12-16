"""Draws the touch HUD's buttons from scratch and writes them as PNG (RGBA, straight alpha), 4x the size they are shown at on the
1200 x 800 reference screen. Pure Python (no image library): shapes are signed distances, antialiased over one pixel.

    python modules/touch_hud/tools/gen_touch_hud_art.py <output folder>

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
RES = 1              # pixels per drawing unit (--res): every picture is drawn this many times larger, same shapes, for scaling up in the game

# ----------------------------------------------------------------------------------------------------------------------- canvas
class Canvas:
    def __init__(self, w, h):
        # w x h drawing units; the picture is RES times larger (shapes are distance functions, so they stay sharp at any size).
        self.w, self.h = w, h
        self.pw, self.ph = int(round(w * RES)), int(round(h * RES))
        self.px = [[0.0, 0.0, 0.0, 0.0] for _ in range(self.pw * self.ph)]   # premultiplied RGBA, 0..1

    def paint(self, dist, color, box=None, aa=1.0):
        """Paints where dist(x, y) < 0 (antialiased over `aa` units; 1 = one pixel of the picture, a sharp edge) with color(x, y) ->
        (r, g, b, a) straight alpha. x, y, dist and box are in drawing units."""
        x0, y0, x1, y1 = box if box else (0, 0, self.w, self.h)
        x0, y0 = max(0, int(x0 * RES)), max(0, int(y0 * RES))
        x1, y1 = min(self.pw, int(math.ceil(x1 * RES))), min(self.ph, int(math.ceil(y1 * RES)))
        soft = aa if aa > 1.0 else aa / RES          # a soft edge keeps its width in drawing units, a sharp one stays one pixel
        inv = 1.0 / RES
        for y in range(y0, y1):
            py = (y + 0.5) * inv
            row = y * self.pw
            for x in range(x0, x1):
                px = (x + 0.5) * inv
                d = dist(px, py)
                cov = 0.5 - d / soft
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
        for y in range(self.ph):
            raw.append(0)
            for x in range(self.pw):
                r, g, b, a = self.px[y * self.pw + x]
                if a > 0.0:
                    r, g, b = r / a, g / a, b / a
                raw += bytes((clamp8(r), clamp8(g), clamp8(b), clamp8(a * scale)))

        def chunk(kind, body):
            return struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body) & 0xFFFFFFFF)

        png = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", self.pw, self.ph, 8, 6, 0, 0, 0))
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
def glass_disc(cv, cx, cy, r, pressed, accent=None, dark=0.26, veil=1.0):
    """The base of every round control: soft shadow, dark tinted glass lighter towards the rim, a sheen on top, a light rim that fades
    from the upper left, a thin dark line inside the rim. `accent` tints the rim (and the glow when pressed); `veil` scales the white fill
    (the large steering pads keep the road visible through them)."""
    body = circle(cx, cy, r)
    hue = accent[:3] if accent else WHITE
    soft_shadow(cv, body, r * 0.12, 0.35, dy=r * 0.04)
    if pressed:
        glow(cv, body, r * 0.30, hue, 0.80)
    cv.paint(body, solid((0.04, 0.05, 0.07, dark + (0.10 if pressed else 0.0))))
    lo, hi = (0.26 * veil, 0.46 * veil) if pressed else (0.11 * veil, 0.22 * veil)     # frosted (a middle ground with the video)
    cv.paint(body, radial(WHITE + (lo,), WHITE + (hi,), cx, cy, r))
    if pressed:
        cv.paint(body, radial(hue + (0.42,), hue + (0.10,), cx, cy, r))
    mesh(cv, circle(cx, cy, r * 0.97), r * 0.075, 0.07 if pressed else 0.05)
    # Sheen: an ellipse over the upper part, white fading downwards.
    sheen = lambda x, y: math.hypot((x - cx) / (r * 0.86), (y - (cy - r * 0.42)) / (r * 0.52)) * r * 0.6 - r * 0.6
    cv.paint(lambda x, y: max(sheen(x, y), body(x, y) + r * 0.04), vertical(WHITE + (0.16 if pressed else 0.10,), WHITE + (0.0,), cy - r, cy))
    # The outline, as on the steering pads (after the reference video): an outer rim of light brighter at the top with a dark hairline
    # inside it, a second thin line close inside, and between the two a band of small dots, strongest along the bottom.
    rim_w = max(1.5, r * 0.022)
    band_out, band_in = r * 0.045, r * 0.165
    bottom_w = lambda y: 0.30 + 0.70 * clamp((y - cy + r * 0.2) / (r * 1.2))

    def dots(x, y):
        d = r - math.hypot(x - cx, y - cy)
        if d < band_out or d > band_in:
            return 1.0
        pitch = r * 0.075
        gx, gy = (x / pitch) % 1.0 - 0.5, ((y / pitch) + 0.5 * (math.floor(x / pitch) % 2)) % 1.0 - 0.5     # staggered grid
        return math.hypot(gx, gy) * pitch - pitch * 0.24
    cv.paint(dots, lambda x, y: hue + ((0.50 if pressed else 0.22) * bottom_w(y),))
    cv.paint(ring(cx, cy, r - rim_w * 2.6, max(0.7, r * 0.006)), solid((0, 0, 0, 0.30)))           # dark hairline inside the rim
    top = hue + (1.0 if pressed else 0.88,)
    bottom = hue + (0.80 if pressed else 0.40,)
    cv.paint(ring(cx, cy, r - rim_w, rim_w * (1.4 if pressed else 1.0)), vertical(top, bottom, cy - r, cy + r))
    cv.paint(ring(cx, cy, r - band_in, max(0.8, r * 0.009)), solid(hue + (0.55 if pressed else 0.26,)))   # the inner line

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


def ellipse_sdf(cx, cy, rx, ry):
    """Approximate signed distance to an ellipse (good near its edge)."""
    def d(x, y):
        dx, dy = x - cx, y - cy
        q = math.hypot(dx / rx, dy / ry)
        g = math.hypot(dx / (rx * rx), dy / (ry * ry))
        return (q - 1.0) * q / g if g > 1e-9 else -min(rx, ry)
    return d


def steer_pad(path, left, pressed):
    """A steering pad shaped as an oval a little wider than tall, drawn only towards its outer end: the left pad's left end, the right pad's
    right end. There the rim is a clear line of light with a second fainter line inside it and a band of small dots; along the top and
    bottom edges the rim runs towards the middle of the screen and fades out, as does the frosted fill. Pressed: all of it brighter,
    with a soft halo along the rim."""
    W, H = 470, 420                                      # rx / ry = 1.12: an oval close to a circle
    cv = Canvas(W, H)
    cx, cy = W / 2, H / 2
    rx, ry = W * 0.44, H * 0.44
    out = -1.0 if left else 1.0
    k = 2.3 if pressed else 1.0
    body = ellipse_sdf(cx, cy, rx, ry)

    def outer(x, y, start=-0.35, length=1.05):
        """0 at the inner end of the oval, 1 at the outer end."""
        t = (x - cx) * out / rx
        return clamp((t - start) / length)
    cv.paint(body, lambda x, y: (0.02, 0.03, 0.05, (0.14 if pressed else 0.09) * outer(x, y) ** 0.8))
    cv.paint(body, lambda x, y: (1, 1, 1, min(1.0, k * (0.02 + 0.15 * clamp(1.0 + body(x, y) / (ry * 0.45)) ** 3) * outer(x, y) ** 1.3)))
    mesh(cv, lambda x, y: body(x, y) + 4, ry * 0.08, 0.06 if pressed else 0.035)

    # The outline, after the reference video and the round buttons: an outer rim of light (brighter at the top, a dark hairline inside it
    # so it reads on bright roads), a second thin line close inside it, and between the two a dense band of small dots. All of it is
    # strongest at the outer end and thins out along the top and bottom towards the middle.
    band_out, band_in = ry * 0.045, ry * 0.150                 # the band between the outer rim and the inner line

    def band_weight(x, y):
        """How wide / strong the band is here: full at the outer end, nothing towards the inner side."""
        return outer(x, y, 0.05, 0.75)

    def dots(x, y):
        d = -body(x, y)
        wgt = band_weight(x, y)
        if wgt <= 0.0 or d < band_out or d > band_out + (band_in - band_out) * (0.35 + 0.65 * wgt):
            return 1.0
        pitch = ry * 0.042
        gx, gy = (x / pitch) % 1.0 - 0.5, ((y / pitch) + 0.5 * (math.floor(x / pitch) % 2)) % 1.0 - 0.5     # staggered grid
        return math.hypot(gx, gy) * pitch - pitch * 0.24
    cv.paint(dots, lambda x, y: (1, 1, 1, (0.55 if pressed else 0.30) * band_weight(x, y) ** 0.7))
    rim = lambda x, y: abs(body(x, y) + 3.0) - 2.4
    fade = lambda x, y: outer(x, y, -0.30, 1.05) ** 1.3
    if pressed:
        glow(cv, lambda x, y: rim(x, y) + (1 - outer(x, y, 0.0, 0.8)) * 40, ry * 0.14, (1, 1, 1), 0.55)
    cv.paint(lambda x, y: abs(body(x, y) + 7.0) - 1.0, lambda x, y: (0, 0, 0, 0.30 * fade(x, y)))       # dark hairline inside the rim
    cv.paint(rim, lambda x, y: (1, 1, 1, (1.0 if pressed else 0.85) * fade(x, y) * (0.55 + 0.45 * clamp((cy + ry * 0.3 - y) / (1.3 * ry)))))
    inner = lambda x, y: abs(-body(x, y) - band_in) - 1.3
    cv.paint(inner, lambda x, y: (1, 1, 1, (0.60 if pressed else 0.34) * outer(x, y, -0.15, 0.95) ** 1.2))
    cv.save(path)


def steer_chevron(path, left, pressed):
    """Sharp, bold chevrons: a light gradient body, a brighter inner face (a bevel), a drop shadow. Pressed: two chevrons, the leading one
    bright with a halo and the trailing one fainter (motion)."""
    w, h = 240, 288
    cv = Canvas(w, h)
    t = w * 0.20
    ch_h, ch_w = h * 0.66, w * 0.46
    y0 = (h - ch_h) / 2
    gap = w * 0.24
    lead_x = (w - ch_w - gap) / 2 + gap
    trail_x = (w - ch_w - gap) / 2
    if left:
        lead_x, trail_x = trail_x, lead_x
    # A faint echo behind the leading chevron (motion); pressed, the echo is stronger.
    shapes = [(sharp_chevron(trail_x, y0, ch_w, ch_h, t, left), 0.55 if pressed else 0.30), (sharp_chevron(lead_x, y0, ch_w, ch_h, t, left), 1.0)]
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


def plate(cv, cx, cy, hw, hh, rad, pressed, rim_top, rim_bottom, accent, shape=None, glass=1.0):
    """`glass` scales the fill of the plate (1 = the pedals; less = more see-through, the rim and the icon unchanged)."""
    body = shape or round_rect(cx, cy, hw, hh, rad)
    soft_shadow(cv, body, hw * 0.16, 0.40, dy=hh * 0.03)
    if pressed:
        glow(cv, body, hw * 0.38, accent, 0.85)
    # Frosted glass (a middle ground between the dark glass and the reference video's light frosted plates): a light tint over the
    # road, lighter at the top.
    cv.paint(body, vertical((0.10, 0.11, 0.13, 0.42 * glass), (0.04, 0.05, 0.06, 0.55 * glass), cy - hh, cy + hh))
    cv.paint(body, vertical(WHITE + (0.24 * glass,), WHITE + (0.10 * glass,), cy - hh, cy + hh))
    if pressed:
        cv.paint(body, vertical(accent[:3] + (0.28,), accent[:3] + (0.55,), cy - hh, cy + hh))
    mesh(cv, lambda x, y: body(x, y) + hw * 0.05, hw * 0.16, 0.06 if pressed else 0.045)
    sheen = round_rect(cx, cy - hh * 0.55, hw * 0.86, hh * 0.40, rad * 0.8)
    cv.paint(lambda x, y: max(sheen(x, y), body(x, y) + 3), vertical(WHITE + (0.14,), WHITE + (0.0,), cy - hh, cy - hh * 0.1))
    # The outline, as on the steering pads and the round buttons: an outer rim of light (the plate's gradient) with a dark hairline
    # inside it, a second thin line close inside, and between the two a band of small dots, strongest along the bottom.
    rim_w = max(2.0, hw * 0.040)
    band_out, band_in = hw * 0.07, hw * 0.17
    bottom_w = lambda y: 0.30 + 0.70 * clamp((y - cy + hh * 0.2) / (hh * 1.2))

    def dots(x, y):
        d = -body(x, y)
        if d < band_out or d > band_in:
            return 1.0
        pitch = hw * 0.075
        gx, gy = (x / pitch) % 1.0 - 0.5, ((y / pitch) + 0.5 * (math.floor(x / pitch) % 2)) % 1.0 - 0.5     # staggered grid
        return math.hypot(gx, gy) * pitch - pitch * 0.24
    cv.paint(dots, lambda x, y: (1, 1, 1, (0.50 if pressed else 0.20) * bottom_w(y)))
    cv.paint(lambda x, y: abs(body(x, y) + rim_w * 2.6) - max(0.6, hw * 0.006), solid((0, 0, 0, 0.30)))     # dark hairline inside the rim
    cv.paint(lambda x, y: abs(body(x, y) + rim_w) - rim_w * (1.5 if pressed else 1.0), vertical(rim_top, rim_bottom, cy - hh, cy + hh))
    cv.paint(lambda x, y: abs(body(x, y) + band_in) - max(0.8, hw * 0.009), solid((1, 1, 1, 0.55 if pressed else 0.24)))   # the inner line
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
    rr = hw * 0.20                                    # corner rounding
    shield = convex([(cx - hw + rr, cy - hh + rr), (cx + hw - rr, cy - hh + rr), (cx + hw - rr, cy + hh * 0.30),
                     (cx + hw * 0.62, cy + hh - rr), (cx - hw * 0.62, cy + hh - rr), (cx - hw + rr, cy + hh * 0.30)])
    plate(cv, cx, cy, hw, hh, hw * 0.28, pressed, rim_top, rim_bottom, red, shape=lambda x, y: shield(x, y) - rr)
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
    glass_disc(cv, cx, cy, r, pressed, dark=0.34 if empty else 0.26)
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
    """A round glass button like the others with a line-art handbrake lever, kept fine (not cartoon-like): a small pivot (a thin ring with
    a centre dot) at the lower left, a slim lever tapering towards the upper right into a long, narrow grip with a release button at its
    tip, and under the pivot the thin arc of the ratchet with short, fine teeth. White icon with a gradient and a soft drop shadow."""
    s = 320
    cv = Canvas(s, s)
    cx = cy = s / 2
    r = s / 2 - s * 0.10
    glass_disc(cv, cx, cy, r, pressed)
    t = s * 0.0125                                        # base line half-width (thin)
    px, py = cx - r * 0.22, cy + r * 0.18                 # pivot
    ang = math.radians(-47)                               # lever direction (up and to the right)
    ca, sa = math.cos(ang), math.sin(ang)
    L = r * 0.80
    at = lambda f: (px + ca * L * f, py + sa * L * f)

    def taper(x, y):
        """The lever: a rod from the pivot to the grip, a little wider at the pivot."""
        u = clamp(((x - px) * ca + (y - py) * sa) / (L * 0.60))
        qx, qy = px + ca * L * 0.60 * u, py + sa * L * 0.60 * u
        return math.hypot(x - qx, y - qy) - t * (1.25 - 0.30 * u)
    g0, g1 = at(0.60), at(0.94)
    grip = segment(g0[0], g0[1], g1[0], g1[1], t * 1.55)                    # long, narrow grip
    b0, b1 = at(0.975), at(1.02)
    button = segment(b0[0], b0[1], b1[0], b1[1], t * 0.95)                  # release button at the tip, a small gap before it
    pivot = union(ring(px, py, r * 0.075, t * 0.55), circle(px, py, t * 0.75))
    rr = r * 0.48
    lo, hi = -12.0, 82.0

    def arc(x, y):
        a = math.degrees(math.atan2(y - py, x - px))
        if not (lo <= a <= hi):
            ends = [(px + rr * math.cos(math.radians(d)), py + rr * math.sin(math.radians(d))) for d in (lo, hi)]
            return min(math.hypot(x - qx, y - qy) for qx, qy in ends) - t * 0.55
        return abs(math.hypot(x - px, y - py) - rr) - t * 0.55
    teeth = union(*[segment(px + rr * math.cos(math.radians(d)), py + rr * math.sin(math.radians(d)),
                            px + (rr - r * 0.055) * math.cos(math.radians(d)), py + (rr - r * 0.055) * math.sin(math.radians(d)), t * 0.45)
                    for d in range(-4, 80, 12)])              # seven short teeth pointing to the pivot
    icon(cv, union(taper, grip, button, pivot, arc, teeth), y0=cy - r * 0.55, y1=cy + r * 0.55, shadow=2)
    # A thin darker line along the grip (its seam), for a little detail.
    s0, s1 = at(0.64), at(0.90)
    cv.paint(segment(s0[0], s0[1], s1[0], s1[1], 0.7), solid((0.35, 0.38, 0.43, 0.55)))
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


def shift(path, pressed, up):
    """The gear buttons: a tall capsule of the pedals' frosted glass (plate(), the gas pedal's look, rounded fully at the ends) with a
    single open chevron (rounded ends) pointing up (shift up) or down (shift down), centred. White icon with a gradient and a drop
    shadow. The capsule is about 50 x 88 on the reference screen (4x here, plus the shadow margin)."""
    w, h = 200, 320
    cv = Canvas(w, h)
    cx, cy, hw, hh = w / 2, h / 2, w * 0.40, h * 0.44
    plate(cv, cx, cy, hw, hh, hw, pressed, (1, 1, 1, 1.0), (0.55, 0.58, 0.62, 0.95 if pressed else 0.75), WHITE + (1.0,), glass=0.45)
    t = w * 0.034                                          # line half-width
    k = -1.0 if up else 1.0                                # the way the chevron points (screen y grows downwards)
    head_w, head_h = hw * 0.52, hw * 0.44
    tip_y = cy + k * head_h / 2                            # the chevron centred on the button
    head = union(segment(cx - head_w, tip_y - k * head_h, cx, tip_y, t), segment(cx + head_w, tip_y - k * head_h, cx, tip_y, t))
    icon(cv, head, top=(1, 1, 1, 0.96), bottom=(0.80, 0.84, 0.89, 0.96), y0=cy - hh * 0.4, y1=cy + hh * 0.4, shadow=3)
    cv.save(path)


def job_table():
    """Every picture: file name -> function(path)."""
    jobs = []
    for st in ("rest", "pressed"):
        p = st == "pressed"
        jobs += [
            (f"steer_pad_left_{st}.png", lambda f, p=p: steer_pad(f, True, p)),
            (f"steer_pad_right_{st}.png", lambda f, p=p: steer_pad(f, False, p)),
            (f"steer_left_{st}.png", lambda f, p=p: steer_chevron(f, True, p)),
            (f"steer_right_{st}.png", lambda f, p=p: steer_chevron(f, False, p)),
            (f"gas_{st}.png", lambda f, p=p: gas(f, p)),
            (f"brake_{st}.png", lambda f, p=p: brake(f, p)),
            (f"handbrake_{st}.png", lambda f, p=p: handbrake(f, p)),
            (f"pause_{st}.png", lambda f, p=p: pause(f, p, False)),
            (f"resume_{st}.png", lambda f, p=p: pause(f, p, True)),
            (f"shift_up_{st}.png", lambda f, p=p: shift(f, p, True)),
            (f"shift_down_{st}.png", lambda f, p=p: shift(f, p, False)),
        ]
    jobs += [("nitro_rest.png", lambda f: nitro(f, "rest")), ("nitro_pressed.png", lambda f: nitro(f, "pressed")),
             ("nitro_empty.png", lambda f: nitro(f, "empty"))]
    return dict(jobs)


def run_job(name, out, res):
    """Draws one picture (in a worker process)."""
    global SAVE_ALPHA, RES
    RES = res
    SAVE_ALPHA = 1.0 if "_pressed" in name else REST_ALPHA
    job_table()[name](Path(out) / name)
    return name


def main():
    import argparse
    import os
    from concurrent.futures import ProcessPoolExecutor
    parser = argparse.ArgumentParser(description="Draws the touch HUD art (hud_aaa/).")
    parser.add_argument("out", nargs="?", default="touch_hud_art", help="output folder")
    parser.add_argument("--res", type=float, default=3.0, help="pixels per drawing unit (default 3: large pictures that stay sharp when the "
                                                               "controls are made bigger in the game)")
    parser.add_argument("--only", default="", help="comma-separated file names (default: all)")
    args = parser.parse_args()
    out = Path(args.out)
    out.mkdir(parents=True, exist_ok=True)
    names = [n for n in job_table() if not args.only or n in args.only.split(",")]
    with ProcessPoolExecutor(max_workers=max(1, min(len(names), os.cpu_count() or 1))) as pool:
        for name in pool.map(run_job, names, [str(out)] * len(names), [args.res] * len(names)):
            print(name)


if __name__ == "__main__":
    main()
