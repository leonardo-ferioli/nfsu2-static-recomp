// The touch HUD module: everything the 64-bit launcher needs for the touch HUD, behind one object the launcher creates once.
//   - which race HUD shows (hud_mode.hpp): classic while a hardware keyboard or a gamepad is connected, touch while neither is (or as [touch] hud says);
//   - the touch controls drawn over the game (touch_overlay.hpp) from touch_layout.ini in the touch assets folder, edited live;
//   - the HUD lab (hud_lab_glue.hpp, --hud-lab; not on Android).
// The launcher: creates it once the platform's input exists, adds gfx_flags() to its nue_gfx flags, sets overlay() as the Win32 layer's d3d9_overlay,
// calls install() before install_widescreen (the lab's hook must be filled before the widescreen layer installs the interface hooks), and destroys it
// before the platform's services go. Portable: NUE and the platform API only (no Windows API).
#pragma once
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>

#include "nue/gfx.h"
#include "touch_controls.hpp"
#include "touch_settings.hpp"

namespace nue::d3d9 { class Device; }
namespace nfsu2::platform { class Input; class Window; }

namespace nfsu2::touchhud {

class TouchHud {
public:
    using Say = std::function<void(const std::string&)>;
    using Overlay = std::function<void(nue::d3d9::Device& device, uint32_t width, uint32_t height)>;

    // Chooses the HUD and starts following the devices on `input` (which must outlive this object); reads the controls' layout.
    TouchHud(const TouchHudSettings& settings, platform::Input& input, const std::filesystem::path& program_dir, Say say);
    ~TouchHud();
    TouchHud(const TouchHud&) = delete;
    TouchHud& operator=(const TouchHud&) = delete;

    uint32_t gfx_flags() const;               // NUE_GFX_CAPTURE when the lab runs (its screenshots), else 0
    // The input to give the Win32 layer (and so the game): the platform's input, with no mouse for the game in a race while the HUD is touch
    // (a touch is not a mouse; menu taps are clicks made here). On every poll of it the touch controls hold the game's own actions
    // (game_actions.hpp: the keyboard device's action mask, as the game itself sets it for a key), no emulated joystick.
    platform::Input& game_input();
    // The window to give the Win32 layer: the platform's, except that while the HUD is touch the game's ShowCursor cannot show the mouse
    // pointer (a touch screen has none to show; the game calls ShowCursor whenever it likes). Valid while this object lives.
    platform::Window& game_window(platform::Window& base);
    Overlay overlay();                        // for Win32LayerOptions::d3d9_overlay; valid while this object lives
    std::string install(nue_gfx gfx);         // the lab when asked for; one line for the log

    // Also told the fingers' controller state (for a trace or a test): called on the input thread whenever it changes, and with a neutral
    // state when the controls go away. The game gets the touch controls through its own actions either way.
    using PadSink = std::function<void(const PadOutput& state)>;
    void set_pad_sink(PadSink sink);

    // Whether the touch HUD is in use now: true while the HUD is touch (no hardware keyboard and no gamepad connected, or hud=touch), false
    // while it is classic. Safe from any thread.
    bool touch_in_force() const;
    // Told whether the touch HUD is in use: once at once (with touch_in_force()), then whenever it changes (a keyboard or a gamepad connected or
    // disconnected). Called on the thread that pumps the input (the game's window thread) or, the first time, on the caller's; under a lock, so
    // it must not call set_mode_sink itself. An empty function stops the calls. For the console hub: a gamepad -> the console's race HUD.
    using ModeSink = std::function<void(bool touch_in_force)>;
    void set_mode_sink(ModeSink sink);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace nfsu2::touchhud
