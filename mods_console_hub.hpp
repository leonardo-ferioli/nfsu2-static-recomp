#pragma once
// The console hub module's seams in the game's code (tools/mods/console_hub.py, mods/console_hub_spec.json): the places where the PC build
// picks something the console builds pick differently (modules/console_hub/DETAILS.md). The hooks here only read and write the game's
// state; what the console would pick is the module's answer, so this file knows nothing of profiles or consoles.
#include <cstdint>
#include <string>

namespace nfsu2raw {
// The module's answers, each asked every time on the game's thread, so they can follow a profile or a pad switched while the game runs.
// A null one leaves its seam alone.
struct ConsoleHubAnswers {
    // The street HUD's engage widget, in state 3: the PC sets its icon to ENGAGE_PHONE_ICON where the consoles show a d-pad. The texture
    // hash to show instead, or 0 to keep the PC's.
    uint32_t (*engage_dpad)() = nullptr;
    // The icon of a $event$ token of the texts ("JOY_EVENT_FENG_SELECT"), with the game's language id: the console's, or 0 to keep the
    // PC's (which draws none: every icon of the PC's input records is 0).
    uint32_t (*help_glyph)(const char* event, int language) = nullptr;
};
// Returns a description for the log. Called before the entry point runs.
std::string install_console_hub_details(const ConsoleHubAnswers&);
}
