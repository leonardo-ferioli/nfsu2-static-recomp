#include "touch_hud.hpp"

#include <atomic>
#include <fstream>
#include <iterator>
#include <mutex>
#include <system_error>
#include <utility>
#include <vector>

#include "hud_mode.hpp"
#include "hud_mode_input.hpp"
#include "platform/input.hpp"
#include "platform/virtual_gamepad.hpp"
#include "platform/window.hpp"
#include "nue/input.h"
#include "nue/window.h"
#include "game_trace.hpp"
#include "touch_controls.hpp"
#include "touch_layout.hpp"
#include "touch_overlay.hpp"
#ifndef __ANDROID__
#include "hud_lab_glue.hpp"
#endif

namespace nfsu2raw::mods {
bool fe_in_race();                 // mods_frontend.cpp: a race or free roam is on screen (the race HUD is drawn)
void set_touch_mode(bool on);      // mods_input.cpp: no menu cursor drawn by the game, and no gamepad texts for the touch controls' pad
}

namespace nfsu2::touchhud {
namespace fs = std::filesystem;

namespace {
// The platform's window for the Win32 layer, with the mouse pointer kept hidden while the HUD is touch.
class PointerGuardWindow final : public platform::Window {
public:
    explicit PointerGuardWindow(platform::Window& base) : base_(base) {}
    platform::Status create(std::string_view title, uint32_t width, uint32_t height, platform::WindowMode mode, uint32_t display_id) override {
        return base_.create(title, width, height, mode, display_id);
    }
    platform::Status adopt(platform::NativeSurface existing) override { return base_.adopt(existing); }
    bool adopted() override { return base_.adopted(); }
    void destroy() override { base_.destroy(); }
    platform::Status set_mode(platform::WindowMode mode) override { return base_.set_mode(mode); }
    platform::NativeSurface native_surface() override { return base_.native_surface(); }
    void set_frame(platform::FrameStyle style) override { base_.set_frame(style); }
    void refresh_frame() override { base_.refresh_frame(); }
    void place_outer(int32_t x, int32_t y, int32_t width, int32_t height) override { base_.place_outer(x, y, width, height); }
    void place_client_centered(int32_t cw, int32_t ch, int32_t dw, int32_t dh, bool show) override { base_.place_client_centered(cw, ch, dw, dh, show); }
    platform::Rect outer_rect() override { return base_.outer_rect(); }
    platform::Rect client_rect() override { return base_.client_rect(); }
    bool cursor_inside_client() override { return base_.cursor_inside_client(); }
    void show_cursor(bool show) override { base_.show_cursor(show && !touch()); }
    void show_cursor_forced() override {
        if (touch()) base_.show_cursor(false);
        else base_.show_cursor_forced();
    }
    void release_cursor_clip() override { base_.release_cursor_clip(); }
    bool focused() override { return base_.focused(); }
    size_t poll_events(std::span<platform::WindowEvent> out) override { return base_.poll_events(out); }

private:
    static bool touch() { return hud::current_hud_mode() == hud::HudMode::touch; }
    platform::Window& base_;
};

// The input the game reads. With the touch HUD no touch is ever made into a system mouse (NUE's touch-to-mouse emulation is off: a system
// mouse moved by fingers shows the Windows pointer and, in a race, turns the camera through the widescreen fix's mouse look). Instead:
//  - in a race (and with the controls on screen) the game gets no mouse at all: the fingers drive the touch controls;
//  - in menus, pause and loading a finger is a click for the game alone, made here: the pointer at the finger, the left button held while it
//    stays down (the menus read the pointer with GetCursorPos and click with the left button). A real mouse still works as it is.
class GameMouseInput final : public platform::Input {
public:
    GameMouseInput(platform::Input& base, const std::atomic<bool>& controls_shown) : base_(base), shown_(controls_shown) {
        forwarder_ = base_.add_listener([this](const platform::InputEvent& e) {
            using platform::InputEventKind;
            const bool mouse = e.kind == InputEventKind::mouse_button || e.kind == InputEventKind::mouse_motion || e.kind == InputEventKind::mouse_wheel;
            if (mouse) {
                if (muted()) return;
                std::lock_guard<std::mutex> lock(m_);
                tap_owns_pointer_ = false;            // the real mouse moved or clicked: its pointer again
            }
            deliver(e);
        });
    }
    ~GameMouseInput() override { base_.remove_listener(forwarder_); }

