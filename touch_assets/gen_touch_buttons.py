# Generates the touch-control button SVGs in the visual language of the game's own menus:
# near-white (#F0F0F0) flat glyphs, black bases, thin double ring, lime edge (#C0F080 / #80A050).
# All art is drawn from scratch; the game's textures were only looked at for palette and shape language.
import os
OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "touch controls")
os.makedirs(OUT, exist_ok=True)

WHITE, GREY, BASE, LIME, LIME_D = "#F0F0F0", "#C9CDD2", "#0A0C10", "#C0F080", "#80A050"
SKEW = 'transform="translate(50 50) skewX(-8) translate(-50 -50)"'

def chev(a):  # one thick chevron pointing left, tip at x=a-20
    return f"M{a} 30 L{a-20} 50 L{a} 70 L{a+11} 70 L{a-9} 50 L{a+11} 30 Z"

GLYPHS = {
 "steer_left":  lambda c: f'<g {SKEW} fill="{c}"><path d="{chev(40)} {chev(56)}" transform="translate(4 0)"/></g>',
 "steer_right": lambda c: f'<g {SKEW} fill="{c}"><path d="{chev(40)} {chev(56)}" transform="translate(96 0) scale(-1 1) translate(0 0)"/></g>',
 "gas":   lambda c: f'<path fill="{c}" d="M50 20 L77 53 L59 53 L59 78 L41 78 L41 53 L23 53 Z"/>',
 "brake": lambda c: f'<path fill="{c}" d="M50 80 L23 47 L41 47 L41 22 L59 22 L59 47 L77 47 Z"/>',
 "pause": lambda c: f'<g {SKEW} fill="{c}"><rect x="33" y="28" width="12" height="44" rx="2"/><rect x="55" y="28" width="12" height="44" rx="2"/></g>',
 "camera": lambda c: f'<path fill="{c}" fill-rule="evenodd" d="M20 40 Q20 35 25 35 H37 L42 27 H58 L63 35 H75 Q80 35 80 40 V70 Q80 75 75 75 H25 Q20 75 20 70 Z M61 55 A11 11 0 1 1 39 55 A11 11 0 1 1 61 55 Z"/>',
 "look_back": lambda c: f'<g fill="none" stroke="{c}" stroke-width="8" stroke-linejoin="round"><path d="M33 34 A24 24 0 1 1 30 62" stroke-linecap="butt"/></g><path fill="{c}" d="M16 22 L44 26 L28 48 Z"/>',
 "handbrake": lambda c: f'<g fill="none" stroke="{c}" stroke-width="6" stroke-linecap="round"><circle cx="50" cy="50" r="15"/><path d="M27 30 A28 28 0 0 0 27 70"/><path d="M73 30 A28 28 0 0 1 73 70"/></g><g fill="{c}"><rect x="47.2" y="41" width="5.6" height="10" rx="2"/><circle cx="50" cy="57" r="3.2"/></g>',
 "nitro": lambda c: f'<path fill="{c}" d="M57 13 L33 45 L48 45 L42 66 L68 33 L52 33 Z"/><g fill="none" stroke="{c}" stroke-width="3.4" stroke-linecap="round" stroke-linejoin="round"><path d="M28 82 V70 L38 82 V70"/><path d="M43 71 Q51 66 51 72 Q51 76 43 82 H52"/><ellipse cx="63" cy="76" rx="4.5" ry="6.5"/></g>',
}

def disc(size, state, accent=None):
    pressed = state == "pressed"
    fill_op = 0.85 if pressed else 0.55
    ring_w = 3.0 if size < 80 else 2.4
    glow = f'<circle cx="50" cy="50" r="48.6" fill="none" stroke="{accent or LIME}" stroke-width="2.2" opacity="0.9"/>' if pressed else ""
    inner_ring = f'<circle cx="50" cy="50" r="41.5" fill="none" stroke="{WHITE}" stroke-width="0.9" opacity="{0.55 if pressed else 0.3}"/>'
    return (f'<circle cx="50" cy="50" r="47" fill="{BASE}" fill-opacity="{fill_op}"/>'
            f'<circle cx="50" cy="50" r="47" fill="none" stroke="{WHITE}" stroke-width="{ring_w}" opacity="{1 if pressed else 0.85}"/>'
            f'{inner_ring}{glow}')

