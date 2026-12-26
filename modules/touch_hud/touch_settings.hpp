// The touch HUD module's settings: [touch] in launcher.ini (the 64-bit launcher's load_ini sends that section here) and the command line
// (--hud, --touch-assets, --hud-lab, --hud-lab-dir, --hud-lab-layout). Kept in the module so the launchers' shared launcher_ini.cpp is not changed.
#pragma once
#include <filesystem>
#include <string>

namespace nfsu2::touchhud {

struct TouchHudSettings {
    std::string hud = "auto";                 // [touch] hud / --hud: auto, classic or touch
    std::filesystem::path assets;             // [touch] assets / --touch-assets (made absolute); empty: "touch" next to the program
    bool portrait = false;                    // the launcher's orientation (not a [touch] key): the *_portrait.ini layouts
    float top_inset = 0;                      // portrait: the top of the screen kept free, as a share of its width (touch_layout.hpp)
    bool lab = false;                         // --hud-lab
    // [touch] hud_layout: a HUD lab layout (NAME.ini in the touch assets folder: the game's HUD pieces moved, e.g. tactil_v1) applied while
    // playing, without the lab's tools. It also tells the touch controls when the game's HUD is on screen (after a race's intro). Every
    // platform, Android included.
    std::string hud_layout;
    std::string lab_dir = "hud_lab", lab_layout;   // --hud-lab-dir, --hud-lab-layout
};

// One [touch] key (or its command-line form): hud, assets, hud_layout. The value may carry a ; comment after it, as in the mods' files. Throws
// std::runtime_error with `origin` ("file:line" or "command line") on an unknown key or a bad value.
void apply_touch_setting(TouchHudSettings& settings, const std::string& key, const std::string& value, const std::string& origin);

}  // namespace nfsu2::touchhud
