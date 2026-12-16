// Tests for touch_controls.hpp: fingers on the built-in layout of the touch HUD, on the 1200 x 800 reference screen.
#include "touch_controls.hpp"

#include <algorithm>
#include <cstdio>

using namespace nfsu2::touchhud;
using nfsu2::hud::ScreenRect;

namespace {
int failures = 0;
void check(bool ok, const char* what) {
    if (!ok) { std::printf("FAIL %s\n", what); ++failures; }
}
// The centre of the built-in element `id` on the reference screen.
bool centre(const char* id, float& x, float& y) {
    for (const auto& e : nfsu2::hud::movement_touch_elements())
        if (e.id == id) {
            const ScreenRect r = nfsu2::hud::place_touch_element(e, 1200, 800);
            x = 0.5f * (r.x0 + r.x1); y = 0.5f * (r.y0 + r.y1);
            return true;
        }
    return false;
}
}  // namespace

int main() {
    check(control_of("steer_left_pad") == Control::steer_left && control_of("steer_right") == Control::steer_right && control_of("gas") == Control::gas &&
              control_of("handbrake") == Control::handbrake && control_of("pause") == Control::pause && control_of("bogus") == Control::none,
          "element ids -> controls");

    TouchControls t;
    t.set_layout(nfsu2::hud::movement_touch_elements(), 1200, 800);
    float lx, ly, rx, ry, gx, gy, bx, by, hx, hy, nx, ny, px, py;
    check(centre("steer_left", lx, ly) && centre("steer_right", rx, ry) && centre("gas", gx, gy) && centre("brake", bx, by) && centre("handbrake", hx, hy) &&
              centre("nitro", nx, ny) && centre("pause", px, py), "the built-in layout has every control");

    check(t.output() == PadOutput{}, "nothing held: a neutral controller");
    check(t.finger_down(1, gx, gy) && t.output().gas == 1.0f && t.pressed(Control::gas), "gas");
    check(t.finger_down(2, lx, ly) && t.output().steer == -1.0f && t.output().gas == 1.0f, "steering left while on the gas (two fingers)");
    check(t.finger_motion(2, rx, ry) && t.output().steer == 1.0f && !t.pressed(Control::steer_left), "sliding to the right pad steers right");
    check(t.finger_motion(2, 600, 300) && t.output().steer == 0.0f, "sliding off the steering lets go");
    check(!t.finger_motion(2, rx, ry) && t.output().steer == 0.0f, "a finger that let go does not come back");
    check(t.finger_up(2) == false, "its lift changes nothing");
    check(t.finger_up(1) && t.output() == PadOutput{}, "lifting the gas");

    t.finger_down(3, bx, by); t.finger_down(4, hx, hy); t.finger_down(5, nx, ny);
    const PadOutput o = t.output();
    check(o.brake == 1.0f && o.handbrake && o.nitro && o.gas == 1.0f, "brake, handbrake and nitro at once (the nitro accelerates)");
    check(t.finger_motion(4, gx, gy) && !t.pressed(Control::handbrake) && t.pressed(Control::gas), "the handbrake finger slides to the gas (it is in the pedal group)");
    check(t.release_all() && t.output() == PadOutput{}, "release_all: everything lets go");

    check(!t.finger_down(6, 600, 300) && t.output() == PadOutput{}, "a finger on no control is ignored");
    check(!t.finger_motion(6, gx, gy) && !t.pressed(Control::gas), "and stays ignored when it slides onto one");
    t.finger_up(6);

    // Both steering pads held by two fingers: straight on; the same control held by two fingers stays pressed until both lift.
    t.finger_down(7, lx, ly); t.finger_down(8, rx, ry);
    check(t.output().steer == 0.0f, "both steering pads: straight on");
    t.finger_up(7); t.finger_up(8);
    t.finger_down(9, gx, gy); t.finger_down(10, gx, gy + 1);
    t.finger_up(9);
    check(t.pressed(Control::gas), "gas held by a second finger stays pressed");
    t.finger_up(10);
    check(!t.pressed(Control::gas), "and lets go with the last one");

    // The pressed pictures, by element index; pause.
    const auto elements = nfsu2::hud::movement_touch_elements();
    size_t gas_index = 0;
    for (size_t i = 0; i < elements.size(); ++i) if (elements[i].id == "gas") gas_index = i;
    t.finger_down(11, gx, gy);
    check(t.element_pressed(gas_index) && !t.element_pressed(elements.size() + 3), "the gas element shows pressed");
    t.finger_up(11);
    t.finger_down(12, px, py);
    check(t.output().pause, "pause");
    t.finger_up(12);

    // A phone screen (20:9): the same controls, placed by the same rules.
    TouchControls phone;
    phone.set_layout(elements, 2400, 1080);
    float gx2 = 0, gy2 = 0;
    for (const auto& e : elements) if (e.id == "gas") { const ScreenRect r = nfsu2::hud::place_touch_element(e, 2400, 1080); gx2 = 0.5f * (r.x0 + r.x1); gy2 = 0.5f * (r.y0 + r.y1); }
    check(phone.finger_down(1, gx2, gy2) && phone.output().gas == 1.0f, "20:9 phone: the gas where it is drawn");

    // The game's own HUD: the phone slid up / right (events / messages), the map tapped.
    {
        TouchControls g;
        g.set_layout(elements, 1200, 800);
        float phx, phy, mx, my;
        check(centre("phone", phx, phy) && centre("map", mx, my), "the built-in layout has the phone and the map");
        check(g.finger_down(20, phx, phy) && g.output() == PadOutput{}, "a finger on the phone does nothing until it slides");
        check(!g.finger_motion(20, phx + 5, phy - 5) && g.output().phone == 0, "a small move is no slide");
        check(g.finger_motion(20, phx + 3, phy - 40) && g.output().phone == kPhoneUp, "slid up: the phone's up (events)");
        check(!g.finger_motion(20, phx + 60, phy - 40) && g.output().phone == kPhoneUp, "decided once: moving on does not change it");
        check(g.finger_up(20) && g.output().phone == 0, "let go when the finger lifts");
        g.finger_down(21, phx, phy);
        check(g.finger_motion(21, phx + 40, phy + 2) && g.output().phone == kPhoneRight, "slid right: the phone's right (messages)");
        g.finger_up(21);
        g.finger_down(22, phx, phy);
        check(!g.finger_motion(22, phx - 50, phy + 50) && g.output().phone == 0, "down or left: nothing");
        check(!g.finger_up(22), "and lifting it changes nothing");
        check(g.finger_down(23, mx, my) && g.output().map, "a finger on the map presses it");
        check(g.finger_up(23) && !g.output().map, "and lets go when it lifts (a tap)");
    }

    // Gas, nitro and brake: one finger slides between them; the nitro accelerates too.
    {
        TouchControls p;
        p.set_layout(elements, 1200, 800);
        float gx, gy, nx, ny, bx, by;
        check(centre("gas", gx, gy) && centre("nitro", nx, ny) && centre("brake", bx, by), "the built-in layout has gas, nitro and brake");
        check(p.finger_down(30, gx, gy) && p.output().gas == 1.0f && !p.output().nitro, "gas");
        check(p.finger_motion(30, nx, ny) && p.output().nitro && p.output().gas == 1.0f, "slid onto the nitro: nitro and gas, without lifting");
        check(!p.finger_motion(30, 0.5f * (nx + bx), -500) && p.output().nitro, "off the pedals: it keeps the last one");
        check(p.finger_motion(30, bx, by) && p.output().brake == 1.0f && p.output().gas == 0.0f && !p.output().nitro, "slid onto the brake: brake only");
        check(p.finger_motion(30, gx, gy) && p.output().gas == 1.0f && p.output().brake == 0.0f, "and back to the gas");
        check(p.finger_up(30) && p.output() == PadOutput{}, "lifted: nothing held");
        check(p.finger_down(31, nx, ny) && p.output().gas == 1.0f && p.output().nitro, "the nitro alone accelerates too");
    }

    // Sliding counts near a control, not only on it; the handbrake is in the group.
    {
        TouchControls p;
        p.set_layout(elements, 1200, 800);
        ScreenRect gas{}, brake{}, hb{};
        for (const auto& e : elements) {
            if (e.id == "gas") gas = nfsu2::hud::place_touch_element(e, 1200, 800);
            if (e.id == "brake") brake = nfsu2::hud::place_touch_element(e, 1200, 800);
            if (e.id == "handbrake") hb = nfsu2::hud::place_touch_element(e, 1200, 800);
        }
        const float gx = 0.5f * (gas.x0 + gas.x1), gy = 0.5f * (gas.y0 + gas.y1);
        const float by = 0.5f * (brake.y0 + brake.y1), reach = 0.5f * std::min(brake.x1 - brake.x0, brake.y1 - brake.y0);
        const float bside = brake.x0 > gas.x1 ? brake.x0 - 0.6f * reach : brake.x1 + 0.6f * reach;   // beside the brake, outside it, within reach
        check(p.finger_down(40, gx, gy) && p.output().gas == 1.0f, "gas");
        if (!(bside > gas.x0 && bside < gas.x1)) {
            check(p.finger_motion(40, bside, by) && p.output().brake == 1.0f && p.output().gas == 0.0f, "near the brake, not on it: the brake");
        }
        check(p.finger_motion(40, 0.5f * (hb.x0 + hb.x1), 0.5f * (hb.y0 + hb.y1)) && p.output().handbrake, "slid onto the handbrake: handbrake");
        check(p.finger_motion(40, gx, gy) && p.output().gas == 1.0f && !p.output().handbrake, "and back to the gas");
        check(!p.finger_motion(40, -1000, -1000) && p.output().gas == 1.0f, "far from every pedal: it keeps the last one");
        p.finger_up(40);
        check(p.finger_down(41, 0.5f * (hb.x0 + hb.x1), 0.5f * (hb.y0 + hb.y1)) && p.output().handbrake && p.output().gas == 0.0f,
              "a finger down on the handbrake: handbrake only");
        check(p.finger_motion(41, gx, gy) && p.output().gas == 1.0f && !p.output().handbrake, "slid from the handbrake to the gas");
    }

    {   // the gear buttons: their own controls, not pedals (a finger sliding off the gas does not take them)
        std::vector<nfsu2::hud::TouchElement> els = nfsu2::hud::movement_touch_elements();
        nfsu2::hud::TouchElement up, down;
        up.id = "shift_up"; up.image = "buttons/shift_up_rest.png"; up.x = 100; up.y = 300; up.w = 80; up.h = 80;
        down.id = "shift_down"; down.image = "buttons/shift_down_rest.png"; down.x = 100; down.y = 420; down.w = 80; down.h = 80;
        els.push_back(up);
        els.push_back(down);
        TouchControls g;
        g.set_layout(els, 1200, 800);
        check(control_of("shift_up") == Control::shift_up && control_of("shift_down") == Control::shift_down, "the gear buttons' ids");
        check(g.finger_down(7, 140, 340) && g.output().shift_up && !g.output().shift_down && g.pressed(Control::shift_up), "shift up held");
        check(g.finger_up(7) && !g.output().shift_up, "shift up let go");
        check(g.finger_down(8, 140, 460) && g.output().shift_down && !g.output().shift_up, "shift down held");
        check(g.finger_up(8) && !g.output().shift_down, "shift down let go");
        // A larger reach: a finger just off the button presses it; far off, nothing.
        check(g.finger_down(9, 140, 270) && g.output().shift_up, "30 px above shift up (its reach is 64): pressed");
        check(g.finger_up(9) && !g.output().shift_up, "and let go");
        g.finger_down(10, 140, 200);   // (the built-in map is up there)
        check(!g.output().shift_up && !g.pressed(Control::shift_up), "100 px above: not the gear");
        g.finger_up(10);
        // Sliding: from the steering up onto the gears, from one gear to the other, off them: let go.
        check(g.finger_down(11, 124, 675) && g.output().steer == -1.0f, "a finger on the left steering pad");
        check(g.finger_motion(11, 124, 540) && g.output().shift_down && g.output().steer == 0.0f, "slid up near shift down: takes it, lets the steering go");
        check(g.finger_motion(11, 140, 340) && g.output().shift_up && !g.output().shift_down, "slid on to shift up");
        check(g.finger_motion(11, 600, 200) && !g.output().shift_up && !g.output().shift_down, "slid away from them: let go");
        check(!g.finger_motion(11, 140, 340) && !g.output().shift_up, "the finger let go: coming back does not press");
        g.finger_up(11);
    }
    if (failures == 0) std::printf("PASS touch_controls\n");
    return failures == 0 ? 0 : 1;
}
