#include "touch_overlay.hpp"
#include "overlay_image.hpp"

#include "nue/d3d9_device.hpp"

#include <algorithm>
#include <cmath>
#include <array>
#include <cstring>
#include <fstream>
#include <iterator>
#include <span>

namespace nfsu2::hud {
namespace fs = std::filesystem;
namespace d9 = nue::d3d9;

namespace {
using Image = OverlayImage;

// ---- images drawn here ("@name"): drawn from scratch with signed distances, 4x the largest size they are shown at, antialiased by one texel.
float clamp01(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }
float coverage(float distance, float texel) { return clamp01(0.5f - distance / texel); }   // distance < 0 inside

// Distance from p to the segment a-b.
float segment_distance(float px, float py, float ax, float ay, float bx, float by) {
    const float vx = bx - ax, vy = by - ay, wx = px - ax, wy = py - ay;
    const float t = clamp01((wx * vx + wy * vy) / (vx * vx + vy * vy));
    const float dx = wx - t * vx, dy = wy - t * vy;
    return std::sqrt(dx * dx + dy * dy);
}

// A translucent disc: white fill that grows lighter towards the rim, a thin rim line, and a soft sheen from the upper left. `pressed`: brighter.
void draw_disc(bool pressed, int size, std::vector<uint8_t>& rgba) {
    const float c = 0.5f * size, r = 0.5f * size - 2.0f;
    const float fill_center = pressed ? 0.22f : 0.07f, fill_rim = pressed ? 0.42f : 0.20f, rim = pressed ? 0.70f : 0.42f;
    for (int y = 0; y < size; ++y)
        for (int x = 0; x < size; ++x) {
            const float dx = x + 0.5f - c, dy = y + 0.5f - c, d = std::sqrt(dx * dx + dy * dy);
            const float inside = coverage(d - r, 1.0f);
            const float t = clamp01(d / r);
            float a = fill_center + (fill_rim - fill_center) * t * t;
            a += 0.10f * clamp01(1.0f - (dx + dy + r) / (1.4f * r));                               // sheen from the upper left
            const float ring = coverage(std::fabs(d - (r - 0.012f * size)) - 0.008f * size, 1.0f);
            a = std::max(a * inside, rim * ring);
            uint8_t* p = &rgba[(size_t(y) * size + x) * 4];
            p[0] = p[1] = p[2] = 255;
            p[3] = uint8_t(std::lround(clamp01(a) * 255));
        }
}

// A chevron pointing right (or left), one or two strokes, white fading to light grey towards the bottom, in a w x h box.
void draw_chevron(bool left, bool doubled, int w, int h, std::vector<uint8_t>& rgba) {
    const float t = 0.17f * h;                                                   // stroke half-width
    const float span = doubled ? 0.46f * w : 0.0f;                              // the second stroke's offset
    const float head = doubled ? 0.54f * w - 2 * t : w - 2 * t;                  // how far a stroke reaches forward
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            float px = x + 0.5f, py = y + 0.5f;
            if (left) px = w - px;
            float d = 1e9f;
            for (int k = 0; k < (doubled ? 2 : 1); ++k) {
                const float x0 = t + k * span, x1 = x0 + head;
                d = std::min(d, std::min(segment_distance(px, py, x0, t, x1, 0.5f * h), segment_distance(px, py, x1, 0.5f * h, x0, h - t)));
            }
            const float a = coverage(d - t, 1.0f);
            const float shade = 1.0f - 0.22f * (py / h);
            uint8_t* p = &rgba[(size_t(y) * w + x) * 4];
            p[0] = p[1] = p[2] = uint8_t(std::lround(255 * shade));
            p[3] = uint8_t(std::lround(a * 0.92f * 255));
        }
}

bool draw_builtin(const std::string& name, Image& out, std::string& error) {
    int w = 0, h = 0;
    std::vector<uint8_t> rgba;
    if (name == "@disc" || name == "@disc_pressed") {
        w = h = 512;
        rgba.resize(size_t(w) * h * 4);
        draw_disc(name == "@disc_pressed", w, rgba);
    } else if (name == "@chevron_left" || name == "@chevron_right" || name == "@chevron_left_double" || name == "@chevron_right_double") {
        const bool doubled = name.find("double") != std::string::npos;
        h = 288;
        w = doubled ? 336 : 200;
        rgba.resize(size_t(w) * h * 4);
        draw_chevron(name.find("left") != std::string::npos, doubled, w, h, rgba);
    } else {
        error = "unknown built-in image " + name;
        return false;
    }
    overlay_image_from_rgba(rgba.data(), w, h, out);
    return true;
}
}  // namespace

