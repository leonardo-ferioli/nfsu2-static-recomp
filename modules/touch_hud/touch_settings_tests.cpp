// Tests for touch_settings.hpp: [touch] keys as launcher.ini and the command line give them.
#include "touch_settings.hpp"

#include <cstdio>
#include <stdexcept>
#include <string>

using namespace nfsu2::touchhud;

namespace {
int failures = 0;
void check(bool ok, const char* what) {
    if (!ok) { std::printf("FAIL %s\n", what); ++failures; }
}
bool throws(TouchHudSettings& s, const std::string& key, const std::string& value) {
    try { apply_touch_setting(s, key, value, "test"); } catch (const std::runtime_error&) { return true; }
    return false;
}
}  // namespace

int main() {
    TouchHudSettings s;
    check(s.hud == "auto" && s.assets.empty() && !s.lab && s.lab_dir == "hud_lab" && s.lab_layout.empty(), "defaults");
    apply_touch_setting(s, "hud", "Touch ; the touch HUD always", "test");
    check(s.hud == "touch", "hud: case and a ; comment");
    apply_touch_setting(s, "HUD", "classic", "test");
    check(s.hud == "classic", "the key without case");
    check(throws(s, "hud", "tablet") && s.hud == "classic", "a bad hud value is refused and changes nothing");
    apply_touch_setting(s, "assets", "  touch assets  ", "test");
    check(s.assets.is_absolute() && s.assets.filename() == "touch assets", "assets: trimmed, made absolute");
    apply_touch_setting(s, "assets", "", "test");
    apply_touch_setting(s, "hud_layout", " tactil_v1 ; the game's HUD moved for touch", "test");
    check(s.hud_layout == "tactil_v1", "hud_layout: the layout name, the comment dropped");
    check(s.assets.empty(), "an empty assets value means the default folder");
    check(throws(s, "colour", "red"), "an unknown key is refused");
    if (failures == 0) std::printf("PASS touch_settings\n");
    return failures == 0 ? 0 : 1;
}
