#include "console_hub_settings.hpp"

#include <algorithm>
#include <cctype>

namespace nfsu2::consolehub {
namespace {

std::string_view trim(std::string_view text) {
    const auto space = [](char c) { return std::isspace(static_cast<unsigned char>(c)) != 0; };
    while (!text.empty() && space(text.front())) text.remove_prefix(1);
    while (!text.empty() && space(text.back())) text.remove_suffix(1);
    return text;
}

bool equal_ignoring_case(std::string_view a, std::string_view b) {
    return a.size() == b.size() &&
           std::equal(a.begin(), a.end(), b.begin(), [](unsigned char x, unsigned char y) {
               return std::tolower(x) == std::tolower(y);
           });
}

bool parse_bool(std::string_view text, bool& out) {
    for (const char* yes : {"1", "on", "true", "yes", "si"}) {
        if (equal_ignoring_case(text, yes)) { out = true; return true; }
    }
    for (const char* no : {"0", "off", "false", "no"}) {
        if (equal_ignoring_case(text, no)) { out = false; return true; }
    }
    return false;
}

}  // namespace

bool apply_setting(ConsoleHubSettings& settings, std::string_view key, std::string_view value, std::string& complaint) {
    const std::string_view name = trim(key);
    const std::string_view text = trim(value);
    complaint.clear();

    if (equal_ignoring_case(name, "enabled")) {
        if (parse_bool(text, settings.enabled)) return true;
        complaint = "enabled=" + std::string(text) + ": se espera 1 o 0";
        return false;
    }
    if (equal_ignoring_case(name, "profile")) {
        if (parse_profile_setting(text, settings.profile_setting)) {
            settings.profile = settings.profile_setting == ProfileSetting::ps2 ? ConsolePlatform::ps2
                               : settings.profile_setting == ProfileSetting::xbox ? ConsolePlatform::xbox : ConsolePlatform::pc;
            return true;
        }
        complaint = "profile=" + std::string(text) + ": se espera auto, pc, ps2 o xbox";
        return false;
    }
    if (equal_ignoring_case(name, "glyphs")) {
        if (parse_glyph_setting(text, settings.glyphs)) return true;
        complaint = "glyphs=" + std::string(text) + ": se espera auto, pc, playstation o xbox";
        return false;
    }
    if (equal_ignoring_case(name, "language")) { settings.language.assign(text); return true; }
    if (equal_ignoring_case(name, "folder")) { settings.folder.assign(text); return true; }
    if (equal_ignoring_case(name, "switch_key")) { settings.switch_key.assign(text); return true; }

    complaint = "clave desconocida: " + std::string(name);
    return false;
}

std::vector<std::string> apply_section(ConsoleHubSettings& settings, std::string_view text) {
    std::vector<std::string> complaints;
    size_t position = 0;
    while (position <= text.size()) {
        const size_t end = text.find('\n', position);
        std::string_view line = trim(text.substr(position, end == std::string_view::npos ? end : end - position));
        position = end == std::string_view::npos ? text.size() + 1 : end + 1;
        if (line.empty() || line.front() == ';' || line.front() == '#' || line.front() == '[') continue;
        // A trailing comment after the value, as ini files allow.
        const size_t comment = line.find_first_of(";#");
        if (comment != std::string_view::npos) line = trim(line.substr(0, comment));
        const size_t equals = line.find('=');
        if (equals == std::string_view::npos) {
            complaints.push_back("linea sin =: " + std::string(line));
            continue;
        }
        std::string complaint;
        if (!apply_setting(settings, line.substr(0, equals), line.substr(equals + 1), complaint)) {
            complaints.push_back(complaint);
        }
    }
    return complaints;
}

std::string describe(const ConsoleHubSettings& settings) {
    if (!settings.enabled) return "hub de consola: apagado (el juego usa su propio frontend)";
    std::string out = "hub de consola: perfil ";
    out += settings.profile_setting == ProfileSetting::automatic ? "automatico (el del mando o teclado en uso)" : display_name(settings.profile);
    out += ", glifos ";
    out += name(settings.glyphs);
    if (!settings.language.empty()) out += ", idioma " + settings.language;
    if (!settings.switch_key.empty()) out += ", " + settings.switch_key + " cambia de perfil";
    return out;
}

}  // namespace nfsu2::consolehub
