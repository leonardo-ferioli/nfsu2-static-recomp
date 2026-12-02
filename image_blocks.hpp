#pragma once
// A block of the guest image held as data inside the program (tools/embed_image.py writes the table): the launchers do not read SPEED2.EXE.
#include <cstdint>

namespace nfsu2raw {
struct EmbeddedImageBlock { uint32_t base, size; const uint8_t* data; };
}  // namespace nfsu2raw
