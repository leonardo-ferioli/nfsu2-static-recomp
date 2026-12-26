// The portrait mode: the game on a screen taller than it is wide (a phone held upright), drawn over the whole screen. Plain arithmetic, tested
// without the game (portrait_tests.cpp); the widescreen layer (mods_*.cpp) and the touch HUD ask it what changes on such a screen.
//
// The game was made for 4:3. The widescreen fix keeps the height and gives a wider screen more width; carried to a 9:20 phone that would leave 216 of
// the interface's 640 units and a third of the view. Portrait turns it round:
//  - the interface keeps its 640 units across the screen, so everything is drawn at (aspect ratio / (4:3)) of its size about the screen's centre: the
//    menus are the original 4:3 picture in the middle; in a race the pieces of the HUD go to the top and the bottom of the screen;
//  - the camera moves neither nearer nor farther: its angle opens, the same on both axes (nothing is deformed, and the game culls with the same matrix).
// Off (the default) or on a screen that is not taller than wide, nothing here applies.
#pragma once
#include <algorithm>
#include <cmath>

namespace nfsu2::portrait {

inline constexpr float kOriginalAspect = 4.0f / 3.0f;
inline constexpr float kLayoutWidth = 640.0f, kLayoutHeight = 480.0f;   // the game's own interface

inline bool active(bool enabled, float width, float height) { return enabled && width > 0.0f && height > width; }

// What the interface is scaled by (about the centre) for its 640 units to fill the width.
inline float interface_scale(float aspect) { return aspect / kOriginalAspect; }

// The interface's space is 480 * aspect units wide and the 640-unit layout is centred on it: what its x = 0 is there (negative in portrait).
inline float layout_left(float virtual_width) { return 0.5f * (virtual_width - kLayoutWidth); }

// The front end's scenery is a set that ends a little above what 4:3 shows: measured in the main menu, its sky stops at 1.975 times the original height
// and there is only the flat clear colour beyond. The camera opens no further than this, so the set reaches the top of the screen.
inline constexpr float kFrontEndMaxZoomOut = 1.9f;

// How much wider the camera sees, on both axes. The front end keeps as much of 4:3's width as its scenery allows (above); the sides beyond are cut. In a
// race all the width would be a fish eye (at 9:20, three times the height), so the loss is shared: the geometric mean between keeping the original
// height and keeping the original width. `camera` is the player's taste (1: as computed; larger sees more).
inline float camera_zoom_out(float aspect, bool racing, float camera) {
    const float full = kOriginalAspect / aspect;
    if (full <= 1.0f) return 1.0f;
    return racing ? std::clamp(std::sqrt(full) * camera, 1.0f, std::max(full, 1.0f)) : std::min(full, kFrontEndMaxZoomOut);
}

// The menus keep the original picture's place, and the screen goes on above and below it: what the game leaves there (parked pieces, texts of its
// developers) was never on a screen. A piece with nothing inside the picture's 480 units is not to be drawn, nor touched.
inline bool outside_picture(float min_y, float max_y) { return max_y <= 0.0f || min_y >= kLayoutHeight; }

// The menus' frame: a strip with the title and the icon bar (units 13..168 of the 480), one with the buttons (429..480) and the panels between them. On an
// upright screen the first goes to the top and the second half way between the middle and the bottom, near the thumb; the rest, the car above all, keeps the
// middle. Both strips are known by their dark background, so a screen without them (a dialog, a loading picture) is left as the game places it.
// Just over the buttons the game shows a car's figures and the song that starts (units 350..427): they go down with the buttons, unless a panel (the
// track's map, a list) fills the middle.
enum class MenuPart { other, header, buttons, window, panel };   // window: a dialog as tall as the picture; its corners lie where the strips are
inline constexpr float kHeaderEnd = 169.0f, kButtonsStart = 427.0f, kFiguresStart = 348.0f, kHeaderMargin = 12.0f, kButtonsShare = 0.5f;

// What a piece says about the screen: the background of one of the strips, a window, or nothing.
inline MenuPart menu_background(float min_x, float max_x, float min_y, float max_y) {
    const float w = max_x - min_x, h = max_y - min_y;
    if (w > 540.0f && w <= kLayoutWidth && h > 380.0f && h < 450.0f) return MenuPart::window;
    if (w > 540.0f && w < 600.0f && h >= 115.0f && h <= 162.0f && max_y <= kHeaderEnd) return MenuPart::header;
    if (w > 540.0f && w < 600.0f && h > 100.0f && min_y > 100.0f && max_y > 400.0f) return MenuPart::panel;
    if (w > 400.0f && w < 600.0f && h >= 45.0f && h <= 60.0f && min_y >= kButtonsStart) return MenuPart::buttons;
    return MenuPart::other;
}

// The vertical translation of a menu's piece (interface units, before the projection's scale s), given which strips the screen has.
inline float menu_translation(float min_y, float max_y, bool header, bool buttons, bool panel, float s, float inset) {
    const float free = 0.5f * kLayoutHeight * (1.0f / s - 1.0f);   // above the original picture, and below it
    if (free <= 0.0f) return 0.0f;
    if (header && max_y <= kHeaderEnd) return std::min(0.0f, -free + kHeaderMargin + inset / s);
    if (buttons && min_y >= (panel ? kButtonsStart : kFiguresStart)) return kButtonsShare * free;
    return 0.0f;
}

enum class Edge { zone, top, middle, bottom };   // zone: the edge the piece is near to in the original layout

// The vertical translation (in interface units, before the projection's scale s about the centre) that puts a HUD piece at the same distance, scaled, from
// its edge of the tall screen. `inset`: units of the screen's top kept free (the camera's cutout).
inline float edge_translation(float mid_y, float s, float zone, Edge edge, float inset) {
    if (edge == Edge::zone) edge = mid_y < zone * kLayoutHeight ? Edge::top : mid_y > (1.0f - zone) * kLayoutHeight ? Edge::bottom : Edge::middle;
    const float half = 0.5f * kLayoutHeight * (1.0f / s - 1.0f);
    if (edge == Edge::top) return -half + inset / s;
    if (edge == Edge::bottom) return half;
    return 0.0f;
}

// The top inset, given as a share of the screen's width (what the layouts scale with), in interface units (480 are the screen's height).
inline float inset_units(float share_of_width, float aspect) { return share_of_width * aspect * kLayoutHeight; }

}  // namespace nfsu2::portrait
