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
    apply_detail_setting(d, "world_detail", "ultra", "test");
    check(d.world == 3, "world_detail ultra is level 3");
    apply_detail_setting(d, "world_detail", "max", "test");
    check(d.world == 2, "world_detail max is level 2");
    check(throws(d, "world_detail", "insane"), "an unknown level is an error");
    check(!throws(d, "world_detail", "extreme") && d.world == 4, "extreme is level 4");
    apply_detail_setting(d, "fog", "game", "test");
    check(d.fog == -1, "game puts it back");
    check(throws(d, "fog", "maybe") && throws(d, "motion_blur", "1"), "anything else is an error");
    apply_detail_setting(d, "world_detail", "max", "test");
    check(d.world == 2, "the other keys still work");
    check(!d.full_map, "the full map is off by default");
    apply_detail_setting(d, "full_map", "On ; ForceLOD 2's full map", "test");
    check(d.full_map, "full_map on (a comment after it, any case)");
    apply_detail_setting(d, "full_map", "off", "test");
    check(!d.full_map, "full_map off");
    check(throws(d, "full_map", "yes") && !d.full_map, "full_map is on or off");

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

    // ---- a forced resolution (--windowed: 1280x720) is not kept as the saved one. The user's settings after a --windowed run held
    //      d0020085 = 0x850002d0 = 1280x720 under the main key, and the next full-screen run drew 1280x720 stretched over 2496x1404.
    const std::string forced_line = std::string(kMain) + "g_RacingResolution=4|d0020085";
    const std::string before = std::string(kMain) + "g_FSAALevel=4|00000000\n" + kMain + "g_RacingResolution=4|40069c89\n" + kFallback + "g_RacingResolution=4|04000000\n";   // 0x899c0640 = 2496x1664
    const std::string after = std::string(kMain) + "g_FSAALevel=4|00000000\n" + forced_line + "\n" + kFallback + "g_RacingResolution=4|04000000\n";
    check(keep_saved_resolution(after, before, 1280, 720) == before, "the forced 1280x720 gives way to the 2496x1664 saved before the run");
    check(keep_saved_resolution(after, before, 0, 0) == after, "nothing forced: the text stays");
    check(keep_saved_resolution(after, before, 1920, 1080) == after, "another forced size: the saved 1280x720 was the player's choice and stays");
    const std::string chosen = std::string(kMain) + "g_RacingResolution=4|38048087\n";   // 0x87800438 = 1920x1080
    check(keep_saved_resolution(chosen, before, 1280, 720) == chosen, "a size chosen in the menu during the run is kept");
    const std::string first_run = std::string(kMain) + "g_FSAALevel=4|00000000\r\n" + forced_line + "\r\n" + kMain + "g_VSyncOn=4|00000000\r\n";
    check(keep_saved_resolution(first_run, "", 1280, 720) == std::string(kMain) + "g_FSAALevel=4|00000000\r\n" + kMain + "g_VSyncOn=4|00000000\r\n",
          "a first run with nothing saved before: the forced line goes (the next run takes the desktop's size), CR LF kept");
    check(keep_saved_resolution(forced_line, "", 1280, 720).empty(), "the forced line alone, without a line end, goes too");

    // ---- the game's vertical sync choice
    check(!game_vsync(""), "nothing saved: off");
    check(!game_vsync(std::string(kMain) + "g_VSyncOn=4|00000000\n" + kFallback + "g_VSyncOn=4|01000000\n"), "the main key wins: off");
    check(game_vsync(std::string(kMain) + "g_VSyncOn=4|01000000\r\n"), "on (CR LF)");
    check(game_vsync(std::string(kFallback) + "g_VSyncOn=4|01000000"), "only the other key: on");
    check(!game_vsync(std::string(kMain) + "xg_VSyncOn=4|01000000\n"), "another name is not it");

    if (failures) { std::fprintf(stderr, "%d failure(s)\n", failures); return 1; }
    std::puts("launcher_ini_tests: all passed");
    return 0;
}
