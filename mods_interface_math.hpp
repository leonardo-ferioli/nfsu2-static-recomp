#pragma once
// The arithmetic of the interface layout (mods_anchor.cpp) and of the hit test that follows it, without guest memory, so it can be tested on its own
// (interface_math_tests.cpp). All coordinates are the interface's virtual space: as wide as the aspect ratio times 480 (2 / [hud_scale_x]), 480 tall.
//
// Where an interface element ends up on screen is the composition of
//   1. what the anchoring decides for it (Decision, applied to each coordinate the game hands to the screen: apply_decision), and
//   2. the front-end projection, which the interface scale (FEScale, in races) shrinks about the screen centre: centre + p * (value - centre).
// Both are affine per axis (value * scale + offset), so a whole element maps as one AxisMap per axis.
//
// The game finds the element under the mouse in its own layout (0x52d020: the pointer against the object's rectangle, before any of the above).
// When the element is drawn somewhere else, the rectangle is mapped like the element (drawn_rect) and the pointer tested against that: the same
// as mapping the pointer back through the inverse, and it stays defined for an element the HUD lab hides (scale 0).
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace nfsu2raw::mods::interface_math {

struct Extent { float min_x, max_x, min_y, max_y; };

// What happens to the element being drawn (mods_anchor.cpp decide()).
struct Decision {
    float dx = 0.0f, dy = 0.0f;                 // translation
    bool unscale_x = false, unscale_y = false;  // keeps filling the screen: undoes the scale about the centre
    float stretch_x = 1.0f;                     // backdrop: widened about the centre
    float scale = 1.0f;
    // The HUD lab (mods_hud_lab_hook.hpp): applied after everything above, about the pivot (the group's centre as the game places it, after the above).
    bool lab = false, lab_hidden = false;
    float lab_dx = 0.0f, lab_dy = 0.0f, lab_scale = 1.0f, lab_pivot_x = 0.0f, lab_pivot_y = 0.0f;
};

// The coordinate the game is handed for `value` (one axis; `center` is the screen centre on that axis).
inline float apply_decision(const Decision& d, float value, float center, bool y) {
    if (!y && d.stretch_x != 1.0f) return center + (value - center) * d.stretch_x;
    if (d.scale != 1.0f && (y ? d.unscale_y : d.unscale_x)) return center + (value - center) / d.scale;
    const float moved = value + (y ? d.dy : d.dx);
    if (!d.lab) return moved;
    const float pivot = y ? d.lab_pivot_y : d.lab_pivot_x;
    if (d.lab_hidden) return pivot;
    return pivot + (moved - pivot) * d.lab_scale + (y ? d.lab_dy : d.lab_dx);
}

// value * scale + offset.
struct AxisMap {
    float scale = 1.0f, offset = 0.0f;
    float operator()(float value) const { return value * scale + offset; }
    bool identity() const { return scale == 1.0f && offset == 0.0f; }
};

// apply_decision as an AxisMap (the same numbers, up to rounding).
inline AxisMap decision_axis(const Decision& d, float center, bool y) {
    if (!y && d.stretch_x != 1.0f) return {d.stretch_x, center * (1.0f - d.stretch_x)};
    if (d.scale != 1.0f && (y ? d.unscale_y : d.unscale_x)) return {1.0f / d.scale, center * (1.0f - 1.0f / d.scale)};
    const float shift = y ? d.dy : d.dx;
    if (!d.lab) return {1.0f, shift};
    const float pivot = y ? d.lab_pivot_y : d.lab_pivot_x;
    if (d.lab_hidden) return {0.0f, pivot};
    return {d.lab_scale, pivot * (1.0f - d.lab_scale) + shift * d.lab_scale + (y ? d.lab_dy : d.lab_dx)};
}

// The decision, then the projection's scale `projection` about the centre: where a coordinate of the element is on screen (in virtual units).
inline AxisMap drawn_axis(const Decision& d, float projection, float center, bool y) {
    const AxisMap a = decision_axis(d, center, y);
    return {projection * a.scale, projection * a.offset + center * (1.0f - projection)};
}

// The pointer (virtual units) back to the game's layout: the inverse of `map` (none when the element collapsed to a point).
inline bool inverse(const AxisMap& map, float drawn, float& value) {
    if (map.scale == 0.0f) return false;
    value = (drawn - map.offset) / map.scale;
    return true;
}

// The game's test (0x52d020): min <= value <= max on both axes.
inline bool contains(const Extent& r, float x, float y) { return x >= r.min_x && x <= r.max_x && y >= r.min_y && y <= r.max_y; }

// The rectangle where an element laid out at `r` is drawn.
inline Extent drawn_rect(const Extent& r, const AxisMap& mx, const AxisMap& my) {
    const float x0 = mx(r.min_x), x1 = mx(r.max_x), y0 = my(r.min_y), y1 = my(r.max_y);
    return {std::min(x0, x1), std::max(x0, x1), std::min(y0, y1), std::max(y0, y1)};
}

// How well two rectangles of the layout are the same element: the area they share over the area they cover together (0: they do not overlap).
// A rectangle without area (a line, a point) counts as one unit wide or tall.
inline float overlap_score(const Extent& a, const Extent& b) {
    const auto grown = [](Extent e) {
        if (e.max_x - e.min_x < 1.0f) { const float m = 0.5f * (e.min_x + e.max_x); e.min_x = m - 0.5f; e.max_x = m + 0.5f; }
        if (e.max_y - e.min_y < 1.0f) { const float m = 0.5f * (e.min_y + e.max_y); e.min_y = m - 0.5f; e.max_y = m + 0.5f; }
        return e;
    };
    const Extent p = grown(a), q = grown(b);
    const float w = std::min(p.max_x, q.max_x) - std::max(p.min_x, q.min_x), h = std::min(p.max_y, q.max_y) - std::max(p.min_y, q.min_y);
    if (!(w > 0.0f) || !(h > 0.0f)) return 0.0f;
    const float shared = w * h;
    const float total = (p.max_x - p.min_x) * (p.max_y - p.min_y) + (q.max_x - q.min_x) * (q.max_y - q.min_y) - shared;
    return total > 0.0f ? shared / total : 0.0f;
}

// The anchoring's translation for an element that starts a group (mods_anchor.cpp decide()): in the low, middle or high `zone` of each axis the pivot
// is 0, the centre or the full extent, and the element moves by (pivot - centre) * (1/s - 1), so that after the projection's scale s about the centre
// it is where it was relative to the pivot: centre + s * (x + t - centre) = pivot + s * (x - pivot).
inline void anchor_translation(const Extent& box, float width, float height, float s, float zone, float& dx, float& dy) {
    const float k = 1.0f / s - 1.0f;
    const float mid_x = 0.5f * (box.min_x + box.max_x), mid_y = 0.5f * (box.min_y + box.max_y);
    float pivot_x = 0.5f * width, pivot_y = 0.5f * height;
    if (mid_x < zone * width) pivot_x = 0.0f;
    else if (mid_x > (1.0f - zone) * width) pivot_x = width;
    if (mid_y < zone * height) pivot_y = 0.0f;
    else if (mid_y > (1.0f - zone) * height) pivot_y = height;
    dx = (pivot_x - 0.5f * width) * k;
    dy = (pivot_y - 0.5f * height) * k;
}

// The client area's top-left corner on the desktop from a window's outer rectangle (left, top, right, bottom) and its client size: the side and bottom
// borders are equal, the rest of the height above the client area is the caption. False when there is no frame or the sizes are not a frame around it.
inline bool client_corner(const int32_t outer[4], int32_t client_w, int32_t client_h, int32_t& left, int32_t& top) {
    const int32_t outer_w = outer[2] - outer[0], outer_h = outer[3] - outer[1];
    if (client_w <= 0 || client_h <= 0 || (outer_w == client_w && outer_h == client_h)) return false;
    const int32_t border = (outer_w - client_w) / 2, above = outer_h - client_h - border;
    if (border < 0 || above < border) return false;
    left = outer[0] + border;
    top = outer[1] + above;
    return true;
}

}  // namespace nfsu2raw::mods::interface_math