    // A finger in a menu (window pixels): the click the game sees.
    void tap(bool down, float x, float y, int64_t time_ns) {
        if (down && muted()) return;                     // a release always goes through: a tap that ended the pause lifts in the race
        if (!down) {
            std::lock_guard<std::mutex> lock(m_);
            if (!tap_down_) return;
        }
        bool changed = false;
        float dx = 0, dy = 0;
        {
            std::lock_guard<std::mutex> lock(m_);
            changed = down != tap_down_;
            if (down) { dx = x - tap_x_; dy = y - tap_y_; }
            tap_down_ = down;
            if (down) { tap_x_ = x; tap_y_ = y; }
            tap_owns_pointer_ = true;
        }
        if (dx != 0 || dy != 0) {                        // the pointer moves to the finger first (the menus light the item under it)
            platform::InputEvent m;
            m.kind = platform::InputEventKind::mouse_motion;
            m.time_ns = time_ns;
            m.value = int32_t(dx);
            m.value2 = int32_t(dy);
            deliver(m);
        }
        if (!changed) return;                            // the finger moved: the pointer follows, no new click
        platform::InputEvent e;
        e.kind = platform::InputEventKind::mouse_button;
        e.time_ns = time_ns;
        e.code = 1;                                     // the left button
        e.value = down ? 1 : 0;
        deliver(e);
    }

    void pump() override { base_.pump(); }
    const uint8_t* key_state() override { return base_.key_state(); }
    uint32_t mouse_state(float* x, float* y) override {
        const uint32_t buttons = base_.mouse_state(x, y);
        if (muted()) return 0u;
        std::lock_guard<std::mutex> lock(m_);
        if (!tap_owns_pointer_) return buttons;
        if (x) *x = tap_x_;
        if (y) *y = tap_y_;
        return tap_down_ ? 1u : 0u;
    }
    uint32_t mouse_relative(float* dx, float* dy) override {
        const uint32_t buttons = base_.mouse_relative(dx, dy);   // consumed either way
        if (!muted()) {
            std::lock_guard<std::mutex> lock(m_);
            return tap_owns_pointer_ ? (tap_down_ ? 1u : 0u) : buttons;
        }
        if (dx) *dx = 0;
        if (dy) *dy = 0;
        return 0;
    }
    bool mouse_present() override { return base_.mouse_present(); }
    uint32_t keyboards() override { return base_.keyboards(); }
    std::vector<platform::GamepadInfo> gamepads() override { return base_.gamepads(); }
    bool gamepad_state(platform::GamepadId id, platform::GamepadState& out) override { return base_.gamepad_state(id, out); }
    uint32_t add_listener(Listener listener) override {
        std::lock_guard<std::mutex> lock(listeners_m_);
        const uint32_t id = next_listener_++;
        listeners_.emplace_back(id, std::move(listener));
        return id;
    }
    void remove_listener(uint32_t id) override {
        std::lock_guard<std::mutex> lock(listeners_m_);
        for (auto it = listeners_.begin(); it != listeners_.end(); ++it)
            if (it->first == id) { listeners_.erase(it); return; }
    }

    // In a race (not the pause) with the touch HUD, or with the controls on screen: no mouse for the game.
    bool muted() const { return shown_.load() || (hud::current_hud_mode() == hud::HudMode::touch && nfsu2raw::mods::fe_in_race()); }

private:
    void deliver(const platform::InputEvent& e) {
        std::vector<Listener> now;
        {
            std::lock_guard<std::mutex> lock(listeners_m_);
            for (const auto& [id, l] : listeners_) now.push_back(l);
        }
        for (const auto& l : now) l(e);
    }

    platform::Input& base_;
    const std::atomic<bool>& shown_;
    uint32_t forwarder_ = 0;
    std::mutex m_;
    bool tap_down_ = false, tap_owns_pointer_ = false;
    float tap_x_ = 0, tap_y_ = 0;
    std::mutex listeners_m_;
    std::vector<std::pair<uint32_t, Listener>> listeners_;
    uint32_t next_listener_ = 1;
};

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
    // The touch controls' gamepad, with the touch HUD on at start (the game lists its devices once; a pad on a PC without a touch screen would
    // turn the menus' button pictures into a gamepad's).
    std::unique_ptr<platform::VirtualGamepad> pad;
    std::unique_ptr<platform::VirtualPadInput> pad_input;
    std::unique_ptr<GameTrace> trace;          // NFSU2_TOUCH_TRACE=1: the game's state in the log, once a frame
    std::unique_ptr<PointerGuardWindow> window;   // game_window()
    std::unique_ptr<GameMouseInput> game_mouse;   // game_input(): no mouse in races, a finger is a click in menus
    platform::Window* real_window = nullptr;      // game_window()'s base: its client size turns finger positions into pixels

