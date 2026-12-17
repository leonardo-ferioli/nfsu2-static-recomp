#!/usr/bin/env python3
"""Writes the inventory of every frontend screen, comparing the console discs against the PC build.

Each platform is given as a label and the folder its bundles were extracted to; the bundles themselves are found by
name, whatever case they are spelled in. The report groups the screens by the bundle they live in (the hubs and menus
in FRONTB, the race overlays in the INGAME* ones) and gives, for each screen, its unpacked size on every platform, so
a screen only the consoles have is plain to see.

    python tools/console_inventory.py out.md ps2="assets console/ps2" xbox="assets console/xbox" pc="data game (pc)"
"""

from __future__ import annotations

import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

from console_frontend import read_bundle  # noqa: E402
from jdlz import JdlzError  # noqa: E402

# The bundles that hold screens, in the order the report shows them, each with what it is for.
BUNDLES = [
    ("FRONTEND/FRONTB.LZC", "Hubs y menus del frontend"),
    ("GLOBAL/GLOBALB.BUN", "Pantallas globales"),
    ("GLOBAL/INGAMECOMMON.BUN", "Comun en carrera (pausa, resultados)"),
    ("GLOBAL/INGAMERACE.BUN", "Carrera de circuito"),
    ("GLOBAL/INGAMEDRAG.BUN", "Drag"),
    ("GLOBAL/INGAMEDRIFT.BUN", "Drift"),
    ("GLOBAL/INGAMEFREEROAM.BUN", "Mundo libre"),
    ("GLOBAL/INGAMEPERFORMANCETUNING.BUN", "Ajuste de rendimiento"),
]


def find(root: str, relative: str) -> str | None:
    """The bundle's real path inside a platform's folder, whatever case it is spelled in."""
    parts = relative.split("/")
    current = root
    for part in parts:
        if not os.path.isdir(current):
            return None
        match = next((e for e in os.listdir(current) if e.upper() == part.upper()), None)
        if match is None:
            return None
        current = os.path.join(current, match)
    return current if os.path.isfile(current) else None


def main(argv: list[str]) -> int:
    if len(argv) < 2 or "=" not in argv[-1]:
        print(__doc__)
        return 2
    out_path = argv[0]
    platforms = [tuple(a.split("=", 1)) for a in argv[1:]]

    lines: list[str] = []
    lines.append("# Inventario de pantallas del frontend")
    lines.append("")
    lines.append("Generado por `tools/console_inventory.py`. Cada tamano es el del paquete FNG ya descomprimido.")
    lines.append("Una celda vacia significa que esa plataforma no trae esa pantalla.")
    lines.append("")
    lines.append("| plataforma | carpeta |")
    lines.append("| --- | --- |")
    for label, root in platforms:
        lines.append(f"| {label} | `{root}` |")
    lines.append("")

    totals = {label: 0 for label, _ in platforms}
    for relative, what in BUNDLES:
        per_platform: dict[str, dict[str, int]] = {}
        unread: dict[str, int] = {}
        for label, root in platforms:
            path = find(root, relative)
            if path is None:
                continue
            with open(path, "rb") as handle:
                data = handle.read()
            try:
                bundle = read_bundle(data, path)
            except JdlzError as exc:
                unread[label] = -1
                print(f"{label} {relative}: no se puede leer ({exc})", file=sys.stderr)
                continue
            per_platform[label] = {s.name: s.unpacked for s in bundle.screens if s.name}
            unread[label] = sum(1 for s in bundle.screens if not s.name)
            totals[label] += len(bundle.screens)
        if not per_platform:
            continue

        names = sorted({n for screens in per_platform.values() for n in screens}, key=str.upper)
        labels = [label for label, _ in platforms if label in per_platform]
        lines.append(f"## {relative} — {what}")
        lines.append("")
        counts = ", ".join(f"{label}: {len(per_platform[label])}" for label in labels)
        extra = ", ".join(f"{label}: {unread[label]} sin leer (HUFF)" for label in labels if unread.get(label, 0) > 0)
        lines.append(f"{len(names)} pantallas distintas — {counts}" + (f" — {extra}" if extra else ""))
        lines.append("")
        lines.append("| pantalla | " + " | ".join(labels) + " |")
        lines.append("| --- | " + " | ".join("---:" for _ in labels) + " |")
        for name in names:
            cells = []
            for label in labels:
                size = per_platform[label].get(name)
                cells.append(f"{size:,}" if size else "")
            only = [label for label in labels if name in per_platform[label]]
            mark = " **(solo consola)**" if only and "pc" not in only and "pc" in labels else ""
            lines.append(f"| `{name}`{mark} | " + " | ".join(cells) + " |")
        lines.append("")

    lines.append("## Total")
    lines.append("")
    lines.append(", ".join(f"{label}: {count} pantallas" for label, count in totals.items()))
    lines.append("")

    with open(out_path, "w", encoding="utf-8") as handle:
        handle.write("\n".join(lines))
    print(f"inventario escrito en {out_path}: " + ", ".join(f"{k} {v}" for k, v in totals.items()))
    return 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv[1:]))
