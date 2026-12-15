#include "touch_layout.hpp"

#include <cmath>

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

namespace {
// A control given by its centre and the size of the button (what is touched and what the art's shape fills); `art_w` / `art_h` is the
// shape's share of its picture (tools/gen_touch_hud_art.py draws each shape inside a margin for its shadow and glow).
TouchElement centred(const char* id, const char* image, float cx, float cy, float w, float h, float art_share) {
    const float pad = 0.5f * h * (1.0f / art_share - 1.0f);
    return {id, image, cx - 0.5f * w, cy - 0.5f * h, w, h, pad, 1.0f};
}
}  // namespace

std::vector<TouchElement> movement_touch_elements() {
    // The art: hud_aaa/*.png in the touch assets folder (tools/gen_touch_hud_art.py), rest pictures; the pressed ones are for the touch step.
    // Steering, measured on the user's reference capture (fractions of its height, brought to the 1200 x 800 reference): two glass discs of
    // radius 107 at the bottom left (centres 107,672 and 313,672), each with a chevron 71 tall centred at 100,665 / 334,665.
    // Gas where the user put it in the editor: 82 tall, centre 306 from the right edge and 196 from the bottom. Nitro where the user had the
    // brake (centre 221 / 135, the user's choice), the brake left of the gas at that height, pause under the bank.
    // Shares of each picture its shape fills: pads 0.84, chevrons 0.70 (height), gas 0.88 (height), brake 0.80, round buttons 0.80.
    const float chevron_h = 56.0f / 0.70f, chevron_w = chevron_h * 240.0f / 288.0f;
    const float gas_h = 170, gas_w = gas_h * (0.80f * 224.0f) / (0.88f * 368.0f), brake_h = 72, brake_w = brake_h * (0.84f * 272.0f) / (0.80f * 256.0f);
    const float gas_x = 1200 - 262, gas_y = 800 - 111, arc_r = 150;
    auto arc = [&](const char* id, const char* image, float degrees, float w, float h, float share) {
        const float a = degrees * 3.14159265f / 180.0f;
        return centred(id, image, gas_x + arc_r * std::cos(a), gas_y - arc_r * std::sin(a), w, h, share);
    };
    // Handbrake: a round glass button with a lever icon, 80 across, at the far bottom right (centre 87 / 119 from the right / bottom).
    return {
        // Steering: two ovals close to circles (168 x 150), each drawn towards its outer end, the chevron towards that end too.
        centred("steer_left_pad", "hud_aaa/steer_pad_left_rest.png", 112, 690, 168, 150, 0.88f),
        centred("steer_right_pad", "hud_aaa/steer_pad_right_rest.png", 262, 690, 168, 150, 0.88f),
        {"steer_left", "hud_aaa/steer_left_rest.png", 88 - 0.5f * chevron_w, 690 - 0.5f * chevron_h, chevron_w, chevron_h, 0, 1},
        {"steer_right", "hud_aaa/steer_right_rest.png", 286 - 0.5f * chevron_w, 690 - 0.5f * chevron_h, chevron_w, chevron_h, 0, 1},
        // Right-hand controls, as the user arranged them in the editor and then made symmetric: the gas large (170 tall) under the
        // speedometer (which, moved up by the lab, ends 233 above the bottom and 292 from the right), sticking out past its left edge; the
        // others on a circle of radius 150 around it, as the reference video arranges its controls around its main one: the brake and the
        // handbrake mirrored on either side at the gas's height (0 and 180 degrees), the nitro halfway between the handbrake and the top
        // (135 degrees).
        arc("brake", "hud_aaa/brake_rest.png", 0, brake_w, brake_h, 0.80f),
        centred("gas", "hud_aaa/gas_rest.png", gas_x, gas_y, gas_w, gas_h, 0.88f),
        arc("handbrake", "hud_aaa/handbrake_rest.png", 180, 76, 76, 0.80f),
        arc("nitro", "hud_aaa/nitro_rest.png", 135, 64, 64, 0.80f),
        centred("pause", "hud_aaa/pause_rest.png", 1200 - 52, 146, 52, 52, 0.80f),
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
