#include "touch_layout.hpp"

#include <algorithm>
#include <cstdlib>
#include <sstream>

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
    // Sizes and distances to the edges measured on the user's reference capture (a 2000 x 1125 phone screen), taken as fractions of the screen
    // height and brought to the 1200 x 800 reference (x 800/1125):
    //  - steering: two equal translucent discs of radius 107 at the bottom left (left disc centre 107,672 touching the left edge; right disc centre
    //    313,672), each with a chevron centred at 100,665 / 334,665, 71 tall. Drawn here at rest (dim disc, single chevron); the capture shows the
    //    left one pressed (brighter disc, double chevron): @disc_pressed / @chevron_left_double are ready for the touch step.
    //  - brake ("LT"): 53 tall, its centre 252 from the right edge and 60 from the bottom. Gas: the faint "RT" control right above the brake
    //    (the big slanted arrow at the far right is not the gas, the user said): about 82 tall, same centre line, 167 from the bottom.
    //    The pedals keep the user's art (its proportions and its transparent border, 6 px at the art's own size).
    const float gas_cx = 1200 - 252, gas_cy = 800 - 167;
    const float gas_h = 82, gas_w = 96.0f * gas_h / 180.0f, brake_h = 53, brake_w = 112.0f * brake_h / 104.0f;
    return {
        {"steer_left_pad", "@disc", 0, 565, 214, 214, 0},
        {"steer_right_pad", "@disc", 206, 565, 214, 214, 0},
        {"steer_left", "@chevron_left", 100 - 25, 665 - 35.5f, 50, 71, 0},
        {"steer_right", "@chevron_right", 334 - 25, 665 - 35.5f, 50, 71, 0},
        {"brake", "pedals/brake_pedal_rest.png", 1200 - 252 - 0.5f * brake_w, 800 - 60 - 0.5f * brake_h, brake_w, brake_h, 6.0f * brake_h / 104.0f},
        {"gas", "pedals/gas_pedal_rest.png", gas_cx - 0.5f * gas_w, gas_cy - 0.5f * gas_h, gas_w, gas_h, 6.0f * gas_h / 180.0f},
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
            if (line.size() > 9 && line.compare(0, 9, "[element ") == 0 && line.back() == ']') {
                list.push_back({});
                cur = &list.back();
                cur->id = trim(line.substr(9, line.size() - 10));
            }
            continue;
        }
        const size_t eq = line.find('=');
        if (!cur || eq == std::string::npos) continue;
        const std::string key = trim(line.substr(0, eq)), value = trim(line.substr(eq + 1));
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
    t << "; Touch HUD layout for nfsu2_launcher64 (tools/touch_hud_editor.html). Units: the 1200 x 800 reference screen.\n";
    for (const TouchElement& e : elements)
        t << "\n[element " << e.id << "]\nimage=" << e.image << "\nx=" << e.x << "\ny=" << e.y << "\nw=" << e.w << "\nh=" << e.h << "\npad=" << e.pad
          << "\nopacity=" << e.opacity << "\n";
    return t.str();
}

}  // namespace nfsu2::hud
