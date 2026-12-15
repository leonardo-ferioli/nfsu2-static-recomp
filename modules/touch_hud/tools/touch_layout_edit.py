#!/usr/bin/env python3
"""Edits touch_layout.ini (the touch controls, 1200 x 800 reference units) from the command line: the lab's `touch` commands.

A running game with the touch HUD watches the file and shows every change at once (TouchOverlay::watch_layout), so this is how the controls
are moved and resized inside the game. Through modules/touch_hud/tools/hudlab.py:

    python modules/touch_hud/tools/hudlab.py --assets "<touch assets folder>" touch list
    python modules/touch_hud/tools/hudlab.py --assets ... touch gas scale=1.2                    every size times 1.2, about each control's own centre
    python modules/touch_hud/tools/hudlab.py --assets ... touch nitro dx=-10 dy=5                move (reference units; y grows downwards)
    python modules/touch_hud/tools/hudlab.py --assets ... touch gas x=1010 y=630                 put the centre there
    python modules/touch_hud/tools/hudlab.py --assets ... touch gas h=170                        size (the other side keeps the aspect unless given too)
    python modules/touch_hud/tools/hudlab.py --assets ... touch gas,brake,nitro,handbrake around=gas scale=1.1
                                                                               the whole group bigger: sizes and distances from gas's centre
    python modules/touch_hud/tools/hudlab.py --assets ... touch all opacity=0.9

Controls are named by their id ([element ID]); several with commas, or `all`.
"""
import os
import sys

KEY_ORDER = ["image", "x", "y", "w", "h", "pad", "opacity"]


class Layout:
    """touch_layout.ini as written by the editor: comment lines before the first section, then [element ID] sections of key=value lines."""

    def __init__(self, text):
        self.header = []
        self.elements = []            # [(id, {key: value string}, [keys in file order])]
        current = None
        for raw in text.splitlines():
            line = raw.strip()
            if line.startswith("[") and line.endswith("]"):
                name = line[1:-1].strip()
                if not name.startswith("element "):
                    raise ValueError(f"unknown section [{name}]")
                current = (name[len("element "):].strip(), {}, [])
                self.elements.append(current)
            elif current is None:
                self.header.append(raw)
            elif line and not line.startswith(";") and "=" in line:
                key, value = line.split("=", 1)
                key, value = key.strip(), value.split(";", 1)[0].strip()
                if key not in current[1]:
                    current[2].append(key)
                current[1][key] = value

    def find(self, element_id):
        for e in self.elements:
            if e[0] == element_id:
                return e
        raise KeyError(f"no control '{element_id}' (have: {', '.join(e[0] for e in self.elements)})")

    @staticmethod
    def number(values, key, default=0.0):
        try:
            return float(values.get(key, default))
        except ValueError:
            return default

    def centre(self, element):
        v = element[1]
        return self.number(v, "x") + self.number(v, "w") / 2, self.number(v, "y") + self.number(v, "h") / 2

    def text(self):
        out = list(self.header)
        while out and not out[-1].strip():
            out.pop()
        out.append("")
        for element_id, values, keys in self.elements:
            out.append(f"[element {element_id}]")
            ordered = [k for k in KEY_ORDER if k in values] + [k for k in keys if k not in KEY_ORDER]
            for k in ordered:
                out.append(f"{k}={values[k]}")
            out.append("")
        return "\n".join(out)


def fmt(v):
    return f"{v:.2f}"


def describe(layout, element):
    v = element[1]
    cx, cy = layout.centre(element)
    return (f"{element[0]:<16} centre {cx:7.1f} {cy:7.1f}  size {layout.number(v, 'w'):6.1f} x {layout.number(v, 'h'):6.1f}"
            f"  from right/bottom {1200 - cx:6.1f} {800 - cy:6.1f}  opacity {v.get('opacity', '1')}  {v.get('image', '')}")


def apply(layout, words):
    """Runs one `touch ...` command (the words after `touch`) on the layout; returns the lines to print."""
    if not words or words[0] == "list":
        return [describe(layout, e) for e in layout.elements]
    targets = layout.elements if words[0] == "all" else [layout.find(name) for name in words[0].split(",") if name]
    settings = {}
    for word in words[1:]:
        if "=" not in word:
            raise ValueError(f"'{word}': expected key=value (dx dy x y w h scale around opacity)")
        key, value = word.split("=", 1)
        settings[key.strip()] = value.strip()
    unknown = set(settings) - {"dx", "dy", "x", "y", "w", "h", "scale", "around", "opacity"}
    if unknown:
        raise ValueError(f"unknown setting(s): {', '.join(sorted(unknown))}")
    num = {k: float(v) for k, v in settings.items() if k != "around"}
    anchor = layout.centre(layout.find(settings["around"])) if "around" in settings else None
    lines = []
    for element in targets:
        v = element[1]
        cx, cy = layout.centre(element)
        w, h, pad = layout.number(v, "w"), layout.number(v, "h"), layout.number(v, "pad")
        if "scale" in num:
            k = num["scale"]
            w, h, pad = w * k, h * k, pad * k
            if anchor is not None:
                cx, cy = anchor[0] + (cx - anchor[0]) * k, anchor[1] + (cy - anchor[1]) * k
        if "w" in num or "h" in num:
            if "w" in num and "h" in num:
                new_w, new_h = num["w"], num["h"]
            elif "w" in num:
                new_w, new_h = num["w"], (h * num["w"] / w if w else h)
            else:
                new_w, new_h = (w * num["h"] / h if h else w), num["h"]
            pad *= (new_h / h) if h else 1.0
            w, h = new_w, new_h
        cx, cy = num.get("x", cx) + num.get("dx", 0.0), num.get("y", cy) + num.get("dy", 0.0)
        for key, value in (("x", cx - w / 2), ("y", cy - h / 2), ("w", w), ("h", h), ("pad", pad)):
            if key not in v:
                element[2].append(key)
            v[key] = fmt(value)
        if "opacity" in num:
            v["opacity"] = f"{max(0.0, min(1.0, num['opacity'])):g}"
        lines.append(describe(layout, element))
    return lines


def run(assets, words):
    """Applies one command to <assets>/touch_layout.ini and writes it back (atomically). Returns (exit code, lines)."""
    path = os.path.join(assets, "touch_layout.ini")
    try:
        with open(path, "r", encoding="utf-8") as handle:
            layout = Layout(handle.read())
        lines = apply(layout, words)
    except (OSError, ValueError, KeyError) as error:
        return 1, [f"error: {error}"]
    if words and words[0] != "list":
        temporary = path + ".tmp"
        with open(temporary, "w", encoding="utf-8", newline="\n") as handle:
            handle.write(layout.text())
        os.replace(temporary, path)
        lines.append(f"written: {path}")
    return 0, lines


if __name__ == "__main__":
    if len(sys.argv) < 2:
        print(__doc__)
        sys.exit(2)
    code, out = run(sys.argv[1], sys.argv[2:])
    print("\n".join(out))
    sys.exit(code)
