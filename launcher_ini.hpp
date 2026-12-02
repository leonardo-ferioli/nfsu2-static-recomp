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

}  // namespace nfsu2raw::launcher_ini
