# Speed and nitro indicator

Speed, gear, rpm and nitro indicator for the touch HUD, in three cases. The outline is traced from a NFS Mobile capture; the look (translucent black, light-grey text with a thin dark edge, orange gear, coral red zone, upright unit label) was measured on a race frame of the ported game (`captures/menu/frame_001400.bmp`, 1280x720).

| File | Case |
|---|---|
| `hud_indicator_race.svg/.png` | the car has nitro equipped, not in use: 4th gear, 126 km/h, rpm 58%, nitro 70% |
| `hud_indicator_nitro.svg/.png` | nitro equipped and in use: 5th gear, 168 km/h, rpm in the red zone, nitro 50% |
| `hud_indicator_no_nitro.svg/.png` | the car has no nitro equipped: no bar, no label, bigger centred speed |
| `hud_indicator_demo.html` | the working reference (open in a browser): pedals, nitro button, N and R gears, and an "equipped nitro" switch |

- SVGs are drawn at 420 x 100 logical px; PNGs are 4x (1680 x 400) with a transparent background.
- Earlier versions (matte slabs, the rpm line also lighting the lower feet) are in git history (`a17fc19`, `48e489d`).

## Which case to draw

Chosen from the car's configuration in the game:

- Nitro equipped: draw the nitro bar and the `N2O` label, and show the nitro button. If the nitro runs out the bar is empty and dimmed (border and ticks at about 30%) and the button is dimmed until it recharges. While in use the bar is lighter and the label turns turquoise.
- No nitro equipped: draw none of those three. The speed number grows from 29 to 40, the gear from 17 to 23 and the unit from 9 to 11, and they move down to the middle of the shape (baseline 73) so they do not touch the top notch. The outline and the rpm line are exactly the same.

## Layout

- The rpm indicator runs from vertex to vertex: it lights from the left vertex, up the side, across the top and down the right side up to the right vertex. The two lower feet are plain outline and never light up. The last 18% is the red zone, always visible in coral. A triangle slides along the line and turns red in the red zone.
- One row under the top line, in the capture's order: nitro label, gear, speed, unit. Under it the nitro bar crosses the shape and is shorter than the outline.
- N is shown when stopped without throttle and R when stopped and braking.

## Colours (measured on the race frame unless noted)

| Use | Colour |
|---|---|
| text and speed | `#BDBDBD` |
| tick marks, scale, marker | `#F0F0ED` |
| gear | `#FD8040` |
| red zone | `#D24A40` (estimated: the sample was blended with the background) |
| nitro | `#4FD3C4` (estimated: no nitro in use in the frame) |

Text has a 0.9 px dark edge (`#000` at 55%), as in the game.

## Type

The game draws numbers in Conduit ITC Medium Italic (38 bold for big numbers, 14 and 21 for small text), units and values in a plain upright sans, and the gear from an LCD set with only 0 to 9, N and R. Conduit is commercial, so this uses the closest free fonts: Barlow Semi Condensed Italic (numbers, label), Chakra Petch Italic (gear) and Arial (unit). The SVG files load the Google fonts with `@import`; as an `<img>` they do not load, so use the PNG, or convert the text to paths before shipping.

## Logic (in the demo)

Rpm drives the dash pattern along the vertex-to-vertex path; the marker is placed with `getPointAtLength`; the nitro bar width follows the nitro charge; gears shift at 45, 85, 125, 170, 215 and 265 km/h and the rpm drops on a shift. The `hud()` function takes `(speed, gear, rpm, nitro, active, equipped)`.
