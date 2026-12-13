// Feeds the platform's input events to the HUD selector (hud_mode.hpp). Kept apart from the selector so the selector stays free of platform types.
#pragma once
#include "hud_mode.hpp"
#include "platform/input.hpp"

#include <algorithm>
#include <vector>

namespace nfsu2::hud {

// Tracks the connected gamepads from the event stream (to know when the last one goes) and passes each event to the selector.
class HudInputFeed {
public:
    HudInputFeed(HudModeSelector& selector, std::vector<platform::GamepadId> connected) : selector_(selector), pads_(std::move(connected)) {}

    // True when the event changed the HUD mode.
    bool feed(const platform::InputEvent& e) {
        using platform::InputEventKind;
        switch (e.kind) {
        case InputEventKind::finger_down: return selector_.on_input(InputSource::touch);
        case InputEventKind::key: return e.value != 0 && selector_.on_input(InputSource::keyboard);
        case InputEventKind::pad_button: return e.value != 0 && selector_.on_input(InputSource::gamepad);
        case InputEventKind::pad_hat: return e.value != 0 && selector_.on_input(InputSource::gamepad);
        case InputEventKind::pad_axis: return selector_.on_axis(e.value);
        case InputEventKind::pad_added:
            if (std::find(pads_.begin(), pads_.end(), e.pad) == pads_.end()) pads_.push_back(e.pad);
            return selector_.on_gamepad_added();
        case InputEventKind::pad_removed:
            pads_.erase(std::remove(pads_.begin(), pads_.end(), e.pad), pads_.end());
            return selector_.on_gamepad_removed(pads_.size());
        case InputEventKind::mouse_button: case InputEventKind::mouse_motion: case InputEventKind::mouse_wheel:
            return selector_.on_input(InputSource::mouse);
        default: return false;
        }
    }
    size_t gamepads() const { return pads_.size(); }

private:
    HudModeSelector& selector_;
    std::vector<platform::GamepadId> pads_;
};

}  // namespace nfsu2::hud
