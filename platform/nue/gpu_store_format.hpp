// The GPU texture store: ready ASTC 4x4 data of every mip level of the game's textures, found by the CONTENT of the level the game uploads (docs/NUEPACK_STORAGE.md section 5).
// One file (tools/make_astc_store.cpp writes it, an Android OBB holds it as a stored entry "textures.astc4x4", PackStorage::find_gpu_level reads it in place):
//
//   header (64 bytes)  "NUEGPUS1", version, record count, block format, flags, offset of the index, offset of the data, size of the file, crc32 of the index, crc32 of the header
//   index              `record_count` records of 48 bytes, sorted by (crc32, d3d_format, width, height, src_size, check, palette_crc)
//   data               the levels' ASTC blocks, each on a 16 byte boundary, rows of blocks tight (ceil(w/4) * ceil(h/4) * 16 bytes), no header
//
// A record's key is the level of the game's texture as the Direct3D 9 layer sees it at UnlockRect: the game's format (the D3DFMT: 'DXT1', 'DXT3', 21 = A8R8G8B8, 41 = P8),
// the level's width and height, its size in bytes and two hashes of its bytes: CRC-32 (IEEE, the same as zlib's) and `level_check` (a second, unrelated 32 bit hash, so a
// CRC collision with an unrelated level needs two collisions). A palettised level (P8) is keyed by its indices and by `palette_crc`, the CRC-32 of the 256 palette entries as
// R, G, B, A bytes (1024 bytes); its blocks were made with that palette, so they are valid only for a game that sets the same palette. Everything is little endian.
// Header only; no NUE, no system calls: the writer tool and the runtime share it.
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>

#if defined(__aarch64__) && (defined(__linux__) || defined(__ANDROID__))
#include <arm_acle.h>
#include <sys/auxv.h>
#endif

namespace nfsu2::platform::gpu_store {

constexpr uint32_t kVersion = 1;
constexpr uint32_t kBlockFormatAstc4x4Unorm = 160;   // nue_tex_format NUE_TEX_ASTC_4x4_UNORM: the format of every level in the store
constexpr uint32_t kD3dDxt1 = 0x31545844u, kD3dDxt3 = 0x33545844u, kD3dDxt5 = 0x35545844u, kD3dA8R8G8B8 = 21, kD3dP8 = 41;
constexpr uint32_t kFlagPaletted = 1;
constexpr const char* kFileName = "textures.astc4x4";

#pragma pack(push, 1)
struct Header {
    char magic[8];             // "NUEGPUS1"
    uint32_t version;
    uint32_t record_count;
    uint32_t block_format;     // kBlockFormatAstc4x4Unorm
    uint32_t flags;            // 0
    uint64_t index_offset;
    uint64_t data_offset;
    uint64_t total_size;
    uint32_t index_crc32;
    uint32_t reserved[2];      // 0
    uint32_t header_crc32;     // of the 60 bytes before it
};
struct Record {
    uint32_t crc32;            // of the level's bytes in the game's format
    uint32_t check;            // level_check of the same bytes
    uint32_t src_size;         // bytes of the level in the game's format
    uint32_t d3d_format;
    uint16_t width, height;    // of the level
    uint32_t flags;            // kFlagPaletted
    uint32_t palette_crc;      // paletted: crc32 of the 1024 byte R, G, B, A palette; else 0
    uint64_t data_offset;      // of the ASTC blocks, from the start of the file; 16 byte aligned
    uint32_t gpu_size;         // bytes of the blocks
    uint32_t reserved[2];      // 0
};
#pragma pack(pop)
static_assert(sizeof(Header) == 64, "header size");
static_assert(sizeof(Record) == 48, "record size");

inline const uint32_t* crc_table() {
    static const struct T { uint32_t v[8][256]; T() {
        for (uint32_t i = 0; i < 256; ++i) { uint32_t c = i; for (int k = 0; k < 8; ++k) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1; v[0][i] = c; }
        for (uint32_t i = 0; i < 256; ++i) for (int t = 1; t < 8; ++t) v[t][i] = (v[t - 1][i] >> 8) ^ v[0][v[t - 1][i] & 255];
    } } table;
    return &table.v[0][0];
}
// CRC-32 (IEEE 802.3, zlib's crc32), slice by 8.
inline uint32_t crc32_soft(const void* data, size_t size, uint32_t crc = 0) {
    const uint32_t (*t)[256] = reinterpret_cast<const uint32_t (*)[256]>(crc_table());
    const uint8_t* p = static_cast<const uint8_t*>(data);
    uint32_t c = ~crc;
    while (size >= 8) {
        uint32_t a, b;
        std::memcpy(&a, p, 4); std::memcpy(&b, p + 4, 4);
        a ^= c;
        c = t[7][a & 255] ^ t[6][(a >> 8) & 255] ^ t[5][(a >> 16) & 255] ^ t[4][a >> 24] ^ t[3][b & 255] ^ t[2][(b >> 8) & 255] ^ t[1][(b >> 16) & 255] ^ t[0][b >> 24];
        p += 8; size -= 8;
    }
    while (size--) c = t[0][(c ^ *p++) & 255] ^ (c >> 8);
    return ~c;
}
#if defined(__aarch64__) && (defined(__linux__) || defined(__ANDROID__))
// The CRC32 instructions of ARMv8 compute this same polynomial (the C variants, __crc32c*, are another one).
__attribute__((target("crc"))) inline uint32_t crc32_arm(const void* data, size_t size, uint32_t crc) {
    const uint8_t* p = static_cast<const uint8_t*>(data);
    uint32_t c = ~crc;
    while (size >= 8) { uint64_t w; std::memcpy(&w, p, 8); c = __crc32d(c, w); p += 8; size -= 8; }
    while (size--) c = __crc32b(c, *p++);
    return ~c;
}
inline bool arm_has_crc() { static const bool has = (getauxval(AT_HWCAP) & (1ul << 7)) != 0; return has; }   // HWCAP_CRC32
#endif
inline uint32_t crc32(const void* data, size_t size, uint32_t crc = 0) {
#if defined(__aarch64__) && (defined(__linux__) || defined(__ANDROID__))
    if (arm_has_crc()) return crc32_arm(data, size, crc);
#endif
    return crc32_soft(data, size, crc);
}

// The second hash of a level (not a CRC: 64 bit multiply and fold, eight bytes at a time).
inline uint32_t level_check(const void* data, size_t size) {
    const uint8_t* p = static_cast<const uint8_t*>(data);
    uint64_t h = 0x9E3779B97F4A7C15ull ^ uint64_t(size);
    while (size >= 8) { uint64_t w; std::memcpy(&w, p, 8); h = (h ^ w) * 0xff51afd7ed558ccdull; h ^= h >> 32; p += 8; size -= 8; }
    uint64_t w = 0;
    if (size) std::memcpy(&w, p, size);
    h = (h ^ w) * 0xc4ceb9fe1a85ec53ull;
    h ^= h >> 29;
    return uint32_t(h ^ (h >> 32));
}

// The order of the index.
inline bool record_less(const Record& a, const Record& b) {
    if (a.crc32 != b.crc32) return a.crc32 < b.crc32;
    if (a.d3d_format != b.d3d_format) return a.d3d_format < b.d3d_format;
    if (a.width != b.width) return a.width < b.width;
    if (a.height != b.height) return a.height < b.height;
    if (a.src_size != b.src_size) return a.src_size < b.src_size;
    if (a.check != b.check) return a.check < b.check;
    return a.palette_crc < b.palette_crc;
}

}  // namespace nfsu2::platform::gpu_store
