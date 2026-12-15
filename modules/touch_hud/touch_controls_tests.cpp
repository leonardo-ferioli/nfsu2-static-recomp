// Tests for touch_controls.hpp: fingers on the built-in layout of the touch HUD, on the 1200 x 800 reference screen.
#include "touch_controls.hpp"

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
    check(o.brake == 1.0f && o.handbrake && o.nitro && o.gas == 0.0f, "brake, handbrake and nitro at once");
    check(!t.finger_motion(4, gx, gy) && t.pressed(Control::handbrake) && !t.pressed(Control::gas), "a button stays held where the finger went down");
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

    if (failures == 0) std::printf("PASS touch_controls\n");
    return failures == 0 ? 0 : 1;
}
