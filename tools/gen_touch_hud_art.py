"""Draws the touch HUD's buttons from scratch and writes them as PNG (RGBA, straight alpha), 4x the size they are shown at on the
1200 x 800 reference screen. Pure Python (no image library): shapes are signed distances, antialiased over one pixel.

    python tools/gen_touch_hud_art.py <output folder>

Style: dark translucent glass with a light rim that fades from the upper left, a soft sheen at the top, a soft shadow under the
shape; white icons with a top-to-bottom gradient and a drop shadow; one accent per function (gas amber, nitro cyan, brake red when
pressed). Every control has a rest and a pressed picture (nitro also an empty one), named <control>_<state>.png.
"""
import math
import struct
import sys
import zlib
from pathlib import Path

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
        raw = bytearray()
        for y in range(self.h):
            raw.append(0)
            for x in range(self.w):
                r, g, b, a = self.px[y * self.w + x]
                if a > 0.0:
                    r, g, b = r / a, g / a, b / a
                raw += bytes((clamp8(r), clamp8(g), clamp8(b), clamp8(a)))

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


# ----------------------------------------------------------------------------------------------------------------------- pieces
def glass_disc(cv, cx, cy, r, pressed, accent=None, dark=0.34, veil=1.0):
    """The base of every round control: soft shadow, dark tinted glass lighter towards the rim, a sheen on top, a light rim that fades
    from the upper left, a thin dark line inside the rim. `accent` tints the rim (and the glow when pressed); `veil` scales the white fill
    (the large steering pads keep the road visible through them)."""
    body = circle(cx, cy, r)
    soft_shadow(cv, body, r * 0.12, 0.35, dy=r * 0.04)
    if pressed:
        glow(cv, body, r * 0.16, accent or (1, 1, 1), 0.45)
    cv.paint(body, solid((0.04, 0.05, 0.07, dark + (0.10 if pressed else 0.0))))
    lo, hi = (0.20 * veil, 0.34 * veil) if pressed else (0.05 * veil, 0.15 * veil)
    cv.paint(body, radial(WHITE + (lo,), WHITE + (hi,), cx, cy, r))
    if accent and pressed:
        cv.paint(body, radial(accent[:3] + (0.30,), accent[:3] + (0.05,), cx, cy, r))
    # Sheen: an ellipse over the upper part, white fading downwards.
    sheen = lambda x, y: math.hypot((x - cx) / (r * 0.86), (y - (cy - r * 0.42)) / (r * 0.52)) * r * 0.6 - r * 0.6
    cv.paint(lambda x, y: max(sheen(x, y), body(x, y) + r * 0.04), vertical(WHITE + (0.16 if pressed else 0.10,), WHITE + (0.0,), cy - r, cy))
    rim_w = max(1.5, r * 0.026)
    cv.paint(ring(cx, cy, r - r * 0.05, rim_w * 0.6), solid((0, 0, 0, 0.30)))
    top = (accent[:3] if accent else WHITE) + (1.0 if pressed else 0.85,)
    bottom = (accent[:3] if accent else WHITE) + (0.55 if pressed else 0.22,)
    cv.paint(ring(cx, cy, r - rim_w, rim_w), diagonal(top, bottom, cx - r * 0.7, cy - r * 0.7, cx + r * 0.7, cy + r * 0.7))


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
def steer_pad(path, pressed):
    s = 512
    cv = Canvas(s, s)
    glass_disc(cv, s / 2, s / 2, s / 2 - s * 0.08, pressed, dark=0.10, veil=0.55)
    cv.save(path)


def steer_chevron(path, left, pressed):
    w, h = 240, 288
    cv = Canvas(w, h)
    shape = chevron(w / 2, h / 2, w * 0.78 if pressed else w * 0.56, h * 0.70, h * 0.085, left, pressed)
    if pressed:
        glow(cv, shape, h * 0.10, (1, 1, 1), 0.55)
    icon(cv, shape, y0=h * 0.15, y1=h * 0.85, shadow=5)
    cv.save(path)


def plate(cv, cx, cy, hw, hh, rad, pressed, rim_top, rim_bottom, accent):
    body = round_rect(cx, cy, hw, hh, rad)
    soft_shadow(cv, body, hw * 0.16, 0.40, dy=hh * 0.03)
    if pressed:
        glow(cv, body, hw * 0.22, accent, 0.50)
    cv.paint(body, vertical((0.16, 0.18, 0.22, 0.72), (0.05, 0.06, 0.08, 0.82), cy - hh, cy + hh))
    if pressed:
        cv.paint(body, vertical(accent[:3] + (0.10,), accent[:3] + (0.32,), cy - hh, cy + hh))
    sheen = round_rect(cx, cy - hh * 0.55, hw * 0.86, hh * 0.40, rad * 0.8)
    cv.paint(lambda x, y: max(sheen(x, y), body(x, y) + 3), vertical(WHITE + (0.14,), WHITE + (0.0,), cy - hh, cy - hh * 0.1))
    rim_w = max(2.0, hw * 0.045)
    cv.paint(outline(round_rect(cx, cy, hw - rim_w * 1.6, hh - rim_w * 1.6, rad * 0.85), rim_w * 0.5), solid((0, 0, 0, 0.30)))
    cv.paint(outline(round_rect(cx, cy, hw - rim_w, hh - rim_w, rad), rim_w), vertical(rim_top, rim_bottom, cy - hh, cy + hh))
    return body


