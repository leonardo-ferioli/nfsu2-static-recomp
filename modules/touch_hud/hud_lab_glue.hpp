#pragma once
// Connects the HUD lab (hud_lab.hpp) to the running game: fills the anchoring hook (mods_hud_lab_hook.hpp), polls a command file once in a few frames and
// takes the screenshots. Used by nfsu2_launcher64 --hud-lab; call install_hud_lab before install_widescreen.
//
// The protocol is files in the lab directory (the user tells Claude, Claude runs modules/touch_hud/tools/hudlab.py, which uses these):
//   cmd.txt    written by the tool: an optional first line "#id <n>", then one command per line (hud_lab.hpp lists them). The game removes it when read.
//   reply.txt  written by the game: "#id <n>" and one answer per command; a snapshot answers when the picture is written.
//   <layout>.ini  the layouts; snap_<n>.png  the snapshots; scene/  the still for modules/touch_hud/tools/touch_hud_editor.html (command "scene").
#include <string>
#include <vector>

#include "nue/gfx.h"

namespace nfsu2::hudlab {

// `directory` holds the layouts, the command file and the pictures; `layout` is loaded at once when not empty ("original" = the game as it is).
// `gfx` must have been created with NUE_GFX_CAPTURE. Returns an error text, or "" when the lab is ready.
std::string install_hud_lab(const std::string& directory, const std::string& layout, nue_gfx gfx);

// True while the "scene" command is capturing (the touch controls must not be drawn into its frames).
bool hud_lab_scene_busy();

// True while the lab runs and the game draws its race HUD (a piece the layout knows, in the last few frames); false during the race intro and
// the talking, when the game hides it. `known` is false when the lab is not running (nothing can be said).
bool hud_lab_game_hud_drawn(bool& known);
// Any piece of the game's HUD on screen lately (Lab::any_hud_on_screen); `known` as above.
bool hud_lab_any_hud_on_screen(bool& known);
// The piece `key` drawn lately (Lab::key_drawn); `known` as above.
bool hud_lab_key_drawn(uint16_t key, bool& known);
// Lines for the log from the lab (a layout key found on a screen of another width ...), each said once.
std::vector<std::string> hud_lab_take_notes();

}  // namespace nfsu2::hudlab
