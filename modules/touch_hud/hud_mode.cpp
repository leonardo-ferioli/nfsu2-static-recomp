#include "hud_mode.hpp"

#include <cctype>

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

HudMode mode_for_devices(uint32_t keyboards, uint32_t gamepads) {
    return keyboards > 0 || gamepads > 0 ? HudMode::classic : HudMode::touch;
}

HudModeSelector::HudModeSelector(HudSetting setting, uint32_t keyboards, uint32_t gamepads)
    : setting_(setting), keyboards_(keyboards), gamepads_(gamepads) {
    decide();
}

void HudModeSelector::decide() {
    if (setting_ == HudSetting::classic) { mode_ = HudMode::classic; reason_ = "hud=classic"; return; }
    if (setting_ == HudSetting::touch) { mode_ = HudMode::touch; reason_ = "hud=touch"; return; }
    mode_ = mode_for_devices(keyboards_, gamepads_);
    if (keyboards_ > 0 && gamepads_ > 0) reason_ = "a keyboard and a gamepad are connected";
    else if (keyboards_ > 0) reason_ = "a keyboard is connected";
    else if (gamepads_ > 0) reason_ = "a gamepad is connected";
    else reason_ = "no keyboard or gamepad is connected";
}

bool HudModeSelector::on_devices(uint32_t keyboards, uint32_t gamepads) {
    const HudMode before = mode_;
    keyboards_ = keyboards;
    gamepads_ = gamepads;
    decide();
    return mode_ != before;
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

void HudModeNotifier::set(Sink sink, HudMode now) {
    std::lock_guard<std::mutex> lock(mutex_);
    sink_ = std::move(sink);
    told_ = false;
    if (!sink_) return;
    sink_(now);
    told_ = true;
    last_ = now;
}

void HudModeNotifier::changed(HudMode now) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!sink_ || (told_ && last_ == now)) return;
    sink_(now);
    told_ = true;
    last_ = now;
}

}  // namespace nfsu2::hud
