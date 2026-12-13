// The HUD selector without a window: start choice, live switching with the device in use, forced settings, gamepads coming and going.
#include "hud_mode.hpp"
#include "hud_mode_input.hpp"

#include <cstdio>

using namespace nfsu2::hud;
using nfsu2::platform::InputEvent;
using nfsu2::platform::InputEventKind;

namespace {
int failures = 0;
void check(bool ok, const char* what) {
    if (!ok) { std::fprintf(stderr, "FAIL %s\n", what); ++failures; }
}
InputEvent event(InputEventKind kind, int32_t value = 1, uint32_t pad = 0) {
    InputEvent e;
    e.kind = kind; e.value = value; e.pad = pad;
    return e;
}
}  // namespace

int main() {
    // ---- the setting's text
    HudSetting s{};
    check(parse_hud_setting("auto", s) && s == HudSetting::automatic, "auto");
    check(parse_hud_setting(" Touch ", s) && s == HudSetting::touch, "touch, case and spaces");
    check(parse_hud_setting("CLASSIC", s) && s == HudSetting::classic, "classic");
    check(!parse_hud_setting("on", s) && !parse_hud_setting("", s), "anything else is refused");

    // ---- start
    check(HudModeSelector(HudSetting::automatic, false, false).mode() == HudMode::classic, "desktop starts classic");
    check(HudModeSelector(HudSetting::automatic, true, false).mode() == HudMode::touch, "phone without gamepad starts touch");
    check(HudModeSelector(HudSetting::automatic, true, true).mode() == HudMode::classic, "phone with gamepad starts classic");
    check(HudModeSelector(HudSetting::touch, false, true).mode() == HudMode::touch, "hud=touch on a desktop with a gamepad");
    check(HudModeSelector(HudSetting::classic, true, false).mode() == HudMode::classic, "hud=classic on a phone");

    // ---- live switching on a desktop (touch screen laptop)
    {
        HudModeSelector sel(HudSetting::automatic, false, false);
        HudInputFeed feed(sel, {});
        check(!feed.feed(event(InputEventKind::mouse_button)) && sel.mode() == HudMode::classic, "a mouse click changes nothing");
        check(feed.feed(event(InputEventKind::finger_down)) && sel.mode() == HudMode::touch, "a touch selects the touch HUD");
        check(!feed.feed(event(InputEventKind::finger_motion)) && !feed.feed(event(InputEventKind::finger_up)), "finger motion and lift change nothing");
        check(!feed.feed(event(InputEventKind::mouse_button)) && sel.mode() == HudMode::touch, "the mouse click a touch also makes keeps the touch HUD");
        check(!feed.feed(event(InputEventKind::key, 0)) && sel.mode() == HudMode::touch, "a key release alone changes nothing");
        check(feed.feed(event(InputEventKind::key, 1)) && sel.mode() == HudMode::classic, "a key press selects the classic HUD");
        check(!feed.feed(event(InputEventKind::key, 1)), "a second key press: no change reported");
        check(feed.feed(event(InputEventKind::finger_down)) && sel.mode() == HudMode::touch, "back to touch");
        check(!feed.feed(event(InputEventKind::pad_axis, 3000)) && sel.mode() == HudMode::touch, "stick drift does not count");
        check(feed.feed(event(InputEventKind::pad_axis, -20000)) && sel.mode() == HudMode::classic, "a stick pushed past the dead zone selects classic");
        check(feed.feed(event(InputEventKind::finger_down)) && feed.feed(event(InputEventKind::pad_button, 1)) && sel.mode() == HudMode::classic, "a gamepad button selects classic");
        check(feed.feed(event(InputEventKind::finger_down)) && feed.feed(event(InputEventKind::pad_hat, 4)) && sel.mode() == HudMode::classic, "the d-pad selects classic");
        check(feed.feed(event(InputEventKind::finger_down)) && !feed.feed(event(InputEventKind::pad_hat, 0)), "a released d-pad changes nothing");
    }

    // ---- gamepads on a phone
    {
        HudModeSelector sel(HudSetting::automatic, true, false);
        HudInputFeed feed(sel, {});
        check(sel.mode() == HudMode::touch, "phone: touch");
        check(feed.feed(event(InputEventKind::pad_added, 0, 5)) && sel.mode() == HudMode::classic && feed.gamepads() == 1, "a gamepad connected: classic");
        check(!feed.feed(event(InputEventKind::pad_added, 0, 6)) && feed.gamepads() == 2, "a second gamepad");
        check(!feed.feed(event(InputEventKind::pad_removed, 0, 5)) && sel.mode() == HudMode::classic, "one of two removed: still classic");
        check(feed.feed(event(InputEventKind::pad_removed, 0, 6)) && sel.mode() == HudMode::touch, "the last one removed: touch");
    }
    {
        HudModeSelector sel(HudSetting::automatic, false, true);
        HudInputFeed feed(sel, {3});
        check(!feed.feed(event(InputEventKind::pad_removed, 0, 3)) && sel.mode() == HudMode::classic, "desktop: removing the last gamepad keeps classic (the keyboard is there)");
    }

    // ---- forced settings never switch
    {
        HudModeSelector sel(HudSetting::classic, false, false);
        HudInputFeed feed(sel, {});
        check(!feed.feed(event(InputEventKind::finger_down)) && sel.mode() == HudMode::classic, "hud=classic ignores touches");
        HudModeSelector sel2(HudSetting::touch, false, false);
        HudInputFeed feed2(sel2, {});
        check(!feed2.feed(event(InputEventKind::key)) && !feed2.feed(event(InputEventKind::pad_added, 0, 1)) && sel2.mode() == HudMode::touch, "hud=touch ignores keys and gamepads");
    }

    // ---- the process-wide mode
    const uint32_t g0 = hud_mode_generation();
    set_current_hud_mode(HudMode::touch);
    check(current_hud_mode() == HudMode::touch && hud_mode_generation() == g0 + 1, "published: touch");
    set_current_hud_mode(HudMode::touch);
    check(hud_mode_generation() == g0 + 1, "the same mode again is not a change");
    set_current_hud_mode(HudMode::classic);
    check(current_hud_mode() == HudMode::classic && hud_mode_generation() == g0 + 2, "published: classic");

    if (failures) { std::fprintf(stderr, "%d check(s) failed\n", failures); return 1; }
    std::printf("PASS hud_mode\n");
    return 0;
}
