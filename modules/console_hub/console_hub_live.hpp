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
#include <map>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <vector>

#include "console_hub_settings.hpp"
#include "control_scheme.hpp"
#include "profile_chooser.hpp"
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

    // The front end in force: the setting's, or with profile=auto the console of the device in use (profile_chooser.hpp).
    ConsolePlatform profile() const;
    GlyphSet glyphs() const;
    const ControlScheme& scheme() const;
    PadFamily family() const;

    // Reads the pads again and publishes the outcome; the listener calls it when a pad arrives or leaves. True when something changed.
    bool refresh();
    // A device was used on purpose (the listener calls it for a key, a mouse button, a pad's button or hat, a stick pushed well off its
    // centre): with profile=auto the front end follows it. True when the profile changed.
    bool used(UsedDevice device, int64_t time_ns);
    // The key of [console_hub] switch_key was pressed (the listener calls it), or the options row was moved: the front end's setting goes
    // to the next one (auto -> pc -> xbox -> ps2 -> auto) and whoever asked to be told (on_chosen) is, to keep it between runs.
    ProfileSetting choose_next();
    using Chosen = std::function<void(ProfileSetting)>;
    void on_chosen(Chosen told);
    ProfileSetting setting() const;

private:
    void publish();
    bool profile_changed(const char* how);   // the choosers and the hooks follow the profile; under the lock
    GlyphSet glyphs_now() const;             // under the lock

    ProfileChooser profile_;
    uint32_t switch_scancode_ = 0;
    Chosen chosen_;
    std::map<platform::GamepadId, PadFamily> families_;   // of the pads connected now
    platform::Input& input_;
    Log log_;
    mutable std::mutex mutex_;
    GlyphChooser glyphs_;
    SchemeChooser scheme_;
    uint32_t listener_ = 0;
};

}  // namespace nfsu2::consolehub
