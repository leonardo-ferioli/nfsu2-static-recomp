#pragma once
// The console hub module's seams in the game's code (tools/mods/console_hub.py, mods/console_hub_spec.json): the places where the PC build
// picks something the console builds pick differently (modules/console_hub/DETAILS.md). The hooks here only read and write the game's
// state; what the console would pick is the module's answer, so this file knows nothing of profiles or consoles.
#include <cstdint>
#include <string>

namespace nfsu2raw {
// The street HUD's engage widget, in state 3: the PC sets its icon to ENGAGE_PHONE_ICON where the consoles show a d-pad. `engage_dpad`
// returns the texture hash to show instead, or 0 to keep the PC's; it is asked each time, on the game's thread, so the answer can follow
// a profile switched while the game runs. nullptr installs nothing. Returns a description for the log. Called before the entry point runs.
std::string install_console_hub_details(uint32_t (*engage_dpad)());
}
