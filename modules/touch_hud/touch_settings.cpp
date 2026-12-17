#include "touch_settings.hpp"

#include <cctype>
#include <stdexcept>

namespace nfsu2::touchhud {
namespace {
std::string trim(std::string s) {
    const char* space = " \t\r\n";
    s.erase(0, s.find_first_not_of(space));
    s.erase(s.find_last_not_of(space) + 1);
    return s;
}
std::string lower(std::string s) {
    for (auto& ch : s) ch = char(std::tolower(static_cast<unsigned char>(ch)));
    return s;
}
}  // namespace

void apply_touch_setting(TouchHudSettings& settings, const std::string& key, const std::string& raw, const std::string& origin) {
    const std::string value = trim(raw.substr(0, raw.find(';')));   // a ; comment after the value, as launcher_ini's value_before_comment
    const std::string k = lower(trim(key));
    if (k == "hud") {
        const std::string hud = lower(value);
        if (hud != "auto" && hud != "classic" && hud != "touch") throw std::runtime_error(origin + ": hud must be auto, classic or touch");
        settings.hud = hud;
    } else if (k == "hud_layout") {
        settings.hud_layout = value;
    } else if (k == "assets") {
        // UTF-8 text as a path (std::filesystem::path(std::string) would read it in the system's code page on Windows); relative to the working folder.
        settings.assets = value.empty() ? std::filesystem::path() : std::filesystem::absolute(std::filesystem::path(std::u8string(value.begin(), value.end())));
    } else {
        throw std::runtime_error(origin + ": unknown key " + key + " in [touch]");
    }
}

}  // namespace nfsu2::touchhud
