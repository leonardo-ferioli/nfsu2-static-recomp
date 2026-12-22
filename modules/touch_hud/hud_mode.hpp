// The two race HUDs of the port and which one is shown.
//
// classic: the game's own HUD, for a keyboard or a gamepad. touch: the HUD for a touch screen (the touch controls are drawn over the game and the
// game's HUD makes room for them).
//
// `[touch] hud` in launcher.ini (or --hud) chooses: classic or touch keep that HUD for the whole run; auto (the default) follows the devices that are
// connected: a hardware keyboard or a gamepad connected -> classic, neither -> touch. It is decided at start and again whenever a keyboard or a
// gamepad is connected or disconnected; touching the screen or pressing keys does not change it. An on-screen keyboard is not a keyboard (NUE's
// nue_keyboard_get_count counts hardware keyboards only). A laptop's built-in keyboard counts, so a touch-screen laptop shows the classic HUD unless
// hud=touch is set.
//
// The selector is plain logic (no platform calls): the launcher gives it the device counts and publishes the result with set_current_hud_mode,
// which the parts that draw or move HUD pieces read once per frame.
#pragma once
#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string_view>

namespace nfsu2::hud {

enum class HudMode : uint8_t { classic, touch };
enum class HudSetting : uint8_t { automatic, classic, touch };

const char* name(HudMode);
const char* name(HudSetting);
// "auto", "classic" or "touch" (case-insensitive); false for anything else.
bool parse_hud_setting(std::string_view text, HudSetting& out);

// The automatic choice for these connected devices.
HudMode mode_for_devices(uint32_t keyboards, uint32_t gamepads);

class HudModeSelector {
public:
    HudModeSelector(HudSetting setting, uint32_t keyboards, uint32_t gamepads);

    HudMode mode() const { return mode_; }
    HudSetting setting() const { return setting_; }
    uint32_t keyboards() const { return keyboards_; }
    uint32_t gamepads() const { return gamepads_; }
    // Why the current mode was chosen, for the log ("a keyboard is connected", "hud=touch", ...).
    const char* reason() const { return reason_; }

    // The connected devices changed (a keyboard or a gamepad came or went). True when the mode changed.
    bool on_devices(uint32_t keyboards, uint32_t gamepads);

private:
    void decide();

    HudSetting setting_;
    uint32_t keyboards_ = 0, gamepads_ = 0;
    HudMode mode_ = HudMode::classic;
    const char* reason_ = "";
};

// The HUD shown now, for the whole process. `generation` grows on every change, so a reader can notice a switch without keeping the old mode.
HudMode current_hud_mode();
uint32_t hud_mode_generation();
void set_current_hud_mode(HudMode mode);

// Tells one listener the HUD mode: once with the current mode when the listener is set, then on every change. Thread-safe: set() and changed()
// may run on different threads; the listener is called under a lock, so it must not call set() (it may read current_hud_mode()).
class HudModeNotifier {
public:
    using Sink = std::function<void(HudMode mode)>;
    void set(Sink sink, HudMode now);   // an empty sink stops the calls
    void changed(HudMode now);          // a mode the listener was already told is not told again
private:
    std::mutex mutex_;
    Sink sink_;
    bool told_ = false;
    HudMode last_ = HudMode::classic;
};

}  // namespace nfsu2::hud
