// launcher.ini's [detail] keys for the game's own treatments (motion blur, depth of field, fog) and the text they write into the saved settings.
//     launcher_ini_tests
#include "launcher_ini.hpp"
#include <cstdio>
#include <stdexcept>
#include <string>

using namespace nfsu2raw;
using namespace nfsu2raw::launcher_ini;

namespace {
int failures = 0;
void check(bool ok, const char* what) { if (!ok) { ++failures; std::fprintf(stderr, "FAIL: %s\n", what); } }
bool has(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }
const char* const kMain = "registry.v|HKLM|Software\\EA Games\\Need for Speed Underground 2|";
const char* const kFallback = "registry.v|HKLM|Software\\Electronic Arts\\EA Games\\Need for Speed Underground 2|";
bool throws(DetailSettings& d, const char* key, const char* value) {
    try { apply_detail_setting(d, key, value, "test"); } catch (const std::runtime_error&) { return true; }
    return false;
}
}  // namespace

int main() {
    // ---- the keys
    DetailSettings d;
    check(d.motion_blur == -1 && d.depth_of_field == -1 && d.fog == -1, "by default the game's own saved choice stands");
    apply_detail_setting(d, "motion_blur", "off", "test");
    apply_detail_setting(d, "depth_of_field", "Off ; no blur of the distance", "test");
    apply_detail_setting(d, "fog", "on", "test");
    check(d.motion_blur == 0 && d.depth_of_field == 0 && d.fog == 1, "off, off (a comment after it, any case) and on");
    apply_detail_setting(d, "fog", "game", "test");
    check(d.fog == -1, "game puts it back");
    check(throws(d, "fog", "maybe") && throws(d, "motion_blur", "1"), "anything else is an error");
    apply_detail_setting(d, "world_detail", "max", "test");
    check(d.world == 2, "the other keys still work");

    // ---- the saved settings: nothing asked, nothing touched
    const std::string saved = std::string(kMain) + "g_MotionBlurEnable=4|01000000\n" + kMain + "g_FSAALevel=4|00000000\n" + kFallback + "g_MotionBlurEnable=4|01000000\n";
    check(apply_game_settings(saved, DetailSettings{}) == saved, "no choice leaves the text as it is");
    check(apply_game_settings("", DetailSettings{}).empty(), "and an empty text empty");

    // ---- a value that is there is replaced where it is, under both keys, and the rest stays
    DetailSettings off;
    off.motion_blur = 0;
    const std::string once = apply_game_settings(saved, off);
    check(once == std::string(kMain) + "g_MotionBlurEnable=4|00000000\n" + kMain + "g_FSAALevel=4|00000000\n" + kFallback + "g_MotionBlurEnable=4|00000000\n", "motion blur off in place under both keys");
    check(apply_game_settings(once, off) == once, "the same choice again changes nothing");
    DetailSettings on;
    on.motion_blur = 1;
    check(has(apply_game_settings(once, on), std::string(kMain) + "g_MotionBlurEnable=4|01000000"), "and on writes a 1 (little endian DWORD)");

    // ---- a value that is not there is added (a first run, or a settings file of an older version), with a line end where the text had none
    DetailSettings all;
    all.depth_of_field = 0; all.fog = 0;
    const std::string added = apply_game_settings(std::string(kMain) + "g_FSAALevel=4|00000000", all);
    check(has(added, std::string(kMain) + "g_FSAALevel=4|00000000\n"), "the last line gets its line end first");
    check(has(added, std::string(kMain) + "g_DepthOfFieldEnable=4|00000000\n") && has(added, std::string(kFallback) + "g_DepthOfFieldEnable=4|00000000\n"), "depth of field added under both keys");
    check(has(added, std::string(kMain) + "g_FogEnable=4|00000000\n") && has(added, std::string(kMain) + "g_HorizonFogEnable=4|00000000\n"), "fog is the fog and the horizon fog");
    const std::string from_nothing = apply_game_settings("", all);
    check(from_nothing.find("registry.v|HKLM|") == 0 && has(from_nothing, "g_HorizonFogEnable=4|00000000\n"), "from an empty text too");

    // ---- a name that only ends like another is not that one, and a Windows line end is kept
    const std::string tricky = std::string(kMain) + "xg_FogEnable=4|01000000\r\n" + kMain + "g_FogEnable=4|01000000\r\n";
    DetailSettings fog;
    fog.fog = 0;
    const std::string fixed = apply_game_settings(tricky, fog);
    check(has(fixed, std::string(kMain) + "xg_FogEnable=4|01000000\r\n"), "another name is left alone");
    check(has(fixed, std::string(kMain) + "g_FogEnable=4|00000000\r\n"), "the real one is replaced and keeps its CR LF");

    if (failures) { std::fprintf(stderr, "%d failure(s)\n", failures); return 1; }
    std::puts("launcher_ini_tests: all passed");
    return 0;
}
