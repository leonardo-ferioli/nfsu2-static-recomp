#include "console_hub_live.hpp"

#include <algorithm>

#include "console_hub_details.hpp"

namespace nfsu2::consolehub {

PadDescription describe(const platform::GamepadInfo& info) {
    PadDescription pad;
    pad.vendor_id = info.vendor_id;
    pad.product_id = info.product_id;
    pad.name = info.name;
    pad.xbox_style = info.xbox_style;
    pad.connected = info.connected;
    return pad;
}

namespace {
// The pads connected now, oldest first: the platform never reuses an id, so a higher id arrived later, and the choosers take the newest last.
std::vector<PadDescription> connected_pads(platform::Input& input) {
    std::vector<platform::GamepadInfo> infos = input.gamepads();
    std::sort(infos.begin(), infos.end(), [](const platform::GamepadInfo& a, const platform::GamepadInfo& b) { return a.id < b.id; });
    std::vector<PadDescription> pads;
    for (const platform::GamepadInfo& info : infos) {
        if (info.connected) pads.push_back(describe(info));
    }
    return pads;
}
}  // namespace

namespace {
constexpr int32_t kStickPushed = 16000;   // of 32767: a stick this far off its centre is somebody using it, not its rest position
}

LivePads::LivePads(const ConsoleHubSettings& settings, platform::Input& input, Log log)
    : profile_(settings.profile_setting), input_(input), log_(std::move(log)), glyphs_(settings.glyphs, glyphs_of(settings.profile)),
      scheme_(settings.profile), switch_scancode_(switch_scancode(settings)) {
    refresh();
    publish();   // even when nothing changed from the defaults: the hooks start from what is here
    listener_ = input_.add_listener([this](const platform::InputEvent& event) {
        using Kind = platform::InputEventKind;
        if (event.kind == Kind::pad_added || event.kind == Kind::pad_removed) { refresh(); return; }
        if (event.kind == Kind::key && event.value == 1 && switch_scancode_ && event.code == switch_scancode_) { choose_next(); return; }
        if ((event.kind == Kind::key || event.kind == Kind::mouse_button) && event.value == 1) { used(UsedDevice::keyboard, event.time_ns); return; }
        const bool pad_used = (event.kind == Kind::pad_button && event.value == 1) || (event.kind == Kind::pad_hat && event.value != 0) ||
                              (event.kind == Kind::pad_axis && (event.value > kStickPushed || event.value < -kStickPushed));
        if (!pad_used) return;
        PadFamily family = PadFamily::unknown;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            const auto found = families_.find(event.pad);
            if (found == families_.end()) return;   // a pad that is gone, or one not listed yet
            family = found->second;
        }
        used(used_device_of(family), event.time_ns);
    });
}

LivePads::~LivePads() {
    if (listener_) input_.remove_listener(listener_);
}

ConsolePlatform LivePads::profile() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return profile_.profile();
}

GlyphSet LivePads::glyphs_now() const {
    // With the profile following the device in use and the glyphs left to follow too, the icons are that device's: the keyboard's none.
    if (profile_.setting() == ProfileSetting::automatic && glyphs_.setting() == GlyphSetting::automatic) return glyphs_of(profile_.profile());
    return glyphs_.glyphs();
}

GlyphSet LivePads::glyphs() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return glyphs_now();
}

const ControlScheme& LivePads::scheme() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return scheme_.scheme();
}

PadFamily LivePads::family() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return glyphs_.family();
}

bool LivePads::profile_changed(const char*) {
    glyphs_.on_fallback(glyphs_of(profile_.profile()));
    scheme_.on_profile(profile_.profile());
    return true;
}

ProfileSetting LivePads::setting() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return profile_.setting();
}

void LivePads::on_chosen(Chosen told) {
    std::lock_guard<std::mutex> lock(mutex_);
    chosen_ = std::move(told);
}

ProfileSetting LivePads::choose_next() {
    ProfileSetting chosen;
    Chosen told;
    std::string note;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        chosen = next_setting(profile_.setting());
        profile_.on_setting(chosen);
        profile_changed("chosen");
        told = chosen_;
        note = std::string("console hub: profile ") + name(chosen) + " chosen; front end " + display_name(profile_.profile()) + ", icons " + name(glyphs_now()) +
               ", scheme " + std::string(scheme_.scheme().key);
    }
    publish();
    if (log_) log_(note);
    if (told) told(chosen);
    return chosen;
}

bool LivePads::used(UsedDevice device, int64_t time_ns) {
    std::string note;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!profile_.on_used(device, time_ns)) return false;
        profile_changed("used");
        note = std::string("console hub: front end ") + display_name(profile_.profile()) + " (" + profile_.reason() + "); icons " + name(glyphs_now()) +
               ", scheme " + std::string(scheme_.scheme().key);
    }
    publish();
    if (log_) log_(note);
    return true;
}

bool LivePads::refresh() {
    std::vector<platform::GamepadInfo> infos = input_.gamepads();
    std::sort(infos.begin(), infos.end(), [](const platform::GamepadInfo& a, const platform::GamepadInfo& b) { return a.id < b.id; });
    const std::vector<PadDescription> pads = connected_pads(input_);
    bool changed;
    std::string note;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        families_.clear();
        std::vector<PadFamily> families;   // oldest first, as the pads
        for (const platform::GamepadInfo& info : infos) {
            if (!info.connected) continue;
            families_[info.id] = family_of(describe(info));
            families.push_back(families_[info.id]);
        }
        const bool profile = profile_.on_pads(families);
        if (profile) profile_changed("pads");
        const bool glyphs = glyphs_.on_pads(pads);
        const bool scheme = scheme_.on_pads(pads);
        changed = profile || glyphs || scheme;
        if (changed) {
            note = std::string("console hub: ") + std::to_string(pads.size()) + " pad(s), " + name(glyphs_.family()) + "; front end " +
                   display_name(profile_.profile()) + " (" + profile_.reason() + "), icons " + name(glyphs_now()) + " (" + glyphs_.reason() +
                   "), scheme " + std::string(scheme_.scheme().key) + " (" + scheme_.reason() + ")";
        }
    }
    if (changed) {
        publish();
        if (log_) log_(note);
    }
    return changed;
}

void LivePads::publish() {
    std::lock_guard<std::mutex> lock(mutex_);
    set_glyph_state(glyphs_now());
    const int type = scheme_.scheme().control_type;
    set_detail_state(profile_.profile(), type >= 0 ? type : 0);   // the PC scheme has no control type: the consoles' first
}

}  // namespace nfsu2::consolehub
