# Steering arrows (left and right)

Flat, static buttons with two states. No animation: swap the image on touch down and touch up.

Redrawn from scratch after the game's own arrow badge (`U2_MENU_ARROW`, 32 x 32 px, measured): a white disc at 20% opacity, a solid white ring of about 7% of the diameter, and a thin white arrow with an open head. The pressed state follows the game's "selected" idiom (`U2_GRAB_ARROW`): a solid white disc with the symbol in dark. No game pixels are used.

| File | Button size (1200x800 screen) | State |
|---|---|---|
| `steer_left_rest.svg/.png` | 116 x 116 px | rest |
| `steer_left_pressed.svg/.png` | 116 x 116 px | pressed |
| `steer_right_rest.svg/.png` | 116 x 116 px | rest |
| `steer_right_pressed.svg/.png` | 116 x 116 px | pressed |

- The SVGs are drawn at 1x, the PNGs at 4x with a transparent background. There is no padding: the button fills the file.
- The left arrow is the exact mirror of the right one.
- `../pedals_and_arrows_demo.html` shows both buttons working: hold one, or both, in any browser.

Regenerate the SVGs with `python gen_arrows.py` (in the parent folder). PNGs were rendered from the SVGs with headless Edge.
