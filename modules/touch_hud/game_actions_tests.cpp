// game_actions: the touch controls as the game's own actions, in the keyboard device's mask, on a fake memory of the game.
#include "game_actions.hpp"

#include <cstdio>
#include <map>

using namespace nfsu2::touchhud;

namespace {
int failures = 0;
void check(bool ok, const char* what) {
    if (!ok) { ++failures; std::printf("FAIL %s\n", what); }
}

struct FakeGame {
    std::map<uint32_t, uint8_t> bytes;
    uint32_t u32(uint32_t a) { return bytes[a] | bytes[a + 1] << 8 | bytes[a + 2] << 16 | uint32_t(bytes[a + 3]) << 24; }
    void set32(uint32_t a, uint32_t v) { for (int i = 0; i < 4; ++i) bytes[a + i] = uint8_t(v >> (8 * i)); }
    GuestMemory memory() {
        GuestMemory m;
        m.read32 = [this](uint32_t a) -> std::optional<uint32_t> { return u32(a); };
        m.read8 = [this](uint32_t a) -> std::optional<uint8_t> { return bytes[a]; };
        m.write32 = [this](uint32_t a, uint32_t v) { set32(a, v); return true; };
        m.write8 = [this](uint32_t a, uint8_t v) { bytes[a] = v; return true; };
        return m;
    }
    uint64_t mask(uint32_t dev) { return uint64_t(u32(dev + kDeviceMaskLow)) | uint64_t(u32(dev + kDeviceMaskHigh)) << 32; }
};

bool pressed(uint64_t mask, GameAction a) { return (mask & action_bit(a)) == 0; }
}  // namespace

int main() {
    // What each control holds.
    PadOutput o;
    check(held_actions(o) == 0, "nothing touched: no action");
    o.gas = 1;
    check(held_actions(o) == action_bit(kThrottle), "gas = Throttle");
    o = {};
    o.nitro = true;
    check(held_actions(o) == (action_bit(kNitrous) | action_bit(kThrottle)), "nitro = Nitrous and Throttle");
    o = {};
    o.brake = 1;
    o.handbrake = true;
    o.steer = -1;
    check(held_actions(o) == (action_bit(kBrake) | action_bit(kHandbrake) | action_bit(kLeft)), "brake, handbrake, left");
    o = {};
    o.steer = 1;
    o.pause = true;
    o.map = true;
    o.phone = kPhoneUp | kPhoneRight;
    check(held_actions(o) == (action_bit(kRight) | action_bit(kPause) | action_bit(kWorldMap) | action_bit(kEngage) | action_bit(kSms)),
          "right, pause, map, phone up (Engage) and right (SMS)");
    {
        PadOutput g;
        g.shift_up = true;
        check(held_actions(g) == action_bit(kShiftUp), "the shift up button = Shift Up (7)");
        g.shift_up = false;
        g.shift_down = true;
        check(held_actions(g) == action_bit(kShiftDown), "the shift down button = Shift Down (8)");
        check(kShiftUp == 7 && kShiftDown == 8, "the game's gear action ids");
    }
    check(kThrottle == 1 && kBrake == 2 && kHandbrake == 5 && kNitrous == 6 && kPause == 12 && kEngage == 15 && kWorldMap == 16 && kSms == 17,
          "the game's action ids");

    // The keyboard device among the game's six device objects.
    FakeGame g;
    for (uint32_t i = 0; i < kDeviceObjectCount; ++i) g.set32(kDeviceObjects + i * kDeviceObjectSize + kDeviceSlot, 0xFFFFFFFFu);
    GameActions actions;
    check(!keyboard_device(g.memory()) && !actions.apply(g.memory(), action_bit(kThrottle)), "no keyboard linked: nothing written");
    const uint32_t joy = kDeviceObjects + 1 * kDeviceObjectSize, kbd = kDeviceObjects + 2 * kDeviceObjectSize;
    g.set32(joy + kDeviceSlot, 0);
    g.set32(joy + kDeviceKind, 0x15);
    g.set32(kbd + kDeviceSlot, 1);
    g.set32(kbd + kDeviceKind, kKindKeyboard);
    g.set32(kbd + kDeviceMaskLow, 0xFFFFFFFFu);
    g.set32(kbd + kDeviceMaskHigh, 0xFFFFFFFFu);
    g.set32(joy + kDeviceMaskLow, 0xFFFFFFFFu);
    check(keyboard_device(g.memory()) == kbd, "the keyboard is the object of kind 0x13 in use");

    // Pressed and released as the game does for a key.
    check(actions.apply(g.memory(), action_bit(kThrottle) | action_bit(kNitrous)), "applied");
    uint64_t m = g.mask(kbd);
    check(pressed(m, kThrottle) && pressed(m, kNitrous) && !pressed(m, kBrake), "held: their bits clear (active low)");
    check(g.u32(joy + kDeviceMaskLow) == 0xFFFFFFFFu, "the gamepad's mask untouched");
    check(g.bytes[kKeyboardSteering] == 0, "no steering yet: the steering flags untouched");

    // A real key down at the same time (the game cleared Brake) stays down; a touch control let go is released.
    g.set32(kbd + kDeviceMaskLow, uint32_t(g.mask(kbd) & ~action_bit(kBrake)));
    actions.apply(g.memory(), action_bit(kThrottle));
    m = g.mask(kbd);
    check(pressed(m, kThrottle) && !pressed(m, kNitrous) && pressed(m, kBrake), "nitro let go, the keyboard's brake kept");

    // A keyboard key let go that the touch still holds: held again at the next poll.
    g.set32(kbd + kDeviceMaskLow, uint32_t(g.mask(kbd) | action_bit(kThrottle)));
    actions.apply(g.memory(), action_bit(kThrottle));
    check(pressed(g.mask(kbd), kThrottle), "a held touch control is pressed again every poll");

    // Steering going down: the keyboard steering flags, as for a steering key.
    g.bytes[kAnalogSteering] = 1;
    actions.apply(g.memory(), action_bit(kThrottle) | action_bit(kLeft));
    check(pressed(g.mask(kbd), kLeft) && g.bytes[kKeyboardSteering] == 1 && g.bytes[kAnalogSteering] == 0, "left: keyboard steering on");

    // A key being assigned in the options: nothing written, and the touch forgets what it held (the game resets the mask).
    g.bytes[kAssigningKey] = 1;
    const uint64_t before = g.mask(kbd);
    check(!actions.apply(g.memory(), action_bit(kPause)) && g.mask(kbd) == before && actions.applied() == 0, "assigning a key: hands off");
    g.bytes[kAssigningKey] = 0;

    // Everything let go.
    g.set32(kbd + kDeviceMaskLow, 0xFFFFFFFFu);
    g.set32(kbd + kDeviceMaskHigh, 0xFFFFFFFFu);
    actions.apply(g.memory(), action_bit(kEngage) | action_bit(kSms) | action_bit(kWorldMap));
    m = g.mask(kbd);
    check(pressed(m, kEngage) && pressed(m, kSms) && pressed(m, kWorldMap), "phone and map actions");
    actions.apply(g.memory(), 0);
    check(g.mask(kbd) == ~uint64_t(0) && actions.applied() == 0, "all let go: the mask all ones again");

    if (failures == 0) std::printf("PASS game_actions\n");
    return failures == 0 ? 0 : 1;
}
