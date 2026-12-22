// The Direct3D 9 layer's "ready texture" question answered from the GPU texture store, with plain types so the launcher's hook is a few lines of glue: a texture of `levels` mip
// levels (the game's format, level 0 `width` x `height`) is a hit only when EVERY level is in the store (one GPU format per texture: a texture cannot mix ASTC and RGBA8 levels).
// Per level the key is the level's size in bytes, CRC-32 and bytes (the second hash); the level's dimensions are max(1, width >> level), max(1, height >> level).
#pragma once
#include "platform/nue/nue_pack_storage.hpp"

namespace nfsu2::platform::nue_backend {

struct ReadyLevelPtr {
    const void* data = nullptr;     // ASTC 4x4 UNORM blocks, valid until the PackStorage is destroyed
    uint32_t bytes = 0;
};

// `crc32[l]`, `bytes[l]` and `sizes[l]` are the game's level l as uploaded (bytes may be null: the CRC, size and format decide). `palette_crc` is 0 except for P8. False leaves `out` unspecified.
inline bool find_ready_levels(PackStorage& storage, uint32_t d3d_format, uint32_t width, uint32_t height, uint32_t levels, const uint32_t* crc32, const void* const* bytes, const uint32_t* sizes,
                              uint32_t palette_crc, ReadyLevelPtr* out) {
    if (!levels || !storage.has_gpu_store()) return false;
    for (uint32_t l = 0; l < levels; ++l) {
        GpuLevel found;
        const uint32_t w = width >> l ? width >> l : 1, h = height >> l ? height >> l : 1;
        if (!storage.find_gpu_level(d3d_format, w, h, sizes[l], crc32 ? crc32[l] : 0, bytes ? bytes[l] : nullptr, palette_crc, found)) return false;
        out[l].data = found.data;
        out[l].bytes = found.size;
    }
    return true;
}

}  // namespace nfsu2::platform::nue_backend
