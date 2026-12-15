// Where the touch controls go, without a window: the reference screen, scaling, edge anchoring on wider and taller screens, image padding.
#include "touch_layout.hpp"

#include <cmath>
#include <cstdio>
#include <string>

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
    // ---- the placement rule on a made-up button
    const TouchElement right_bottom{"x", "", 1000, 600, 100, 100, 10};
    ScreenRect r = place_touch_element(right_bottom, 1200, 800);
    check(near(r.x0, 1000) && near(r.y0, 600) && near(r.x1, 1100) && near(r.y1, 700), "the reference screen: the numbers as they are");
    r = place_touch_element(right_bottom, 1200, 800, true);
    check(near(r.x0, 990) && near(r.y0, 590) && near(r.x1, 1110) && near(r.y1, 710), "with the image border");
    r = place_touch_element(right_bottom, 2400, 1600);
    check(near(r.x0, 2000) && near(r.y0, 1200) && near(r.x1 - r.x0, 200), "twice the reference: doubled");
    r = place_touch_element(right_bottom, 1280, 720);   // 16:9, scale 0.9 by height
    check(near(r.x1, 1280 - 100 * 0.9f) && near(r.y1, 720 - 100 * 0.9f) && near(r.x1 - r.x0, 90), "16:9: kept at its distance to the right and bottom edges");
    const TouchElement left_top{"y", "", 20, 30, 50, 50, 0};
    r = place_touch_element(left_top, 1280, 720);
    check(near(r.x0, 18) && near(r.y0, 27), "16:9: a top-left button keeps its corner");
    r = place_touch_element(right_bottom, 1200, 1200);   // taller, scale 1 by width
    check(near(r.y1, 1200 - 100) && near(r.x0, 1000), "taller screen: stays at the bottom");

    // ---- the movement controls
    const auto els = movement_touch_elements();
    const TouchElement* lpad = find(els, "steer_left_pad");
    const TouchElement* rpad = find(els, "steer_right_pad");
    const TouchElement* left = find(els, "steer_left");
    const TouchElement* right = find(els, "steer_right");
    const TouchElement* brake = find(els, "brake");
    const TouchElement* gas = find(els, "gas");
    const TouchElement* nitro = find(els, "nitro");
    const TouchElement* handbrake = find(els, "handbrake");
    const TouchElement* pause = find(els, "pause");
    check(lpad && rpad && left && right && brake && gas && nitro && handbrake && pause && els.size() == 9,
          "steering discs and chevrons, pedals, nitro, handbrake, pause");
    if (!(lpad && rpad && left && right && brake && gas && nitro && handbrake && pause)) return 1;
    for (const auto& e : els) check(e.image.rfind("hud_aaa/", 0) == 0 && e.image.size() > 12 && e.image.compare(e.image.size() - 9, 9, "_rest.png") == 0,
                                    "every control uses its rest picture from hud_aaa/");
    // Steering: two ovals close to circles, 168 x 150, each with its own picture (drawn towards its outer end), the chevrons towards those ends.
    r = place_touch_element(*lpad, 1200, 800);
    check(near(r.x1 - r.x0, 168) && near(r.y1 - r.y0, 150) && near(0.5f * (r.x0 + r.x1), 112) && near(0.5f * (r.y0 + r.y1), 690) &&
              lpad->image == "hud_aaa/steer_pad_left_rest.png", "left pad: oval 168 x 150 at 112 / 690");
    r = place_touch_element(*rpad, 1200, 800);
    check(near(r.x1 - r.x0, 168) && near(0.5f * (r.x0 + r.x1), 240) && rpad->image == "hud_aaa/steer_pad_right_rest.png", "right pad: oval at 240, close to the left one");
    check(0.5f * (place_touch_element(*left, 1200, 800).x0 + place_touch_element(*left, 1200, 800).x1) < 112 &&
              0.5f * (place_touch_element(*right, 1200, 800).x0 + place_touch_element(*right, 1200, 800).x1) > 240,
          "chevrons towards the outer ends");
    r = place_touch_element(*gas, 1200, 800);
    // The right-hand controls: the gas large under the speedometer, the others on a circle of radius 150 around it (see touch_layout.cpp).
    const float gx = 1200 - 262, gy = 800 - 111;
    const auto centre_x = [](const ScreenRect& q) { return 0.5f * (q.x0 + q.x1); };
    const auto centre_y = [](const ScreenRect& q) { return 0.5f * (q.y0 + q.y1); };
    const auto on_arc = [&](const ScreenRect& q, float degrees) {
        const float a = degrees * 3.14159265f / 180.0f;
        return near(centre_x(q), gx + 150 * std::cos(a)) && near(centre_y(q), gy - 150 * std::sin(a));
    };
    check(near(r.y1 - r.y0, 170) && near(centre_x(r), gx) && near(centre_y(r), gy) && 800 - r.y0 < 233,
          "gas: large (170 tall), under the speedometer (which ends 233 above the bottom), not on it");
    check(1200 - r.x0 > 292, "gas: sticks out past the speedometer's left edge (292 from the right)");
    const ScreenRect gas_rect = r;
    r = place_touch_element(*brake, 1200, 800);
    check(near(r.y1 - r.y0, 72) && on_arc(r, 0) && r.x0 > gas_rect.x1, "brake: on the circle, right of the gas at its height");
    const ScreenRect hb = place_touch_element(*handbrake, 1200, 800);
    const ScreenRect nitro_rect = place_touch_element(*nitro, 1200, 800);
    check(near(hb.x1 - hb.x0, 76) && on_arc(hb, 180) && hb.x1 < gas_rect.x0, "handbrake: 76, on the circle, left of the gas at its height (mirrors the brake)");
    check(near(nitro_rect.x1 - nitro_rect.x0, 64) && on_arc(nitro_rect, 135) && nitro_rect.y1 < hb.y0 && 1200 - nitro_rect.x1 > 292,
          "nitro: 64, on the circle halfway between the handbrake and the top, clear of the speedometer");
    // Nothing overlaps another control (the two steering discs touch by design, and each chevron sits in its disc).
    for (size_t i = 0; i < els.size(); ++i)
        for (size_t j = i + 1; j < els.size(); ++j) {
            if (els[i].id.rfind("steer", 0) == 0 && els[j].id.rfind("steer", 0) == 0) continue;
            const ScreenRect a = place_touch_element(els[i], 1200, 800), b = place_touch_element(els[j], 1200, 800);
            check(a.x1 <= b.x0 || b.x1 <= a.x0 || a.y1 <= b.y0 || b.y1 <= a.y0, "no two controls on top of each other");
        }
    // The chevrons sit inside their discs.
    const ScreenRect ld = place_touch_element(*lpad, 1200, 800), lc = place_touch_element(*left, 1200, 800);
    const ScreenRect rd = place_touch_element(*rpad, 1200, 800), rc = place_touch_element(*right, 1200, 800);
    check(lc.x0 > ld.x0 && lc.x1 < ld.x1 && lc.y0 > ld.y0 && lc.y1 < ld.y1, "left chevron inside the left pad");
    check(rc.x0 > rd.x0 && rc.x1 < rd.x1 && rc.y0 > rd.y0 && rc.y1 < rd.y1, "right chevron inside the right pad");

    // ---- a phone (2400x1080, 20:9): every image on screen, nothing on top of another control
    for (const auto& e : els) {
        r = place_touch_element(e, 2400, 1080);   // the button; its picture's shadow margin may leave the screen at an edge
        check(r.x0 >= -0.01f && r.y0 >= 0 && r.x1 <= 2400.01f && r.y1 <= 1080.01f, "20:9 phone: every control on screen");
    }
    const ScreenRect b = place_touch_element(*brake, 2400, 1080), g = place_touch_element(*gas, 2400, 1080);
    check(g.x1 <= b.x0 || b.x1 <= g.x0 || g.y1 <= b.y0 || b.y1 <= g.y0, "20:9 phone: gas and brake apart");

    // ---- touch_layout.ini (the external editor's file)
    {
        std::vector<TouchElement> back;
        std::string error;
        check(parse_touch_layout(touch_layout_text(els), back, error) && back.size() == els.size(), "write and read back: same number of controls");
        bool same = back.size() == els.size();
        for (size_t i = 0; same && i < els.size(); ++i)
            same = back[i].id == els[i].id && back[i].image == els[i].image && std::fabs(back[i].x - els[i].x) < 0.01f && std::fabs(back[i].h - els[i].h) < 0.01f
                && std::fabs(back[i].pad - els[i].pad) < 0.01f && back[i].opacity == els[i].opacity;
        check(same, "write and read back: same values, same order");

        const char* text =
            "; comment\n"
            "[element gas]\nimage = pedals/gas_pedal_rest.png ; the user's pedal\nx=900\ny = 500\nw=60\nh=120\npad=4\nopacity=0.8\ncolour=red\n"
            "[something else]\nx=1\n"
            "[element dot]\nimage=@disc\nw=0\nh=-5\nopacity=3\n";
        check(parse_touch_layout(text, back, error) && back.size() == 2, "sections, comments, spaces; other sections and unknown keys ignored");
        if (back.size() == 2) {
            check(back[0].id == "gas" && back[0].image == "pedals/gas_pedal_rest.png" && near(back[0].x, 900) && near(back[0].y, 500) && near(back[0].h, 120)
                  && near(back[0].pad, 4) && near(back[0].opacity, 0.8f), "the values of a control");
            check(back[1].w >= 1 && back[1].h >= 1 && back[1].opacity == 1.0f && back[1].x == 0, "sizes at least 1, opacity at most 1, missing keys 0");
        }
        std::vector<TouchElement> keep = els;
        check(!parse_touch_layout("[element a]\nx=left\n", keep, error) && error.find("line 2") != std::string::npos && keep.size() == els.size(),
              "a value that is not a number: refused with its line, the list unchanged");
        check(!parse_touch_layout("; nothing here\n", keep, error), "no control: refused");
    }

    if (failures) { std::fprintf(stderr, "%d check(s) failed\n", failures); return 1; }
    std::printf("PASS touch_layout\n");
    return 0;
}
