#pragma once
// launcher.ini: the file format and the sections both launchers read (the 32-bit nfsu2_launcher and the 64-bit one). Every launcher keeps
// the [launcher] keys it has; the mods' sections ([widescreen] and the widescreen fix's own [MAIN], [MISC], [CAMERA], [GRAPHICS], [NOSTrail],
// [LANGUAGE]; [detail]) are parsed here, so a file means the same to both. Names are compared without case; an unknown key is an error.
#include "mods_detail.hpp"
#include "mods_widescreen.hpp"
#include <filesystem>
#include <functional>
#include <string>

namespace nfsu2raw::launcher_ini {

std::string trim(std::string s);
std::string lower(std::string s);
bool parse_bool(const std::string& value, bool fallback);
std::string value_before_comment(const std::string& value);   // the mod's file puts a ; comment after the value

// One key=value line: the section and key in lower case, the value trimmed (a ; comment after it is still there: [launcher] paths may hold ;),
// "file:line" for messages and the folder of the file (relative paths are relative to it).
struct IniLine {
    std::string section, key, value, origin;
    std::filesystem::path base;
};
// Calls `line` for every key=value of the file; false when the file cannot be read. Throws on a line that is not a section, a comment or key=value.
bool read_ini(const std::filesystem::path& file, const std::function<void(const IniLine&)>& line);

bool is_widescreen_section(const std::string& section);
void apply_widescreen_setting(WidescreenSettings& settings, const std::string& section, const std::string& key, const std::string& value, const std::string& origin);
void apply_detail_setting(DetailSettings& settings, const std::string& key, const std::string& value, const std::string& origin);   // [detail]

// The text the 64-bit host keeps of the game's saved settings (Win32Facade registry text: "registry.v|HKLM|<key>|<name>=<type>|<hex>" lines) with the
// motion blur, depth of field and fog the settings ask for written into it, under both keys the game reads. Values that are -1 leave the text alone;
// a missing value is added. The result is what the host gives the facade, so the game finds them as if its options menu had saved them.
std::string apply_game_settings(std::string registry_text, const DetailSettings& settings);

// A resolution forced for one run (--windowed, --width/--height: WidescreenSettings::force_resolution) must not become the saved one. The game saves
// the size it ran at (g_RacingResolution, packed by mods_resolution.cpp as 0x80000000 | width << 16 | height), so after a --windowed run the next
// full-screen run drew 1280x720 and the port stretched it over the whole screen. `after` is the registry text the run leaves, `before` the one it
// started from: wherever `after` holds exactly the forced size, the line of `before` comes back (or the line goes, if `before` had none). A size the
// player chose in the options menu during the run differs from the forced one and is kept.
// The game's own vertical sync choice (its options menu, g_VSyncOn) in the registry text: the main key first, then the other key the game reads; false when
// neither holds it. The 64-bit host turns NUE's vertical sync on with it (the Direct3D 9 layer on nue_gfx does not follow the game's present interval).
bool game_vsync(const std::string& registry_text);

std::string keep_saved_resolution(std::string after, const std::string& before, int forced_width, int forced_height);

}  // namespace nfsu2raw::launcher_ini