struct TouchOverlay::Impl {
    fs::path assets;
    std::vector<TouchElement> elements;
    Visible visible;
    Log log;

    // The rest picture and, when there is one (the name with _rest. -> _pressed.), the pressed picture.
    struct Loaded { Image image; bool ok = false; d9::TextureId texture; Image pressed_image; bool pressed_ok = false; d9::TextureId pressed_texture; };
    std::vector<Loaded> loaded;          // one per element
    bool images_read = false;
    d9::Device* device = nullptr;        // the device the textures belong to

    // Live editing (watch_layout), and the file of the race type (set_layout_chooser).
    fs::path layout_file;
    std::function<fs::path()> chooser;
    fs::file_time_type layout_stamp{};
    std::vector<fs::file_time_type> image_stamps;   // one per element, when its image was read
    uint32_t frames_since_check = 0;

    // The touch side.
    Pressed pressed;
    LayoutSeen layout_seen;
    Shown shown;
    bool was_shown = false, layout_dirty = true;
    uint32_t seen_width = 0, seen_height = 0;

    static fs::file_time_type stamp_of(const fs::path& p) {
        std::error_code ec;
        const auto t = fs::last_write_time(p, ec);
        return ec ? fs::file_time_type{} : t;
    }
    void remember_image_stamps() {
        image_stamps.assign(elements.size(), {});
        for (size_t i = 0; i < elements.size(); ++i)
            if (!elements[i].image.empty() && elements[i].image[0] != '@') image_stamps[i] = stamp_of(find_image(elements[i].image));
    }
    void drop_textures(d9::Device& d) {
        if (device == &d)
            for (Loaded& l : loaded) {
                if (l.texture) d.destroy(l.texture);
                if (l.pressed_texture) d.destroy(l.pressed_texture);
            }
        loaded.clear();
        images_read = false;
        device = nullptr;
    }
    // Called from draw(): reads the layout and the images again when their files changed.
    void check_for_edits(d9::Device& d) {
        if (layout_file.empty() || ++frames_since_check < 30) return;
        frames_since_check = 0;
        if (chooser) {
            if (fs::path wanted = chooser(); !wanted.empty() && wanted != layout_file) {
                if (log) log("touch HUD: the layout for this race: " + wanted.string());
                layout_file = std::move(wanted);
                layout_stamp = {};             // read now
            }
        }
        bool reload_images = false;
        const auto now = stamp_of(layout_file);
        if (now != layout_stamp) {
            layout_stamp = now;
            std::ifstream in(layout_file, std::ios::binary);
            std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
            std::vector<TouchElement> fresh;
            std::string error;
            if (!in.bad() && parse_touch_layout(text, fresh, error)) {
                bool same_images = fresh.size() == elements.size();
                for (size_t i = 0; same_images && i < fresh.size(); ++i) same_images = fresh[i].image == elements[i].image;
                elements = std::move(fresh);
                layout_dirty = true;
                reload_images = !same_images;
                if (log) log("touch HUD: " + layout_file.string() + " changed: " + std::to_string(elements.size()) + " controls");
            } else if (log) {
                log("touch HUD: " + layout_file.string() + " changed but was not used (" + error + "); the controls stay as they were");
            }
        }
        if (!reload_images && image_stamps.size() == elements.size())
            for (size_t i = 0; i < elements.size() && !reload_images; ++i)
                if (!elements[i].image.empty() && elements[i].image[0] != '@' && stamp_of(find_image(elements[i].image)) != image_stamps[i]) reload_images = true;
        if (reload_images) {
            if (log) log("touch HUD: images changed, reading them again");
            drop_textures(d);
        }
    }

    void read_images() {
        images_read = true;
        loaded.resize(elements.size());
        int ok = 0;
        for (size_t i = 0; i < elements.size(); ++i) {
            std::string error;
            const std::string& name = elements[i].image;
            if (name == "@none") continue;   // an invisible touch area (the phone and the map of the game's own HUD): nothing to draw
            const bool read = !name.empty() && name[0] == '@' ? draw_builtin(name, loaded[i].image, error) : load_overlay_png(find_image(name), loaded[i].image, error);
            if (read) { loaded[i].ok = true; ++ok; }
            else if (log) log("touch HUD: " + error);
            if (const size_t at = name.rfind("_rest."); read && at != std::string::npos && name[0] != '@') {
                const std::string pressed_name = name.substr(0, at) + "_pressed." + name.substr(at + 6);
                std::string unused;
                if (const fs::path p = find_image(pressed_name); fs::exists(p) && load_overlay_png(p, loaded[i].pressed_image, unused)) loaded[i].pressed_ok = true;
            }
        }
        if (log) log("touch HUD: " + std::to_string(ok) + " of " + std::to_string(elements.size()) + " images read from " + assets.string());
        remember_image_stamps();
    }

