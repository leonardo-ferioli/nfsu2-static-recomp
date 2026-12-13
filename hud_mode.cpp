#include "hud_mode.hpp"

#include <cctype>
#include <cstdlib>

namespace nfsu2::hud {

const char* name(HudMode mode) { return mode == HudMode::touch ? "touch" : "classic"; }

const char* name(HudSetting setting) {
    switch (setting) {
    case HudSetting::classic: return "classic";
    case HudSetting::touch: return "touch";
    default: return "auto";
    }
}

bool parse_hud_setting(std::string_view text, HudSetting& out) {
    std::string_view t = text;
    while (!t.empty() && std::isspace(static_cast<unsigned char>(t.front()))) t.remove_prefix(1);
    while (!t.empty() && std::isspace(static_cast<unsigned char>(t.back()))) t.remove_suffix(1);
    auto is = [&](std::string_view word) {
        if (t.size() != word.size()) return false;
        for (size_t i = 0; i < t.size(); ++i)
            if (std::tolower(static_cast<unsigned char>(t[i])) != word[i]) return false;
        return true;
    };
    if (is("auto")) out = HudSetting::automatic;
    else if (is("classic")) out = HudSetting::classic;
    else if (is("touch")) out = HudSetting::touch;
    else return false;
    return true;
}

HudModeSelector::HudModeSelector(HudSetting setting, bool touch_platform, bool gamepad_connected)
    : setting_(setting), touch_platform_(touch_platform) {
    if (setting == HudSetting::classic) { mode_ = HudMode::classic; reason_ = "hud=classic"; }
    else if (setting == HudSetting::touch) { mode_ = HudMode::touch; reason_ = "hud=touch"; }
    else if (gamepad_connected) { mode_ = HudMode::classic; reason_ = "start: a gamepad is connected"; }
    else if (touch_platform) { mode_ = HudMode::touch; reason_ = "start: touch device, no gamepad"; }
    else { mode_ = HudMode::classic; reason_ = "start: desktop"; }
}

bool HudModeSelector::select(HudMode mode, const char* reason) {
    if (setting_ != HudSetting::automatic || mode == mode_) return false;
    mode_ = mode;
    reason_ = reason;
    return true;
}

bool HudModeSelector::on_input(InputSource source) {
    switch (source) {
    case InputSource::touch: return select(HudMode::touch, "a touch");
    case InputSource::keyboard: return select(HudMode::classic, "a key press");
    case InputSource::gamepad: return select(HudMode::classic, "a gamepad button");
    case InputSource::mouse: return false;
    }
    return false;
}

bool HudModeSelector::on_axis(int32_t value) {
    if (std::abs(value) < kAxisThreshold) return false;
    return select(HudMode::classic, "a gamepad stick or trigger");
}

bool HudModeSelector::on_gamepad_added() { return select(HudMode::classic, "a gamepad was connected"); }

bool HudModeSelector::on_gamepad_removed(size_t gamepads_left) {
    if (gamepads_left != 0 || !touch_platform_) return false;
    return select(HudMode::touch, "the last gamepad was disconnected");
}

namespace {
std::atomic<uint8_t> g_mode{static_cast<uint8_t>(HudMode::classic)};
std::atomic<uint32_t> g_generation{0};
}  // namespace

HudMode current_hud_mode() { return static_cast<HudMode>(g_mode.load(std::memory_order_acquire)); }
uint32_t hud_mode_generation() { return g_generation.load(std::memory_order_acquire); }

void set_current_hud_mode(HudMode mode) {
    if (g_mode.exchange(static_cast<uint8_t>(mode), std::memory_order_acq_rel) != static_cast<uint8_t>(mode))
        g_generation.fetch_add(1, std::memory_order_acq_rel);
}

}  // namespace nfsu2::hud
