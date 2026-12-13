// Where the touch controls go on screen. Positions and sizes come from the user's reference screen (1200 x 800, top-left corner of each button,
// "new assets touch" READMEs) and are scaled to the real screen with one factor for both axes, s = min(W / 1200, H / 800), so the buttons keep
// their shape; each button keeps its distance to the nearest left/right edge and to the nearest top/bottom edge (scaled), so on a wider or taller
// screen the controls stay where the thumbs are.
#pragma once
#include <string>
#include <vector>

namespace nfsu2::hud {

constexpr float kTouchReferenceWidth = 1200.0f, kTouchReferenceHeight = 800.0f;

struct TouchElement {
    std::string id;
    std::string image;                        // PNG, relative to the touch assets folder (the user's art, 4x)
    float x = 0, y = 0, w = 0, h = 0;         // the button on the reference screen (top-left corner and size)
    float pad = 0;                            // transparent border of the image around the button, in reference pixels (the pedals have 6)
};

struct ScreenRect { float x0 = 0, y0 = 0, x1 = 0, y1 = 0; };

// The button's rectangle on a screen of width x height pixels (the image's rectangle when with_pad).
ScreenRect place_touch_element(const TouchElement& e, float width, float height, bool with_pad = false);

// The movement controls: steering arrows (left side, bottom) and the brake and gas pedals (right side), at rest.
std::vector<TouchElement> movement_touch_elements();

}  // namespace nfsu2::hud
