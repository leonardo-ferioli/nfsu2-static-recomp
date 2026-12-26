#pragma once
// The seam between the interface anchoring (mods_anchor.cpp) and the HUD lab (hud_lab.hpp): plain function pointers and floats, so the 32-bit builds that
// compile mods_anchor.cpp need nothing of the lab. All coordinates are the interface's virtual space (480 tall, as wide as the aspect ratio says).
// The launcher fills the hook before install_widescreen when started with --hud-lab; with `active` false nothing changes anywhere.
#include <cstdint>

namespace nfsu2raw::mods {

struct HudLabBox { float min_x, max_x, min_y, max_y; };

struct HudLabTransform {
    float dx = 0, dy = 0, scale = 1;   // lab translation and scale (about the pivot)
    bool hidden = false;
    int edge = 0;                      // portrait mode: the edge the piece keeps to (nfsu2::portrait::Edge: 0 the one it is near, 1 top, 2 middle, 3 bottom)
    float pivot_x = 0, pivot_y = 0;    // centre of the group as the game places it (original coordinates)
};

struct HudLabHook {
    bool active = false;
    // A new frame starts (called from the per-frame event, on the game's thread).
    // virtual_width/height: the size of the interface space this frame (0 when not known yet).
    void (*begin_frame)(uint32_t frame, float virtual_width, float virtual_height) = nullptr;
    // A group of the race HUD: key from its first object's box; what to do with it. `first` is that first object's box.
    void (*lookup)(const HudLabBox& first, uint16_t& key, HudLabTransform& out) = nullptr;
    // An object of the group was drawn: where the game places it (original) and where it ends up (shown).
    void (*observe)(uint16_t key, const HudLabBox& original, const HudLabBox& shown) = nullptr;
};

HudLabHook& hud_lab_hook();

}  // namespace nfsu2raw::mods