    // The system's mouse pointer: hidden while the HUD is touch (menus included: a touch is still a click there, the pointer is not wanted),
    // given back when the HUD becomes classic. The game shows it again with ShowCursor at times, so it is hidden again twice a second.
    int pointer_hidden = -1;                   // -1 not decided yet
    uint32_t pointer_frames = 0;
    void keep_pointer() {
        const bool hide = hud::current_hud_mode() == hud::HudMode::touch;
        if (int(hide) == pointer_hidden && !(hide && ++pointer_frames >= 30)) return;
        pointer_frames = 0;
        if (int(hide) != pointer_hidden) {
            say(hide ? "touch HUD: the mouse pointer is hidden; touches are not made into a mouse (menus: a touch is a click for the game)"
                     : "touch HUD: the mouse pointer is back; touches are the mouse again");
            // With the touch HUD no touch is a system mouse: GameMouseInput makes menu taps clicks for the game itself.
            nue_touch_set_mouse_emulation(hide ? NUE_FALSE : NUE_TRUE);
            nfsu2raw::mods::set_touch_mode(hide);
        }
        pointer_hidden = int(hide);
        nue_cursor_set_visible(hide ? NUE_FALSE : NUE_TRUE);
    }

    // The agreed layout (platform-api): axes[0] steering, axes[5] gas (right trigger), axes[4] brake (left trigger; DirectInput puts the
    // triggers together on Z, right minus left, as Xbox pads do); buttons 0 handbrake, 1 nitro, 7 pause (Start). 2/3 (gears) and 6 (look back)
    // are kept for controls not on screen yet; the phone slid is the d-pad (up / right), the map tapped is button 6 (Back). Which ones NFSU2 reads has to be seen in the game (NFSU2_DINPUT_TRACE=1).
    static void to_pad(platform::VirtualGamepad& p, const PadOutput& o) {
        const auto axis = [](float v) { return int16_t(v < -1 ? -32768 : v > 1 ? 32767 : v < 0 ? v * 32768.0f : v * 32767.0f); };
        p.set_axis(0, axis(o.steer));
        p.set_axis(5, axis(o.gas));
        p.set_axis(4, axis(o.brake));
        p.set_button(0, o.handbrake);
        p.set_button(1, o.nitro);
        p.set_button(7, o.pause);
        p.set_hat(0, o.phone);                // the phone slid up / right: the d-pad's up / right (events / text messages)
        p.set_button(6, o.map);               // the map tapped: Back (provisional, like the rest: NFSU2_DINPUT_TRACE will tell)
    }

    // The touch side: the fingers on the controls (input thread) and the overlay's view of them (render thread).
    std::mutex touch_mutex;
    TouchControls controls;
    float screen_w = 0, screen_h = 0;
    std::atomic<bool> controls_shown{false};
    PadSink pad_sink;
    PadOutput last_output;

    void publish() {   // under touch_mutex
        const PadOutput now = controls.output();
        if (now == last_output) return;
        last_output = now;
        if (pad_sink) pad_sink(now);
    }
    // A finger in a menu (the controls not on screen, the HUD touch): a click for the game alone, by the first finger down.
    uint32_t tap_finger = UINT32_MAX;
    void menu_finger(const platform::InputEvent& e) {
        using platform::InputEventKind;
        if (!game_mouse || !real_window || hud::current_hud_mode() != hud::HudMode::touch) return;
        const platform::Rect r = real_window->client_rect();
        const float w = float(r.right - r.left), h = float(r.bottom - r.top);
        if (w <= 0 || h <= 0) return;
        const float x = float(e.value) / float(platform::kFingerUnit) * w, y = float(e.value2) / float(platform::kFingerUnit) * h;
        if (e.kind == InputEventKind::finger_down && tap_finger == UINT32_MAX) {
            tap_finger = e.code;
            game_mouse->tap(true, x, y, e.time_ns);
        } else if (e.code == tap_finger && e.kind == InputEventKind::finger_motion) {
            game_mouse->tap(true, x, y, e.time_ns);
        } else if (e.code == tap_finger && e.kind == InputEventKind::finger_up) {
            tap_finger = UINT32_MAX;
            game_mouse->tap(false, x, y, e.time_ns);
        }
    }

