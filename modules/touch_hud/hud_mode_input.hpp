// Feeds the platform's device events to the HUD selector (hud_mode.hpp). Kept apart from the selector so the selector stays free of platform types.
#pragma once
#include "hud_mode.hpp"
#include "platform/input.hpp"

#include <algorithm>
#include <cstdint>
#include <functional>
#include <set>
#include <utility>

namespace nfsu2::hud {

// When a keyboard or a gamepad is connected or disconnected, gives the selector the device counts again. Every other event (keys, touches,
// sticks, the mouse) leaves the HUD as it is.
//
// Keyboards are counted two ways and the larger wins: the platform's count (Input::keyboards, NUE's nue_keyboard_get_count) and the keyboards
// seen in the events (one keyboard_added per keyboard present at start and per connection, keyboard_removed per disconnection). The events alone
// are enough where the platform count is not wired yet (NUE on Android delivers the events before its count includes those keyboards).
class HudInputFeed {
public:
    using Count = std::function<uint32_t()>;
    HudInputFeed(HudModeSelector& selector, Count keyboards, Count gamepads)
        : selector_(selector), keyboards_(std::move(keyboards)), gamepads_(std::move(gamepads)) {}

    // True when the event changed the HUD mode.
    bool feed(const platform::InputEvent& e) {
        using platform::InputEventKind;
        switch (e.kind) {
        case InputEventKind::keyboard_added: seen_keyboards_.insert(e.code); break;
        case InputEventKind::keyboard_removed: seen_keyboards_.erase(e.code); break;
        case InputEventKind::pad_added: case InputEventKind::pad_removed: break;
        default: return false;
        }
        return selector_.on_devices(keyboards(), gamepads_());
    }
    uint32_t keyboards() const { return std::max(keyboards_(), uint32_t(seen_keyboards_.size())); }

private:
    HudModeSelector& selector_;
    Count keyboards_, gamepads_;
    std::set<uint32_t> seen_keyboards_;
};

}  // namespace nfsu2::hud
