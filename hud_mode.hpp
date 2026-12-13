// The two race HUDs of the port and which one is shown.
//
// classic: the game's own HUD, for a keyboard or a gamepad. touch: the HUD for a touch screen with no keyboard or gamepad in use (the touch
// controls are drawn over the game and the game's HUD makes room for them).
//
// `[touch] hud` in launcher.ini (or --hud) chooses: classic or touch keep that HUD for the whole run; auto (the default) switches live with the
// device the player uses: a touch selects the touch HUD, a key press, a gamepad button, a stick or trigger pushed past its dead zone, or a gamepad
// being connected select the classic HUD. Mouse input changes nothing (on a touch screen the touches also arrive as mouse clicks). At start auto
// picks the classic HUD when a gamepad is connected or the platform is a desktop, the touch HUD on a phone or tablet; on a phone or tablet
// unplugging the last gamepad returns to the touch HUD.
//
// The selector is plain logic (no platform calls): the launcher feeds it input events and publishes the result with set_current_hud_mode, which
// the parts that draw or move HUD pieces read once per frame.
#pragma once
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace nfsu2::hud {

enum class HudMode : uint8_t { classic, touch };
enum class HudSetting : uint8_t { automatic, classic, touch };
enum class InputSource : uint8_t { keyboard, gamepad, touch, mouse };

const char* name(HudMode);
const char* name(HudSetting);
// "auto", "classic" or "touch" (case-insensitive); false for anything else.
bool parse_hud_setting(std::string_view text, HudSetting& out);

// A stick or trigger counts as used past this many units of 32767 (drift and a resting trigger stay below it).
constexpr int32_t kAxisThreshold = 12000;

class HudModeSelector {
public:
    HudModeSelector(HudSetting setting, bool touch_platform, bool gamepad_connected);

    HudMode mode() const { return mode_; }
    HudSetting setting() const { return setting_; }
    // Why the current mode was chosen, for the log ("a touch", "a key press", "start: gamepad connected", ...).
    const char* reason() const { return reason_; }

    // Each returns true when the mode changed.
    bool on_input(InputSource source);
    bool on_axis(int32_t value);                    // a gamepad stick or trigger moved: counts as gamepad input past kAxisThreshold
    bool on_gamepad_added();
    bool on_gamepad_removed(size_t gamepads_left);

private:
    bool select(HudMode mode, const char* reason);

    HudSetting setting_;
    bool touch_platform_;
    HudMode mode_ = HudMode::classic;
    const char* reason_ = "";
};

// The HUD shown now, for the whole process. `generation` grows on every change, so a reader can notice a switch without keeping the old mode.
HudMode current_hud_mode();
uint32_t hud_mode_generation();
void set_current_hud_mode(HudMode mode);

}  // namespace nfsu2::hud
