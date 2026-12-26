// The game's icon bars (the main menu, the pause): a tap on an icon other than the selected one moves the bar to it.
//
// From translated-code-guest-re's note nfsu2-icon-bar.md (static analysis of SPEED2.EXE). The bar is an "option list" (vtable 0x79c0f4) embedded in
// its screen at screen + 0x4c; the screens with it come from the base 0x552330 (UI_Main.fng, UI_Pause.fng, UI_PauseOptionsMain.fng and about 30
// more). The screen is the package node's +0x14 (the message broadcast 0x55dc50 sends each screen its messages from there).
//   screen +0x04 char* the FNG name; +0x4c the list's vtable (0x79c0f4); +0x50 the list head (a node points at its item + 4; next = [node], previous = [node + 4] (0x51f820);
//   the end is screen + 0x50); +0x58 the selected item; +0x74 a 1-based counter of the items added; +0x78 wraps around; +0x79 vertical (0 =
//   horizontal: left / right move it); +0x7b input on; +0x114 the selected item's 1-based index.
//   item +0x0c the entry's id; +0x10 the icon's FE object; +0x20 disabled (the cursor skips it).
// An FE object's rectangle as the game's 0x51d9f0 computes it: type [obj+0x18] 1, 7, 9 (images): the centre [[obj+0x2c]+0x1c, +0x20] plus or
// minus half the size [+0x38, +0x3c]; type 5 (a group): the union of its children ([obj+0x64], next [child+4]) moved by the group's centre.
// Other types are not computed here (that icon is then not tappable). The units are those of the mouse minus the interface's middle:
// (x - [0x797d50], y - [0x78da30]), as the game's hit test 0x52d020 compares them.
// The bar's code does no picking on the icons (the game ignores a click on them); a tap on one is that many steps of the game's own menu
// actions (29 left / 30 right; 27 up / 28 down when vertical), the cursor skipping the disabled items as the game's does.
#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "race_hud.hpp"

namespace nfsu2::touchhud {

inline constexpr uint32_t kFEngNodeScreenOffset = 0x14;
inline constexpr uint32_t kOptionListVtable = 0x79c0f4;
inline constexpr uint32_t kScreenName = 0x04, kScreenList = 0x4c, kScreenListHead = 0x50, kScreenSelected = 0x58, kScreenCounter = 0x74,
                          kScreenWraps = 0x78, kScreenVertical = 0x79, kScreenInputOn = 0x7b, kScreenIndex = 0x114;
inline constexpr uint32_t kItemId = 0x0c, kItemObject = 0x10, kItemDisabled = 0x20;
inline constexpr uint32_t kObjectType = 0x18, kObjectData = 0x2c, kObjectChildren = 0x64, kObjectNext = 0x04;
inline constexpr uint32_t kDataX = 0x1c, kDataY = 0x20, kDataW = 0x38, kDataH = 0x3c;
inline constexpr uint32_t kMouseX = 0x8763d4, kMouseY = 0x8763d8;   // the game's mouse (its interface units)
inline constexpr uint32_t kInterfaceMiddleX = 0x797d50, kInterfaceMiddleY = 0x78da30;   // floats (the widescreen mod moves the x)
inline constexpr int kMaxItems = 32;

struct Rect { float x0 = 0, y0 = 0, x1 = 0, y1 = 0; };
// An FE object's rectangle (0x51d9f0's types 1, 5, 7, 9); nothing for the other types or an unreadable object.
std::optional<Rect> fe_object_rect(const GuestReader& read, uint32_t object, int depth = 0);

struct BarIcon {
    uint32_t item = 0, id = 0, object = 0, type = 0;
    bool disabled = false;
    std::optional<Rect> rect;
};
struct IconBar {
    uint32_t screen = 0, vtable = 0;
    std::string name;
    bool vertical = false, wraps = false, input_on = false;
    uint32_t counter = 0, selected_item = 0, selected_index = 0;
    std::vector<BarIcon> icons;     // in the list's order
    int selected = -1;              // the position of the selected item in `icons`
};
// Every loaded screen with an option list, in the package list's order.
std::vector<IconBar> icon_bars(const GuestReader& read);

// A tap at the game's mouse position (already moved there): the signed number of steps to the icon under it (+ = the next ones), 0 when it is
// on no icon of a bar with two icons or more, on the selected icon, on a disabled one, or when the bar takes no input. The bar is the last
// one in the package list that has the pointer on one of its icons.
struct BarStep { int steps = 0; bool vertical = false; };
// `drawn`: where a rectangle of the layout is on screen, in the same units (the widescreen layer scales and moves the menus in portrait); none: as laid out.
using DrawnRect = std::function<Rect(const Rect&)>;
BarStep icon_bar_step(const GuestReader& read, const DrawnRect& drawn = {});

// NFSU2_TOUCH_TRACE: the bars as read (for checking the note against the running game), and the pointer.
std::string describe_icon_bars(const GuestReader& read);

}  // namespace nfsu2::touchhud
