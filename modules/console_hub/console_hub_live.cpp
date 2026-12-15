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

LivePads::LivePads(const ConsoleHubSettings& settings, platform::Input& input, Log log)
    : profile_(settings.profile), input_(input), log_(std::move(log)), glyphs_(settings.glyphs, glyphs_of(settings.profile)),
      scheme_(settings.profile) {
    refresh();
    publish();   // even when nothing changed from the defaults: the hooks start from what is here
    listener_ = input_.add_listener([this](const platform::InputEvent& event) {
        if (event.kind == platform::InputEventKind::pad_added || event.kind == platform::InputEventKind::pad_removed) refresh();
    });
}

LivePads::~LivePads() {
    if (listener_) input_.remove_listener(listener_);
}

GlyphSet LivePads::glyphs() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return glyphs_.glyphs();
}

const ControlScheme& LivePads::scheme() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return scheme_.scheme();
}

PadFamily LivePads::family() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return glyphs_.family();
}

bool LivePads::refresh() {
    const std::vector<PadDescription> pads = connected_pads(input_);
    bool changed;
    std::string note;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        const bool glyphs = glyphs_.on_pads(pads);
        const bool scheme = scheme_.on_pads(pads);
        changed = glyphs || scheme;
        if (changed) {
            note = std::string("console hub: ") + std::to_string(pads.size()) + " pad(s), " + name(glyphs_.family()) + "; icons " +
                   name(glyphs_.glyphs()) + " (" + glyphs_.reason() + "), scheme " + std::string(scheme_.scheme().key) + " (" +
                   scheme_.reason() + ")";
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
    set_glyph_state(glyphs_.glyphs());
    const int type = scheme_.scheme().control_type;
    set_detail_state(profile_, type >= 0 ? type : 0);   // the PC scheme has no control type: the consoles' first
}

}  // namespace nfsu2::consolehub
