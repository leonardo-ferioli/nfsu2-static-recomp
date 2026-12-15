#include "touch_controls.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace nfsu2::touchhud {

const char* name(Control c) {
    switch (c) {
        case Control::steer_left: return "steer_left";
        case Control::steer_right: return "steer_right";
        case Control::gas: return "gas";
        case Control::brake: return "brake";
        case Control::handbrake: return "handbrake";
        case Control::nitro: return "nitro";
        case Control::pause: return "pause";
        case Control::phone: return "phone";
        case Control::map: return "map";
        case Control::shift_up: return "shift_up";
        case Control::shift_down: return "shift_down";
        default: return "none";
    }
}

Control control_of(const std::string& id) {
    if (id == "steer_left_pad" || id == "steer_left") return Control::steer_left;
    if (id == "steer_right_pad" || id == "steer_right") return Control::steer_right;
    if (id == "gas") return Control::gas;
    if (id == "brake") return Control::brake;
    if (id == "handbrake") return Control::handbrake;
    if (id == "nitro") return Control::nitro;
    if (id == "pause") return Control::pause;
    if (id == "phone") return Control::phone;
    if (id == "map") return Control::map;
    if (id == "shift_up") return Control::shift_up;
    if (id == "shift_down") return Control::shift_down;
    return Control::none;
}

void TouchControls::set_layout(const std::vector<hud::TouchElement>& elements, float width, float height) {
    areas_.clear();
    element_controls_.clear();
    for (const auto& e : elements) {
        const Control c = control_of(e.id);
        element_controls_.push_back(c);
        if (c == Control::none) continue;
        const hud::ScreenRect r = hud::place_touch_element(e, width, height);   // the button, not its picture's margin
        areas_.push_back({c, r});
        if (c == Control::phone) phone_slide_ = std::max(12.0f, 0.25f * std::min(r.x1 - r.x0, r.y1 - r.y0));
    }
}

Control TouchControls::hit(float x, float y) const {
    Control best = Control::none;
    float best_d = std::numeric_limits<float>::max();
    for (const Area& a : areas_) {
        const hud::ScreenRect& r = a.rect;
        if (x < r.x0 || x > r.x1 || y < r.y0 || y > r.y1) continue;
        const float dx = x - 0.5f * (r.x0 + r.x1), dy = y - 0.5f * (r.y0 + r.y1);
        const float d = dx * dx + dy * dy;
        if (d < best_d) { best_d = d; best = a.control; }
    }
    return best;
}

static bool steering(Control c) { return c == Control::steer_left || c == Control::steer_right; }
static bool pedal(Control c) { return c == Control::gas || c == Control::nitro || c == Control::brake || c == Control::handbrake; }
static bool gear(Control c) { return c == Control::shift_up || c == Control::shift_down; }
static bool left_hand(Control c) { return steering(c) || gear(c); }   // the steering and the gears: one finger slides between them

// The gears are taken a little outside their picture too (when a finger goes down, and sliding): a larger reach than the others.
static constexpr float kGearReach = 0.8f;   // of its smaller side: in the user's drag layout (40 wide) about 32 units around it

// A sliding finger takes a control of its group as soon as it comes near: within kSlideReach of the control's smaller side around it. Of the
// controls in reach, the nearest (distance to the rectangle, 0 inside; the centre decides between overlapping ones).
static constexpr float kSlideReach = 0.5f;

Control TouchControls::nearby(float x, float y, bool (*group)(Control), float reach_of_side) const {
    Control best = Control::none;
    float best_d = std::numeric_limits<float>::max(), best_c = best_d;
    for (const Area& a : areas_) {
        if (!group(a.control)) continue;
        const hud::ScreenRect& r = a.rect;
        const float reach = (gear(a.control) ? std::max(reach_of_side, kGearReach) : reach_of_side) * std::min(r.x1 - r.x0, r.y1 - r.y0);
        const float dx = std::max({r.x0 - x, 0.0f, x - r.x1}), dy = std::max({r.y0 - y, 0.0f, y - r.y1});
        const float d = std::sqrt(dx * dx + dy * dy);
        if (d > reach) continue;
        const float cx = x - 0.5f * (r.x0 + r.x1), cy = y - 0.5f * (r.y0 + r.y1);
        const float c = cx * cx + cy * cy;
        if (d < best_d || (d == best_d && c < best_c)) { best_d = d; best_c = c; best = a.control; }
    }
    return best;
}

