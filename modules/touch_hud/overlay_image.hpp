// What the port draws over the finished frame with the user's or its own PNGs (the touch controls, the portrait menu's backdrop): the image with its
// mip levels, its texture, and the state of NUE's Direct3D 9 layer for textured quads.
#pragma once
#include "nue/d3d9_device.hpp"

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace nfsu2::hud {

inline constexpr uint32_t kOverlayTriangleStrip = 5;
struct OverlayVertex { float x, y, z, rhw; uint32_t color; float u, v; };   // screen pixels; the colour premultiplied by its alpha
static_assert(sizeof(OverlayVertex) == 28);

// One image: premultiplied BGRA levels, largest first (each half the size of the one before, box filtered), ready for a managed texture.
struct OverlayImage {
    uint32_t width = 0, height = 0;
    std::vector<std::vector<uint8_t>> levels;
};

void overlay_image_from_rgba(const uint8_t* rgba, int w, int h, OverlayImage& out);   // straight alpha
bool load_overlay_png(const std::filesystem::path& file, OverlayImage& out, std::string& error);
bool upload_overlay_image(nue::d3d9::Device& device, const OverlayImage& image, nue::d3d9::TextureId& texture);
void begin_overlay_quads(nue::d3d9::Device& device, uint32_t width, uint32_t height);   // every state the quads need but the texture

}  // namespace nfsu2::hud
