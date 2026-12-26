#!/usr/bin/env python3
"""Writes the console hub's screen catalogue from the discs themselves.

Every screen of every bundle is listed with the platforms that carry it, the size of its package on each, and the part
of the game it belongs to. The module needs that table to know what a profile has to provide, so the table is
generated from the user's own discs rather than typed out: run this again whenever a disc or the PC install changes.

    python tools/gen_console_catalog.py modules/console_hub/console_catalog.inc \\
        ps2="assets console/ps2" xbox="assets console/xbox" pc="data game (pc)"

The categories are decided by the bundle a screen lives in and by its name, in the order the rules below are written.
"""

from __future__ import annotations

import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

from console_frontend import read_bundle  # noqa: E402
from console_inventory import BUNDLES, find  # noqa: E402

# A category per part of the game, so a profile can be filled in by areas instead of screen by screen.
CATEGORIES = [
    "boot",        # legal screens, splashes, intro movies, press start, credits
    "memcard",     # memory card and save handling
    "profile",     # profiles, starting a career
    "hub",         # the crib, the main menu, the garage, the world map
    "selection",   # modes, tracks, cars, anything chosen from a list or a carousel
    "customize",   # body, paint, vinyls, rims, neon, audio, performance parts
    "magazine",    # the magazines and their rewards
    "options",     # settings, controller, audio, display
    "dialog",      # the generic dialogs, help, keyboard, date entry
    "online",      # EA online, Xbox Live, LAN
    "race_hud",    # what is drawn over a race, split screen included, and the pause over it
    "street",      # free roam: the street, its map, its prompts, the shops you drive up to
    "postrace",    # results, standings, rewards, sponsors
    "tuning",      # dyno and performance tuning
    "jukebox",     # EA Trax
    "system",      # status, disc errors, movie and replay playback
    "demo",        # what only the demo build shows
    "debug",       # the developers' own screens
    "other",
]

# Ordered rules: the first whose pattern matches the screen's name decides, except that a bundle can force one first.
BUNDLE_CATEGORY = {
    "GLOBAL/INGAMEFREEROAM.BUN": "street",
    "GLOBAL/INGAMEPERFORMANCETUNING.BUN": "tuning",
}
RULES: list[tuple[str, str]] = [
    (r"^(LS_|MW_LS_|UG_LS_|2P_PressStart|Credits)", "boot"),
    (r"^MC_", "memcard"),
    (r"(ProfileManager|DeleteProfile|StartCareer|CreateUser|SelectPersona|UseExisting)", "profile"),
    (r"^(UI_CareerCrib|UI_Main$|GarageMain|WorldMapMain|UI_CareerWorldMap|UI_CribRewardOptionsMain|UI_Menu_Asset)", "hub"),
    (r"(Jukebox)", "jukebox"),
    (r"^UI_Debug", "debug"),
    (r"^(UI_OL|PC_OL_|UI_PC_LAN)", "online"),
    # Over a race: the one-player HUDs, both halves of the split screen with their per-mode variants, and the pause.
    (r"(^HUD_|^2PHud|^UI_pause$)", "race_hud"),
    # Free roam: the map and minimap while driving, the prompts to engage a race or a shop, the phone, the showcase.
    (r"(^UI_Engage|^UI_ShowCase_|^UI_SMS_|^UI_InGame_WorldMap|MiniMap|FreeRoam|Street|Cruise)", "street"),
    (r"^(UI_PostRace|UI_postrace|MU_PostRaceConfirm|UI_Sponsorship|UI_RewardsSponsor)", "postrace"),
    (r"^(UI_Status_|DiscError|IG_PlayMovie|UI_ReplayControl|UI_Trailers)", "system"),
    (r"^(DEMO_|Demo_)", "demo"),
    (r"^(GenericDialog|HelpDialog|IG_GenericDialog|UI_InGameDialog|UI_VirtualKeyboard|UI_DateEntry|UI_SponsorPopup|PC_ContextHelp)", "dialog"),
    (r"^UI_Magazine", "magazine"),
    # Quick race is a chain of choices, even where a screen of it is called Options.
    (r"^(UI_QR|MU_)", "selection"),
    (r"(Options|UI_Wheel_Options|UI_PC_Customize_Options)", "options"),
    (r"^(UI_Choose|UI_Decal|UI_CustomNeon|UI_ICEMAIN|UI_Rims|UI_Paint|UI_BuyPerformanceParts|UI_GenericParts"
     r"|UI_PerformanceBrandSelect|UI_CustomHUDOverlay|UI_NeonPartsOverlay|UI_IcePartsOverlay|UI_DecalsOverlay)", "customize"),
    (r"(Select|CarLot|Browser)", "selection"),
]


def category_for(bundle: str, name: str) -> str:
    forced = BUNDLE_CATEGORY.get(bundle)
    if forced and not re.match(r"^(GenericDialog|HelpDialog)", name):
        return forced
    for pattern, category in RULES:
        if re.search(pattern, name):
            return category
    return "other"


def main(argv: list[str]) -> int:
    if len(argv) < 2 or "=" not in argv[-1]:
        print(__doc__)
        return 2
    out_path = argv[0]
    platforms = [tuple(a.split("=", 1)) for a in argv[1:]]
    labels = [label for label, _ in platforms]

    # name -> {bundle, category, sizes per platform}
    screens: dict[str, dict] = {}
    for relative, _what in BUNDLES:
        for label, root in platforms:
            path = find(root, relative)
            if path is None:
                continue
            with open(path, "rb") as handle:
                bundle = read_bundle(handle.read(), path)
            for screen in bundle.screens:
                if not screen.name:
                    continue
                stem = screen.name[:-4] if screen.name.lower().endswith(".fng") else screen.name
                entry = screens.setdefault(stem, {"bundle": relative, "sizes": {}})
                entry["sizes"][label] = screen.unpacked
    for stem, entry in screens.items():
        entry["category"] = category_for(entry["bundle"], stem)

    by_category: dict[str, int] = {}
    for entry in screens.values():
        by_category[entry["category"]] = by_category.get(entry["category"], 0) + 1

    lines: list[str] = []
    lines.append("// Generated by tools/gen_console_catalog.py from the user's own discs and PC install. Do not edit by hand.")
    lines.append("// One row per frontend screen: its name, the bundle it lives in, what part of the game it belongs to and")
    lines.append("// the size of its package on each platform (0 = that platform does not have the screen).")
    lines.append(f"// Platforms, in the order of the sizes: {', '.join(labels)}.")
    lines.append("")
    lines.append("// clang-format off")
    lines.append("CONSOLE_CATALOG_BEGIN")
    for stem in sorted(screens, key=str.upper):
        entry = screens[stem]
        sizes = ", ".join(str(entry["sizes"].get(label, 0)) for label in labels)
        lines.append(f'CONSOLE_SCREEN("{stem}", "{entry["bundle"]}", {entry["category"]}, {sizes})')
    lines.append("CONSOLE_CATALOG_END")
    lines.append("// clang-format on")
    lines.append("")

    os.makedirs(os.path.dirname(out_path) or ".", exist_ok=True)
    with open(out_path, "w", encoding="utf-8") as handle:
        handle.write("\n".join(lines))

    print(f"{len(screens)} pantallas escritas en {out_path}")
    for category in CATEGORIES:
        if by_category.get(category):
            print(f"  {category:<10} {by_category[category]}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv[1:]))
