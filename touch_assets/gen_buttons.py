# Remaining touch buttons: shift up / shift down, handbrake, nitro, pause / resume, and the three layers of
# the long-press camera ring. Same badge language as gen_arrows.py (measured on the original menu arrow):
# white disc at 20% opacity, solid white ring ~7% of the diameter, flat symbol, no shadow, no gradient.
# Pressed state = the game's "selected" idiom: near-solid white disc with the symbol cut out in dark.
# The art is redrawn from scratch; no game pixels are used. Symbols are plain paths (no font needed).
import os, sys
OUT = sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(os.path.abspath(__file__)), "buttons")
os.makedirs(OUT, exist_ok=True)
DARK = "#20252c"

# symbol -> SVG fragment drawn in a 100x100 box, `ink` is the symbol colour
SYM = {
    # solid triangles, as the original SHIFTUP / SHIFTDOWN icons (roughly as tall as wide)
    "shift_up":   lambda i: f'<path d="M50 29 L72 67 H28 Z" fill="{i}"/>',
    "shift_down": lambda i: f'<path d="M28 33 H72 L50 71 Z" fill="{i}"/>',
    # the standard parking-brake sign: a P in a ring, between two brackets
    "handbrake":  lambda i: (f'<g fill="none" stroke="{i}" stroke-width="4.6" stroke-linejoin="miter">'
                             f'<circle cx="50" cy="50" r="16.5"/>'
                             f'<path d="M45.6 59.5 V40.5 H51.6 A5.2 5.2 0 0 1 51.6 50.9 H45.6" stroke-width="4.2"/>'
                             f'<path d="M32.6 29.3 A27 27 0 0 0 32.6 70.7"/><path d="M67.4 29.3 A27 27 0 0 1 67.4 70.7"/></g>'),
    # solid bolt with sharp corners, like the shift triangles
    "nitro":      lambda i: f'<path d="M57.5 23 L31 55 H46.5 L41 78 L69 44.5 H53 Z" fill="{i}" stroke="{i}" stroke-width="1.2" stroke-linejoin="miter"/>',
    # two thin bars
    "pause":      lambda i: f'<path d="M37 28 H45 V72 H37 Z M55 28 H63 V72 H55 Z" fill="{i}"/>',
    # shown instead of pause while the game is paused
    "resume":     lambda i: f'<path d="M38 28 L72.5 50 L38 72 Z" fill="{i}"/>',
}

# (file prefix, logical size in px on a 1200x800 screen, states)
BUTTONS = [
    ("shift_up",   80, ("rest", "pressed")),
    ("shift_down", 80, ("rest", "pressed")),
    ("handbrake",  80, ("rest", "pressed")),
    ("nitro",      80, ("rest", "pressed", "empty")),   # empty = no nitro left: rest look at 38% opacity
    ("pause",      64, ("rest", "pressed")),
    ("resume",     64, ("rest", "pressed")),
]

def badge(name, size, state, scale=1):
    pressed = state == "pressed"
    disc = 0.96 if pressed else 0.20
    ink = DARK if pressed else "#ffffff"
    op = ' opacity="0.38"' if state == "empty" else ""
    s = size * scale
    return (f'<svg xmlns="http://www.w3.org/2000/svg" width="{s}" height="{s}" viewBox="0 0 100 100" role="img">'
            f'<title>{name} {state}</title><g{op}>'
            f'<circle cx="50" cy="50" r="48.4" fill="#fff" fill-opacity="{disc}"/>'
            f'<circle cx="50" cy="50" r="44.95" fill="none" stroke="#fff" stroke-width="6.9"/>'
            f'{SYM[name](ink)}</g></svg>\n')

# Long-press camera ring, 96x96 px, three layers drawn in this order at runtime. The ring appears where the
# finger lands; the arc layer is revealed clockwise from the top over 3 s (as a sweep or a clip), then the knob
# layer is rotated about the centre (48,48) to show where the camera is looking while it orbits.
RING = 96
def ring(layer, scale=1):
    s = RING * scale
    head = f'<svg xmlns="http://www.w3.org/2000/svg" width="{s}" height="{s}" viewBox="0 0 96 96" role="img"><title>hold ring {layer}</title>'
    if layer == "track":      # disc + dim ring
        body = ('<circle cx="48" cy="48" r="40" fill="#fff" fill-opacity="0.12"/>'
                '<circle cx="48" cy="48" r="40" fill="none" stroke="#fff" stroke-opacity="0.28" stroke-width="5"/>')
    elif layer == "arc":      # the completed progress ring (full circle, starts at 12 o'clock)
        body = ('<circle cx="48" cy="48" r="40" fill="none" stroke="#fff" stroke-opacity="0.95" stroke-width="5"/>')
    else:                     # knob, at 12 o'clock
        body = ('<circle cx="48" cy="8" r="8" fill="#F0F0ED"/>'
                '<circle cx="48" cy="8" r="8" fill="none" stroke="#000" stroke-opacity="0.35" stroke-width="1"/>')
    return head + body + '</svg>\n'

if __name__ == "__main__":
    for name, size, states in BUTTONS:
        for st in states:
            open(os.path.join(OUT, f"{name}_{st}.svg"), "w", encoding="utf-8").write(badge(name, size, st))
    for layer in ("track", "arc", "knob"):
        open(os.path.join(OUT, f"hold_ring_{layer}.svg"), "w", encoding="utf-8").write(ring(layer))
    print(len(os.listdir(OUT)), "files")
