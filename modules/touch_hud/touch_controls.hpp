// What the fingers on the touch controls mean for the car: steering, gas, brake, handbrake, nitro, pause, as the state of a game controller (the
// virtual gamepad the platform presents to the game as a joystick; platform/virtual_gamepad.hpp). Plain logic, tested without a window.
//
// Every finger belongs to the control it first touched; a finger that started on a steering pad steers with whichever steering pad it is on now
// (sliding from left to right without lifting works), and lets go when it leaves both. Several fingers at once (gas and steering) are the point.
// A finger on gas, nitro, brake or handbrake takes whichever of them it slides near without lifting (near: within half the control's smaller
// side; it keeps the last one away from them); a steering finger likewise between the two pads. The nitro is gas and nitro at once.
// A control is pressed while at least one finger holds it.
// The game's own HUD: the phone (an invisible area over it) is slid: up is the phone's "up" (events to take on), right its "right" (the text
// messages), held while the finger stays down after sliding; the map area is pressed while a finger is on it (a tap opens the map).
#pragma once
#include <array>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#include "touch_layout.hpp"

namespace nfsu2::touchhud {

enum class Control : uint8_t { none, steer_left, steer_right, gas, brake, handbrake, nitro, pause, phone, map, shift_up, shift_down, count };
const char* name(Control c);
Control control_of(const std::string& element_id);   // steer_left_pad / steer_left -> steer_left ...; unknown ids -> none

// The controller state the fingers give: what the virtual gamepad is set to.
struct PadOutput {
    float steer = 0;                 // -1 full left .. +1 full right
    float gas = 0, brake = 0;        // 0 .. 1
    bool handbrake = false, nitro = false, pause = false;
    uint8_t phone = 0;               // the phone slid: kPhoneUp, kPhoneRight (a gamepad's d-pad directions)
    bool map = false;                // a finger on the map
    bool shift_up = false, shift_down = false;   // the gear buttons (the game's Shift Up / Shift Down)
    bool operator==(const PadOutput&) const = default;
};

inline constexpr uint8_t kPhoneUp = 1, kPhoneRight = 2;   // the d-pad masks of platform::VirtualGamepad::set_hat (1 up, 2 right)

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
    struct Finger { Control control; float x0, y0; uint8_t slid = 0; };   // where it went down; the phone's slide once decided
    Control hit(float x, float y) const;                  // the control under the point (the nearest centre when several overlap)
    // For a sliding finger: the control of the group it is near (within `reach` of its smaller side around it), or none.
    Control nearby(float x, float y, bool (*group)(Control), float reach = 0.5f) const;
    void hold(Control c, int delta) { held_[size_t(c)] += delta; }

    std::vector<Area> areas_;
    std::vector<Control> element_controls_;
    std::unordered_map<uint32_t, Finger> fingers_;        // finger -> the control it holds now
    float phone_slide_ = 24;                              // pixels a phone finger moves before it counts as a slide
    std::array<int, size_t(Control::count)> held_{};
};

}  // namespace nfsu2::touchhud
