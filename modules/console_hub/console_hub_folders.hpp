// Which console front end the game reads, and where it is.
//
// The PlayStation and Xbox front ends are folders built from the user's own discs by tools/console_frontend_port.py: "playstation" and "xbox",
// each laid out like the game's own folder (FRONTEND\FrontB.lzc, GLOBAL\GLOBALB.BUN, GLOBAL\InGame*.bun...) and holding the PC bundles with the
// console's screens in them. The launcher mounts the one for the chosen profile in front of the game's folder (Win32LayerOptions::data_overlays),
// so the game reads the console's menus and race HUDs and everything else from its own folder, which is never written to.
//
// The PC profile mounts nothing: the game exactly as it is.
//
// Plain logic over std::filesystem: no window, no game memory.
#pragma once
#include <filesystem>
#include <string>
#include <vector>

#include "console_hub_settings.hpp"

namespace nfsu2::consolehub {

// The name of a profile's folder inside the hubs folder: "playstation" or "xbox"; empty for the PC.
const char* folder_name(ConsolePlatform);

struct FrontEndChoice {
    std::filesystem::path folder;   // the folder to mount in front of the game's, empty for none
    std::string reason;             // one line for the log
};

// The folder to mount for these settings. A relative `settings.folder` is looked for next to the launcher, then next to the game. Nothing is
// mounted when the module is off, the profile is the PC's, or the folder is not there (the reason then says where it was looked for).
FrontEndChoice choose_front_end(const ConsoleHubSettings& settings, const std::filesystem::path& program_dir,
                                const std::filesystem::path& game_dir);

// The module's own files: what it loads into memory of its own, with the game's files left as they are (mods_console_hub.hpp). Each
// console's are in the CONSOLEHUB folder of its hub folder: its loading screen with the pad drawings and its button icons, bundles for the
// game's chunk loader, and its screens, which the module keeps (tools/console_frontend_port.py, tools/console_hub_bundle.py).
struct OwnFile {
    std::filesystem::path path;
    ConsolePlatform console = ConsolePlatform::pc;
    bool screens = false;           // a bundle of screens the module keeps; else chunks for the game's loader
    bool race = false;              // the screens of a race (its HUD, pause menu, results)
    bool controls = false;          // no bundle: the console's table of controls, as text (console_bindings.hpp)
};
// Those of both consoles that are there, whatever the profile (it can change while the game runs): empty with the module off. `missing`
// gets one line per file that is not there, for the log.
std::vector<OwnFile> own_files(const ConsoleHubSettings& settings, const std::filesystem::path& program_dir,
                               const std::filesystem::path& game_dir, std::vector<std::string>* missing = nullptr);

}  // namespace nfsu2::consolehub
