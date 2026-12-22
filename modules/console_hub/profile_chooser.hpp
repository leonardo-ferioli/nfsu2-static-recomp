// Which front end is in force when nobody has fixed one: the console of whatever the player is using.
//
// An Xbox pad in use shows the Xbox's menus, a PlayStation pad the PlayStation 2's, and the keyboard or the mouse the PC's. What counts is
// the device that was used last, not the one that was plugged in last: a second pad lying on the table changes nothing until somebody
// presses something on it. And two devices used in turn do not make the front end flicker: another device takes over only once the one in
// force has been quiet for kQuietNs.
//
// Plain logic: no window, no input API, no game memory. The seam with the platform's input (console_hub_live.hpp) tells it what was used.
#pragma once
#include <cstdint>
#include <string_view>
#include <vector>

#include "console_profile.hpp"
#include "pad_family.hpp"

namespace nfsu2::consolehub {

// What the profile follows: the device in use (the default) or one front end, held whatever is used.
enum class ProfileSetting : uint8_t { automatic, pc, ps2, xbox };

const char* name(ProfileSetting);
// "auto", "pc", "ps2" (or "playstation"), "xbox" (case-insensitive, spaces around it allowed); false for anything else.
bool parse_profile_setting(std::string_view text, ProfileSetting& out);

// The setting after this one for a key or a menu row that goes round them: auto -> pc -> xbox -> ps2 -> auto.
ProfileSetting next_setting(ProfileSetting);

// A device somebody used on purpose: a key or a mouse button, or a pad's button, hat or a stick pushed well off its centre.
enum class UsedDevice : uint8_t { none, keyboard, playstation_pad, xbox_pad };
// A pad of a family as a used device; a pad of an unknown family counts as an Xbox one (most pads that are neither report like one).
UsedDevice used_device_of(PadFamily);
// The front end a device calls for.
ConsolePlatform platform_of(UsedDevice);

class ProfileChooser {
public:
    static constexpr int64_t kQuietNs = 2'000'000'000;   // how long the device in force must have been quiet before another takes over

    explicit ProfileChooser(ProfileSetting setting = ProfileSetting::automatic);

    ConsolePlatform profile() const { return profile_; }
    ProfileSetting setting() const { return setting_; }
    UsedDevice device() const { return device_; }
    const char* reason() const { return reason_; }

    // A device was used at `time_ns` (monotonic). True when the profile changed.
    bool on_used(UsedDevice device, int64_t time_ns);
    // The pads connected now, newest last. Before anything is used, the newest pad's front end shows (none: the PC's); when the pad in
    // force is no longer there, the newest that is takes over, or the keyboard. True when the profile changed.
    bool on_pads(const std::vector<PadFamily>& families);
    bool on_setting(ProfileSetting);

private:
    bool decide(UsedDevice device, const char* why);

    ProfileSetting setting_;
    ConsolePlatform profile_ = ConsolePlatform::pc;
    UsedDevice device_ = UsedDevice::none;      // the device in force; none: nothing used yet and no pad connected
    bool used_ = false;                         // somebody has used a device (so a pad that merely arrives no longer takes over)
    int64_t last_use_ns_ = 0;                   // of the device in force
    std::vector<PadFamily> pads_;
    const char* reason_ = "";
};

}  // namespace nfsu2::consolehub
