#include "hub_backdrop.hpp"

#include "modules/touch_hud/overlay_image.hpp"
#include "nue/d3d9_device.hpp"

#include <chrono>
#include <cmath>
#include <span>

namespace nfsu2::portrait {
namespace d9 = nue::d3d9;

namespace {
struct TallPicture {   // a PNG read the first time it is needed, and strips of it across the whole screen
    std::filesystem::path picture;
    std::string name;
    HubBackdrop::Log log;
    hud::OverlayImage image;
    bool read = false, ok = false;
    d9::Device* device = nullptr;   // the device the texture belongs to
    d9::TextureId texture;

    void say(const std::string& text) const { if (log) log("portrait: " + text); }

    bool ready(d9::Device& d) {
        if (!read) {
            read = true;
            std::string error;
            ok = hud::load_overlay_png(picture, image, error);
            say(ok ? name + " " + std::to_string(image.width) + "x" + std::to_string(image.height) + " from " + picture.string() : "no " + name + ": " + error);
        }
        if (!ok) return false;
        if (device != &d) {         // the first frame, or the game made its device again: the old texture went with the old one
            device = &d;
            texture = {};
            if (!hud::upload_overlay_image(d, image, texture)) say("the texture of the " + name + " could not be made");
        }
        return bool(texture);
    }

    void strip(d9::Device& d, const std::vector<BackdropRow>& rows, float width, float opacity) const {
        std::vector<hud::OverlayVertex> v;
        for (const BackdropRow& r : rows) {
            const uint32_t a = uint32_t(std::lround(255.0f * r.alpha * opacity)), color = a << 24 | a << 16 | a << 8 | a;   // premultiplied
            v.push_back({-0.5f, r.y - 0.5f, 0, 1, color, 0, r.v});
            v.push_back({width - 0.5f, r.y - 0.5f, 0, 1, color, 1, r.v});
        }
        if (v.size() >= 4) d.draw_up(hud::kOverlayTriangleStrip, uint32_t(v.size() - 2), std::as_bytes(std::span<const hud::OverlayVertex>(v)), sizeof(hud::OverlayVertex));
    }
};
}  // namespace

struct HubBackdrop::Impl : TallPicture {
    float shown = 0.0f;             // it comes in a few frames each time the scene does
    std::chrono::steady_clock::time_point last{};
};
struct TitlePicture::Impl : TallPicture {};

HubBackdrop::HubBackdrop(std::filesystem::path picture, Log log) : impl_(std::make_unique<Impl>()) {
    impl_->picture = std::move(picture);
    impl_->name = "menu backdrop";
    impl_->log = std::move(log);
}
HubBackdrop::~HubBackdrop() = default;

void HubBackdrop::draw(d9::Device& d, uint32_t width, uint32_t height) {
    Impl& m = *impl_;
    if (height <= width || !m.ready(d)) return;
    const auto now = std::chrono::steady_clock::now();
    if (now - m.last > std::chrono::milliseconds(300)) m.shown = 0.0f;
    m.last = now;
    m.shown = std::min(1.0f, m.shown + 1.0f / 15.0f);
    const Backdrop b = hub_backdrop(float(width), float(height), float(m.image.width), float(m.image.height));
    if (b.top.empty()) return;
    hud::begin_overlay_quads(d, width, height);
    d.set_texture(0, m.texture);
    m.strip(d, b.top, float(width), m.shown);
    m.strip(d, b.bottom, float(width), m.shown);
}

TitlePicture::TitlePicture(std::filesystem::path picture, HubBackdrop::Log log) : impl_(std::make_unique<Impl>()) {
    impl_->picture = std::move(picture);
    impl_->name = "title picture";
    impl_->log = std::move(log);
}
TitlePicture::~TitlePicture() = default;

bool TitlePicture::draw(d9::Device& d, uint32_t width, uint32_t height, float shade) {
    Impl& m = *impl_;
    if (height <= width || !m.ready(d)) return false;
    hud::begin_overlay_quads(d, width, height);
    d.set_texture(0, m.texture);
    const TitleArea a = title_area(float(width), float(height), float(m.image.width), float(m.image.height));
    const uint32_t c = uint32_t(std::lround(255.0f * std::clamp(shade, 0.0f, 1.0f))), color = 0xff000000u | c << 16 | c << 8 | c;
    const float right = float(width) - 0.5f, bottom = float(height) - 0.5f;
    const hud::OverlayVertex v[4] = {{-0.5f, -0.5f, 0, 1, color, a.u0, a.v0}, {right, -0.5f, 0, 1, color, a.u1, a.v0},
                                     {-0.5f, bottom, 0, 1, color, a.u0, a.v1}, {right, bottom, 0, 1, color, a.u1, a.v1}};
    d.draw_up(hud::kOverlayTriangleStrip, 2, std::as_bytes(std::span<const hud::OverlayVertex>(v)), sizeof(hud::OverlayVertex));
    return true;
}

}  // namespace nfsu2::portrait
