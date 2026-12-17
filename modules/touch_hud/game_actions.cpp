#include "game_actions.hpp"

namespace nfsu2::touchhud {

uint64_t held_actions(const PadOutput& o) {
    uint64_t held = 0;
    if (o.gas > 0.5f || o.nitro) held |= action_bit(kThrottle);
    if (o.brake > 0.5f) held |= action_bit(kBrake);
    if (o.steer < -0.5f) held |= action_bit(kLeft);
    if (o.steer > 0.5f) held |= action_bit(kRight);
    if (o.handbrake) held |= action_bit(kHandbrake);
    if (o.nitro) held |= action_bit(kNitrous);
    if (o.pause) held |= action_bit(kPause);
    if (o.phone & kPhoneUp) held |= action_bit(kEngage);
    if (o.phone & kPhoneRight) held |= action_bit(kSms);
    if (o.map) held |= action_bit(kWorldMap);
    if (o.shift_up) held |= action_bit(kShiftUp);
    if (o.shift_down) held |= action_bit(kShiftDown);
    return held;
}

std::optional<uint32_t> keyboard_device(const GuestMemory& m) {
    for (uint32_t i = 0; i < kDeviceObjectCount; ++i) {
        const uint32_t dev = kDeviceObjects + i * kDeviceObjectSize;
        const auto slot = m.read32(dev + kDeviceSlot), kind = m.read32(dev + kDeviceKind);
        if (slot && kind && *slot != 0xFFFFFFFFu && *kind == kKindKeyboard) return dev;
    }
    return std::nullopt;
}

bool GameActions::apply(const GuestMemory& m, uint64_t held) {
    const auto assigning = m.read8(kAssigningKey);
    if (!assigning) return false;
    if (*assigning) { applied_ = 0; return false; }       // the options are taking a key: the game keeps the mask all ones meanwhile
    const auto dev = keyboard_device(m);
    if (!dev) return false;
    const auto low = m.read32(*dev + kDeviceMaskLow), high = m.read32(*dev + kDeviceMaskHigh);
    if (!low || !high) return false;
    uint64_t mask = uint64_t(*low) | (uint64_t(*high) << 32);
    const uint64_t released = applied_ & ~held;
    mask &= ~held;                                        // held: the bit clear, as for a key down
    mask |= released;                                     // let go: the bit set, as for a key up
    if (held & ~applied_ & (action_bit(kLeft) | action_bit(kRight))) {   // a steering key going down: keyboard steering, as the game does
        m.write8(kKeyboardSteering, 1);
        m.write8(kAnalogSteering, 0);
    }
    if (mask != (uint64_t(*low) | (uint64_t(*high) << 32))) {
        m.write32(*dev + kDeviceMaskLow, uint32_t(mask));
        m.write32(*dev + kDeviceMaskHigh, uint32_t(mask >> 32));
    }
    applied_ = held;
    return true;
}

}  // namespace nfsu2::touchhud
