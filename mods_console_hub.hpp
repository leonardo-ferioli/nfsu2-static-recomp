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

// The PC game's driving actions, as its own table of controls names and numbers them (read from the game while it runs).
struct GameAction { const char* name = nullptr; uint32_t number = 0; };
// What a pad's buttons do while driving, in those numbers (0: nothing), in the Xbox pad's order: A B X Y LB RB Back Start L3 R3; the d-pad down up
// left right.
struct PadControls { uint32_t buttons[10] = {}, dpad[4] = {}, left_trigger = 0, right_trigger = 0; };

// The module's answers, each asked every time on the game's thread, so they can follow a profile or a pad switched while the game runs.
// A null one leaves its seam alone.
struct ConsoleHubAnswers {
    // The street HUD's engage widget, in state 3: the PC sets its icon to ENGAGE_PHONE_ICON where the consoles show a d-pad. The texture
    // hash to show instead, or 0 to keep the PC's.
    uint32_t (*engage_dpad)() = nullptr;
    // The icon of a $event$ token of the texts ("JOY_EVENT_FENG_SELECT"), with the game's language id: the console's, or 0 to keep the
    // PC's (which draws none: every icon of the PC's input records is 0).
    uint32_t (*help_glyph)(const char* event, int language) = nullptr;
    // The front end in force now, asked every time: 0 the game's own (the PC's), or the number of a console's set (below). Null: the
    // set of the first bundle, for good. Everything a console changes follows it while the game runs: the screens the front end opens
    // from then on, the loading screen, the PC's help bar, the console-only objects.
    int (*screen_set)() = nullptr;
    // The same for the screens of a race (the HUD, the pause menu, the results: the bundles marked `race` below), asked when the game
    // opens one, so a race keeps the HUD it started with. Null: screen_set. Apart, so that something else can own the race's HUD (the
    // touch HUD is built on the PC's).
    int (*race_set)() = nullptr;
    // The hub's own files (their paths on the host), each with the set it belongs to; read right after the game's GLOBALA.BUN into
    // memory of the module's own.
    struct Bundle {
        const char* path = nullptr;
        int set = 0;
        // false: chunks for the game's chunk loader (texture packs, the tagged controller loading screen): they are the game's from
        // then on. true: screens (0x00030203 chunks under their own names) the module keeps: when the front end looks a package up by
        // name and the game has it, it is handed the set's package of that name instead (one already on show stays the one it is).
        bool screens = false;
        bool race = false;                          // screens of a race: race_set picks their set
    };
    Bundle bundles[8];
    int bundle_count = 0;
    // The console's loading screen in place of the PC's PC_Loading.fng, by set (index 0 unused): its package's name, which a bundle
    // above carries, and what to put in it, asked each time it comes up with the game's language id.
    const char* loading_screens[4] = {};
    bool (*fill_loading_screen)(int language, LoadingScreenFill& out) = nullptr;
    // Titles the PC's code names where a console's names another: the mod variable of the PC's PUSH (tools/mods/console_hub.py,
    // MENU_TEXTS) and the language key to push with each set in force (index 0 unused; 0 keeps the PC's). A menu takes the titles of the
    // set in force when it is built.
    struct MenuText {
        const char* variable = nullptr;
        uint32_t key[4] = {};
    };
    const MenuText* menu_texts = nullptr;
    int menu_text_count = 0;
    // What the pad's buttons do while driving with a console's set in force: that console's own assignment. False: none known, the game's stays.
    // Asked once per set. It goes into the game's own assignment of the pad, unless the player has changed that in the options.
    bool (*pad_controls)(int set, const GameAction* actions, int count, PadControls& out) = nullptr;
    // With a console's set in force: keep the PC's own help bar (UI_PC_Help_Bar.fng, mouse buttons) hidden, so the console's bar the
    // screens carry shows, and keep the objects only the consoles show.
    bool hide_pc_help_bar = false;
};
// Returns a description for the log. Called before the entry point runs.
std::string install_console_hub_details(const ConsoleHubAnswers&);
// How many times the game has fetched the package of that name to open its screen (the file's name, any case), since the start; any
// thread may ask. For a run's input script (runner.cpp, NFSU2_BOOT64_INPUT) and its tests. 0 while no screens of the hub are in.
int console_hub_times_opened(const char* name);
}
