// Drawing with NUE's Direct3D 9 layer in the middle of the game's frame (Win32LayerOptions::d3d9_overlay is its end): the portrait menus' backdrop goes over
// the 3D scene and under the menus.
#pragma once
#include <cstdint>
#include <functional>

namespace nue::d3d9 { class Device; }

namespace nfsu2raw {
// Calls `draw` now with the game's device and the size of its back buffer, under the rules of d3d9_overlay (what it may change; everything is put back
// afterwards). On the thread that runs the game, from code the game called. False when there is no device yet or a state block is being recorded.
bool draw_in_frame(const std::function<void(nue::d3d9::Device& device, uint32_t width, uint32_t height)>& draw);
}  // namespace nfsu2raw
