// Upscaling of the 64-bit launcher (NUE's upscale module, nue/upscale.h): the game renders below the screen's resolution, with the screen's own aspect ratio,
// and a spatial upscaler draws its back buffer into the window (the Direct3D 9 layer's present hook, nue_legacy/d3d9_gfx.hpp).
//
// launcher.ini, section [upscale] (also the command line: --upscaler KEY, --render MODE):
//   upscaler = auto | off | <nue_upscaler_key>   auto: on phones and tablets the best available SPATIAL provider (SGSR 1, then FSR 1, then bilinear);
//                                                  elsewhere off. Only spatial providers fit the present hook: the temporal ones (FSR 2, SGSR 2, Arm ASR...)
//                                                  need depth, motion vectors and jitter the game does not give.
//   render   = auto | fhd | hd | native | WIDTHxHEIGHT
//                                                  fhd: 1920 pixels on the long side, hd: 1280, with the screen's aspect ratio (a 20:9 phone at 2400x1080 renders
//                                                  1920x864 or 1280x576); never more than the screen. auto: with upscaling, fhd, or hd when the machine has
//                                                  less than 6 GB of memory; without upscaling, native.
//   sharpness = 0..1                               providers that sharpen (FSR 1's RCAS)
//   msaa     = auto | game | off | 2 | 4 | 8 | 16   multisampling of the game's targets (the Direct3D 9 layer's msaa_override). auto: off on phones and
//                                                  tablets (the game asks for 8 samples, which a mobile GPU pays dearly), as the game asks elsewhere.
// The render size becomes the game's resolution (forced for the run, never saved over the player's own choice).
#pragma once
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <string>
#include <vector>

#include "nue/gfx.h"
#include "nue/system.h"
#include "nue/upscale.h"
#include "nue_legacy/d3d9_gfx.hpp"

