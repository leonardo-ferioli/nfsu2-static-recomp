#include "touch_layout.hpp"

#include <algorithm>

namespace nfsu2::hud {

ScreenRect place_touch_element(const TouchElement& e, float width, float height, bool with_pad) {
    const float s = std::min(width / kTouchReferenceWidth, height / kTouchReferenceHeight);
    const float pad = with_pad ? e.pad : 0.0f;
    const float x = e.x - pad, y = e.y - pad, w = e.w + 2 * pad, h = e.h + 2 * pad;
    // Anchored by the button's centre: left half -> distance to the left edge, right half -> distance to the right edge (same for top / bottom).
    const bool right = e.x + 0.5f * e.w > 0.5f * kTouchReferenceWidth;
    const bool bottom = e.y + 0.5f * e.h > 0.5f * kTouchReferenceHeight;
    ScreenRect r;
    r.x0 = right ? width - (kTouchReferenceWidth - x) * s : x * s;
    r.y0 = bottom ? height - (kTouchReferenceHeight - y) * s : y * s;
    r.x1 = r.x0 + w * s;
    r.y1 = r.y0 + h * s;
    return r;
}

std::vector<TouchElement> movement_touch_elements() {
    // Steering arrows: 116 x 116, "left side, bottom" (README); no exact spot was given, so 24 reference pixels from the left and bottom edges, 24 apart.
    // Pedals: the spots the README gives (brake 928,666 112x104; gas 1064,590 96x180), images with 6 px of transparent border.
    return {
        {"steer_left", "arrows/steer_left_rest.png", 24, 660, 116, 116, 0},
        {"steer_right", "arrows/steer_right_rest.png", 164, 660, 116, 116, 0},
        {"brake", "pedals/brake_pedal_rest.png", 928, 666, 112, 104, 6},
        {"gas", "pedals/gas_pedal_rest.png", 1064, 590, 96, 180, 6},
    };
}

}  // namespace nfsu2::hud
