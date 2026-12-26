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
    const TouchElement middle_top{"pause", "", 568, 24, 64, 64, 0};   // centred across
    r = place_touch_element(middle_top, 1280, 720);
    check(near(0.5f * (r.x0 + r.x1), 640) && near(r.y0, 24 * 0.9f) && near(r.x1 - r.x0, 64 * 0.9f), "16:9: a centred button stays in the middle");
    r = place_touch_element(middle_top, 2400, 1080);
    check(near(0.5f * (r.x0 + r.x1), 1200), "20:9: a centred button stays in the middle");
    const TouchElement almost{"z", "", 570, 24, 64, 64, 0};          // two units right of the middle: anchored to the right edge as before
    r = place_touch_element(almost, 1280, 720);
    check(near(r.x1, 1280 - (1200 - 634) * 0.9f), "off the middle: the nearer edge as before");

    // ---- a layout for another reference screen (portrait)
    {
        std::vector<TouchElement> upright, again;
        std::string error;
        const std::string text = "[screen]\nwidth=1200\nheight=2133\n[element gas]\nx=1010\ny=1772\nw=150\nh=271\n[element pause]\nx=552\ny=24\nw=96\nh=96\n";
        check(parse_touch_layout(text, upright, error) && upright.size() == 2 && near(upright[0].screen_h, 2133), "[screen] gives the reference screen");
        ScreenRect g = place_touch_element(upright[0], 1080, 2400);
        check(near(g.x1, 1080 - 40 * 0.9f) && near(g.y1, 2400 - 90 * 0.9f) && near(g.x1 - g.x0, 135), "20:9 upright: the gas keeps the bottom right corner");
        set_touch_top_inset(0.1f);
        ScreenRect p = place_touch_element(upright[1], 1080, 2400);
        check(near(p.y0, 24 * 0.9f + 108) && near(0.5f * (p.x0 + p.x1), 540), "the pause starts below the cutout");
        check(near(place_touch_element(upright[0], 1080, 2400).y1, g.y1), "the cutout moves nothing at the bottom");
        check(near(place_touch_element(middle_top, 1280, 720).y0, 24 * 0.9f), "a wide screen has no top inset");
        set_touch_top_inset(0.0f);
        check(parse_touch_layout(touch_layout_text(upright), again, error) && near(again[1].screen_w, 1200) && near(again[1].screen_h, 2133), "the reference screen survives the file");
        check(!parse_touch_layout("[screen]\nheight=0\n[element gas]\nx=1\n", again, error), "a bad reference screen is refused");
    }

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
    const TouchElement* phone = find(els, "phone");
    const TouchElement* map = find(els, "map");
    check(lpad && rpad && left && right && brake && gas && nitro && handbrake && pause && phone && map && els.size() == 11,
          "steering discs and chevrons, pedals, nitro, handbrake, pause, the phone and map areas");
    check(phone && map && phone->image == "@none" && map->image == "@none", "the phone and the map are invisible touch areas");
    if (!(lpad && rpad && left && right && brake && gas && nitro && handbrake && pause)) return 1;
    for (const auto& e : els) check(e.image == "@none" || e.image.rfind("hud_aaa/", 0) == 0 && e.image.size() > 12 && e.image.compare(e.image.size() - 9, 9, "_rest.png") == 0,
                                    "every control uses its rest picture from hud_aaa/");
    // The layout the user made in the editor (see touch_layout.cpp): steering at the bottom left, the right-hand cluster around the gas.
    const auto centre_x = [](const ScreenRect& q) { return 0.5f * (q.x0 + q.x1); };
    r = place_touch_element(*lpad, 1200, 800);
    check(near(r.x0, 40.731f) && near(r.y0, 599.946f) && near(r.x1 - r.x0, 168) && near(r.y1 - r.y0, 150) && lpad->image == "hud_aaa/steer_pad_left_rest.png",
          "left pad: the user's place, 168 x 150");
    const ScreenRect lpad_rect = r;
    r = place_touch_element(*rpad, 1200, 800);
    check(near(r.x0, 215.441f) && near(r.x1 - r.x0, 168) && rpad->image == "hud_aaa/steer_pad_right_rest.png", "right pad: the user's place");
    check(centre_x(place_touch_element(*left, 1200, 800)) < centre_x(lpad_rect) && centre_x(place_touch_element(*right, 1200, 800)) > centre_x(r),
          "chevrons towards the outer ends");
    r = place_touch_element(*gas, 1200, 800);
    check(near(r.x0, 900.637f) && near(r.y0, 606.151f) && near(r.y1 - r.y0, 159.646f) && 800 - r.y0 < 233 && 1200 - r.x0 > 292,
          "gas: the user's place, under the speedometer (which ends 233 above the bottom) and sticking out past its left edge (292 from the right)");
    const ScreenRect gas_rect = r;
    r = place_touch_element(*brake, 1200, 800);
    check(near(r.x0, 1044.614f) && r.x0 > gas_rect.x1, "brake: the user's place, right of the gas");
    const ScreenRect hb = place_touch_element(*handbrake, 1200, 800);
    const ScreenRect nitro_rect = place_touch_element(*nitro, 1200, 800);
    check(near(hb.x0, 767.722f) && hb.x1 < gas_rect.x0, "handbrake: the user's place, left of the gas");
    check(near(nitro_rect.x0, 803.673f) && nitro_rect.y1 < hb.y0 && 1200 - nitro_rect.x1 > 292, "nitro: the user's place, above the handbrake, clear of the speedometer");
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
