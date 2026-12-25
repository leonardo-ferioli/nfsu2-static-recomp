// What the console would pick where the PC's code picks something else (DETAILS.md): the module's answers to the hooks of
// mods_console_hub.hpp.
//
// The answers depend on things that can change while the game runs: the profile (pc, ps2, xbox), the control type the player is on (0..8,
// control_scheme.hpp) and the glyphs of the pad in use (pad_family.hpp). They are held here in atomics, set from wherever they change and read on the
// game's thread by the hooks, which take plain functions with no arguments.
//
// Plain logic: no game memory. The values are texture hashes as the game's packs name them.
#pragma once
#include <cstdint>
#include <string_view>

#include "console_profile.hpp"

namespace nfsu2::consolehub {

// The textures of the street HUD's engage widget in state 3, as each build's own code picks them.
// The _LEFT ones' names are cut at 23 characters in the packs ("3RDPERSON_DPAD_XBOX_LEF", "3RDPERSON_DPAD_PS2_LEFT"), so their full
// names are unknown; their hashes are the packs' own, and the Xbox one is also what the Xbox code computes (the cross + 0x78fcbf87).
constexpr uint32_t kDpadXbox = 0x718741F7;       // 3RDPERSON_DPAD_XBOX: the cross
constexpr uint32_t kDpadXboxLeft = 0xEA84017E;   // 3RDPERSON_DPAD_XBOX_LEF...
constexpr uint32_t kDpadPs2 = 0x58C5E9CB;        // 3rdperson_DPAD_PS2
constexpr uint32_t kDpadPs2Left = 0x5A759CD2;    // 3RDPERSON_DPAD_PS2_LEFT...

// The engage widget's d-pad for a profile and a control type (0..8, control_scheme.hpp), read in each console's code: the Xbox's
// FUN_000e09c0 and its twins, the PlayStation 2's state machine at 0x249148 with its helper 0x248d30 (slti / movn on the player's control
// type). Both: the _LEFT texture from 5 up, the types that steer with the d-pad. 0 for the PC, which keeps its own.
uint32_t engage_dpad_texture(ConsolePlatform, int control_type);

// The state the hooks read: set it when the profile or the control type changes.
void set_detail_state(ConsolePlatform, int control_type);
// engage_dpad_texture for the state in force: the function handed to install_console_hub_details.
uint32_t engage_dpad_now();

// The game's language ids (the PC's table at 0x7f7020, the Xbox's the same): the ones some Xbox icons change with.
constexpr int kLanguageFrench = 1;
constexpr int kLanguageItalian = 3;
constexpr int kLanguageSwedish = 6;
// ICON_SPACER: what the renderer draws for $ICON_SPACER$, a blank the width of an icon; never replaced.
constexpr uint32_t kIconSpacer = 0xBCA80379;

// The icon a console draws for a $event$ token of the texts ("JOY_EVENT_FENG_SELECT" -> XBOX_A / PS2_CROSS), as each console's own
// table holds it (console_help_glyphs.inc, from tools/console_help_glyphs.py), with the Xbox's per-language triggers and sticks
// (FUN_0017bc40: French, Italian, Swedish). 0 for the PC's set, for an event the console has no icon for, or for anything else.
uint32_t help_glyph(GlyphSet, std::string_view event, int language);

// The glyphs the help tokens draw in: the connected pad's (pad_family.hpp, GlyphChooser), not necessarily the profile's.
void set_glyph_state(GlyphSet);
// help_glyph for the glyphs in force: the function handed to install_console_hub_details.
uint32_t help_glyph_now(const char* event, int language);

// ---- the loading screen with the pad (Loading_Controller.fng), as the consoles fill it (Xbox FUN_000f0490 -> FUN_000c2570,
// FUN_000dc8b0, FUN_000c2490; DETAILS.md)
constexpr const char* kLoadingControllerScreen = "Loading_Controller.fng";
// The hub's own copy of it, tagged with its console, in the hub's own bundle (tools/console_frontend_port.py, loading_bundle), which the
// module loads right after GLOBALA (mods_console_hub.hpp, extra_bundle): so the screen and its textures (also tagged, "U2_Menu_Box_xbox"
// ...) are there from the boot's load on, and the game's bundles keep theirs; the untagged one in GLOBALB is not used.
constexpr const char* kLoadingControllerScreenXbox = "Loading_Controller_xbox.fng";
constexpr const char* kLoadingControllerScreenPs2 = "Loading_Controller_ps2.fng";
constexpr const char* loading_controller_screen(ConsolePlatform console) {
    return console == ConsolePlatform::ps2 ? kLoadingControllerScreenPs2 : kLoadingControllerScreenXbox;
}
// That bundle: its folder in the hub, its file, and the path the game is given (relative to the game's folder, where the hub is mounted).
constexpr const char* kHubBundleFolder = "CONSOLEHUB";
constexpr const char* hub_bundle_file(ConsolePlatform console) { return console == ConsolePlatform::ps2 ? "Loading_ps2.bun" : "Loading_xbox.bun"; }
constexpr const char* hub_bundle_path(ConsolePlatform console) {
    return console == ConsolePlatform::ps2 ? "CONSOLEHUB\\Loading_ps2.bun" : "CONSOLEHUB\\Loading_xbox.bun";
}
// The module's other files of a console, in the same folder (tools/console_hub_bundle.py): its button icons, a texture pack for the
// game's chunk loader, and its screens, which the module keeps and hands to the front end by name.
constexpr const char* hub_glyphs_file(ConsolePlatform console) { return console == ConsolePlatform::ps2 ? "Glyphs_ps2.bun" : "Glyphs_xbox.bun"; }
constexpr const char* hub_screens_file(ConsolePlatform console) { return console == ConsolePlatform::ps2 ? "Screens_ps2.bun" : "Screens_xbox.bun"; }
constexpr const char* hub_race_file(ConsolePlatform console) { return console == ConsolePlatform::ps2 ? "Race_ps2.bun" : "Race_xbox.bun"; }
constexpr const char* hub_controls_file(ConsolePlatform console) { return console == ConsolePlatform::ps2 ? "Controls_ps2.txt" : "Controls_xbox.txt"; }   // tools/console_controls_table.py
// The front end in force as a number, the "set" of mods_console_hub.hpp: 0 the PC's (the game's own), else the console's.
constexpr int screen_set(ConsolePlatform console) { return int(console); }
// screen_set for the profile in force (set_detail_state): the function handed to install_console_hub_details.
int screen_set_now();
// The same for a race's screens (its HUD, pause menu, results): the profile's, except while the touch HUD is in force, which is built on the
// PC's HUD (modules/touch_hud: its buttons wait for the game's own speedometer and nitrous arc), and then the PC's.
void set_touch_hud_in_force(bool);
int race_set_now();
constexpr uint32_t kLoadingPadObject = 0x922A39C4;   // the drawing
constexpr uint32_t kLoadingTipObject = 0xBE813131;   // a tip the consoles hide on this screen
constexpr uint32_t kNotUsed = 0xF8B4303B;            // "Not Used"
constexpr int kLoadingCallouts = 14;

// The pad drawing (a DYNTEX texture, also in the hub's resident pack) for the pad's glyphs: the PlayStation 2's, or the Xbox's by
// language (French G/D, Italian S/D, Swedish V/H, else L/R); each with the alternate guide lines when steering with the d-pad. 0 for the
// PC's glyphs: the screen keeps what it has.
uint32_t loading_pad_texture(GlyphSet, int language, bool dpad_steering);
// The object of callout `n` (1..14): the hash of "CButton_<n>".
uint32_t callout_object(int callout);
// The language key callout `n` shows (Xbox FUN_001196b0): the table's for the glyphs' drawing and the control type, except that away from
// the open world (the career's free roam) the four that only mean something there (Enter Shop / Challenge, World Map, Career Statistics,
// Display SMS) say "Not Used". 0 hides the callout.
uint32_t loading_callout_key(GlyphSet, int callout, int control_type, bool open_world);

// What the screen shows now, for the glyphs (the skin's when the PC's are forced) and the control type in force: the function handed to install_console_hub_details.
struct LoadingScreenContent {
    uint32_t pad_texture = 0;                    // 0: leave the drawing alone
    uint32_t callout_keys[kLoadingCallouts] = {};   // 0: hide that callout
};
LoadingScreenContent loading_screen_now(int language, bool open_world);

}  // namespace nfsu2::consolehub