def gas(path, pressed):
    w, h = 224, 368                                       # 4x of about 50 x 82 plus the shadow margin
    cv = Canvas(w, h)
    cx, cy, hw, hh = w / 2, h / 2, w * 0.40, h * 0.44
    amber = hexc("#F2B33D")
    plate(cv, cx, cy, hw, hh, hw * 0.42, pressed, hexc("#FFE1A0", 1.0), hexc("#D9821A", 0.95 if pressed else 0.75), amber)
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
    red = hexc("#FF4D42")
    rim_top = (red[:3] + (1.0,)) if pressed else (1, 1, 1, 0.85)
    rim_bottom = (red[:3] + (0.70,)) if pressed else (1, 1, 1, 0.25)
    plate(cv, cx, cy, hw, hh, hw * 0.28, pressed, rim_top, rim_bottom, red)
    bars = [segment(cx - hw * 0.55, cy + (i - 1) * hh * 0.42, cx + hw * 0.55, cy + (i - 1) * hh * 0.42, h * 0.024) for i in range(3)]
    icon(cv, union(*bars), top=(1, 1, 1, 0.92), bottom=(0.78, 0.80, 0.84, 0.85), y0=cy - hh, y1=cy + hh, shadow=3)
    cv.save(path)


def bottle(cx, cy, s):
    """A nitro bottle outline: body, shoulder, neck and valve, as a stroke."""
    t = s * 0.045
    body = outline(round_rect(cx, cy + s * 0.12, s * 0.20, s * 0.30, s * 0.10), t)
    neck = outline(round_rect(cx, cy - s * 0.25, s * 0.075, s * 0.09, s * 0.03), t)
    valve = segment(cx - s * 0.13, cy - s * 0.37, cx + s * 0.13, cy - s * 0.37, t)
    bolt = union(segment(cx + s * 0.05, cy - s * 0.02, cx - s * 0.06, cy + s * 0.15, t * 0.9),
                 segment(cx - s * 0.06, cy + s * 0.15, cx + s * 0.06, cy + s * 0.15, t * 0.9),
                 segment(cx + s * 0.06, cy + s * 0.15, cx - s * 0.05, cy + s * 0.32, t * 0.9))
    return union(body, neck, valve, bolt)


def nitro(path, state):
    s = 360
    cv = Canvas(s, s)
    cyan = hexc("#4FC3F7")
    r = s / 2 - s * 0.10
    if state == "empty":
        glass_disc(cv, s / 2, s / 2, r, False, accent=(0.55, 0.60, 0.65, 1), dark=0.30)
        icon(cv, bottle(s / 2, s / 2, r * 1.15), top=(0.75, 0.78, 0.82, 0.55), bottom=(0.55, 0.58, 0.62, 0.55), y0=s * 0.2, y1=s * 0.8, shadow=2)
    else:
        pressed = state == "pressed"
        if not pressed:
            glow(cv, circle(s / 2, s / 2, r), s * 0.06, cyan, 0.35)
        glass_disc(cv, s / 2, s / 2, r, pressed, accent=cyan, dark=0.36)
        cv.paint(circle(s / 2, s / 2, r * 0.92), radial(cyan[:3] + (0.30 if pressed else 0.16,), cyan[:3] + (0.0,), s / 2, s / 2, r * 0.92))
        icon(cv, bottle(s / 2, s / 2, r * 1.15), y0=s * 0.2, y1=s * 0.8, shadow=4)
    cv.save(path)


def handbrake(path, pressed):
    s = 320
    cv = Canvas(s, s)
    r = s / 2 - s * 0.10
    red = hexc("#FF4D42")
    glass_disc(cv, s / 2, s / 2, r, pressed, accent=red if pressed else None)
    cx, cy = s / 2, s / 2
    t = s * 0.022
    # The brake warning symbol: a circle with an exclamation mark, and two arcs either side.
    sym = union(ring(cx, cy, r * 0.36, t),
                segment(cx, cy - r * 0.20, cx, cy + r * 0.06, t),
                circle(cx, cy + r * 0.19, t * 1.15),
                lambda x, y: max(ring(cx, cy, r * 0.54, t)(x, y), -(abs(x - cx) - r * 0.36)))
    icon(cv, sym, y0=cy - r * 0.6, y1=cy + r * 0.6, shadow=3)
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
    for name, job in jobs:
        job(out / name)
        print(name)


if __name__ == "__main__":
    main()
