// The touch controls give the game its own control actions, the way its keyboard does: no emulated joystick, no keys typed.
//
// How the game reads its controls (SPEED2.EXE, the same addresses in the port; nfsu2-joystick-mapping.md of translated-code-guest-re):
//  - every input device of the game is an object of 0x370 bytes, six of them from 0x874c40; [+0x230] is its slot (-1 = unused), [+0x234] its
//    kind (0x13 = the keyboard). [+0x08]/[+0x0c] is its 64-bit mask of actions, ACTIVE LOW: bit `id` clear = the action is held.
//  - the keyboard's mask persists from one poll to the next: for every buffered keyboard event (uAppData = the action id) the game clears
//    bit `id` when the key goes down and sets it when it comes up (0x5c18e0..0x5c1944); a steering key going down also sets [0x870785] = 1 and
//    [0x870784] = 0 (keyboard steering). While [0x870768] is set (a key being assigned in the options) the game resets the mask to all ones.
//  - the poll (0x5cfd60) ANDs every device's mask into the actions the race and the menus read (0x86eaf0/0x86eaf4, 0x5cf249).
// So a touch control held is its action's bit cleared in the keyboard's mask, as if its key were down, and set again when the finger lifts;
// applied on every poll of the game's input (the game thread), so a keyboard key let go meanwhile cannot drop a touch control still held.
//
// Action ids (the game's keyboard table 0x7fcac0): 1 Throttle, 2 Brake (also reverse: there is no reverse action), 3 Left, 4 Right,
// 5 Handbrake, 6 Nitrous, 7 Shift Up, 8 Shift Down, 9 Look Back, 10 Camera, 12 Pause, 14 Respot, 15 Engage (the phone: take on an event,
// enter a garage), 16 World Map, 17 SMS (text messages).
#pragma once
#include <cstdint>
#include <functional>
#include <optional>

#include "touch_controls.hpp"

namespace nfsu2::touchhud {

enum GameAction : uint8_t {
    kThrottle = 1, kBrake = 2, kLeft = 3, kRight = 4, kHandbrake = 5, kNitrous = 6, kShiftUp = 7, kShiftDown = 8, kLookBack = 9, kCamera = 10,
    kPause = 12, kRespot = 14, kEngage = 15, kWorldMap = 16, kSms = 17,
};

constexpr uint64_t action_bit(GameAction a) { return uint64_t(1) << a; }

// The actions the touch controls hold: gas = Throttle, brake = Brake, the steering pads = Left / Right, nitro = Nitrous and Throttle, handbrake,
// pause, the phone slid up = Engage, right = SMS, the map tapped = World Map.
uint64_t held_actions(const PadOutput& o);

// The game's memory as the module sees it (the live game, or a fake one in the tests).
struct GuestMemory {
    std::function<std::optional<uint32_t>(uint32_t address)> read32;
    std::function<std::optional<uint8_t>(uint32_t address)> read8;
    std::function<bool(uint32_t address, uint32_t value)> write32;
    std::function<bool(uint32_t address, uint8_t value)> write8;
};

inline constexpr uint32_t kDeviceObjects = 0x874c40, kDeviceObjectSize = 0x370, kDeviceObjectCount = 6;
inline constexpr uint32_t kDeviceSlot = 0x230, kDeviceKind = 0x234, kDeviceMaskLow = 0x08, kDeviceMaskHigh = 0x0c, kKindKeyboard = 0x13;
inline constexpr uint32_t kKeyboardSteering = 0x870785, kAnalogSteering = 0x870784, kAssigningKey = 0x870768;

// The game's keyboard device object, or nothing (no keyboard linked yet).
std::optional<uint32_t> keyboard_device(const GuestMemory& m);

// Keeps the keyboard's action mask in step with the touch controls.
class GameActions {
public:
    // One poll: the actions held now are pressed in the keyboard's mask, those the touch held before and holds no more are released.
    // Returns false when there is no keyboard device to write to (nothing changed; the held actions are tried again next poll).
    bool apply(const GuestMemory& m, uint64_t held);
    uint64_t applied() const { return applied_; }

private:
    uint64_t applied_ = 0;   // the actions this class holds pressed in the game
};

}  // namespace nfsu2::touchhud