bool TouchControls::finger_down(uint32_t finger, float x, float y) {
    if (fingers_.count(finger)) finger_up(finger);        // a down for a finger already held: start it again
    Control c = hit(x, y);
    if (c == Control::none) c = nearby(x, y, gear, kGearReach);   // just off a gear button still presses it
    if (c == Control::none) return false;                 // not on a control: the finger is ignored until it lifts
    fingers_[finger] = Finger{c, x, y};
    if (c != Control::phone) hold(c, +1);                 // the phone counts once it is slid
    return true;
}

bool TouchControls::finger_motion(uint32_t finger, float x, float y) {
    const auto it = fingers_.find(finger);
    if (it == fingers_.end()) return false;
    const Control now = it->second.control;
    if (now == Control::phone) {                          // up or right, decided once, by the larger movement past the threshold
        if (it->second.slid) return false;
        const float dx = x - it->second.x0, up = it->second.y0 - y;
        if (up > phone_slide_ && up > std::fabs(dx)) it->second.slid = kPhoneUp;
        else if (dx > phone_slide_ && dx > std::fabs(up)) it->second.slid = kPhoneRight;
        return it->second.slid != 0;
    }
    if (pedal(now)) {                                     // gas, nitro, brake, handbrake: the finger takes whichever it slides near, and keeps
        const Control under = nearby(x, y, pedal);          // the last one away from them (a gap must not cut the gas)
        if (!pedal(under) || under == now) return false;
        hold(now, -1);
        it->second.control = under;
        hold(under, +1);
        return true;
    }
    if (!left_hand(now)) return false;                    // a button stays held where the finger went down
    // The steering and the gears: the finger takes whichever it slides near (the gears with their larger reach), and lets go away from them.
    const Control under = nearby(x, y, left_hand, kSlideReach);
    const Control next = left_hand(under) ? under : Control::none;
    if (next == now) return false;
    hold(now, -1);
    if (next == Control::none) { fingers_.erase(it); return true; }   // slid off the steering and the gears: lets go
    it->second.control = next;
    hold(next, +1);
    return true;
}

bool TouchControls::finger_up(uint32_t finger) {
    const auto it = fingers_.find(finger);
    if (it == fingers_.end()) return false;
    const bool phone = it->second.control == Control::phone;
    const bool changed = !phone || it->second.slid;
    if (!phone) hold(it->second.control, -1);
    fingers_.erase(it);
    return changed;
}

bool TouchControls::release_all() {
    const bool any = !fingers_.empty();
    fingers_.clear();
    held_.fill(0);
    return any;
}

PadOutput TouchControls::output() const {
    PadOutput o;
    o.steer = float(pressed(Control::steer_right)) - float(pressed(Control::steer_left));   // both held: straight on
    o.gas = pressed(Control::gas) || pressed(Control::nitro) ? 1.0f : 0.0f;   // the nitro accelerates too
    o.brake = pressed(Control::brake) ? 1.0f : 0.0f;
    o.handbrake = pressed(Control::handbrake);
    o.nitro = pressed(Control::nitro);
    o.pause = pressed(Control::pause);
    o.map = pressed(Control::map);
    o.shift_up = pressed(Control::shift_up);
    o.shift_down = pressed(Control::shift_down);
    for (const auto& [id, f] : fingers_)
        if (f.control == Control::phone) o.phone |= f.slid;
    return o;
}

bool TouchControls::element_pressed(size_t element) const {
    return element < element_controls_.size() && element_controls_[element] != Control::none && pressed(element_controls_[element]);
}

}  // namespace nfsu2::touchhud