    void on_finger(const platform::InputEvent& e) {
        using platform::InputEventKind;
        if (!controls_shown.load()) {
            menu_finger(e);
            return;
        }
        if (tap_finger != UINT32_MAX && game_mouse) {   // the controls came up with a finger still on a menu: let the click go
            tap_finger = UINT32_MAX;
            game_mouse->tap(false, 0, 0, e.time_ns);
        }
        std::lock_guard<std::mutex> lock(touch_mutex);
        if (screen_w <= 0) return;
        const float x = float(e.value) / float(platform::kFingerUnit) * screen_w, y = float(e.value2) / float(platform::kFingerUnit) * screen_h;
        bool changed = false;
        if (e.kind == InputEventKind::finger_down) changed = controls.finger_down(e.code, x, y);
        else if (e.kind == InputEventKind::finger_motion) changed = controls.finger_motion(e.code, x, y);
        else if (e.kind == InputEventKind::finger_up) changed = controls.finger_up(e.code);
        if (changed) publish();
    }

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
        using platform::InputEventKind;
        if (e.kind == InputEventKind::finger_down || e.kind == InputEventKind::finger_motion || e.kind == InputEventKind::finger_up) {
            m.on_finger(e);
            return;
        }
        if (!m.feed.feed(e)) return;
        hud::set_current_hud_mode(m.selector.mode());
        m.report("");
    });

    if (m.selector.mode() == hud::HudMode::touch) {
        m.pad = std::make_unique<platform::VirtualGamepad>("Touch controls");
        m.pad->set_connected(true);
        m.pad_input = std::make_unique<platform::VirtualPadInput>(input, *m.pad);
        platform::VirtualGamepad* p = m.pad.get();
        m.pad_sink = [p](const PadOutput& o) { Impl::to_pad(*p, o); };
        m.say("touch HUD: the touch controls' gamepad is connected (the game sees it as a joystick)");
    }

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
        // The race intro, the talking before a race: the game hides its own HUD, and the player cannot drive yet. While the lab runs it sees
        // the game's HUD pieces, so the controls show only with them. (Without the lab nothing tells; the controls show with the race.)
        bool known = false;
        if (const bool drawn = hudlab::hud_lab_game_hud_drawn(known); known && !drawn) return false;
#endif
        return true;
    }, m.say);
    m.overlay->watch_layout(layout_file);   // edits to touch_layout.ini and to the art show at once
    if (touch_trace_requested()) {
        m.trace = std::make_unique<GameTrace>(m.say);
        m.say("touch HUD: NFSU2_TOUCH_TRACE on: the game's state goes to this log when it changes");
    }
    // The fingers act on the controls as they are drawn: same layout, same screen size. While the controls are on screen a touch is a finger on
    // them; otherwise (menus, pause) it is a click for the game, made by GameMouseInput.
    m.overlay->set_touch_side(
        [&m](size_t element) {
            std::lock_guard<std::mutex> lock(m.touch_mutex);
            return m.controls.element_pressed(element);
        },
        [&m](const std::vector<hud::TouchElement>& elements, uint32_t width, uint32_t height) {
            std::lock_guard<std::mutex> lock(m.touch_mutex);
            m.controls.set_layout(elements, float(width), float(height));
            m.screen_w = float(width);
            m.screen_h = float(height);
        },
        [&m](bool shown) {
            {
                std::lock_guard<std::mutex> lock(m.touch_mutex);
                m.controls_shown = shown;
                if (!shown && m.controls.release_all()) m.publish();
                if (!shown) m.publish();
            }
            m.say(shown ? "touch HUD: controls on screen (touches drive the car)" : "touch HUD: controls hidden (a touch is a click in menus)");
        });
    m.say("touch HUD: images from " + assets.string());
}

TouchHud::~TouchHud() {
    if (impl_->listener) impl_->input.remove_listener(impl_->listener);
}

platform::Window& TouchHud::game_window(platform::Window& base) {
    if (!impl_->window) impl_->window = std::make_unique<PointerGuardWindow>(base);
    impl_->real_window = &base;
    return *impl_->window;
}

platform::Input& TouchHud::game_input() {
    if (!impl_->game_mouse) {
        platform::Input& inner = impl_->pad_input ? static_cast<platform::Input&>(*impl_->pad_input) : impl_->input;
        impl_->game_mouse = std::make_unique<GameMouseInput>(inner, impl_->controls_shown);
    }
    return *impl_->game_mouse;
}

void TouchHud::set_pad_sink(PadSink sink) {
    std::lock_guard<std::mutex> lock(impl_->touch_mutex);
    impl_->pad_sink = std::move(sink);
}

uint32_t TouchHud::gfx_flags() const {
#ifndef __ANDROID__
    if (impl_->settings.lab) return NUE_GFX_CAPTURE;   // the lab's screenshots (the next presented frame)
#endif
    return 0;
}

TouchHud::Overlay TouchHud::overlay() {
    hud::TouchOverlay* o = impl_->overlay.get();
    GameTrace* t = impl_->trace.get();
    Impl* m = impl_.get();
    return [o, t, m](nue::d3d9::Device& device, uint32_t width, uint32_t height) {
        m->keep_pointer();                      // the game's thread (the one that calls ShowCursor), once a frame
        if (t) t->frame();
        o->draw(device, width, height);
    };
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
