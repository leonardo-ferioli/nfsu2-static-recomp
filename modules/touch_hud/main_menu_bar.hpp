// The main menu's icon bar (UI_Main.fng): a tap on an icon beside the selected one moves the bar to it.
//
// The main menu's screen (its handler 0x55dfa0) keeps a list of mouse regions at [screen + 0x4c]. On a poll with no press its hover routine
// (0x52d4f0) lights the region under the pointer (region +0x0c); on a press (0x55de00) the region hit scrolls the bar (flags +0x1c bit 1 or 2:
// the arrows) or opens the selected item. The icons beside the selected one are no region: the game does nothing when they are clicked, even
// with a mouse. So: when the pointer went to the finger and the game lit no region of that screen, a finger beside the selected icon (the
// middle of the interface, [0x797d50]) is one step of the bar toward it, with the game's own menu actions (29 left, 30 right).
// The package list: race_hud.hpp. A package's node in the list holds the package at +0x0c and its screen at +0x14 (the message broadcast
// 0x55dc50 sends each screen its messages from there).
#pragma once

#include <cstdint>
#include <optional>
#include <string>

#include "race_hud.hpp"

namespace nfsu2::touchhud {

inline constexpr uint32_t kFEngNodeScreenOffset = 0x14;
inline constexpr uint32_t kScreenRegionsOffset = 0x4c;     // the list head: a link to the first region's +4
inline constexpr uint32_t kRegionNextOffset = 0x04;
inline constexpr uint32_t kRegionLitOffset = 0x0c;
inline constexpr uint32_t kRegionEnabledOffset = 0x18;
inline constexpr uint32_t kRegionFlagsOffset = 0x1c;       // bit 0 / bit 1: an arrow of the bar
inline constexpr uint32_t kMouseX = 0x8763d4;              // the game's mouse x (its interface units)
inline constexpr uint32_t kInterfaceMiddleX = 0x797d50;    // float: the interface's middle (the widescreen mod moves it)
inline constexpr float kSelectedHalfWidth = 60.0f;         // the selected icon's half width, about (interface units)
inline constexpr int kMaxRegions = 64;

struct MainMenuBar {
    bool loaded = false;     // the main menu's screen is there, with its arrows
    bool lit = false;        // a region of it is lit (the pointer is on an arrow or the selected icon)
};
MainMenuBar main_menu_bar(const GuestReader& read);

// After the pointer went to a finger: -1 one step left, +1 one step right, 0 the game's own click (not the main menu, a region lit, or a finger
// on the selected icon).
int main_menu_bar_step(const GuestReader& read);

// NFSU2_TOUCH_TRACE: what the above reads (each package's screen; the main menu's regions: lit, enabled, flags; the pointer and the middle).
std::string describe_main_menu_bar(const GuestReader& read);

}  // namespace nfsu2::touchhud
