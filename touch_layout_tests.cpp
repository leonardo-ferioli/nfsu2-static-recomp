// Where the touch controls go, without a window: the reference screen, scaling, edge anchoring on wider and taller screens, image padding.
#include "touch_layout.hpp"

#include <cmath>
#include <cstdio>

using namespace nfsu2::hud;

namespace {
int failures = 0;
void check(bool ok, const char* what) {
    if (!ok) { std::fprintf(stderr, "FAIL %s\n", what); ++failures; }
}
bool near(float a, float b) { return std::fabs(a - b) < 0.01f; }
const TouchElement* find(const std::vector<TouchElement>& v, const char* id) {
    for (const auto& e : v) if (e.id == id) return &e;
    return nullptr;
}
}  // namespace

int main() {
    const auto els = movement_touch_elements();
    const TouchElement* left = find(els, "steer_left");
    const TouchElement* right = find(els, "steer_right");
    const TouchElement* brake = find(els, "brake");
    const TouchElement* gas = find(els, "gas");
    check(left && right && brake && gas && els.size() == 4, "the movement controls: two arrows and two pedals");
    if (!(left && right && brake && gas)) return 1;

    // ---- the reference screen: the README's numbers as they are
    ScreenRect r = place_touch_element(*brake, 1200, 800);
    check(near(r.x0, 928) && near(r.y0, 666) && near(r.x1, 1040) && near(r.y1, 770), "brake at 928,666 112x104 on 1200x800");
    r = place_touch_element(*gas, 1200, 800);
    check(near(r.x0, 1064) && near(r.y0, 590) && near(r.x1, 1160) && near(r.y1, 770), "gas at 1064,590 96x180");
    r = place_touch_element(*gas, 1200, 800, true);
    check(near(r.x0, 1058) && near(r.y0, 584) && near(r.x1, 1166) && near(r.y1, 776), "the gas image has 6 px of border around the button");
    r = place_touch_element(*left, 1200, 800);
    check(near(r.x0, 24) && near(r.y1, 776) && near(r.x1 - r.x0, 116), "left arrow 24 px from the left and bottom edges, 116 wide");

    // ---- twice the reference: everything doubles
    r = place_touch_element(*brake, 2400, 1600);
    check(near(r.x0, 1856) && near(r.y0, 1332) && near(r.x1 - r.x0, 224), "2400x1600: doubled");

    // ---- a wider screen (1280x720, 16:9): scale 0.9 by height; right-hand controls keep their distance to the right edge
    r = place_touch_element(*gas, 1280, 720);
    check(near(r.x1, 1280 - 40 * 0.9f) && near(r.y1, 720 - 30 * 0.9f) && near(r.x1 - r.x0, 96 * 0.9f), "16:9: gas 36 px from the right edge, scale 0.9");
    r = place_touch_element(*left, 1280, 720);
    check(near(r.x0, 24 * 0.9f) && near(r.y1, 720 - 24 * 0.9f), "16:9: left arrow keeps its corner");

    // ---- a taller screen (1200x1200): scale 1 by width; bottom controls stay at the bottom
    r = place_touch_element(*brake, 1200, 1200);
    check(near(r.y1, 1200 - 30) && near(r.x0, 928), "taller screen: brake 30 px from the bottom");

    // ---- a phone (2400x1080, 20:9): scale 1.35, nothing overlaps or leaves the screen
    for (const auto& e : els) {
        r = place_touch_element(e, 2400, 1080, true);
        check(r.x0 >= 0 && r.y0 >= 0 && r.x1 <= 2400 && r.y1 <= 1080, "20:9 phone: every image on screen");
    }
    const ScreenRect a = place_touch_element(*left, 2400, 1080), b = place_touch_element(*right, 2400, 1080);
    check(a.x1 < b.x0, "the two arrows do not overlap");
    const ScreenRect br = place_touch_element(*brake, 2400, 1080), g = place_touch_element(*gas, 2400, 1080);
    check(br.x1 < g.x0, "brake left of gas");

    if (failures) { std::fprintf(stderr, "%d check(s) failed\n", failures); return 1; }
    std::printf("PASS touch_layout\n");
    return 0;
}
