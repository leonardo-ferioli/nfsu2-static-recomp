// Outlined screenshots for the HUD lab: draws a labelled rectangle around every group of the HUD over a captured frame and writes a PNG.
// No dependencies (a stored-block PNG writer and a 3x5 hex font): the output is large but exact, and this runs only when the user asks for a snapshot.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "hud_lab.hpp"

namespace nfsu2::hudlab {

struct Frame {
    int width = 0, height = 0;
    std::vector<uint8_t> bgra;  // width * height * 4, top row first
};

// Maps a box in virtual interface units (virtual_width x virtual_height, 480 tall) to pixels of a frame; the interface fills the frame.
struct PixelBox { int x0, y0, x1, y1; };
PixelBox to_pixels(const Box& b, float virtual_width, float virtual_height, int frame_w, int frame_h);

// Draws the `shown` box of each group (or only `only` when not empty) with its key above the rectangle; different groups get different colours.
// Returns the number of groups drawn.
// `area` is where the interface sits inside the frame (the game is letterboxed into the window); width 0 = the whole frame.
int outline_groups(Frame& frame, const std::vector<GroupSeen>& groups, const std::vector<uint16_t>& only, float virtual_width, float virtual_height, PixelBox area = {0, 0, 0, 0});

// The rectangle the interface (aspect virtual_width/virtual_height) takes in a frame when it is fitted, centred, keeping its aspect.
PixelBox fit_area(float virtual_width, float virtual_height, int frame_w, int frame_h);

// PNG (8-bit RGB, or RGBA with `alpha`: the frame's fourth byte, straight alpha) from a BGRA frame. False with `error` when the file cannot be written.
bool write_png(const std::string& path, const Frame& frame, std::string& error, bool alpha = false);

// Pieces exposed for the tests.
uint32_t crc32_ieee(const uint8_t* data, size_t size, uint32_t crc = 0);
uint32_t adler32(const uint8_t* data, size_t size);
void draw_text(Frame& frame, int x, int y, const std::string& hex_text, int scale, uint32_t bgra_fg, uint32_t bgra_bg);

}  // namespace nfsu2::hudlab
