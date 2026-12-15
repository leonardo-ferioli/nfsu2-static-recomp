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
    // The input to give the Win32 layer (and so the game): with the touch HUD on at start, the platform's input plus the touch controls' virtual
    // gamepad (platform/virtual_gamepad.hpp), which DirectInput lists to the game as a joystick; otherwise the platform's input as it is. While
    // the touch controls are on screen the game gets no mouse from it (Windows makes mouse moves of the touches: the camera would turn).
    platform::Input& game_input();
    // The window to give the Win32 layer: the platform's, except that while the HUD is touch the game's ShowCursor cannot show the mouse
    // pointer (a touch screen has none to show; the game calls ShowCursor whenever it likes). Valid while this object lives.
    platform::Window& game_window(platform::Window& base);
    Overlay overlay();                        // for Win32LayerOptions::d3d9_overlay; valid while this object lives
    std::string install(nue_gfx gfx);         // the lab when asked for; one line for the log

    // Where the fingers' controller state goes (the virtual gamepad the game reads as a joystick). Called on the input thread whenever it changes,
    // and with a neutral state when the controls go away. Without one, the fingers still press the controls on screen.
    using PadSink = std::function<void(const PadOutput& state)>;
    void set_pad_sink(PadSink sink);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace nfsu2::touchhud
