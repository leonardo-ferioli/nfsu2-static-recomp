# Steering arrows (left / right): flat, static, two states, drawn after the game's own HUD/menu arrow badges.
# Measured on the original 32x32 badge (U2_MENU_ARROW): white disc at 20% opacity, solid white ring ~7% of the
# diameter, a thin white arrow (shaft + open chevron head), no shadow, no gradient. The game's "selected" idiom
# (U2_GRAB_ARROW) is a solid white disc with the symbol cut out in dark; that is the pressed state here.
# The art is redrawn from scratch; no game pixels are used.
import os, sys
OUT = sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(os.path.abspath(__file__)), "arrows")
os.makedirs(OUT, exist_ok=True)
SIZE = 116   # logical button size on a 1200x800 screen

def svg(d, pressed, scale=1):
    name = "left" if d < 0 else "right"
    flip = "" if d > 0 else ' transform="translate(100 0) scale(-1 1)"'
    disc = 0.96 if pressed else 0.20
    ink = "#20252c" if pressed else "#ffffff"
    return (f'<svg xmlns="http://www.w3.org/2000/svg" width="{SIZE*scale}" height="{SIZE*scale}" viewBox="0 0 100 100" role="img">'
            f'<title>steer {name} {"pressed" if pressed else "rest"}</title>'
            f'<circle cx="50" cy="50" r="48.4" fill="#fff" fill-opacity="{disc}"/>'
            f'<circle cx="50" cy="50" r="44.95" fill="none" stroke="#fff" stroke-width="6.9"/>'
            f'<g{flip} fill="none" stroke="{ink}" stroke-width="7.4" stroke-linejoin="miter" stroke-miterlimit="4">'
            f'<path d="M19 50 H64"/><path d="M41 26 L67.5 50 L41 74"/></g></svg>\n')

if __name__ == "__main__":
    for d, n in ((-1, "left"), (1, "right")):
        for pr in (False, True):
            open(os.path.join(OUT, f"steer_{n}_{'pressed' if pr else 'rest'}.svg"), "w", encoding="utf-8").write(svg(d, pr))
    print(sorted(os.listdir(OUT)))
