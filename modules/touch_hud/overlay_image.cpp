#include "overlay_image.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <fstream>
#include <iterator>

#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunused-function"
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
#endif
#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#include "third_party/nue-engine/src/texture/third_party/stb/stb_image.h"
#if defined(__clang__)
#pragma clang diagnostic pop
#endif

namespace nfsu2::hud {
namespace fs = std::filesystem;
namespace d9 = nue::d3d9;

namespace {
constexpr uint32_t kFmtA8R8G8B8 = 21, kPoolManaged = 1;
constexpr uint32_t kFvfXyzRhwDiffuseTex1 = 0x004 | 0x040 | 0x100;
}  // namespace

// Straight-alpha RGBA rows -> premultiplied BGRA with its mip chain.
void overlay_image_from_rgba(const uint8_t* rgba, int w, int h, OverlayImage& out) {
    out.width = uint32_t(w);
    out.height = uint32_t(h);
    out.levels.clear();
    std::vector<uint8_t> level(size_t(w) * size_t(h) * 4);
    for (size_t i = 0; i < size_t(w) * size_t(h); ++i) {
        const uint32_t a = rgba[i * 4 + 3];
        level[i * 4 + 0] = uint8_t((rgba[i * 4 + 2] * a + 127) / 255);   // B
        level[i * 4 + 1] = uint8_t((rgba[i * 4 + 1] * a + 127) / 255);   // G
        level[i * 4 + 2] = uint8_t((rgba[i * 4 + 0] * a + 127) / 255);   // R
        level[i * 4 + 3] = uint8_t(a);
    }
    out.levels.push_back(std::move(level));
    uint32_t lw = out.width, lh = out.height;
    while (lw > 1 || lh > 1) {
        const uint32_t nw = std::max(1u, lw / 2), nh = std::max(1u, lh / 2);
        const std::vector<uint8_t>& src = out.levels.back();
        std::vector<uint8_t> dst(size_t(nw) * nh * 4);
        for (uint32_t y = 0; y < nh; ++y)
            for (uint32_t x = 0; x < nw; ++x)
                for (int c = 0; c < 4; ++c) {
                    uint32_t sum = 0, count = 0;
                    for (uint32_t dy = 0; dy < 2; ++dy)
                        for (uint32_t dx = 0; dx < 2; ++dx) {
                            const uint32_t sx = std::min(lw - 1, x * 2 + dx), sy = std::min(lh - 1, y * 2 + dy);
                            sum += src[(size_t(sy) * lw + sx) * 4 + c];
                            ++count;
                        }
                    dst[(size_t(y) * nw + x) * 4 + c] = uint8_t((sum + count / 2) / count);
                }
        out.levels.push_back(std::move(dst));
        lw = nw;
        lh = nh;
    }
}

bool load_overlay_png(const fs::path& file, OverlayImage& out, std::string& error) {
    std::ifstream in(file, std::ios::binary);
    if (!in) { error = "cannot open " + file.string(); return false; }
    const std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    int w = 0, h = 0, n = 0;
    stbi_uc* rgba = stbi_load_from_memory(bytes.data(), int(bytes.size()), &w, &h, &n, 4);
    if (!rgba) { error = file.string() + ": " + (stbi_failure_reason() ? stbi_failure_reason() : "not a PNG"); return false; }
    overlay_image_from_rgba(rgba, w, h, out);
    stbi_image_free(rgba);
    return true;
}

bool upload_overlay_image(d9::Device& d, const OverlayImage& img, d9::TextureId& texture) {
    const auto made = d.create_texture(img.width, img.height, uint32_t(img.levels.size()), 0, kFmtA8R8G8B8, kPoolManaged);
    if (!made) return false;
    uint32_t lw = img.width, lh = img.height;
    for (uint32_t level = 0; level < img.levels.size(); ++level) {
        const auto region = d.lock_texture(made.value, level, 0, nullptr, 0);
        if (!region || !region.value.data) { d.destroy(made.value); return false; }
        for (uint32_t y = 0; y < lh; ++y) std::memcpy(region.value.data + size_t(y) * region.value.pitch, img.levels[level].data() + size_t(y) * lw * 4, size_t(lw) * 4);
        d.unlock_texture(made.value, level, 0);
        lw = std::max(1u, lw / 2);
        lh = std::max(1u, lh / 2);
    }
    texture = made.value;
    return true;
}

void begin_overlay_quads(d9::Device& d, uint32_t width, uint32_t height) {
    // Fixed-function textured quads with premultiplied alpha, no depth, no culling.
    const std::array<std::pair<uint32_t, uint32_t>, 15> states = {{{7, 0}, {14, 0}, {15, 0}, {19, 2}, {20, 6}, {22, 1}, {27, 1}, {28, 0}, {52, 0},
                                                                    {137, 0}, {168, 0xF}, {171, 1}, {174, 0}, {194, 0}, {206, 0}}};
    for (const auto& [state, value] : states) d.set_render_state(state, value);
    d.set_texture_stage_state(0, 1, 4); d.set_texture_stage_state(0, 2, 2); d.set_texture_stage_state(0, 3, 0);   // colour = texture * diffuse
    d.set_texture_stage_state(0, 4, 4); d.set_texture_stage_state(0, 5, 2); d.set_texture_stage_state(0, 6, 0);   // alpha = texture * diffuse
    d.set_texture_stage_state(0, 11, 0); d.set_texture_stage_state(0, 24, 0);
    d.set_texture_stage_state(1, 1, 1); d.set_texture_stage_state(1, 4, 1);                                       // stage 1 off
    d.set_sampler_state(0, 1, 3); d.set_sampler_state(0, 2, 3);                                                    // clamp
    d.set_sampler_state(0, 5, 2); d.set_sampler_state(0, 6, 2); d.set_sampler_state(0, 7, 2);                      // linear, linear mips
    d.set_sampler_state(0, 8, 0); d.set_sampler_state(0, 9, 0); d.set_sampler_state(0, 11, 0);
    d.set_vertex_shader({});
    d.set_pixel_shader({});
    d.set_fvf(kFvfXyzRhwDiffuseTex1);
    const uint32_t viewport[4] = {0, 0, width, height};
    d.set_viewport(viewport, 0.0f, 1.0f);
}

}  // namespace nfsu2::hud
