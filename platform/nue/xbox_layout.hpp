#pragma once
// A pad of NUE's built-in list (nue-engine src/core/internal/known_pads.h: pads SDL's database lacks, the first one the 8BitDo SN30 Pro for
// Android) is an Xbox 360 pad to NUE, but it numbers its raw buttons in its own way. The game reads the raw buttons through DirectInput and knows
// the Xbox pad's order, as do the widescreen fix's button mapping and the console hub's icons, so such a pad is given in that order: the layout of
// VirtualGamepad, of the XInput host and of NUE's own DirectInput layer. Every other pad keeps its raw layout.
#include "nue/nue.h"
#include "platform/input.hpp"

namespace nfsu2::platform::nue_backend {

constexpr uint32_t kXboxAxes = 6, kXboxButtons = 10, kXboxHats = 1;

// A B X Y LB RB Back Start L3 R3; left stick, right stick, triggers; the d-pad is the hat (1 up, 2 right, 4 down, 8 left).
inline GamepadState xbox_layout(const nue_gamepad_state& s) {
    constexpr nue_gamepad_axis axes[kXboxAxes] = {NUE_PAD_AXIS_LEFTX, NUE_PAD_AXIS_LEFTY, NUE_PAD_AXIS_RIGHTX, NUE_PAD_AXIS_RIGHTY,
                                                  NUE_PAD_AXIS_LEFT_TRIGGER, NUE_PAD_AXIS_RIGHT_TRIGGER};
    constexpr nue_gamepad_button buttons[kXboxButtons] = {NUE_PAD_SOUTH, NUE_PAD_EAST, NUE_PAD_WEST, NUE_PAD_NORTH, NUE_PAD_LEFT_SHOULDER,
                                                          NUE_PAD_RIGHT_SHOULDER, NUE_PAD_BACK, NUE_PAD_START, NUE_PAD_LEFT_STICK, NUE_PAD_RIGHT_STICK};
    constexpr nue_gamepad_button hat[4] = {NUE_PAD_DPAD_UP, NUE_PAD_DPAD_RIGHT, NUE_PAD_DPAD_DOWN, NUE_PAD_DPAD_LEFT};
    GamepadState out;
    for (uint32_t i = 0; i < kXboxAxes; ++i) out.axes[i] = s.axes[axes[i]];
    for (uint32_t i = 0; i < kXboxButtons; ++i) if (s.buttons & (1u << buttons[i])) out.buttons |= 1u << i;
    for (uint32_t i = 0; i < 4; ++i) if (s.buttons & (1u << hat[i])) out.hats[0] |= uint8_t(1u << i);
    return out;
}

}  // namespace nfsu2::platform::nue_backend
