// The HUD selector without a window: keyboard or gamepad connected -> classic, neither -> touch; decided at start and when a device comes or goes.
#include "hud_mode.hpp"
#include "hud_mode_input.hpp"

#include <cstdio>
#include <string_view>
#include <vector>

using namespace nfsu2::hud;
using nfsu2::platform::InputEvent;
using nfsu2::platform::InputEventKind;

namespace {
int failures = 0;
void check(bool ok, const char* what) {
    if (!ok) { std::fprintf(stderr, "FAIL %s\n", what); ++failures; }
}
InputEvent event(InputEventKind kind, int32_t value = 1) {
    InputEvent e;
    e.kind = kind; e.value = value;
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

    // ---- the rule
    check(mode_for_devices(1, 0) == HudMode::classic, "a keyboard: classic");
    check(mode_for_devices(0, 1) == HudMode::classic, "a gamepad: classic");
    check(mode_for_devices(2, 3) == HudMode::classic, "both: classic");
    check(mode_for_devices(0, 0) == HudMode::touch, "neither: touch");

    // ---- start
    check(HudModeSelector(HudSetting::automatic, 1, 0).mode() == HudMode::classic, "desktop with a keyboard starts classic");
    check(HudModeSelector(HudSetting::automatic, 0, 0).mode() == HudMode::touch, "phone without keyboard or gamepad starts touch");
    check(HudModeSelector(HudSetting::automatic, 0, 1).mode() == HudMode::classic, "phone with a gamepad starts classic");
    check(HudModeSelector(HudSetting::touch, 1, 1).mode() == HudMode::touch, "hud=touch with a keyboard and a gamepad");
    check(HudModeSelector(HudSetting::classic, 0, 0).mode() == HudMode::classic, "hud=classic with nothing connected");

    // ---- devices coming and going, through the event feed
    {
        uint32_t keyboards = 0, pads = 0;
        HudModeSelector sel(HudSetting::automatic, keyboards, pads);
        HudInputFeed feed(sel, [&] { return keyboards; }, [&] { return pads; });
        check(sel.mode() == HudMode::touch, "start: nothing connected, touch");
        // Input never changes the HUD: only devices do.
        check(!feed.feed(event(InputEventKind::key)) && !feed.feed(event(InputEventKind::pad_button)) && !feed.feed(event(InputEventKind::pad_axis, 30000))
              && !feed.feed(event(InputEventKind::mouse_button)) && !feed.feed(event(InputEventKind::finger_down)) && sel.mode() == HudMode::touch,
              "keys, buttons, sticks, mouse and touches leave the HUD alone");
        keyboards = 1;
        check(feed.feed(event(InputEventKind::keyboard_added)) && sel.mode() == HudMode::classic, "a keyboard connected: classic");
        pads = 1;
        check(!feed.feed(event(InputEventKind::pad_added)) && sel.mode() == HudMode::classic, "a gamepad too: still classic, no change");
        keyboards = 0;
        check(!feed.feed(event(InputEventKind::keyboard_removed)) && sel.mode() == HudMode::classic, "keyboard gone, gamepad left: classic");
        pads = 0;
        check(feed.feed(event(InputEventKind::pad_removed)) && sel.mode() == HudMode::touch, "the last device gone: touch");
        check(std::string_view(sel.reason()) == "no keyboard or gamepad is connected", "the reason says why");
        pads = 2;
        check(feed.feed(event(InputEventKind::pad_added)) && sel.mode() == HudMode::classic && sel.gamepads() == 2, "a gamepad connected: classic");
        pads = 1;
        check(!feed.feed(event(InputEventKind::pad_removed)) && sel.mode() == HudMode::classic, "one of two gamepads removed: classic");
        // NUE sends one KEYBOARD_ADDED per keyboard already there at start: counting again from the platform cannot double them.
        keyboards = 1;
        check(!feed.feed(event(InputEventKind::keyboard_added)) && !feed.feed(event(InputEventKind::keyboard_added)) && sel.keyboards() == 1, "repeated added events: the count comes from the platform");
    }

    // ---- a platform whose keyboard count is not wired yet (NUE on Android today): the events alone track the keyboards
    {
        HudModeSelector sel(HudSetting::automatic, 0, 0);
        HudInputFeed feed(sel, [] { return 0u; }, [] { return 0u; });
        InputEvent added = event(InputEventKind::keyboard_added);
        added.code = 0x40000005;
        check(feed.feed(added) && sel.mode() == HudMode::classic && sel.keyboards() == 1, "a Bluetooth keyboard announced by event: classic");
        InputEvent second = added;
        second.code = 0x40000009;
        check(!feed.feed(second) && sel.keyboards() == 2, "a second keyboard");
        InputEvent removed = added;
        removed.kind = InputEventKind::keyboard_removed;
        check(!feed.feed(removed) && sel.mode() == HudMode::classic && sel.keyboards() == 1, "one of two removed: classic");
        removed.code = second.code;
        check(feed.feed(removed) && sel.mode() == HudMode::touch && sel.keyboards() == 0, "the last one removed: touch");
        check(!feed.feed(removed) && sel.keyboards() == 0, "a removal of an unknown keyboard is harmless");
    }

    // ---- forced settings never switch
    {
        uint32_t keyboards = 0, pads = 0;
        HudModeSelector sel(HudSetting::classic, keyboards, pads);
        HudInputFeed feed(sel, [&] { return keyboards; }, [&] { return pads; });
        check(!feed.feed(event(InputEventKind::pad_removed)) && sel.mode() == HudMode::classic, "hud=classic with nothing connected stays classic");
        keyboards = 1;
        HudModeSelector sel2(HudSetting::touch, 0, 0);
        HudInputFeed feed2(sel2, [&] { return keyboards; }, [&] { return pads; });
        check(!feed2.feed(event(InputEventKind::keyboard_added)) && sel2.mode() == HudMode::touch, "hud=touch ignores a keyboard being connected");
    }

    // ---- the process-wide mode
    const uint32_t g0 = hud_mode_generation();
    set_current_hud_mode(HudMode::touch);
    check(current_hud_mode() == HudMode::touch && hud_mode_generation() == g0 + 1, "published: touch");
    set_current_hud_mode(HudMode::touch);
    check(hud_mode_generation() == g0 + 1, "the same mode again is not a change");
    set_current_hud_mode(HudMode::classic);
    check(current_hud_mode() == HudMode::classic && hud_mode_generation() == g0 + 2, "published: classic");

    // ---- telling a listener (the console hub: the race HUD it gives the game follows whether the touch HUD is in use)
    {
        HudModeNotifier notifier;
        std::vector<HudMode> told;
        notifier.changed(HudMode::touch);
        check(told.empty(), "no listener yet: nothing told");
        notifier.set([&told](HudMode m) { told.push_back(m); }, HudMode::touch);
        check(told.size() == 1 && told[0] == HudMode::touch, "a new listener is told the current mode at once");
        notifier.changed(HudMode::touch);
        check(told.size() == 1, "the same mode again is not told");
        notifier.changed(HudMode::classic);
        check(told.size() == 2 && told[1] == HudMode::classic, "a gamepad connected: told classic");
        notifier.changed(HudMode::touch);
        check(told.size() == 3 && told[2] == HudMode::touch, "the gamepad gone: told touch");
        notifier.set(nullptr, HudMode::touch);
        notifier.changed(HudMode::classic);
        check(told.size() == 3, "the listener removed: nothing more told");
    }

    if (failures) { std::fprintf(stderr, "%d check(s) failed\n", failures); return 1; }
    std::printf("PASS hud_mode\n");
    return 0;
}
