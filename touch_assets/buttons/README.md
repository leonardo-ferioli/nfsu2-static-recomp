# Remaining touch buttons

Shift up, shift down, handbrake, nitro, pause / resume, and the long-press camera ring. Flat and static: swap the image on touch down and touch up. No animation.

They use the same badge as the steering arrows (`../arrows`), drawn after the game's own arrow badge (measured on the 32 x 32 `U2_MENU_ARROW`): a white disc at 20% opacity, a solid white ring of about 7% of the diameter, and a flat symbol. The pressed state follows the game's "selected" idiom (`U2_GRAB_ARROW`): a near-solid white disc with the symbol cut out in dark. The shift symbols are solid triangles, as in the game's `SHIFTUP` and `SHIFTDOWN` icons. Everything is redrawn from scratch; no game pixels are used, and no font is needed (all symbols are paths).

## Buttons

| Files | Size (1200 x 800 screen) | States |
|---|---|---|
| `shift_up_*`, `shift_down_*` | 80 x 80 px | `rest`, `pressed` |
| `handbrake_*` | 80 x 80 px | `rest`, `pressed` |
| `nitro_*` | 80 x 80 px | `rest`, `pressed`, `empty` (no nitro left: the rest look at 38% opacity, ignores touches) |
| `pause_*` | 64 x 64 px | `rest`, `pressed` |
| `resume_*` | 64 x 64 px | `rest`, `pressed` (the pause button shows this while the game is paused) |

Each exists as `.svg` (1x) and `.png` (4x, transparent, no padding).

## Behaviour these were designed for

- **No reverse button.** The normal brake pedal reverses by itself: with the car stopped and the brake held (no throttle) for 0.35 s it engages reverse (up to about 35 km/h, gear shown as `R`, white reverse lights). Throttle brings it back to forward.
- **Shift up / down** exist only with the manual gearbox and are hidden with the automatic one. Suggested spot: side by side above the throttle pedal.
- **Handbrake** is held. While moving it brakes harder than the pedal, lights the rear lamps and lets the rear slide. It does nothing at a standstill. Suggested spot: left of the brake pedal.
- **Nitro** is held. The indicator's nitro bar drains while it burns (about 5 s for a full tank) and refills slowly when released. When it hits zero the button goes to `empty` until a small charge returns. Suggested spot: above the brake pedal.
- **Pause** sits at the top right, away from the thumbs. Tapping it stops the game and dims the screen; the same button then shows `resume`, and another tap resumes.
- **No look-back button.** Looking back and orbiting the camera is a gesture on the screen: press and hold on the car or the middle of the screen. The ring forms under the finger and fills in 3 s; once full the camera orbits by itself (about 50 degrees per second) while you keep pressing. On release the camera returns behind the car, except when the car is stopped, where it stays put until the car moves. Moving the finger more than about 26 px before the ring fills cancels it. With the car stopped, dragging horizontally rotates the camera by hand (0.4 degrees per pixel).

## Long-press camera ring (96 x 96 px, three layers)

| File | Layer |
|---|---|
| `hold_ring_track.svg/.png` | Disc at 12% and a dim ring (28%): shown as soon as the finger lands |
| `hold_ring_arc.svg/.png` | The finished white progress ring. Reveal it clockwise from 12 o'clock over 3 s (sweep or clip) |
| `hold_ring_knob.svg/.png` | The knob at 12 o'clock. Show it once the ring is full and rotate it about the centre to the camera's yaw |

Centre the ring on the touch point (kept 60 px inside the screen edges). Draw track, then arc, then knob.

## Regenerate

`python gen_buttons.py` (in the parent folder) writes the SVGs. `python render_png.py buttons` renders each one to a 4x transparent PNG with headless Edge or Chrome.
