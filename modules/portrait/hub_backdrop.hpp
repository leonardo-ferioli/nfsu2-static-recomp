// The front end on an upright screen: the menus keep the original 4:3 picture in the middle and, above and below it, the game's own scenery is nearly
// black. Two pieces of one tall picture (portrait/hub.png in the touch assets folder: a night city, wet asphalt) are drawn there over the scene, fading
// into it before the menus begin. Only while the front end draws its 3D scene: not over the title, the videos, the loading screens or a race.
// The arithmetic is here, tested without a window (portrait_tests.cpp); hub_backdrop.cpp draws it through NUE's Direct3D 9 layer.
#pragma once
#include "portrait.hpp"
#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace nue::d3d9 { class Device; }

namespace nfsu2::portrait {

struct BackdropRow { float y, v, alpha; };                      // a line across the whole screen: pixels from the top, the picture's v, opacity
struct Backdrop { std::vector<BackdropRow> top, bottom; };      // each a strip, from top to bottom; empty: nothing to draw

// The screen and the picture, in pixels. The picture is as wide as the screen; its top stays at the screen's top and its bottom at the screen's bottom.
inline Backdrop hub_backdrop(float width, float height, float art_width, float art_height) {
    Backdrop out;
    if (!(width > 0) || !(art_width > 0) || !(art_height > 0)) return out;
    const float free = 0.5f * (height - width / kOriginalAspect);   // above the menus' picture, and below it
    if (!(free > 0.02f * height)) return out;
    const float art = std::max(width * art_height / art_width, 2.0f * free);   // its height on this screen: never read past its middle
    constexpr int kRows = 8;
    constexpr float kSolid = 0.55f;   // the share of the strip, from the screen's edge, that is only the picture
    for (int i = 0; i <= kRows; ++i) {
        const float t = kSolid + (1.0f - kSolid) * float(i) / float(kRows), f = float(i) / float(kRows);
        const float alpha = 1.0f - f * f * (3.0f - 2.0f * f);
        if (i == 0) { out.top.push_back({0.0f, 0.0f, 1.0f}); out.bottom.push_back({height, 1.0f, 1.0f}); }
        out.top.push_back({t * free, t * free / art, alpha});
        out.bottom.push_back({height - t * free, 1.0f - t * free / art, alpha});
    }
    std::reverse(out.bottom.begin(), out.bottom.end());
    return out;
}

// The title: one tall picture (portrait/title.png) over the whole screen, in place of the game's own 4:3 one. What does not fit is cut the same on both sides.
struct TitleArea { float u0 = 0, u1 = 0, v0 = 0, v1 = 0; bool shown = false; };
inline TitleArea title_area(float width, float height, float art_width, float art_height) {
    if (!(width > 0) || !(height > width) || !(art_width > 0) || !(art_height > 0)) return {};
    const float ratio = (width / height) / (art_width / art_height), u = std::min(1.0f, ratio), v = std::min(1.0f, 1.0f / ratio);   // the shares of the picture seen
    return {0.5f - 0.5f * u, 0.5f + 0.5f * u, 0.5f - 0.5f * v, 0.5f + 0.5f * v, true};
}

class HubBackdrop {
public:
    using Log = std::function<void(const std::string&)>;
    // `picture`: a PNG, read the first time it is needed; if it is not there, the menus are as they were.
    HubBackdrop(std::filesystem::path picture, Log log);
    ~HubBackdrop();
    void draw(nue::d3d9::Device& device, uint32_t width, uint32_t height);   // once per frame that has the 3D scene, over it and under the menus

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

class TitlePicture {
public:
    TitlePicture(std::filesystem::path picture, HubBackdrop::Log log);
    ~TitlePicture();
    // In place of the game's title picture; `shade` 0..1 is how bright that one is now (it fades). False: nothing drawn (no picture, or not an upright screen).
    bool draw(nue::d3d9::Device& device, uint32_t width, uint32_t height, float shade);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace nfsu2::portrait
