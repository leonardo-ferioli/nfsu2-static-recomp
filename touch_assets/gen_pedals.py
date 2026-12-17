# Final touch pedals (gas + brake): rigid rubber pads on a fixed angular plate, drawn after the sober HUD of the original game.
# Rest = flat. Pressed = the pad tilted about its hinge and pushed back, projected with the same maths as the CSS demo
# (gas: hinge at the bottom, 22 deg, pushed 10 px; brake: hinge at the top, -16 deg, pushed 8 px; perspective 1100 px, origin 50% 40%).
# No glow, no particles. Original art, drawn from scratch; only the palette comes from the game's menus.
import math, os
HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "pedals"); os.makedirs(OUT, exist_ok=True)
LIME, WHITE, G, GD, GDD, CUT, BASE = "#C0F080", "#F0F0F0", "#C9CDD2", "#8A8F96", "#5f656d", "#1d2229", "#0A0C10"
PAD = 6      # transparent padding (logical px) on every side of the exported canvas
PERSP, ORG_Y = 1100.0, 0.40

CFG = {
 "gas":   dict(W=96,  H=180, m=5, depth=8,  face=G,        acc=LIME,    ca=4, cb=12, pa=3, pb=9, hinge="bottom", deg=22,  push=10),
 "brake": dict(W=112, H=104, m=5, depth=12, face="#7d848d", acc="#FFFFFF", ca=9, cb=9,  pa=6, pb=6, hinge="top",    deg=-16, push=8),
}

def cham_pts(x, y, w, h, a, b):
    return [(x+a, y), (x+w-b, y), (x+w, y+b), (x+w, y+h-a), (x+w-a, y+h), (x+b, y+h), (x, y+h-b), (x, y+a)]

def path(pts):
    return "M" + " L".join(f"{x:.2f} {y:.2f}" for x, y in pts) + " Z"

def make_proj(c, pressed):
    W, H, m = c["W"], c["H"], c["m"]
    th = math.radians(c["deg"] if pressed else 0.0)
    push = c["push"] if pressed else 0.0
    pivy = (H - m) if c["hinge"] == "bottom" else m
    ox, oy = W / 2, H * ORG_Y
    def proj(x, y, z=0.0):
        dy = y - pivy
        y2 = pivy + dy * math.cos(th) - z * math.sin(th)
        z2 = dy * math.sin(th) + z * math.cos(th) - push
        s = PERSP / (PERSP - z2)
        return (ox + (x - ox) * s, oy + (y2 - oy) * s)
    return proj

def circle_pts(cx, cy, r, n=28, proj=None):
    return [proj(cx + r * math.cos(2*math.pi*i/n), cy + r * math.sin(2*math.pi*i/n)) for i in range(n)]

def build(kind, pressed):
    c = CFG[kind]; W, H, m = c["W"], c["H"], c["m"]; gas = kind == "gas"; acc = c["acc"]
    proj = make_proj(c, pressed)
    plate = cham_pts(1, 1, W-2, H-2, c["ca"], c["cb"])
    pad = cham_pts(m, m, W-2*m, H-2*m, c["pa"], c["pb"])
    well = cham_pts(m-2, m-2, W-2*m+4, H-2*m+4, c["pa"]+1, c["pb"]+1)
    pc = 1.0 if pressed else 0.0
    padp = [proj(x, y) for x, y in pad]
    o = [f'<defs><clipPath id="padclip"><path d="{path(padp)}"/></clipPath></defs>']
    # fixed plate: fill, depth well, ring
    o.append(f'<path d="{path(plate)}" fill="{BASE}" fill-opacity="{0.55 + 0.25*pc:.2f}"/>')
    if pressed:
        o.append(f'<path d="{path(well)}" fill="#000" opacity="0.7"/>')
    o.append(f'<path d="{path(plate)}" fill="none" stroke="{acc if pressed else WHITE}" stroke-width="{2.5 if pressed else 2}" opacity="{1 if pressed else 0.85}"/>')
    # extrusion layers (back to front), then the face
    for i in range(c["depth"], 0, -1):
        col = GDD if i > c["depth"] - 2 else (GD if gas else "#575d65")
        o.append(f'<path d="{path([proj(x, y, -i*0.9) for x, y in pad])}" fill="{col}"/>')
    o.append(f'<path d="{path(padp)}" fill="{c["face"]}"/>')
    o.append('<g clip-path="url(#padclip)">')
    sy = H * (0.62 if gas else 0.66)
    shade = [proj(0, sy), proj(W, sy), proj(W, H), proj(0, H)]
    o.append(f'<path d="{path(shade)}" fill="{GD if gas else "#000"}" opacity="{0.3 if gas else 0.22}"/>')
    if gas:
        n = 9; px = m + 9; pw = W - 2*m - 18; top = m + 14; bot = H - m - 12; gap = (bot - top) / n
        for i in range(n):
            y = top + i*gap; h = gap*0.52
            o.append(f'<path d="{path([proj(px, y), proj(px+pw, y), proj(px+pw, y+h), proj(px, y+h)])}" fill="{CUT}"/>')
            o.append(f'<path d="{path([proj(px+1, y+h+0.4), proj(px+pw-1, y+h+0.4), proj(px+pw-1, y+h+1.5), proj(px+1, y+h+1.5)])}" fill="#fff" opacity="0.5"/>')
    else:
        cols, rows = 4, 3; ix = m + 10; iy = m + 14; iw = W - 2*m - 20; ih = H - 2*m - 26
        for j in range(rows):
            for i in range(cols):
                cx = ix + (i+0.5)*iw/cols; cy = iy + (j+0.5)*ih/rows
                o.append(f'<path d="{path(circle_pts(cx, cy, 6.2, proj=proj))}" fill="#2d333b"/>')
                o.append(f'<path d="{path(circle_pts(cx, cy-0.6, 5.0, proj=proj))}" fill="#eef1f4"/>')
                o.append(f'<path d="{path(circle_pts(cx-1.4, cy-2.0, 1.6, n=16, proj=proj))}" fill="#fff" opacity="0.9"/>')
    if pressed:
        o.append(f'<path d="{path(padp)}" fill="#000" opacity="0.2"/>')
    o.append('</g>')
    a, b = proj(m+7, m+1.8), proj(W-m-10, m+1.8)
    o.append(f'<path d="M{a[0]:.2f} {a[1]:.2f} L{b[0]:.2f} {b[1]:.2f}" stroke="#fff" stroke-width="1.8" stroke-linecap="round" opacity="{1 if gas else 0.7}"/>')
    cw, ch = W + 2*PAD, H + 2*PAD
    state = "pressed" if pressed else "rest"
    return (f'<svg xmlns="http://www.w3.org/2000/svg" width="{cw}" height="{ch}" viewBox="{-PAD} {-PAD} {cw} {ch}" role="img">'
            f'<title>{kind} pedal {state}</title>' + "".join(o) + '</svg>\n')

for kind in CFG:
    for pressed in (False, True):
        name = f"{kind}_pedal_{'pressed' if pressed else 'rest'}"
        open(os.path.join(OUT, name + ".svg"), "w", encoding="utf-8").write(build(kind, pressed))
print(sorted(f for f in os.listdir(OUT) if f.endswith(".svg")))
