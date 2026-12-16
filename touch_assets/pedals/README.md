# Touch pedals (gas and brake)

Final art for the two race pedals, in the sober style of the original game's HUD: rubber pads on an angular translucent plate, thin ring, no glow and no particles. Drawn from scratch; only the palette (near-white, greys, black, lime) comes from the game's menus.

| File | Button size (1200x800 screen) | State |
|---|---|---|
| `gas_pedal_rest.svg/.png` | 96 x 180 px | rest |
| `gas_pedal_pressed.svg/.png` | 96 x 180 px | pressed (full) |
| `brake_pedal_rest.svg/.png` | 112 x 104 px | rest |
| `brake_pedal_pressed.svg/.png` | 112 x 104 px | pressed (full) |

- The SVGs are drawn at 1x. The PNGs are 4x with a transparent background.
- Each file has 6 logical px (24 px in the PNG) of transparent padding on every side. The button is the plate in the middle: offset by that padding when placing it.
- `../pedals_and_arrows_demo.html` is the interactive reference (open it in any browser): hold a pedal or an arrow, with a 4x slow-motion switch.

## Differences between the two pedals

| | Gas | Brake |
|---|---|---|
| Shape | narrow and tall, angled plate | wide and almost square, symmetric corners |
| Surface | 9 long slots, light rubber | 4 x 3 round studs, dark rubber |
| Hinge | bottom (top of the pad moves away) | top, hanging (bottom of the pad moves away) |
| Tilt at full press | 22 degrees, pushed back 10 px | 16 degrees, pushed back 8 px |
| Pressed ring | lime `#C0F080` | white |

## Animation (as in the demo)

- The plate never moves. Only the pad moves, as a rigid piece (no stretching or squashing), about its hinge line: it tilts and sinks back. Perspective 1100 px, origin 50% / 40%.
- Press depth `p` goes 0 to 1 with a spring. Pressing: stiffness 800, damping 56, so it enters fast without bounce. Releasing: stiffness 230, damping 18, a small bounce.
- Tilt = `deg * p`, push = `push * p`. A dark well opens behind the pad (0 to 70% black), the pad darkens up to 20%, the plate fill goes from 55% to 80% opacity, and the ring changes colour and grows from 2 to 2.5 px.
- Progressive pressure: the target depth is 0.5 + 0.5 x (position of the finger along the pad, 1 at the end far from the hinge).
- Haptics: 10 ms on touch down, where the device allows it.
- With the system's reduce-motion setting on, skip the spring and switch between rest and pressed.

Regenerate the SVGs with `python gen_pedals.py` (in the parent folder). PNGs were rendered from the SVGs with headless Edge.
