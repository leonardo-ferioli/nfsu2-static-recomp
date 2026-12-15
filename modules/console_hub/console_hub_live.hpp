// The console hub following the pads as they come and go, while the game runs.
//
// The user asked for the game to see which pad is connected and pick by itself: a PlayStation pad shows the PlayStation's button icons and its
// control scheme, an Xbox pad the Xbox's, and plugging one out and the other in changes them without restarting. The logic of what to pick is
// pad_family.hpp (the icons) and control_scheme.hpp (the scheme); this unit is the seam between them and the platform's input: it listens for
// pads arriving and leaving, describes each one to that logic, and publishes the outcome to what the game's hooks read
// (console_hub_details.hpp: the icons of the texts' button tokens, the control type of the street HUD's d-pad).
//
// The pads are the platform's own (platform::Input, real devices), not the touch controls' virtual pad, which is no console's.
#pragma once
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <vector>

#include "console_hub_settings.hpp"
#include "control_scheme.hpp"
#include "pad_family.hpp"
#include "platform/input.hpp"

namespace nfsu2::consolehub {

// What pad_family needs of a pad the platform reports.
PadDescription describe(const platform::GamepadInfo&);

class LivePads {
public:
    using Log = std::function<void(const std::string&)>;

    // Reads the pads connected now, publishes what they call for and keeps listening. `input` must outlive this.
    LivePads(const ConsoleHubSettings&, platform::Input& input, Log log = {});
    ~LivePads();
    LivePads(const LivePads&) = delete;
    LivePads& operator=(const LivePads&) = delete;

    GlyphSet glyphs() const;
    const ControlScheme& scheme() const;
    PadFamily family() const;

    // Reads the pads again and publishes the outcome; the listener calls it when a pad arrives or leaves. True when something changed.
    bool refresh();

private:
    void publish();

    ConsolePlatform profile_;
    platform::Input& input_;
    Log log_;
    mutable std::mutex mutex_;
    GlyphChooser glyphs_;
    SchemeChooser scheme_;
    uint32_t listener_ = 0;
};

}  // namespace nfsu2::consolehub
