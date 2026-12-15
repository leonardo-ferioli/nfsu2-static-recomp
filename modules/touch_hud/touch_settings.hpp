// The touch HUD module's settings: [touch] in launcher.ini (the 64-bit launcher's load_ini sends that section here) and the command line
// (--hud, --touch-assets, --hud-lab, --hud-lab-dir, --hud-lab-layout). Kept in the module so the launchers' shared launcher_ini.cpp is not changed.
#pragma once
#include <filesystem>
#include <string>

namespace nfsu2::touchhud {

struct TouchHudSettings {
    std::string hud = "auto";                 // [touch] hud / --hud: auto, classic or touch
    std::filesystem::path assets;             // [touch] assets / --touch-assets (made absolute); empty: "touch" next to the program
    bool lab = false;                         // --hud-lab
    std::string lab_dir = "hud_lab", lab_layout;   // --hud-lab-dir, --hud-lab-layout
};

// One [touch] key (or its command-line form): hud, assets. The value may carry a ; comment after it, as in the mods' files. Throws
// std::runtime_error with `origin` ("file:line" or "command line") on an unknown key or a bad value.
void apply_touch_setting(TouchHudSettings& settings, const std::string& key, const std::string& value, const std::string& origin);

}  // namespace nfsu2::touchhud
