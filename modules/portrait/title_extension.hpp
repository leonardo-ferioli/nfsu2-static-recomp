// The title picture (PC_LOAD: sky, logo, cars, all in one 4:3 picture) carried on over an upright screen: above it the night sky goes on, below it the
// ground mirrors the picture, out of focus and darker with the distance. Nothing is added to the game's files: every piece is the same texture, drawn
// again with other coordinates before the picture itself, which stays whole and sharp in its place.
//
// A blur is the average of the picture taken at several places (taps). With blending, the k-th tap (from 0) at 1 / (k + 1) of opacity leaves the plain
// average of all of them. The spread of the taps is zero at the picture's edge, so there is no seam there.
// Plain arithmetic, with no game (portrait_tests.cpp); mods_anchor.cpp draws it.
#pragma once
#include "portrait.hpp"
#include <algorithm>
#include <cmath>
#include <vector>

namespace nfsu2::portrait {

struct ExtensionVertex { float x, y, u, v, r, g, b; };           // x, y: interface units; r, g, b: what the picture is multiplied by
struct ExtensionQuad { ExtensionVertex corner[4]; float alpha; };   // top left, top right, bottom right, bottom left

// The texture repeats: read at its very edge, the filter mixes in the opposite one (a thin line of the ground's gold at the top of the sky). Both the
// extension and the picture itself are read from this much inside.
inline constexpr float kPictureEdge = 0.002f;
inline float inside_texture(float t) { return std::clamp(t, kPictureEdge, 1.0f - kPictureEdge); }

// `left`, `right`: the picture across (its 480 units of height are 0..480). `reach`: interface units above and below it to fill.
inline std::vector<ExtensionQuad> title_extension(float left, float right, float reach) {
    std::vector<ExtensionQuad> quads;
    if (!(reach > 0.0f) || !(right > left)) return quads;
    constexpr int kSkyRows = 5, kSkyTaps = 9, kGroundRows = 7, kGroundTaps = 16;
    // Rows are thinner near the picture, where the light changes most.
    const auto row = [&](int i, int rows) { const float t = float(i) / float(rows); return reach / kLayoutHeight * t * (0.45f + 0.55f * t); };   // distance in picture heights
    const auto fade = [](float d, float speed) { return std::exp(-speed * d); };
    const auto vertex = [&](bool sky, bool at_right, float d, float du, float dv) {
        ExtensionVertex p;
        p.x = at_right ? right : left;
        p.y = sky ? -d * kLayoutHeight : (1.0f + d) * kLayoutHeight;
        p.u = inside_texture((at_right ? 1.0f : 0.0f) + du);
        if (sky) {
            p.v = inside_texture(0.04f * (1.0f - fade(d, 3.0f)) + dv);
            const float k = fade(d, 1.9f);
            p.r = 0.10f + 0.90f * k; p.g = 0.13f + 0.87f * k; p.b = 0.24f + 0.76f * k;
        } else {
            p.v = inside_texture(1.0f - 0.55f * d + dv);
            p.r = p.g = p.b = 0.05f + 0.95f * fade(d, 3.6f);
        }
        return p;
    };
    for (const bool sky : {true, false}) {
        const int rows = sky ? kSkyRows : kGroundRows, taps = sky ? kSkyTaps : kGroundTaps;
        for (int i = 0; i < rows; ++i) {
            const float near_d = row(i, rows), far_d = row(i + 1, rows);
            for (int k = 0; k < taps; ++k) {
                float ox, oy;   // the tap's place in a disc of radius 1 (the sky: along the horizontal)
                if (sky) { ox = 2.0f * float(k) / float(taps - 1) - 1.0f; oy = 0.0f; }
                else { const float a = 2.39996f * float(k), r = std::sqrt((float(k) + 0.5f) / float(taps)); ox = r * std::cos(a); oy = r * std::sin(a); }
                const float spread_x = sky ? 0.07f : 0.13f, spread_y = 0.16f;
                const auto at = [&](bool at_right, float d) { return vertex(sky, at_right, d, ox * spread_x * std::min(d, 1.0f), oy * spread_y * std::min(d, 1.0f)); };
                const float top = sky ? far_d : near_d, bottom = sky ? near_d : far_d;
                quads.push_back({{at(false, top), at(true, top), at(true, bottom), at(false, bottom)}, 1.0f / float(k + 1)});
            }
        }
    }
    return quads;
}

}  // namespace nfsu2::portrait
