// The touch controls drawn over the game (Win32LayerOptions::d3d9_overlay): the user's PNGs as textured quads through NUE's Direct3D 9 layer, after
// the game's frame and before Present, while the HUD is touch (hud_mode.hpp) and a race or free roam is on screen. No window of its own.
#pragma once
#include "touch_layout.hpp"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace nue::d3d9 { class Device; }

namespace nfsu2::hud {

class TouchOverlay {
public:
    using Log = std::function<void(const std::string&)>;
    using Visible = std::function<bool()>;
    // `assets`: the folder with the user's art (arrows/, pedals/, buttons/ ...). `visible`: whether the controls are drawn this frame.
    TouchOverlay(std::filesystem::path assets, std::vector<TouchElement> elements, Visible visible, Log log);
    ~TouchOverlay();

    // Draws the controls on the game's back buffer (width x height). Called by the facade just before Present, on the render thread.
    void draw(nue::d3d9::Device& device, uint32_t width, uint32_t height);

    // Live editing: about twice a second (checked while drawing) the overlay looks at `layout_file` (touch_layout.ini) and at the images it
    // uses; when the file changed it reads the layout again, when an image changed (or the layout names other images) it reads the images and
    // makes their textures again. A layout that does not parse is reported and the controls on screen stay as they were.
    void watch_layout(std::filesystem::path layout_file);
    // The layout file to show now (asked twice a second from draw(); the race type has its own file): when it changes, its controls come in.
    using LayoutChooser = std::function<std::filesystem::path()>;
    void set_layout_chooser(LayoutChooser chooser);
    // Decodes the images of these layout files (touch_layout.ini, touch_layout_drag.ini) on a thread of its own, now, so that showing the
    // controls or switching layouts in a race decodes nothing on the game's thread (only the textures are made, once per device).
    void preload(std::vector<std::filesystem::path> layout_files);

    // The touch side (touch_controls.hpp). Set before the first frame; all three are called on the render thread, from draw().
    using Pressed = std::function<bool(size_t element)>;                                                  // draw that element's pressed picture
    using LayoutSeen = std::function<void(const std::vector<TouchElement>& elements, uint32_t width, uint32_t height)>;   // the controls as drawn
    using Shown = std::function<void(bool shown)>;                                                        // the controls appeared / went away
    void set_touch_side(Pressed pressed, LayoutSeen layout_seen, Shown shown);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace nfsu2::hud
