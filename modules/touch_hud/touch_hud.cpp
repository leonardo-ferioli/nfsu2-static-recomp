#include "touch_hud.hpp"

#include <fstream>
#include <iterator>
#include <system_error>
#include <utility>
#include <vector>

#include "hud_mode.hpp"
#include "hud_mode_input.hpp"
#include "platform/input.hpp"
#include "touch_layout.hpp"
#include "touch_overlay.hpp"
#ifndef __ANDROID__
#include "hud_lab_glue.hpp"
#endif

namespace nfsu2raw::mods { bool fe_in_race(); }   // mods_frontend.cpp: a race or free roam is on screen (the race HUD is drawn)

namespace nfsu2::touchhud {
namespace fs = std::filesystem;

namespace {
std::string read_file(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}
}  // namespace

struct TouchHud::Impl {
    TouchHudSettings settings;
    platform::Input& input;
    Say say;
    hud::HudModeSelector selector;
    hud::HudInputFeed feed;
    uint32_t listener = 0;
    std::unique_ptr<hud::TouchOverlay> overlay;

    static hud::HudSetting setting_of(const std::string& text) {
        hud::HudSetting s = hud::HudSetting::automatic;
        hud::parse_hud_setting(text, s);       // launcher_ini.cpp has checked it
        return s;
    }

    Impl(const TouchHudSettings& s, platform::Input& in, Say log)
        : settings(s), input(in), say(std::move(log)),
          selector(setting_of(s.hud), in.keyboards(), uint32_t(in.gamepads().size())),
          feed(selector, [&in] { return in.keyboards(); }, [&in] { return uint32_t(in.gamepads().size()); }) {}

    void report(const char* how) {
        say(std::string("HUD: ") + hud::name(selector.mode()) + " (" + how + selector.reason() + ", keyboards " + std::to_string(selector.keyboards()) +
            ", gamepads " + std::to_string(selector.gamepads()) + ")");
    }
};

TouchHud::TouchHud(const TouchHudSettings& settings, platform::Input& input, const fs::path& program_dir, Say say)
    : impl_(std::make_unique<Impl>(settings, input, std::move(say))) {
    Impl& m = *impl_;
    // The race HUD: decided now and again whenever a keyboard or a gamepad is connected or disconnected. The listener runs on the thread that pumps
    // the input (the game's window thread); the choice is published for the parts that draw the HUD.
    hud::set_current_hud_mode(m.selector.mode());
    m.report((std::string("setting ") + hud::name(m.selector.setting()) + ", ").c_str());
    m.listener = input.add_listener([&m](const platform::InputEvent& e) {
        if (!m.feed.feed(e)) return;
        hud::set_current_hud_mode(m.selector.mode());
        m.report("");
    });

    // The touch controls over the game: the user's images, drawn while the HUD is touch and a race or free roam is on screen; the layout from
    // touch_layout.ini in the assets folder (modules/touch_hud/tools/touch_hud_editor.html, the lab's touch commands), else the built-in one.
    const fs::path assets = settings.assets.empty() ? program_dir / "touch" : settings.assets;
    const fs::path layout_file = assets / "touch_layout.ini";
    std::vector<hud::TouchElement> elements = hud::movement_touch_elements();
    if (std::error_code ec; fs::exists(layout_file, ec)) {
        std::string error;
        if (hud::parse_touch_layout(read_file(layout_file), elements, error))
            m.say("touch HUD: " + std::to_string(elements.size()) + " controls from " + layout_file.string());
        else
            m.say("touch HUD: " + layout_file.string() + " not used (" + error + "); built-in layout");
    } else {
        m.say("touch HUD: built-in layout (no " + layout_file.string() + ")");
    }
    m.overlay = std::make_unique<hud::TouchOverlay>(assets, elements, [] {
        if (hud::current_hud_mode() != hud::HudMode::touch || !nfsu2raw::mods::fe_in_race()) return false;
#ifndef __ANDROID__
        if (hudlab::hud_lab_scene_busy()) return false;   // the lab's "scene" frames show the game alone
#endif
        return true;
    }, m.say);
    m.overlay->watch_layout(layout_file);   // edits to touch_layout.ini and to the art show at once
    m.say("touch HUD: images from " + assets.string());
}

TouchHud::~TouchHud() {
    if (impl_->listener) impl_->input.remove_listener(impl_->listener);
}

uint32_t TouchHud::gfx_flags() const {
#ifndef __ANDROID__
    if (impl_->settings.lab) return NUE_GFX_CAPTURE;   // the lab's screenshots (the next presented frame)
#endif
    return 0;
}

TouchHud::Overlay TouchHud::overlay() {
    hud::TouchOverlay* o = impl_->overlay.get();
    return [o](nue::d3d9::Device& device, uint32_t width, uint32_t height) { o->draw(device, width, height); };
}

std::string TouchHud::install(nue_gfx gfx) {
#ifndef __ANDROID__
    const TouchHudSettings& s = impl_->settings;
    if (!s.lab) return "HUD lab: off";
    // Before the widescreen layer: it installs the interface hooks the lab rides on. The game is not changed otherwise.
    const std::string error = hudlab::install_hud_lab(s.lab_dir, s.lab_layout, gfx);
    if (!error.empty()) return "HUD lab: not started: " + error;
    return "HUD lab: on, folder " + fs::absolute(fs::path(std::u8string(s.lab_dir.begin(), s.lab_dir.end()))).string() + ", layout " +
           (s.lab_layout.empty() ? "original" : s.lab_layout) + " (it edits the touch HUD: its changes show only while the HUD is touch, --hud touch on a PC)";
#else
    (void)gfx;
    return "HUD lab: not on Android";
#endif
}

}  // namespace nfsu2::touchhud
