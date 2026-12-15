// launcher.ini, the parts both launchers read (launcher_ini.hpp). Moved from launcher.cpp unchanged.
#include "launcher_ini.hpp"
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <initializer_list>
#include <stdexcept>
#include <utility>

namespace nfsu2raw::launcher_ini {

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

bool parse_bool(const std::string& value, bool fallback) {
    const std::string v = lower(value);
    if (v == "1" || v == "true" || v == "yes" || v == "on") return true;
    if (v == "0" || v == "false" || v == "no" || v == "off") return false;
    return fallback;
}

std::string value_before_comment(const std::string& value) { return trim(value.substr(0, value.find(';'))); }

bool read_ini(const std::filesystem::path& file, const std::function<void(const IniLine&)>& on_line) {
    std::ifstream stream(file);
    if (!stream) return false;
    IniLine out;
    out.base = file.parent_path();
    std::string text;
    unsigned number = 0;
    while (std::getline(stream, text)) {
        ++number;
        text = trim(text);
        if (text.empty() || text[0] == ';' || text[0] == '#') continue;
        if (text.front() == '[' && text.back() == ']') {
            out.section = lower(trim(text.substr(1, text.size() - 2)));
            continue;
        }
        const auto equals = text.find('=');
        if (equals == std::string::npos) throw std::runtime_error(file.string() + ":" + std::to_string(number) + ": expected key=value");
        out.key = lower(trim(text.substr(0, equals)));
        out.value = trim(text.substr(equals + 1));
        out.origin = file.string() + ":" + std::to_string(number);
        on_line(out);
    }
    return true;
}

// The widescreen fix keeps the section and key names of the mod's own configuration file ([MAIN], [MISC], [CAMERA], [GRAPHICS],
// [NOSTrail], [LANGUAGE]); [widescreen] holds the switches of this program. Names are compared without case.
void apply_widescreen_setting(WidescreenSettings& w, const std::string& section, const std::string& key, const std::string& value, const std::string& origin) {
    auto integer = [&](long long low, long long high) {
        try {
            size_t used = 0;
            const long long v = std::stoll(value, &used);
            if (used != value.size() || v < low || v > high) throw std::out_of_range("range");
            return v;
        } catch (const std::exception&) {
            throw std::runtime_error(origin + ": invalid number for " + key);
        }
    };
    auto real = [&] {
        try {
            size_t used = 0;
            const float v = std::stof(value, &used);
            if (used != value.size()) throw std::out_of_range("range");
            return v;
        } catch (const std::exception&) {
            throw std::runtime_error(origin + ": invalid number for " + key);
        }
    };
    auto flag = [&] { return parse_bool(value, false); };
    if (section == "widescreen") {
        if (key == "enabled") w.enabled = flag();
        else if (key == "width") w.width = int(integer(0, 16384));
        else if (key == "height") w.height = int(integer(0, 16384));
        else if (key == "extra_resolutions") w.extra_resolutions = flag();
        else if (key == "force_resolution") w.force_resolution = flag();
        else if (key == "scaled_resolutions") w.scale_all_resolutions = flag();
        else if (key == "windowed") w.windowed_mode = int(integer(0, 5));
        else throw std::runtime_error(origin + ": unknown key " + key);
    } else if (section == "main") {
        if (key == "fixhud") w.fix_hud = flag();
        else if (key == "fixfov") w.fix_fov = flag();
        else if (key == "scaling") w.fov_scaling = flag();
        else if (key == "hudaspectratioconstraint") w.hud_aspect_constraint = value;
        else if (key == "fmvwidescreenmode") w.fmv_mode = int(integer(0, 2));
        else if (key == "fescale") w.fe_scale = real();
        else if (key == "fmvscale") w.fmv_scale = real();
        else if (key == "autofitfe") w.auto_fit_fe = flag();
        else if (key == "autofitfmv") w.auto_fit_fmv = flag();
        else if (key == "fescaleanchor") w.fe_anchor = flag();
        else if (key == "fescaleanchorzone") w.fe_anchor_zone = real();
        else if (key == "festretchbackdrops") w.fe_stretch_backdrops = flag();
        else throw std::runtime_error(origin + ": unknown key " + key);
    } else if (section == "misc") {
        if (key == "skipintro") w.skip_intro = flag();
        else if (key == "windowedmode") w.windowed_mode = int(integer(0, 5));
        else if (key == "disablecutsceneborders") w.cutscene_borders = !flag();
        else if (key == "customuserfilesdirectoryingamedir") w.custom_user_directory = value;
        else if (key == "writesettingstofile") w.write_settings_to_file = flag();
        else if (key == "improvegamepadsupport") w.improve_gamepad = int(integer(0, 4));
        else if (key == "leftstickdeadzone") w.left_stick_deadzone = real();
        else if (key == "rightstickdeadzone") w.right_stick_deadzone = real();
        else if (key == "fpslimit") w.fps_limit = int(integer(-2, 1000));
        else if (key == "highfpscutscenes") w.high_fps_cutscenes = flag();
        else if (key == "singlecoreaffinity") w.single_core_affinity = flag();
        else if (key == "noopticaldrivefix") w.no_optical_drive_fix = flag();
        else if (key == "raindropletsscale") w.rain_droplets_scale = real();
        else throw std::runtime_error(origin + ": unknown key " + key);
    } else if (section == "camera") {
        if (key == "enable") w.camera = flag();
        else if (key == "camerareturntimeout") w.camera_return_timeout = real();
        else if (key == "camerareturnspeed") w.camera_return_speed = real();
        else if (key == "sticklooksensitivity") w.stick_look_sensitivity = real();
        else if (key == "mouselooksensitivity") w.mouse_look_sensitivity = real();
        else if (key == "invertlook") w.invert_look = flag();
        else if (key == "onlyallowhorizontalstickmovement") w.only_horizontal_stick = flag();
        else throw std::runtime_error(origin + ": unknown key " + key);
    } else if (section == "graphics") {
        if (key == "consolegamma") w.console_gamma = flag();
        else if (key == "hideaabug") w.hide_aa_bug = int(integer(0, 2));
        else if (key == "radarmaskscale") w.radar_mask_scale = real();
        else if (key == "radarmasklimit") w.radar_mask_limit = real();
        else if (key == "smaa" && !flag()) {}
        else if (key == "smaa") throw std::runtime_error(origin + ": SMAA is not part of this port");
        else throw std::runtime_error(origin + ": unknown key " + key);
    } else if (section == "nostrail") {
        if (key == "fixnostraillength") w.fix_nos_trail = flag();
        else if (key == "customnostraillength") w.custom_nos_trail_length = real();
        else throw std::runtime_error(origin + ": unknown key " + key);
    } else if (section == "language") {
        if (key == "language") w.language = value;
        else throw std::runtime_error(origin + ": unknown key " + key);
    }
}

bool is_widescreen_section(const std::string& section) {
    return section == "widescreen" || section == "main" || section == "misc" || section == "camera" || section == "graphics" || section == "nostrail" || section == "language";
}

void apply_detail_setting(DetailSettings& detail, const std::string& key, const std::string& raw, const std::string& origin) {
    const std::string value = lower(value_before_comment(raw));
    if (key == "world_detail") {
        if (value == "original") detail.world = 0;
        else if (value == "high") detail.world = 1;
        else if (value == "max") detail.world = 2;
        else if (value == "ultra") detail.world = 3;
        else if (value == "extreme") detail.world = 4;
        else throw std::runtime_error(origin + ": world_detail is original, high, max, ultra or extreme");
    } else if (key == "world_sections") {   // sections a view draws: visible (the map's visibility data) or loaded (every section in memory)
        if (value == "visible") detail.draw_loaded_sections = false;
        else if (value == "loaded") detail.draw_loaded_sections = true;
        else throw std::runtime_error(origin + ": world_sections is visible or loaded");
    } else if (key == "full_map") {   // the whole region streamed in and drawn as real geometry in LOD A (mods_fullmap.cpp, a port of NFSU2 ForceLOD 2)
        if (value == "on") detail.full_map = true;
        else if (value == "off") detail.full_map = false;
        else throw std::runtime_error(origin + ": full_map is on or off");
    } else if (key == "car_detail") {
        if (value == "original") detail.cars = false;
        else if (value == "max") detail.cars = true;
        else throw std::runtime_error(origin + ": car_detail is original or max");
    } else if (key == "streamer_lookahead") {   // seconds ahead of the car the track streamer also loads (0 = off; mods_detail.hpp)
        try {
            size_t used = 0;
            const float seconds = std::stof(value, &used);
            if (used != value.size() || !(seconds >= 0.0f && seconds <= 10.0f)) throw std::out_of_range("range");
            detail.streamer_lookahead = seconds;
        } catch (const std::exception&) {
            throw std::runtime_error(origin + ": streamer_lookahead is a number of seconds from 0 to 10");
        }
    } else if (key == "motion_blur" || key == "depth_of_field" || key == "fog") {   // the game's own treatments (mods_detail.hpp): game, on or off
        int choice;
        if (value == "game") choice = -1;
        else if (value == "on") choice = 1;
        else if (value == "off") choice = 0;
        else throw std::runtime_error(origin + ": " + key + " is game, on or off");
        (key == "motion_blur" ? detail.motion_blur : key == "depth_of_field" ? detail.depth_of_field : detail.fog) = choice;
    } else throw std::runtime_error(origin + ": unknown key " + key);
}

namespace {
// Writes `name` = a DWORD under one key of the registry text; the line is replaced where it is, or added at the end.
void force_dword(std::string& text, const std::string& key_path, const std::string& name, uint32_t value) {
    const std::string prefix = "registry.v|HKLM|" + key_path + "|" + name + "=";
    char hex[9];
    std::snprintf(hex, sizeof hex, "%02x%02x%02x%02x", unsigned(value & 0xFF), unsigned((value >> 8) & 0xFF), unsigned((value >> 16) & 0xFF), unsigned((value >> 24) & 0xFF));
    const std::string line = prefix + "4|" + hex;
    for (size_t at = text.find(prefix); at != std::string::npos; at = text.find(prefix, at + 1)) {
        if (at != 0 && text[at - 1] != '\n') continue;   // the name inside another line
        size_t end = text.find_first_of("\r\n", at);
        if (end == std::string::npos) end = text.size();
        text.replace(at, end - at, line);
        return;
    }
    if (!text.empty() && text.back() != '\n') text += '\n';
    text += line + "\n";
}
}  // namespace

std::string apply_game_settings(std::string text, const DetailSettings& settings) {
    static const char* const keys[] = {"Software\\EA Games\\Need for Speed Underground 2", "Software\\Electronic Arts\\EA Games\\Need for Speed Underground 2"};
    const auto set = [&](int choice, std::initializer_list<const char*> names) {
        if (choice < 0) return;
        for (const char* key : keys) for (const char* name : names) force_dword(text, key, name, choice ? 1u : 0u);
    };
    set(settings.motion_blur, {"g_MotionBlurEnable"});
    set(settings.depth_of_field, {"g_DepthOfFieldEnable"});
    set(settings.fog, {"g_FogEnable", "g_HorizonFogEnable"});
    return text;
}

namespace {
// The line `prefix...` that starts a line of `text`: its start and end (without the line end), or npos.
std::pair<size_t, size_t> find_line(const std::string& text, const std::string& prefix) {
    for (size_t at = text.find(prefix); at != std::string::npos; at = text.find(prefix, at + 1)) {
        if (at != 0 && text[at - 1] != '\n') continue;
        size_t end = text.find_first_of("\r\n", at);
        if (end == std::string::npos) end = text.size();
        return {at, end};
    }
    return {std::string::npos, std::string::npos};
}
}  // namespace

bool game_vsync(const std::string& registry_text) {
    static const char* const keys[] = {"Software\\EA Games\\Need for Speed Underground 2", "Software\\Electronic Arts\\EA Games\\Need for Speed Underground 2"};
    for (const char* key : keys) {
        const std::string prefix = std::string("registry.v|HKLM|") + key + "|g_VSyncOn=4|";
        const auto [at, end] = find_line(registry_text, prefix);
        if (at == std::string::npos) continue;
        const std::string hex = registry_text.substr(at + prefix.size(), end - at - prefix.size());
        return hex.find_first_not_of('0') != std::string::npos;   // a little-endian DWORD in hex: any digit other than 0 is on
    }
    return false;
}

std::string keep_saved_resolution(std::string after, const std::string& before, int forced_width, int forced_height) {
    if (forced_width <= 0 || forced_height <= 0) return after;
    const uint32_t packed = 0x80000000u | (uint32_t(forced_width) & 0x7FFFu) << 16 | (uint32_t(forced_height) & 0xFFFFu);
    char hex[9];
    std::snprintf(hex, sizeof hex, "%02x%02x%02x%02x", unsigned(packed & 0xFF), unsigned((packed >> 8) & 0xFF), unsigned((packed >> 16) & 0xFF), unsigned((packed >> 24) & 0xFF));
    static const char* const keys[] = {"Software\\EA Games\\Need for Speed Underground 2", "Software\\Electronic Arts\\EA Games\\Need for Speed Underground 2"};
    for (const char* key : keys) {
        const std::string prefix = std::string("registry.v|HKLM|") + key + "|g_RacingResolution=";
        const auto [at, end] = find_line(after, prefix);
        if (at == std::string::npos || after.compare(at, end - at, prefix + "4|" + hex) != 0) continue;   // not there, or a size of the player's choice
        const auto [old_at, old_end] = find_line(before, prefix);
        if (old_at != std::string::npos) {
            after.replace(at, end - at, before, old_at, old_end - old_at);
        } else {
            size_t line_end = end;
            while (line_end < after.size() && (after[line_end] == '\r' || after[line_end] == '\n')) {
                const bool lf = after[line_end] == '\n';
                ++line_end;
                if (lf) break;
            }
            after.erase(at, line_end - at);
        }
    }
    return after;
}

}  // namespace nfsu2raw::launcher_ini