namespace nfsu2::launcher {

struct UpscaleConfig {
    std::string upscaler = "auto";
    std::string render = "auto";
    float sharpness = 0.5f;
    std::string msaa = "auto";
};

// One key of [upscale] (or of the command line); false with `error` set for a bad value.
inline bool apply_upscale_setting(UpscaleConfig& c, const std::string& key, const std::string& value, std::string& error) {
    if (key == "upscaler") { c.upscaler = value.empty() ? "auto" : value; return true; }
    if (key == "render") {
        int w = 0, h = 0;
        char x = 0;
        const bool size = std::sscanf(value.c_str(), "%d%c%d", &w, &x, &h) == 3 && (x == 'x' || x == 'X') && w >= 64 && h >= 64;
        if (value != "auto" && value != "fhd" && value != "hd" && value != "native" && !size) { error = "render must be auto, fhd, hd, native or WIDTHxHEIGHT"; return false; }
        c.render = value;
        return true;
    }
    if (key == "sharpness") { c.sharpness = std::clamp(float(std::atof(value.c_str())), 0.0f, 1.0f); return true; }
    if (key == "msaa") {
        if (value != "auto" && value != "game" && value != "off" && value != "2" && value != "4" && value != "8" && value != "16") { error = "msaa must be auto, game, off, 2, 4, 8 or 16"; return false; }
        c.msaa = value;
        return true;
    }
    error = "unknown key '" + key + "' in [upscale]";
    return false;
}

inline bool is_mobile_host() {
#if defined(__ANDROID__) || (defined(__APPLE__) && defined(__arm64__) && !defined(__MAC_OS_X_VERSION_MIN_REQUIRED))
    return true;
#else
    return false;
#endif
}

// The Direct3D 9 layer's msaa_override for a setting: 0 = as the game asks, 1 = none, N = N samples.
inline uint32_t msaa_override(const UpscaleConfig& c) {
    if (c.msaa == "game") return 0;
    if (c.msaa == "off") return 1;
    if (c.msaa == "auto") return is_mobile_host() ? 1u : 0u;
    return uint32_t(std::atoi(c.msaa.c_str()));
}

struct RenderPlan {
    int width = 0, height = 0;   // 0: the game chooses (native)
    std::string reason;
};

// The size the game renders at, for a screen of screen_w x screen_h pixels (landscape or portrait: the long side is the one scaled).
inline RenderPlan plan_render(const UpscaleConfig& c, bool upscaling, int screen_w, int screen_h, uint64_t memory_total_bytes) {
    RenderPlan p;
    if (screen_w <= 0 || screen_h <= 0) { p.reason = "screen size unknown: the game's own resolution"; return p; }
    std::string mode = c.render;
    if (mode == "auto") {
        if (!upscaling) { p.reason = "native (no upscaling)"; return p; }
        const bool limited = memory_total_bytes && memory_total_bytes < (6ull << 30);
        mode = limited ? "hd" : "fhd";
        p.reason = std::string(limited ? "hd (less than 6 GB of memory)" : "fhd") + ", screen aspect";
    } else p.reason = mode;
    if (mode == "native") { p.reason = "native"; return p; }
    int w = 0, h = 0;
    char x = 0;
    if (std::sscanf(mode.c_str(), "%d%c%d", &w, &x, &h) == 3 && (x == 'x' || x == 'X')) {
        p.width = std::min(w, screen_w);
        p.height = std::min(h, screen_h);
        return p;
    }
    const int long_target = mode == "hd" ? 1280 : 1920;
    const bool landscape = screen_w >= screen_h;
    const int long_side = landscape ? screen_w : screen_h, short_side = landscape ? screen_h : screen_w;
    if (long_side <= long_target) { p.reason += ": the screen is not bigger, native"; return p; }
    const int long_px = long_target;
    int short_px = int((int64_t(short_side) * long_px + long_side / 2) / long_side);
    short_px = std::max(2, short_px & ~1);   // even
    p.width = landscape ? long_px : short_px;
    p.height = landscape ? short_px : long_px;
    return p;
}

// The provider for a key: auto picks the best available spatial one.
inline nue_upscaler choose_upscaler(nue_gfx gfx, const std::string& key, std::string& note) {
    if (key == "off" || key == "none") { note = "off"; return NUE_UPSCALER_NONE; }
    std::vector<nue_upscaler_info> infos(64);
    for (auto& i : infos) NUE_STRUCT_INIT(&i);
    uint32_t count = 0;
    if (NUE_FAILED(nue_upscale_list(gfx, infos.data(), uint32_t(infos.size()), &count))) { note = "the upscale module answers nothing"; return NUE_UPSCALER_NONE; }
    infos.resize(std::min<size_t>(count, infos.size()));
    const auto find = [&](nue_upscaler id) -> const nue_upscaler_info* {
        for (const auto& i : infos) if (i.id == id) return &i;
        return nullptr;
    };
    const auto usable = [&](const nue_upscaler_info* i) { return i && i->available && (i->caps & NUE_UPSCALE_CAP_SPATIAL) && !(i->caps & (NUE_UPSCALE_CAP_NEEDS_DEPTH | NUE_UPSCALE_CAP_NEEDS_MOTION | NUE_UPSCALE_CAP_NEEDS_JITTER)); };
    if (key == "auto") {
        if (!is_mobile_host()) { note = "auto: off on this host (upscaler=<key> turns it on)"; return NUE_UPSCALER_NONE; }
        // By the GPU's maker: its own provider first. The temporal ones (Arm ASR on Mali, SGSR 2) need depth, motion vectors and jitter that the game does
        // not give through the present hook, so they are only tried (and skipped, with the reason in the log) before the spatial ones.
        nue_gfx_caps caps;
        NUE_STRUCT_INIT(&caps);
        nue_gfx_get_caps(gfx, &caps);
        std::vector<nue_upscaler> order;
        std::string gpu;
        switch (caps.vendor_id) {
            case 0x13B5: gpu = "Arm Mali"; order = {NUE_UPSCALER_ARM_ASR, NUE_UPSCALER_SGSR1, NUE_UPSCALER_FSR1, NUE_UPSCALER_BILINEAR}; break;
            case 0x5143: gpu = "Qualcomm Adreno"; order = {NUE_UPSCALER_ANF, NUE_UPSCALER_SGSR2, NUE_UPSCALER_SGSR1, NUE_UPSCALER_FSR1, NUE_UPSCALER_BILINEAR}; break;
            case 0x106B: gpu = "Apple"; order = {NUE_UPSCALER_METALFX_SPATIAL, NUE_UPSCALER_SGSR1, NUE_UPSCALER_FSR1, NUE_UPSCALER_BILINEAR}; break;
            default: gpu = "GPU vendor 0x" + [&] { char b[8]; std::snprintf(b, sizeof b, "%04X", caps.vendor_id); return std::string(b); }();
                     order = {NUE_UPSCALER_SGSR1, NUE_UPSCALER_FSR1, NUE_UPSCALER_BILINEAR}; break;
        }
        std::string skipped;
        for (nue_upscaler id : order) {
            const auto* i = find(id);
            if (usable(i)) { note = "auto (" + gpu + "): " + i->name + skipped; return id; }
            if (i) skipped += std::string("; ") + i->name + (i->available ? " skipped: needs depth, motion vectors and jitter the game does not give" : std::string(" not available: ") + i->reason);
        }
        note = "auto (" + gpu + "): no spatial provider available" + skipped;
        return NUE_UPSCALER_NONE;
    }
    const nue_upscaler id = nue_upscaler_from_key(key.c_str());
    const auto* i = find(id);
    if (!i) { note = "'" + key + "' is not a provider of this build"; return NUE_UPSCALER_NONE; }
    if (!i->available) { note = std::string(i->name) + " not available: " + i->reason; return NUE_UPSCALER_NONE; }
    if (!usable(i)) { note = std::string(i->name) + " needs depth, motion vectors or jitter the game does not give (only spatial providers work here)"; return NUE_UPSCALER_NONE; }
    note = i->name;
    return id;
}

// The present hook's state: the upscaler is made at the first frame and again when the output rectangle or nue_gfx's device changes.
struct Upscaling {
    nue_gfx gfx = nullptr;
    nue_upscaler provider = NUE_UPSCALER_NONE;
    float sharpness = 0.5f;
    std::function<void(const std::string&)> log;
    nue_upscale up = nullptr;
    uint32_t w = 0, h = 0, generation = ~0u;
    uint64_t frames = 0;
    bool failed = false;   // creation failed once: the layer's own blit from then on (logged once)