def svg(size, body, title):
    return (f'<svg xmlns="http://www.w3.org/2000/svg" width="{size}" height="{size}" viewBox="0 0 100 100" role="img">'
            f'<title>{title}</title>{body}</svg>\n')

def write(name, size, body, title):
    open(os.path.join(OUT, name + ".svg"), "w", encoding="utf-8").write(svg(size, body, title))

PIECES = [  # name, size px (on a 1200x800 screen), accent for the glyph/glow
 # steer_left / steer_right moved to arrows/ (gen_arrows.py); gas / brake moved to pedals/ (gen_pedals.py).
 ("pause", 52, None), ("camera", 52, None), ("look_back", 52, None),
 ("handbrake", 88, None), ("nitro", 96, None),
]
for name, size, accent in PIECES:
    for state in ("rest", "pressed"):
        icon = (WHITE if state == "pressed" else GREY)
        if accent: icon = accent if state == "rest" else "#E4FFC0"
        write(f"{name}_{state}", size, disc(size, state, accent) + GLYPHS[name](icon), f"{name} {state}")

# nitro extra states: empty (dim, dashed ring) and charging (lime progress arc)
import math
def arc(frac, r=44):
    a = 2 * math.pi * frac; x = 50 + r * math.sin(a); y = 50 - r * math.cos(a)
    big = 1 if frac > 0.5 else 0
    return f'<path d="M50 {50-r} A{r} {r} 0 {big} 1 {x:.2f} {y:.2f}" fill="none" stroke="{LIME}" stroke-width="4" stroke-linecap="round"/>'
empty = (f'<circle cx="50" cy="50" r="47" fill="{BASE}" fill-opacity="0.45"/>'
         f'<circle cx="50" cy="50" r="47" fill="none" stroke="{WHITE}" stroke-width="2.4" stroke-dasharray="6 5" opacity="0.4"/>'
         + f'<g opacity="0.35">{GLYPHS["nitro"]("#8A8F96")}</g>')
write("nitro_empty", 96, empty, "nitro empty")
charging = disc(96, "rest") + f'<g opacity="0.55">{GLYPHS["nitro"](GREY)}</g>' + arc(0.6)
write("nitro_charging", 96, charging, "nitro charging (60%)")

# minimap ring (150 px): ring only, transparent centre, game-style tick marks like the N2O tachometer arc
ticks = "".join(f'<line x1="50" y1="3.6" x2="50" y2="{6.6 if i%3 else 8.4}" stroke="{WHITE}" stroke-width="1" opacity="0.8" transform="rotate({i*10} 50 50)"/>' for i in range(36))
ring = (f'<circle cx="50" cy="50" r="48" fill="none" stroke="{WHITE}" stroke-width="2.4" opacity="0.9"/>'
        f'<circle cx="50" cy="50" r="45.2" fill="none" stroke="{BASE}" stroke-width="2.4" opacity="0.8"/>{ticks}'
        f'<path d="M50 -1 L56 8 L44 8 Z" transform="translate(0 1.6)" fill="{LIME}"/>')
write("minimap_ring", 150, ring, "minimap ring")

# preview sheet (HTML) for quick review in a browser
names = sorted(f[:-4] for f in os.listdir(OUT) if f.endswith(".svg"))
cells = "".join(f'<figure><img src="touch controls/{n}.svg"><figcaption>{n}</figcaption></figure>' for n in names)
open(os.path.join(os.path.dirname(OUT), "preview.html"), "w", encoding="utf-8").write(
 '<!doctype html><meta charset="utf-8"><title>touch buttons</title><style>body{margin:0;padding:24px;background:#242a33;color:#9aa3ad;font:12px sans-serif}'
 'main{display:flex;flex-wrap:wrap;gap:20px;align-items:flex-end}figure{margin:0;text-align:center}img{display:block;margin:0 auto 6px}</style><main>' + cells + '</main>')
print(len(names), "svg files")
