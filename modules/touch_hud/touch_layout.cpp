#include "touch_layout.hpp"

#include <cmath>

#include <algorithm>
#include <cstdlib>
#include <sstream>

namespace nfsu2::hud {

namespace { float g_top_inset = 0.0f; }
void set_touch_top_inset(float share_of_width) { g_top_inset = std::max(share_of_width, 0.0f); }

ScreenRect place_touch_element(const TouchElement& e, float width, float height, bool with_pad) {
    const float s = std::min(width / e.screen_w, height / e.screen_h);
    const float pad = with_pad ? e.pad : 0.0f;
    const float x = e.x - pad, y = e.y - pad, w = e.w + 2 * pad, h = e.h + 2 * pad;
    // Anchored by the button's centre: left half -> distance to the left edge, right half -> distance to the right edge (same for top / bottom).
    // A button centred across (its centre within half a unit of the middle) stays in the middle of any screen.
    const float centre_x = e.x + 0.5f * e.w;
    const bool middle = std::fabs(centre_x - 0.5f * e.screen_w) <= 0.5f;
    const bool right = centre_x > 0.5f * e.screen_w;
    const bool bottom = e.y + 0.5f * e.h > 0.5f * e.screen_h;
    ScreenRect r;
    r.x0 = middle ? 0.5f * width - (0.5f * e.screen_w - x) * s : right ? width - (e.screen_w - x) * s : x * s;
    r.y0 = bottom ? height - (e.screen_h - y) * s : y * s + (height > width ? g_top_inset * width : 0.0f);
    r.x1 = r.x0 + w * s;
    r.y1 = r.y0 + h * s;
    return r;
}

std::vector<TouchElement> movement_touch_elements() {
    // The art: hud_aaa/*.png in the touch assets folder (modules/touch_hud/tools/gen_touch_hud_art.py), rest pictures; the pressed ones are for the touch step.
    // The layout the user made in modules/touch_hud/tools/touch_hud_editor.html (its touch_layout.ini, taken as it is), in 1200 x 800 reference units: the
    // steering ovals at the bottom left with their chevrons towards the outer ends; on the right the gas large under the speedometer (which,
    // moved up by the lab, ends 233 above the bottom and 292 from the right), sticking out past its left edge, the brake right of it, the
    // handbrake left of it, the nitro up and to the left; pause under the bank.
    // Each: top-left x, y, size w, h, pad (the picture's transparent border), opacity.
    return {
        {"steer_left_pad", "hud_aaa/steer_pad_left_rest.png", 40.731f, 599.946f, 168.0f, 150.0f, 10.23f, 1.0f},
        {"steer_right_pad", "hud_aaa/steer_pad_right_rest.png", 215.441f, 599.946f, 168.0f, 150.0f, 10.23f, 1.0f},
        {"steer_left", "hud_aaa/steer_left_rest.png", 67.401f, 634.946f, 66.67f, 80.0f, 0.0f, 1.0f},
        {"steer_right", "hud_aaa/steer_right_rest.png", 290.111f, 634.946f, 66.67f, 80.0f, 0.0f, 1.0f},
        {"brake", "hud_aaa/brake_rest.png", 1044.614f, 660.131f, 69.966f, 62.719f, 7.84f, 1.0f},
        {"gas", "hud_aaa/gas_rest.png", 900.637f, 606.151f, 88.341f, 159.646f, 10.884f, 1.0f},
        {"handbrake", "hud_aaa/handbrake_rest.png", 767.722f, 648.69f, 65.646f, 65.646f, 8.206f, 1.0f},
        {"nitro", "hud_aaa/nitro_rest.png", 803.673f, 535.956f, 74.354f, 74.354f, 9.294f, 1.0f},
        {"pause", "hud_aaa/pause_rest.png", 1122.0f, 120.0f, 52.0f, 52.0f, 6.5f, 1.0f},
        // Invisible touch areas over the game's own HUD, where the HUD lab puts it (the scene of 2026-12-13): the phone (slide up: events,
        // slide right: messages) and the minimap (a tap opens the map). touch_controls.hpp says what they do.
        {"phone", "@none", 222.0f, 52.0f, 90.0f, 90.0f, 0.0f, 1.0f},
        {"map", "@none", 6.0f, 26.0f, 214.0f, 210.0f, 0.0f, 1.0f},
    };
}

namespace {
std::string trim(std::string v) {
    const size_t a = v.find_first_not_of(" \t\r"), b = v.find_last_not_of(" \t\r");
    return a == std::string::npos ? std::string() : v.substr(a, b - a + 1);
}
}  // namespace

bool parse_touch_layout(const std::string& text, std::vector<TouchElement>& out, std::string& error) {
    std::vector<TouchElement> list;
    TouchElement* cur = nullptr;
    bool in_screen = false;
    float screen_w = kTouchReferenceWidth, screen_h = kTouchReferenceHeight;
    std::istringstream in(text);
    std::string line;
    int number = 0;
    while (std::getline(in, line)) {
        ++number;
        const size_t comment = line.find_first_of(";#");
        if (comment != std::string::npos) line.erase(comment);
        line = trim(line);
        if (line.empty()) continue;
        if (line.front() == '[') {
            cur = nullptr;
            in_screen = line == "[screen]";
            if (line.size() > 9 && line.compare(0, 9, "[element ") == 0 && line.back() == ']') {
                list.push_back({});
                cur = &list.back();
                cur->id = trim(line.substr(9, line.size() - 10));
            }
            continue;
        }
        const size_t eq = line.find('=');
        if ((!cur && !in_screen) || eq == std::string::npos) continue;
        const std::string key = trim(line.substr(0, eq)), value = trim(line.substr(eq + 1));
        if (in_screen) {
            char* end = nullptr;
            const float v = std::strtof(value.c_str(), &end);
            if (value.empty() || !end || *end || !(v >= 100.0f && v <= 10000.0f)) { error = "line " + std::to_string(number) + ": bad [screen] " + key; return false; }
            if (key == "width") screen_w = v;
            else if (key == "height") screen_h = v;
            continue;
        }
        if (key == "image") { cur->image = value; continue; }
        float* field = key == "x" ? &cur->x : key == "y" ? &cur->y : key == "w" ? &cur->w : key == "h" ? &cur->h : key == "pad" ? &cur->pad
                     : key == "opacity" ? &cur->opacity : nullptr;
        if (!field) continue;
        char* end = nullptr;
        const float v = std::strtof(value.c_str(), &end);
        if (value.empty() || !end || *end) { error = "line " + std::to_string(number) + ": " + key + " is not a number"; return false; }
        *field = v;
    }
    if (list.empty()) { error = "no [element ...] section"; return false; }
    for (TouchElement& e : list) {
        e.screen_w = screen_w;
        e.screen_h = screen_h;
        e.w = std::max(e.w, 1.0f);
        e.h = std::max(e.h, 1.0f);
        e.pad = std::max(e.pad, 0.0f);
        e.opacity = std::clamp(e.opacity, 0.0f, 1.0f);
    }
    out = std::move(list);
    return true;
}

std::string touch_layout_text(const std::vector<TouchElement>& elements) {
    std::ostringstream t;
    const float screen_w = elements.empty() ? kTouchReferenceWidth : elements.front().screen_w, screen_h = elements.empty() ? kTouchReferenceHeight : elements.front().screen_h;
    t << "; Touch HUD layout for nfsu2_launcher64 (modules/touch_hud/tools/touch_hud_editor.html). Units: the " << screen_w << " x " << screen_h << " reference screen.\n";
    if (screen_w != kTouchReferenceWidth || screen_h != kTouchReferenceHeight) t << "\n[screen]\nwidth=" << screen_w << "\nheight=" << screen_h << "\n";
    for (const TouchElement& e : elements)
        t << "\n[element " << e.id << "]\nimage=" << e.image << "\nx=" << e.x << "\ny=" << e.y << "\nw=" << e.w << "\nh=" << e.h << "\npad=" << e.pad
          << "\nopacity=" << e.opacity << "\n";
    return t.str();
}

}  // namespace nfsu2::hud
