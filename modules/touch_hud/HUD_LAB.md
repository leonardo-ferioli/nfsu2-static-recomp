# HUD lab (`--hud-lab`)

Edit the game's race HUD live, with the game open, and keep the result as a named layout. Branch `hud-lab`; 64-bit PC launcher only.

The lab starts from **the game's own HUD** (layout `original`): every piece of the HUD can be moved, scaled or hidden by a command, and the result saved
as an `.ini`. The idea is to build the touch HUD from a copy of the original: move the pieces where they belong on a touch screen, save, and hand the
numbers to the touch HUD code (`touch_hud_layout.hpp`, owned by the touch-screen session).

**The lab edits the touch HUD only.** Its changes are applied while the HUD is touch (`hud_mode.hpp`: no keyboard or gamepad connected, or
`--hud touch`); while the HUD is classic the game draws its own HUD unchanged. On a PC start the game with `--hud-lab --hud touch` to see them.

## How it works

* The game turns interface coordinates (480 tall, as wide as the aspect ratio says) into screen positions in two routines, both hooked by
  `mods_anchor.cpp`. Objects that touch each other are one *group* (a speedometer, the minimap, the nitro bar...). With `--hud-lab` every group gets a
  4-hex-digit **key** (a hash of where the game puts its first object) and the lab can add a translation / scale / hide on top of the widescreen layer's
  own placement (`mods_hud_lab_hook.hpp` is the only seam; with the lab off nothing changes).
* Commands are text lines; `modules/touch_hud/tools/hudlab.py` hands them to the running game through files in the lab folder (`cmd.txt` in, `reply.txt` out) and prints
  the answer. The game looks about 10 times a second.
* `snap` writes a PNG of the next presented frame with every group outlined and labelled with its key.

## Use

```powershell
nfsu2_launcher64.exe --hud-lab                      # folder hud_lab next to the working directory; --hud-lab-dir X / --hud-lab-layout NAME
python modules/touch_hud/tools/hudlab.py list                         # the groups seen in the last frames: key, box, override
python modules/touch_hud/tools/hudlab.py snap                         # hud_lab/snap_1.png with the outlines
python modules/touch_hud/tools/hudlab.py "name 3fa2 speedometer" "set speedometer dx=-60 dy=30 scale=0.8"
python modules/touch_hud/tools/hudlab.py "to speedometer 700 400"     # centre of the group at (700, 400) of the original 480-tall space
python modules/touch_hud/tools/hudlab.py save touch_v1                # hud_lab/touch_v1.ini (also: layouts, load NAME, copy A B, reset KEY|all, status)
```

Groups only exist while they are on screen: start a race (or any screen that draws the HUD), then `list`.

A group with no change of its own whose first object sits inside a changed group moves with that group (same move, scale and centre; the
smallest such group wins). This keeps together the parts of an instrument whose key is not stable, such as the nitro arc around the speedometer.

Units are the interface's virtual units. `dx`/`dy` add to wherever the widescreen layer puts the group (`FEScale`, corner anchoring); `scale` is about the
group's centre; `hide=1` collapses it. Layout files are plain text and safe to edit by hand.

## Portrait

With `--portrait` the launcher uses `<layout>_portrait.ini` when it is there (`tactil_v1_portrait.ini`), and `touch_layout_portrait.ini` /
`touch_layout_drag_portrait.ini` for the controls. Two keys exist for these files:

* `anchor=top|middle|bottom` in a HUD group: the edge of the upright screen the group keeps its distance from (by default, its own third). It does nothing in landscape.
* `[screen]` with `width` and `height` in a controls file: its reference screen (1200 x 800 without it; the portrait files use 1200 x 2133).

The browser editor and the command-line `touch` commands only know the landscape files; edit the portrait ones by hand (the running game reloads them).

## The touch controls

The touch HUD's controls are read from `touch_layout.ini` in the touch assets folder (`--touch-assets`). The running game watches that file and
the images it names (about twice a second): a change shows at once, no restart. `modules/touch_hud/tools/hudlab.py` edits the file:

    python modules/touch_hud/tools/hudlab.py --assets "<touch assets>" touch list
    python modules/touch_hud/tools/hudlab.py --assets ... touch gas scale=1.2                                every size times 1.2, about the control's centre
    python modules/touch_hud/tools/hudlab.py --assets ... touch nitro dx=-10 dy=5                            move (1200 x 800 reference units)
    python modules/touch_hud/tools/hudlab.py --assets ... touch gas h=170                                    size, keeping the aspect
    python modules/touch_hud/tools/hudlab.py --assets ... touch gas,brake,nitro,handbrake around=gas scale=1.1   the group bigger, distances from gas too

(`NFSU2_TOUCH_ASSETS` can stand for `--assets`.) The art (`modules/touch_hud/tools/gen_touch_hud_art.py`, `--res 3` by default) is drawn three times larger than
its use, so a control made bigger in the game stays sharp; regenerating it while the game runs reloads the textures.

## What is verified

* `hud_lab_tests` (host, no window): keys, layout files, every command, outlines, PNG writer, fit into a letterboxed frame.
* Everything that touches the running game (hook, capture, polling) is compiled but must be checked by running the game.

## Not done yet

* The touch controls are drawn but do not respond to touches yet.
* Group keys come from the first object of a group; HUD pieces that appear in a different draw order, or that animate across a 2-unit boundary, may get a
  new key (`list` shows it). A resolution with another aspect ratio re-anchors the widescreen layer, so layouts are made per aspect ratio.
