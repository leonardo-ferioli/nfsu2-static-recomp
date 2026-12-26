#include "touch_hud.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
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
#include "platform/window.hpp"
#include "nue/input.h"
#include "nue/window.h"
#include "game_trace.hpp"
#include "touch_controls.hpp"
#include "touch_layout.hpp"
#include "main_menu_bar.hpp"
#include "tap_click.hpp"
#include "touch_overlay.hpp"
#include "hud_lab_glue.hpp"

namespace nfsu2raw::mods {
bool fe_in_race();                 // mods_frontend.cpp: a race or free roam is on screen (the race HUD is drawn)
void fe_drawn_rect(float& x0, float& y0, float& x1, float& y1);   // mods_anchor.cpp: a menu rectangle (relative to the interface's origin) as drawn
void set_touch_mode(bool on);      // mods_input.cpp: no menu cursor drawn by the game, and no gamepad texts in the menus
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
    // The two the Win32 layer also uses: where it puts the client area, and the client area in the units of the mouse position (GetCursorPos scales the
    // pointer by it: in pixels, a scaled display would put every click elsewhere).
    void place_client(int32_t x, int32_t y, int32_t width, int32_t height) override { base_.place_client(x, y, width, height); }
    platform::Rect client_logical_rect() override { return base_.client_logical_rect(); }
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

    // A finger in a menu (in the units of the mouse position, the window's logical coordinates): the pointer goes there, with no button. The game's
    // menus light the item under a pointer that moved on a poll with no press, and a press clicks the lit item (tap_click.hpp): the press comes
    // later, with button(). The same spot as the last finger is still a motion (a few units off), or the item a swipe lit would stay lit.
    // `race`: a tap in a race, on no touch control: for the game's own buttons, with no pointer motion event (the mouse look would turn the
    // camera); the game still gets the position (GetCursorPos), and its menus see it move from there.
    bool point(float x, float y, int64_t time_ns, bool race = false) {
        if (muted() && !race) return false;
        float dx = 0, dy = 0;
        {
            std::lock_guard<std::mutex> lock(m_);
            if (std::fabs(x - tap_x_) < 3.0f && std::fabs(y - tap_y_) < 3.0f) x = tap_x_ + (tap_x_ >= 3.0f ? -3.0f : 3.0f);
            dx = x - tap_x_;
            dy = y - tap_y_;
            tap_x_ = x;
            tap_y_ = y;
            tap_owns_pointer_ = true;
            race_tap_ = race;
        }
        if (!race) {
            platform::InputEvent m;
            m.kind = platform::InputEventKind::mouse_motion;
            m.time_ns = time_ns;
            m.value = int32_t(dx);
            m.value2 = int32_t(dy);
            deliver(m);
        }
        return true;
    }
    // The left button where point() put the pointer. A release always goes through (a tap that ended the pause lifts in the race).
    void button(bool down, int64_t time_ns) {
        {
            std::lock_guard<std::mutex> lock(m_);
            if (down == tap_down_) return;
            if (down && (!tap_owns_pointer_ || (muted() && !race_tap_))) return;
            tap_down_ = down;
        }
        platform::InputEvent e;
        e.kind = platform::InputEventKind::mouse_button;
        e.time_ns = time_ns;
        e.code = 1;                                     // the left button
        e.value = down ? 1 : 0;
        deliver(e);
    }