    ~Upscaling() { if (up) nue_upscale_destroy(up); }

    static bool present(const nue::d3d9::PresentSource& s, void* user) {
        auto* u = static_cast<Upscaling*>(user);
        if (u->provider == NUE_UPSCALER_NONE || u->failed) return false;
        nue_gfx_native native;
        NUE_STRUCT_INIT(&native);
        nue_gfx_get_native(u->gfx, &native);
        if (!u->up || u->w != s.w || u->h != s.h || u->generation != native.generation) {
            if (u->up) nue_upscale_destroy(u->up);
            u->up = nullptr;
            nue_upscale_desc d;
            NUE_STRUCT_INIT(&d);
            d.upscaler = u->provider;
            d.quality = NUE_UPSCALE_CUSTOM;
            d.custom_scale = std::clamp(float(s.w) / float(std::max<uint32_t>(s.width, 1)), 1.0f, 4.0f);
            d.output_width = int32_t(s.w);
            d.output_height = int32_t(s.h);
            d.sharpness = u->sharpness;
            if (NUE_FAILED(nue_upscale_create(u->gfx, &d, &u->up)) || !u->up) {
                u->failed = true;
                if (u->log) u->log(std::string("upscale: cannot be made (") + nue_get_last_error_message() + "); the layer's own scaling from now on");
                return false;
            }
            u->w = s.w;
            u->h = s.h;
            u->generation = native.generation;
            if (u->log) {
                char text[200];
                std::snprintf(text, sizeof text, "upscale: %s, %ux%u -> %ux%u (window %ux%u)", nue_upscaler_name(u->provider), s.width, s.height, s.w, s.h, s.window_width, s.window_height);
                u->log(text);
            }
        }
        nue_upscale_inputs in;
        NUE_STRUCT_INIT(&in);
        in.color = s.texture_idx;
        in.depth = in.motion = in.exposure = in.reactive = NUE_UPSCALE_NO_TEXTURE;
        in.output = NUE_UPSCALE_OUTPUT_BACKBUFFER;
        in.output_x = s.x;
        in.output_y = s.y;
        in.color_width = int32_t(s.width);
        in.color_height = int32_t(s.height);
        const bool ok = nue_upscale_dispatch(u->up, &in) == NUE_OK;
        if (ok) ++u->frames;
        return ok;   // false: the layer blits the frame itself
    }
};

}  // namespace nfsu2::launcher