    // The image's path: as written, relative to the assets folder; if it is not there, a file of that name anywhere under the folder (the editor
    // adds loose images by their bare name).
    fs::path find_image(const std::string& name) const {
        const fs::path direct = assets / fs::path(std::u8string(name.begin(), name.end()));
        std::error_code ec;
        if (fs::exists(direct, ec)) return direct;
        const fs::path wanted = fs::path(std::u8string(name.begin(), name.end())).filename();
        for (auto it = fs::recursive_directory_iterator(assets, fs::directory_options::skip_permission_denied, ec); !ec && it != fs::recursive_directory_iterator(); it.increment(ec))
            if (it->is_regular_file(ec) && it->path().filename() == wanted) return it->path();
        return direct;
    }

    void prepare(d9::Device& d) {
        if (!images_read) read_images();
        if (device == &d) return;
        // A new device (the first frame, or the game made its device again): the textures of the old one went with it.
        device = &d;
        int ok = 0;
        for (Loaded& l : loaded) {
            l.texture = {};
            l.pressed_texture = {};
            if (l.ok && upload_overlay_image(d, l.image, l.texture)) ++ok;
            if (l.pressed_ok) upload_overlay_image(d, l.pressed_image, l.pressed_texture);
        }
        if (log) log("touch HUD: " + std::to_string(ok) + " textures made on the game's device");
    }

    void draw(d9::Device& d, uint32_t width, uint32_t height) {
        const bool now_shown = visible && visible() && width != 0 && height != 0;
        if (now_shown != was_shown) {
            was_shown = now_shown;
            if (now_shown) frames_since_check = 29;   // the race's own layout file at once (set_layout_chooser), not half a second later
            if (shown) shown(now_shown);
        }
        if (!now_shown) return;
        check_for_edits(d);
        prepare(d);
        if (layout_seen && (layout_dirty || width != seen_width || height != seen_height)) {
            layout_dirty = false;
            seen_width = width;
            seen_height = height;
            layout_seen(elements, width, height);
        }
        begin_overlay_quads(d, width, height);
        for (size_t i = 0; i < elements.size(); ++i) {
            if (!loaded[i].ok || !loaded[i].texture) continue;
            const ScreenRect r = place_touch_element(elements[i], float(width), float(height), true);
            const float x0 = r.x0 - 0.5f, y0 = r.y0 - 0.5f, x1 = r.x1 - 0.5f, y1 = r.y1 - 0.5f;   // Direct3D 9 pixel centres
            const uint32_t a = uint32_t(std::lround(std::clamp(elements[i].opacity, 0.0f, 1.0f) * 255.0f));
            const uint32_t color = a << 24 | a << 16 | a << 8 | a;                                    // premultiplied: every channel times the opacity
            if (a == 0) continue;
            const OverlayVertex quad[4] = {{x0, y0, 0, 1, color, 0, 0}, {x1, y0, 0, 1, color, 1, 0},
                                    {x0, y1, 0, 1, color, 0, 1}, {x1, y1, 0, 1, color, 1, 1}};
            const bool down = pressed && loaded[i].pressed_texture && pressed(i);
            d.set_texture(0, down ? loaded[i].pressed_texture : loaded[i].texture);
            d.draw_up(kOverlayTriangleStrip, 2, std::as_bytes(std::span<const OverlayVertex>(quad)), sizeof(OverlayVertex));
        }
    }
};

TouchOverlay::TouchOverlay(fs::path assets, std::vector<TouchElement> elements, Visible visible, Log log) : impl_(std::make_unique<Impl>()) {
    impl_->assets = std::move(assets);
    impl_->elements = std::move(elements);
    impl_->visible = std::move(visible);
    impl_->log = std::move(log);
}
TouchOverlay::~TouchOverlay() = default;

void TouchOverlay::draw(nue::d3d9::Device& device, uint32_t width, uint32_t height) { impl_->draw(device, width, height); }

void TouchOverlay::set_touch_side(Pressed pressed, LayoutSeen layout_seen, Shown shown) {
    impl_->pressed = std::move(pressed);
    impl_->layout_seen = std::move(layout_seen);
    impl_->shown = std::move(shown);
}

void TouchOverlay::set_layout_chooser(LayoutChooser chooser) { impl_->chooser = std::move(chooser); }

void TouchOverlay::watch_layout(std::filesystem::path layout_file) {
    impl_->layout_stamp = Impl::stamp_of(layout_file);
    impl_->layout_file = std::move(layout_file);
}

}  // namespace nfsu2::hud
