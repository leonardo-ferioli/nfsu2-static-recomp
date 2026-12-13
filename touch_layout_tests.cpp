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
    check(lpad && rpad && left && right && brake && gas && els.size() == 6, "two steering discs, two chevrons, two pedals");
    if (!(lpad && rpad && left && right && brake && gas)) return 1;
    // Measured on the capture (fractions of its height, brought to 800 tall).
    r = place_touch_element(*lpad, 1200, 800);
    check(near(r.x0, 0) && near(0.5f * (r.y0 + r.y1), 672) && near(r.x1 - r.x0, 214), "left disc: radius 107, touching the left edge, centre 128 above the bottom");
    r = place_touch_element(*rpad, 1200, 800);
    check(near(0.5f * (r.x0 + r.x1), 313), "right disc centre 313 from the left edge");
    r = place_touch_element(*gas, 1200, 800);
    check(near(r.y1 - r.y0, 82) && near(1200 - 0.5f * (r.x0 + r.x1), 252) && near(800 - 0.5f * (r.y0 + r.y1), 167), "gas (RT): 82 tall, centre 252 from the right, 167 from the bottom");
    const ScreenRect gas_rect = r;
    r = place_touch_element(*brake, 1200, 800);
    check(near(r.y1 - r.y0, 53) && near(1200 - 0.5f * (r.x0 + r.x1), 252) && near(800 - 0.5f * (r.y0 + r.y1), 60), "brake: 53 tall, centre 252 from the right, 60 from the bottom");
    check(gas_rect.y1 < r.y0 && near(0.5f * (gas_rect.x0 + gas_rect.x1), 0.5f * (r.x0 + r.x1)), "the gas sits right above the brake, on the same centre line");
    check(near((gas->w) / (gas->h), 96.0f / 180.0f) && near(brake->w / brake->h, 112.0f / 104.0f), "the pedals keep the user's art's proportions");
    // The chevrons sit inside their discs.
    const ScreenRect ld = place_touch_element(*lpad, 1200, 800), lc = place_touch_element(*left, 1200, 800);
    const ScreenRect rd = place_touch_element(*rpad, 1200, 800), rc = place_touch_element(*right, 1200, 800);
    check(lc.x0 > ld.x0 && lc.x1 < ld.x1 && lc.y0 > ld.y0 && lc.y1 < ld.y1, "left chevron inside the left disc");
    check(rc.x0 > rd.x0 && rc.x1 < rd.x1 && rc.y0 > rd.y0 && rc.y1 < rd.y1, "right chevron inside the right disc");

    // ---- a phone (2400x1080, 20:9): every image on screen, nothing on top of another control
    for (const auto& e : els) {
        r = place_touch_element(e, 2400, 1080, true);
        check(r.x0 >= -0.01f && r.y0 >= 0 && r.x1 <= 2400 && r.y1 <= 1080, "20:9 phone: every image on screen");
    }
    const ScreenRect b = place_touch_element(*brake, 2400, 1080), g = place_touch_element(*gas, 2400, 1080);
    check(g.y1 < b.y0, "20:9 phone: gas above the brake, not on top of it");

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
