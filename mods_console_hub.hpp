#pragma once
// The console hub module's seams in the game's code (tools/mods/console_hub.py, mods/console_hub_spec.json): the places where the PC build
// picks something the console builds pick differently (modules/console_hub/DETAILS.md). The hooks here only read and write the game's
// state; what the console would pick is the module's answer, so this file knows nothing of profiles or consoles.
#include <cstdint>
#include <string>

namespace nfsu2raw {
// What to put in the console's loading screen when it comes up (the console code's FUN_000c2570 / FUN_000dc8b0 / FUN_000c2490).
struct LoadingScreenFill {
    uint32_t image_object = 0, image_texture = 0;   // set that object's texture and show it; texture 0 leaves it alone
    uint32_t hide[4] = {};                          // objects to hide
    struct Text {
        uint32_t object = 0;                        // a text object of the screen
        uint32_t key = 0;                           // the language key to show in it; 0 hides it
    } texts[16];
    int text_count = 0;
};

// The module's answers, each asked every time on the game's thread, so they can follow a profile or a pad switched while the game runs.
// A null one leaves its seam alone.
struct ConsoleHubAnswers {
    // The street HUD's engage widget, in state 3: the PC sets its icon to ENGAGE_PHONE_ICON where the consoles show a d-pad. The texture
    // hash to show instead, or 0 to keep the PC's.
    uint32_t (*engage_dpad)() = nullptr;
    // The icon of a $event$ token of the texts ("JOY_EVENT_FENG_SELECT"), with the game's language id: the console's, or 0 to keep the
    // PC's (which draws none: every icon of the PC's input records is 0).
    uint32_t (*help_glyph)(const char* event, int language) = nullptr;
    // The console's loading screen in place of the PC's PC_Loading.fng: its package (which the PC build carries and loads, but never shows)
    // and what to put in it, asked each time it comes up with the game's language id. Both or neither.
    const char* loading_screen = nullptr;
    bool (*fill_loading_screen)(int language, LoadingScreenFill& out) = nullptr;
    // The hub's own bundle (its path on the host), loaded right after GLOBALA.BUN into memory of the module's own and handed to the game's
    // chunk loader, so what it holds (the tagged controller loading screen, its textures, the pad drawings) is there from the boot's load on
    // and stays, without taking from the game's pools. Null for none.
    const char* extra_bundle = nullptr;
    // Keep the PC's own help bar (UI_PC_Help_Bar.fng, mouse buttons) closed, so the console's bar the screens carry shows.
    bool hide_pc_help_bar = false;
};
// Returns a description for the log. Called before the entry point runs.
std::string install_console_hub_details(const ConsoleHubAnswers&);
}
