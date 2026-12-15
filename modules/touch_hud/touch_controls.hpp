// What the fingers on the touch controls mean for the car: steering, gas, brake, handbrake, nitro, pause, as the state of a game controller (the
// virtual gamepad the platform presents to the game as a joystick; platform/virtual_gamepad.hpp). Plain logic, tested without a window.
//
// Every finger belongs to the control it first touched; a finger that started on a steering pad steers with whichever steering pad it is on now
// (sliding from left to right without lifting works), and lets go when it leaves both. Several fingers at once (gas and steering) are the point.
// A control is pressed while at least one finger holds it.
#pragma once
#include <array>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#include "touch_layout.hpp"

namespace nfsu2::touchhud {

enum class Control : uint8_t { none, steer_left, steer_right, gas, brake, handbrake, nitro, pause, count };
const char* name(Control c);
Control control_of(const std::string& element_id);   // steer_left_pad / steer_left -> steer_left ...; unknown ids -> none

// The controller state the fingers give: what the virtual gamepad is set to.
struct PadOutput {
    float steer = 0;                 // -1 full left .. +1 full right
    float gas = 0, brake = 0;        // 0 .. 1
    bool handbrake = false, nitro = false, pause = false;
    bool operator==(const PadOutput&) const = default;
};

class TouchControls {
public:
    // The controls on a screen of `width` x `height` pixels (the same placement the overlay draws with). Fingers held keep their control.
    void set_layout(const std::vector<hud::TouchElement>& elements, float width, float height);

    // Fingers in screen pixels. Returns true when the output or the pressed controls changed.
    bool finger_down(uint32_t finger, float x, float y);
    bool finger_motion(uint32_t finger, float x, float y);
    bool finger_up(uint32_t finger);
    bool release_all();                                   // the race HUD went away: every finger lets go

    PadOutput output() const;
    bool pressed(Control c) const { return held_[size_t(c)] > 0; }
    bool element_pressed(size_t element) const;           // for the pressed pictures, by index in the layout

private:
    struct Area { Control control; hud::ScreenRect rect; };
    Control hit(float x, float y) const;                  // the control under the point (the nearest centre when several overlap)
    void hold(Control c, int delta) { held_[size_t(c)] += delta; }

    std::vector<Area> areas_;
    std::vector<Control> element_controls_;
    std::unordered_map<uint32_t, Control> fingers_;       // finger -> the control it holds now
    std::array<int, size_t(Control::count)> held_{};
};

}  // namespace nfsu2::touchhud
