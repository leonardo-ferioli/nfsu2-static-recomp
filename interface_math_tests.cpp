// The interface layout's arithmetic (mods_interface_math.hpp): the anchoring's decisions as per-axis maps, the front-end projection's scale, and the hit
// test that maps a button's rectangle like the element drawn there (no game, no window).
//     interface_math_tests
#include "mods_interface_math.hpp"
#include <cmath>
#include <cstdio>

using namespace nfsu2raw::mods::interface_math;

namespace {
int failures = 0;
void check(bool ok, const char* what) { if (!ok) { ++failures; std::fprintf(stderr, "FAIL: %s\n", what); } }
bool near(float a, float b, float tolerance = 1e-3f) { return std::fabs(a - b) <= tolerance; }

// The virtual space at 16:9 (480 * 16 / 9 wide) and at 4:3.
constexpr float kWide = 480.0f * 16.0f / 9.0f, kTall = 480.0f;

bool same_as_apply(const Decision& d, float center, bool y) {
    const AxisMap map = decision_axis(d, center, y);
    for (float v = -200.0f; v <= 1100.0f; v += 37.5f)
        if (!near(map(v), apply_decision(d, v, center, y), 2e-3f)) return false;
    return true;
}
}  // namespace

int main() {
    // ---- each kind of decision is the same affine map as the coordinate the anchoring hands the game
    {
        Decision plain;
        check(same_as_apply(plain, kWide / 2, false) && decision_axis(plain, kWide / 2, false).identity(), "no decision: the identity");
        Decision stretch; stretch.stretch_x = kWide / 640.0f;
        check(same_as_apply(stretch, kWide / 2, false), "a widened backdrop");
        check(decision_axis(stretch, kTall / 2, true).identity(), "a backdrop is only widened");
        Decision fill; fill.scale = 0.8f; fill.unscale_x = fill.unscale_y = true;
        check(same_as_apply(fill, kWide / 2, false) && same_as_apply(fill, kTall / 2, true), "an element that fills the screen");
        Decision moved; moved.scale = 0.8f; moved.dx = -106.7f; moved.dy = 60.0f;
        check(same_as_apply(moved, kWide / 2, false) && same_as_apply(moved, kTall / 2, true), "an anchored group");
        Decision lab = moved; lab.lab = true; lab.lab_scale = 1.4f; lab.lab_dx = 12.0f; lab.lab_dy = -7.0f; lab.lab_pivot_x = 90.0f; lab.lab_pivot_y = 400.0f;
        check(same_as_apply(lab, kWide / 2, false) && same_as_apply(lab, kTall / 2, true), "a group the HUD lab moves and scales");
        Decision hidden = lab; hidden.lab_hidden = true;
        check(same_as_apply(hidden, kWide / 2, false) && decision_axis(hidden, kWide / 2, false).scale == 0.0f, "a group the HUD lab hides collapses to its pivot");
    }

    // ---- the anchoring keeps a corner element in its corner: after the projection's scale s about the centre, pivot + s * (x - pivot)
    {
        const float s = 0.8f;
        const Extent corner{780.0f, 840.0f, 420.0f, 470.0f};   // bottom right
        Decision d; d.scale = s;
        anchor_translation(corner, kWide, kTall, s, 0.30f, d.dx, d.dy);
        const AxisMap mx = drawn_axis(d, s, kWide / 2, false), my = drawn_axis(d, s, kTall / 2, true);
        check(near(mx(800.0f), kWide + s * (800.0f - kWide)) && near(my(450.0f), kTall + s * (450.0f - kTall)), "a bottom-right element keeps its corner");
        const Extent centre{400.0f, 450.0f, 220.0f, 260.0f};
        Decision c; c.scale = s;
        anchor_translation(centre, kWide, kTall, s, 0.30f, c.dx, c.dy);
        check(c.dx == 0.0f && c.dy == 0.0f, "a centre element is not moved, only scaled");
        const Extent top_left{10.0f, 60.0f, 5.0f, 40.0f};
        Decision t; t.scale = s;
        anchor_translation(top_left, kWide, kTall, s, 0.30f, t.dx, t.dy);
        check(near(drawn_axis(t, s, kWide / 2, false)(30.0f), s * 30.0f) && near(drawn_axis(t, s, kTall / 2, true)(20.0f), s * 20.0f), "a top-left element keeps its corner");
    }

    // ---- the hit test: the pointer against the rectangle mapped like the element
    {
        // A button in the bottom zone of the race's interface (FEScale 0.8, anchored to the bottom edge): the game's rectangle and the drawn one differ.
        const float s = 0.8f;
        const Extent button{390.0f, 464.0f, 380.0f, 404.0f};
        Decision d; d.scale = s;
        anchor_translation(button, kWide, kTall, s, 0.30f, d.dx, d.dy);
        const AxisMap mx = drawn_axis(d, s, kWide / 2, false), my = drawn_axis(d, s, kTall / 2, true);
        const Extent drawn = drawn_rect(button, mx, my);
        const float px = 0.5f * (drawn.min_x + drawn.max_x), py = 0.5f * (drawn.min_y + drawn.max_y);   // a click on the middle of what is drawn
        check(contains(drawn, px, py), "a click on the drawn button hits it");
        check(!contains(button, px, py), "where the game alone would place it, the same click misses");
        float gx = 0, gy = 0;
        check(inverse(mx, px, gx) && inverse(my, py, gy) && contains(button, gx, gy), "the pointer mapped back lands in the game's rectangle");
        check(near(gx, 0.5f * (button.min_x + button.max_x), 0.01f) && near(gy, 0.5f * (button.min_y + button.max_y), 0.01f), "the inverse is exact");
        const float outside_x = drawn.max_x + 2.0f;
        check(!contains(drawn, outside_x, py), "a click beside the drawn button misses");

        // The projection alone (an element the anchoring does not move): scaled about the centre.
        const Extent middle{400.0f, 460.0f, 200.0f, 230.0f};
        const Extent shrunk = drawn_rect(middle, drawn_axis(Decision{}, s, kWide / 2, false), drawn_axis(Decision{}, s, kTall / 2, true));
        check(near(shrunk.min_x, kWide / 2 + s * (400.0f - kWide / 2)) && near(shrunk.max_y, kTall / 2 + s * (230.0f - kTall / 2)), "the projection's scale about the centre");

        // A hidden group: its rectangle is a point, nothing hits it and the pointer has no inverse.
        Decision hidden; hidden.lab = true; hidden.lab_hidden = true; hidden.lab_pivot_x = 100.0f; hidden.lab_pivot_y = 100.0f;
        const AxisMap hx = drawn_axis(hidden, 1.0f, kWide / 2, false);
        const Extent gone = drawn_rect(button, hx, drawn_axis(hidden, 1.0f, kTall / 2, true));
        check(gone.min_x == gone.max_x && !contains(gone, 101.0f, 100.0f), "a hidden group is not hit beside its pivot");
        check(!inverse(hx, 100.0f, gx), "a hidden group has no inverse");
    }

    // ---- nothing changes where nothing is moved: 4:3, or a menu (no decision, projection 1), at any aspect ratio
    {
        for (const float width : {640.0f, kWide, 480.0f * 21.0f / 9.0f}) {
            const AxisMap mx = drawn_axis(Decision{}, 1.0f, width / 2, false), my = drawn_axis(Decision{}, 1.0f, kTall / 2, true);
            check(mx.identity() && my.identity(), "a menu's map is the identity");
            const Extent r{100.25f, 180.5f, 300.0f, 333.0f};
            bool same = true;
            for (float x = 90.0f; x <= 190.0f; x += 0.25f)
                for (float y = 295.0f; y <= 340.0f; y += 0.5f) same = same && contains(drawn_rect(r, mx, my), x, y) == contains(r, x, y);
            check(same, "the identity gives the game's answer at every point, edges included");
        }
    }

    // ---- which drawn element a rectangle is: shared area over covered area
    {
        const Extent a{100.0f, 200.0f, 100.0f, 150.0f};
        check(near(overlap_score(a, a), 1.0f), "the same rectangle");
        check(overlap_score(a, {300.0f, 400.0f, 100.0f, 150.0f}) == 0.0f, "rectangles apart");
        const Extent backdrop{0.0f, kWide, 0.0f, kTall}, own{110.0f, 190.0f, 105.0f, 145.0f};
        check(overlap_score(a, own) > overlap_score(a, backdrop), "a button's own picture beats the backdrop behind it");
        check(overlap_score(a, backdrop) > 0.0f, "the backdrop still overlaps (used only when nothing else does)");
        check(overlap_score({150.0f, 150.0f, 120.0f, 120.0f}, a) > 0.0f, "a point inside counts");
    }

    // ---- the mouse is measured from the client area's corner, not the outer rectangle's
    {
        int32_t left = -1, top = -1;
        const int32_t popup[4] = {0, 130, 1280, 850};
        check(!client_corner(popup, 1280, 720, left, top), "no frame: the outer corner is the client's (nothing changes)");
        const int32_t framed[4] = {100, 50, 1384, 794};                         // 2 px borders, a 22 px caption above a 1280x720 client area
        check(client_corner(framed, 1280, 720, left, top) && left == 102 && top == 72, "a frame: the client area starts inside it");
        const int32_t overlapped[4] = {100, 50, 1390, 800};                   // 5 px borders, 25 px above the client area (the Win32 layer's overlapped window)
        check(client_corner(overlapped, 1280, 720, left, top) && left == 105 && top == 75, "a thick frame and a title (25 px above the client area, border included)");
        // The game's sum: (cursor - corner) * 640 / client width. With the pointer on the client's middle it must be 320 x 240.
        const int32_t cursor_x = 102 + 640, cursor_y = 72 + 360;
        check(client_corner(framed, 1280, 720, left, top) && (cursor_x - left) * 640 / 1280 == 320 && (cursor_y - top) * 480 / 720 == 240, "the middle of the client area is the middle of 640x480");
        check((cursor_x - framed[0]) * 640 / 1280 != 320 || (cursor_y - framed[1]) * 480 / 720 != 240, "measured from the outer corner it is not");
        const int32_t odd[4] = {0, 0, 1200, 700};
        check(!client_corner(odd, 1280, 720, left, top), "an outer rectangle smaller than the client area is not a frame");
    }

    if (failures) { std::fprintf(stderr, "%d failure(s)\n", failures); return 1; }
    std::printf("interface math: all checks passed\n");
    return 0;
}