    // Run after every pump: the game polls its input right after (the touch controls' actions go in then, on the game's thread).
    void set_after_pump(std::function<void()> f) { after_pump_ = std::move(f); }
    void pump() override {
        base_.pump();
        if (after_pump_) after_pump_();
    }
    const uint8_t* key_state() override { return base_.key_state(); }
    uint32_t mouse_state(float* x, float* y) override {
        const uint32_t buttons = base_.mouse_state(x, y);
        std::lock_guard<std::mutex> lock(m_);
        if (muted() && !(tap_owns_pointer_ && race_tap_)) return 0u;   // in a race only a tap on the game's buttons is seen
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
    std::function<void()> after_pump_;
    std::mutex m_;
    bool tap_down_ = false, tap_owns_pointer_ = false, race_tap_ = false;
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
    // The touch controls as the game's own actions (game_actions.hpp), applied on every poll of the game's input.
    GameActions game_actions;
    std::atomic<uint64_t> held_actions_now{0};
    bool actions_reported = false;
    // A swipe in a menu: the game's own menu direction (its keyboard map's actions 27 up, 28 down, 29 left, 30 right), held for a moment.
    std::atomic<uint64_t> pulse_actions{0};
    std::atomic<int64_t> pulse_until_ns{0};
    static int64_t now_ns() { return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
    void pulse(uint8_t action) {
        pulse_actions = uint64_t(1) << action;
        pulse_until_ns = now_ns() + 90'000'000;     // a few of the game's polls
    }
    // Steps of an icon bar, one at a time: the action held for a few polls, then let go a few polls, as a key would be pressed again.
    uint8_t step_action = 0;
    int steps_left = 0;
    bool step_down = false;
    int64_t step_until_ns = 0;
    void queue_steps(int steps, bool vertical) {
        step_action = vertical ? (steps < 0 ? 27 : 28) : (steps < 0 ? 29 : 30);
        steps_left = steps < 0 ? -steps : steps;
        step_down = false;
        step_until_ns = 0;
    }
    uint64_t stepping() {   // the step action's bit while it is held
        if (steps_left <= 0) return 0;
        const int64_t now = now_ns();
        if (now < step_until_ns) return step_down ? uint64_t(1) << step_action : 0;
        if (!step_down) {
            step_down = true;
            step_until_ns = now + 80'000'000;
            return uint64_t(1) << step_action;
        }
        step_down = false;
        step_until_ns = now + 70'000'000;
        --steps_left;
        return 0;
    }
    // NFSU2_TOUCH_TRACE: after a tap, what the game's mouse object (0x8763d0) read: x, y (its 640 x 480 screen), left held, left pressed.
    int tap_trace_polls = 0;
    void trace_game_mouse() {
        if (!trace || tap_trace_polls <= 0) return;
        --tap_trace_polls;
        const GuestReader r = live_guest_reader();
        const auto x = r.u32(0x8763d4), y = r.u32(0x8763d8);
        const auto held = r.u8(0x8763f1), pressed = r.u8(0x8763f2);
        char text[160];
        std::snprintf(text, sizeof text, "touch tap: the game's mouse reads x %d y %d, left held %d pressed %d", x ? int32_t(*x) : -1, y ? int32_t(*y) : -1,
                      held ? int(*held) : -1, pressed ? int(*pressed) : -1);
        say(text);
    }
    // A finger's click on the game's own buttons: the pointer first, the press and the release on later polls (tap_click.hpp).
    TapClick click;
    void step_click() {
        if (!game_mouse) return;
        switch (click.poll(now_ns())) {
        case TapClick::Step::press:
            // The game's icon bars (main menu, pause; main_menu_bar.hpp): a finger on an icon other than the selected one moves the bar to it,
            // that many steps of the game's own menu actions (its bar ignores a click there).
            if (trace) say("touch tap: " + describe_icon_bars(live_guest_reader()));
            if (const BarStep bar = icon_bar_step(live_guest_reader(), [](const Rect& r) { Rect d = r; nfsu2raw::mods::fe_drawn_rect(d.x0, d.y0, d.x1, d.y1); return d; }); bar.steps != 0) {
                queue_steps(bar.steps, bar.vertical);
                if (trace) say("touch tap: the icon bar, " + std::to_string(bar.steps) + " step(s)" + (bar.vertical ? " (vertical)" : ""));
                break;
            }
            game_mouse->button(true, now_ns());
            tap_trace_polls = 8;
            if (trace) say("touch tap: press");
            break;
        case TapClick::Step::release:
            game_mouse->button(false, now_ns());
            if (trace) say("touch tap: release");
            break;
        case TapClick::Step::none: break;
        }
    }
    void apply_actions() {
        step_click();
        trace_game_mouse();
        uint64_t held = hud::current_hud_mode() == hud::HudMode::touch ? held_actions_now.load() : 0;
        if (pulse_actions.load() && now_ns() < pulse_until_ns.load()) held |= pulse_actions.load();
        else pulse_actions = 0;
        held |= stepping();
        if (held == 0 && game_actions.applied() == 0) return;
        const bool ok = game_actions.apply(live_guest_memory(), held);
        if (ok && !actions_reported) {
            actions_reported = true;
            say("touch HUD: the touch controls hold the game's own actions (its keyboard device's action mask)");
        }
    }
    std::unique_ptr<GameTrace> trace;          // NFSU2_TOUCH_TRACE=1: the game's state in the log, once a frame
    std::unique_ptr<PointerGuardWindow> window;   // game_window()
    std::unique_ptr<GameMouseInput> game_mouse;   // game_input(): no mouse in races, a finger is a click in menus
    platform::Window* real_window = nullptr;      // game_window()'s base: its client size turns finger positions into the mouse position's units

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

    // The touch side: the fingers on the controls (input thread) and the overlay's view of them (render thread).
    std::mutex touch_mutex;
    TouchControls controls;
    float screen_w = 0, screen_h = 0;
    std::atomic<bool> controls_shown{false};
    // Drag: its needle panel (cea0) came with the race; the controls stay until the race is left or paused (the needle, once it moves, is
    // drawn under other keys).
    std::atomic<bool> drag_hud_seen{false};
    std::atomic<int> hidden_reason{-1};   // why the controls were hidden last (logged when it changes): 0 shown, 1 not touch mode, 2 not in a race, 3 lab scene, 4 the game's HUD not drawn
    fs::path assets_dir;                       // the touch assets folder ([touch] hud_layout's layout is there too)
    PadSink pad_sink;
    PadOutput last_output;

    void publish() {   // under touch_mutex
        const PadOutput now = controls.output();
        if (now == last_output) return;
        last_output = now;
        held_actions_now = held_actions(now);
        if (pad_sink) pad_sink(now);
    }
    // A finger in a menu (the controls not on screen, the HUD touch): a click for the game alone, by the first finger down. In a race, a finger
    // that goes down on no touch control is the same click for the game's own buttons (race = true: no pointer motion, no camera turn).
    // With the controls hidden (menus, pause, the game's screens in a race) a finger is a tap or a swipe: lifted without moving far, a click
    // where it went down (pressed and released then: the game's DirectInput reports the press once); moved far, the game's menu direction,
    // once per step of the swipe (the carousels' arrows, the lists), and no click.
    uint32_t tap_finger = UINT32_MAX;
    bool tap_in_race = false, tap_on_release = false;
    float tap_x0 = 0, tap_y0 = 0, swipe_x = 0, swipe_y = 0;
    bool swiped = false;
    void menu_finger(const platform::InputEvent& e, bool race = false, bool click_on_down = false) {
        using platform::InputEventKind;
        if (!game_mouse || !real_window || hud::current_hud_mode() != hud::HudMode::touch) return;
        const platform::Rect r = real_window->client_logical_rect();   // the units of the mouse position the tap stands for
        const float w = float(r.right - r.left), h = float(r.bottom - r.top);
        if (w <= 0 || h <= 0) return;
        const float x = float(e.value) / float(platform::kFingerUnit) * w, y = float(e.value2) / float(platform::kFingerUnit) * h;
        const float step = 0.07f * std::min(w, h);      // a swipe step
        if (e.kind == InputEventKind::finger_down && tap_finger == UINT32_MAX) {
            tap_finger = e.code;
            tap_in_race = race;
            tap_on_release = !click_on_down;
            tap_x0 = swipe_x = x;
            tap_y0 = swipe_y = y;
            swiped = false;
            if (click.cancel()) game_mouse->button(false, e.time_ns);   // the last finger's click still down: let it go
            if (game_mouse->point(x, y, e.time_ns, race)) {      // the pointer first: the game lights the item under it
                click.pointed(now_ns());
                if (!tap_on_release) click.want_press();
            } else {
                click.cancel();
            }
            if (trace) say("touch tap: finger down at " + std::to_string(int(x)) + "," + std::to_string(int(y)) + " of " + std::to_string(int(w)) + "x" +
                           std::to_string(int(h)) + (race ? " (in a race: no pointer motion)" : ""));
        } else if (e.code == tap_finger && e.kind == InputEventKind::finger_motion) {
            if (!tap_on_release) return;                  // a click held on the game's button in a race stays where it went down
            const float dx = x - swipe_x, dy = y - swipe_y;
            if (std::max(std::fabs(dx), std::fabs(dy)) < step) return;
            uint8_t action;
            // Sideways the bar follows the finger like a phone's: pulled to the left, the item on the right comes in (the right arrow).
            if (std::fabs(dx) >= std::fabs(dy)) action = dx < 0 ? 30 : 29;
            else action = dy < 0 ? 27 : 28;
            pulse(action);
            swiped = true;
            swipe_x = x;
            swipe_y = y;
            if (trace) say("touch tap: swipe, the game's menu action " + std::to_string(action));
        } else if (e.code == tap_finger && e.kind == InputEventKind::finger_up) {
            tap_finger = UINT32_MAX;
            if (!tap_on_release || !swiped) click.want_click();   // the press and the release on the game's next polls (step_click)
            else click.cancel();
        }
    }

    void on_finger(const platform::InputEvent& e) {
        using platform::InputEventKind;
        if (!controls_shown.load()) {
            // A screen of the game with the controls hidden. In a race (an SMS, a message, the intro: the game is not paused) the click has no
            // pointer motion, so the mouse look does not turn the camera; in menus and the pause it moves the pointer as before.
            if (e.kind == InputEventKind::finger_down) menu_finger(e, game_mouse && game_mouse->muted());
            else menu_finger(e, tap_in_race);
            return;
        }
        if (tap_finger != UINT32_MAX && !tap_in_race && game_mouse) {   // the controls came up with a finger still on a menu: let the click go
            tap_finger = UINT32_MAX;
            if (click.cancel()) game_mouse->button(false, e.time_ns);
        }
        if (tap_in_race && e.code == tap_finger) {    // the finger clicking the game's own button
            menu_finger(e, true);
            return;
        }
        bool on_control = false;
        {
            std::lock_guard<std::mutex> lock(touch_mutex);
            if (screen_w <= 0) return;
            const float x = float(e.value) / float(platform::kFingerUnit) * screen_w, y = float(e.value2) / float(platform::kFingerUnit) * screen_h;
            bool changed = false;
            if (e.kind == InputEventKind::finger_down) on_control = changed = controls.finger_down(e.code, x, y);
            else if (e.kind == InputEventKind::finger_motion) changed = controls.finger_motion(e.code, x, y);
            else if (e.kind == InputEventKind::finger_up) changed = controls.finger_up(e.code);
            if (changed) publish();
        }
        // A finger down on no touch control: a click for whatever button of the game is there (out of the lock: the game's input gets it).
        if (e.kind == InputEventKind::finger_down && !on_control) menu_finger(e, true, true);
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

    // The touch controls over the game: the user's images, drawn while the HUD is touch and a race or free roam is on screen; the layout from
    // touch_layout.ini in the assets folder (modules/touch_hud/tools/touch_hud_editor.html, the lab's touch commands), else the built-in one.
    const fs::path assets = settings.assets.empty() ? program_dir / "touch" : settings.assets;
    m.assets_dir = assets;
    // On an upright phone (the launcher's orientation=portrait) the portrait layouts, when the folder has them.
    const auto present = [](const fs::path& file) { std::error_code ec; return fs::exists(file, ec); };
    const bool portrait = settings.portrait && present(assets / touch_layout_file_name(RaceHud::none, true));
    hud::set_touch_top_inset(settings.portrait ? settings.top_inset : 0.0f);
    const fs::path layout_file = assets / touch_layout_file_name(RaceHud::none, portrait);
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
    m.overlay = std::make_unique<hud::TouchOverlay>(assets, elements, [&m] {
        const auto because = [&m](int reason) {
            static const char* const why[] = {"shown", "the HUD mode is not touch", "not in a race or free roam (fe_in_race)", "the HUD lab's scene", "the game's HUD is not drawn yet"};
            if (m.hidden_reason.exchange(reason) != reason) m.say(std::string("touch HUD: controls ") + (reason ? std::string("hidden: ") + why[reason] : std::string(why[0])));
            return reason == 0;
        };
        if (hud::current_hud_mode() != hud::HudMode::touch || !nfsu2raw::mods::fe_in_race()) {
            m.drag_hud_seen = false;                       // paused, or out of the race: a restarted race waits for its needle again
            return because(hud::current_hud_mode() != hud::HudMode::touch ? 1 : 2);
        }
        for (const std::string& note : hudlab::hud_lab_take_notes()) m.say("HUD lab: " + note);
        if (hudlab::hud_lab_scene_busy()) return because(3);   // the lab's "scene" frames show the game alone
        // The race intro, the talking before a race: the game hides its own HUD, and the player cannot drive yet. While the lab runs it sees
        // the game's HUD pieces, so the controls show only with them. (Without the lab nothing tells; the controls show with the race.)
        // Two modes (the user's choice): drag waits for its needle panel cea0 (it comes with the race, after the intro); everything else is
        // the general mode and waits for the speedometer (the lab's check).
        bool known = false;
        const RaceHud race = active_race_hud(live_guest_reader());
        if (race != RaceHud::drag) m.drag_hud_seen = false;
        else if (hudlab::hud_lab_key_drawn(0xcea0, known)) m.drag_hud_seen = true;
        const bool drawn = race == RaceHud::drag ? m.drag_hud_seen.load()   // `known` set just above
                                                 : hudlab::hud_lab_game_hud_drawn(known);
        if (known && !drawn) return because(4);
        return because(0);
    }, m.say);
    m.overlay->watch_layout(layout_file);   // edits to touch_layout.ini and to the art show at once
    // Two modes: touch_layout_drag.ini in drag races (when the file exists), touch_layout.ini in everything else (race_hud.hpp).
    m.overlay->set_layout_chooser([assets, layout_file, portrait] {
        const fs::path own = assets / touch_layout_file_name(active_race_hud(live_guest_reader()), portrait);
        std::error_code ec;
        return fs::exists(own, ec) ? own : layout_file;
    });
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
        impl_->game_mouse = std::make_unique<GameMouseInput>(impl_->input, impl_->controls_shown);
        Impl* m = impl_.get();
        impl_->game_mouse->set_after_pump([m] { m->apply_actions(); });
    }
    return *impl_->game_mouse;
}

void TouchHud::set_pad_sink(PadSink sink) {
    std::lock_guard<std::mutex> lock(impl_->touch_mutex);
    impl_->pad_sink = std::move(sink);
}

uint32_t TouchHud::gfx_flags() const {
    if (impl_->settings.lab) return NUE_GFX_CAPTURE;   // the lab's screenshots (the next presented frame); not while only playing a layout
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
    const TouchHudSettings& s = impl_->settings;
    if (!s.lab && !s.hud_layout.empty()) {
        // [touch] hud_layout: the layout from the touch assets folder, applied while playing (the lab's tools are there but nobody calls them).
        const std::string folder = reinterpret_cast<const char*>(impl_->assets_dir.u8string().c_str());
        std::string layout = s.hud_layout;
        if (std::error_code ec; s.portrait && fs::exists(impl_->assets_dir / (layout + "_portrait.ini"), ec)) layout += "_portrait";
        const std::string error = hudlab::install_hud_lab(folder, layout, gfx);
        if (!error.empty()) return "HUD layout " + layout + ": not applied: " + error;
        return "HUD layout: " + layout + " from " + impl_->assets_dir.string() + " (the game's HUD moved for touch; the touch controls wait for it)";
    }
    if (!s.lab) return "HUD lab: off (no [touch] hud_layout: the game's HUD as it is, the touch controls show with the race)";
    // Before the widescreen layer: it installs the interface hooks the lab rides on. The game is not changed otherwise.
    const std::string error = hudlab::install_hud_lab(s.lab_dir, s.lab_layout, gfx);
    if (!error.empty()) return "HUD lab: not started: " + error;
    return "HUD lab: on, folder " + fs::absolute(fs::path(std::u8string(s.lab_dir.begin(), s.lab_dir.end()))).string() + ", layout " +
           (s.lab_layout.empty() ? "original" : s.lab_layout) + " (it edits the touch HUD: its changes show only while the HUD is touch, --hud touch on a PC)";
}

}  // namespace nfsu2::touchhud
