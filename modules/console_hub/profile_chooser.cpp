#include "profile_chooser.hpp"

#include <algorithm>
#include <cctype>

namespace nfsu2::consolehub {
namespace {
std::string_view trimmed(std::string_view text) {
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.front()))) text.remove_prefix(1);
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.back()))) text.remove_suffix(1);
    return text;
}
bool same(std::string_view a, std::string_view b) {
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) {
        return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y));
    });
}
ConsolePlatform fixed(ProfileSetting setting) {
    return setting == ProfileSetting::ps2 ? ConsolePlatform::ps2 : setting == ProfileSetting::xbox ? ConsolePlatform::xbox : ConsolePlatform::pc;
}
}  // namespace

const char* name(ProfileSetting setting) {
    switch (setting) {
        case ProfileSetting::automatic: return "auto";
        case ProfileSetting::pc: return "pc";
        case ProfileSetting::ps2: return "ps2";
        case ProfileSetting::xbox: return "xbox";
    }
    return "auto";
}

bool parse_profile_setting(std::string_view text, ProfileSetting& out) {
    text = trimmed(text);
    if (same(text, "auto") || same(text, "automatic") || same(text, "automatico")) { out = ProfileSetting::automatic; return true; }
    if (same(text, "playstation")) { out = ProfileSetting::ps2; return true; }
    ConsolePlatform platform;
    if (!parse_platform(text, platform)) return false;
    out = platform == ConsolePlatform::ps2 ? ProfileSetting::ps2 : platform == ConsolePlatform::xbox ? ProfileSetting::xbox : ProfileSetting::pc;
    return true;
}

ProfileSetting next_setting(ProfileSetting setting) {
    switch (setting) {
        case ProfileSetting::automatic: return ProfileSetting::pc;
        case ProfileSetting::pc: return ProfileSetting::xbox;
        case ProfileSetting::xbox: return ProfileSetting::ps2;
        case ProfileSetting::ps2: break;
    }
    return ProfileSetting::automatic;
}

UsedDevice used_device_of(PadFamily family) { return family == PadFamily::playstation ? UsedDevice::playstation_pad : UsedDevice::xbox_pad; }

ConsolePlatform platform_of(UsedDevice device) {
    switch (device) {
        case UsedDevice::playstation_pad: return ConsolePlatform::ps2;
        case UsedDevice::xbox_pad: return ConsolePlatform::xbox;
        case UsedDevice::keyboard:
        case UsedDevice::none: break;
    }
    return ConsolePlatform::pc;
}

ProfileChooser::ProfileChooser(ProfileSetting setting) : setting_(setting) {
    profile_ = fixed(setting);
    reason_ = setting == ProfileSetting::automatic ? "nothing used yet" : "the setting";
}

bool ProfileChooser::decide(UsedDevice device, const char* why) {
    device_ = device;
    if (setting_ != ProfileSetting::automatic) return false;
    const ConsolePlatform wanted = platform_of(device);
    reason_ = why;
    if (wanted == profile_) return false;
    profile_ = wanted;
    return true;
}

bool ProfileChooser::on_used(UsedDevice device, int64_t time_ns) {
    if (device == UsedDevice::none) return false;
    if (device == device_) {
        last_use_ns_ = time_ns;
        used_ = true;
        return false;
    }
    // Another device: it takes over when nothing was in use yet, or when the one in force has been quiet long enough.
    if (used_ && device_ != UsedDevice::none && time_ns - last_use_ns_ < kQuietNs) return false;
    used_ = true;
    last_use_ns_ = time_ns;
    return decide(device, device == UsedDevice::keyboard ? "the keyboard or the mouse is in use" : device == UsedDevice::playstation_pad
                                                                                                    ? "a PlayStation pad is in use" : "an Xbox pad is in use");
}

bool ProfileChooser::on_pads(const std::vector<PadFamily>& families) {
    pads_ = families;
    const auto connected = [&](UsedDevice device) {
        return std::any_of(pads_.begin(), pads_.end(), [&](PadFamily family) { return used_device_of(family) == device; });
    };
    const bool pad_in_force = device_ == UsedDevice::playstation_pad || device_ == UsedDevice::xbox_pad;
    if (pad_in_force && !connected(device_)) {   // the pad in force left: the newest that is there, or the keyboard
        used_ = false;
        return decide(pads_.empty() ? UsedDevice::keyboard : used_device_of(pads_.back()), pads_.empty() ? "the pad in use was unplugged" : "the pad in use was unplugged; another is connected");
    }
    if (!used_ && device_ != UsedDevice::keyboard) {   // nothing used yet: what is plugged in says
        return decide(pads_.empty() ? UsedDevice::none : used_device_of(pads_.back()), pads_.empty() ? "no pad connected" : "a pad is connected");
    }
    return false;
}

bool ProfileChooser::on_setting(ProfileSetting setting) {
    if (setting == setting_) return false;
    setting_ = setting;
    const ConsolePlatform before = profile_;
    if (setting == ProfileSetting::automatic) {
        profile_ = platform_of(device_);
        reason_ = "following the device in use";
    } else {
        profile_ = fixed(setting);
        reason_ = "the setting";
    }
    return profile_ != before;
}

}  // namespace nfsu2::consolehub
