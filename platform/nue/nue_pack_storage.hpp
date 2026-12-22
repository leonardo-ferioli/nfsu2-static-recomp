// A Storage that serves the game's resource files from .nuepack packages (docs/NUEPACK_STORAGE.md; NUE's docs/NUEPACK.md): for a file of the game
// root "TRACKS/STREAML4RA.BUN" it looks for "TRACKS/STREAML4RA.BUN.nuepack" under the package root and, when there is one, hands out the game's own bytes
// rebuilt from the package's source variant (nue_pack_export_container). Everything else (files without a package, writes, folders, the saves) is the inner
// storage's, so the game reads what it always read, from wherever it is.
//
// An archive (an Android OBB: a zip with its entries stored) can hold the whole game: packages (X.nuepack, rebuilt into the game's file) and every other file of the game as it is
// (SOUND, MOVIES, the vinyls...), each served by mapping its bytes in place. A name found in several roots comes from the first (patch before main); a package that cannot be
// rebuilt falls back to the raw file of the same name when the archive has one.
//
// What the game receives. .BUN and .BIN: the very bytes of the original file (NUE tests this on every game file). .LZC: the original is JDLZ compressed and the package
// keeps the decoded content, so the file is compressed again with NUE's encoder: the stream differs from the original's, the content it decodes to is identical (the
// game decompresses it itself). Rebuilding costs time (a 120 MB streaming BUN takes about a second) and memory: the result is cached, whole, under a byte budget;
// a file that is open is never evicted from under its reader.
//
// Which one wins when both exist is a policy: loose_first (default; the package serves what is not there) or pack_first. Writes are never served from a package.
// A package that cannot be rebuilt (damaged, or a container NUE cannot export) is remembered as broken: its file is the inner storage's, and an error when there is none.
// Folders that only exist in the package root (a phone whose game folder holds nothing but packages) are synthesised, so stat and list see the game's tree.
// Links nue::assets. NUE must be initialised. Thread: [any].
#pragma once
#include "platform/storage.hpp"
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace nfsu2::platform::nue_backend {

enum class PackPolicy : uint8_t { loose_first, pack_first };

struct PackOptions {
    std::string package_root;                   // native folder (or NUE VFS path) holding the packages, in the game's folder layout
    std::vector<std::string> package_roots;     // several, highest priority first (packs/patch, packs/main); a root that is missing is skipped while another is readable; replaces package_root when not empty
    std::string game_root = "data";             // the root of the inner storage the packages stand for
    PackPolicy policy = PackPolicy::loose_first;
    bool prefer_stored = true;                  // an archive that holds both the game's own file and a package of it serves the file (mapped in place: no rebuild), the package only backs it up
    size_t kept_mappings = 64;                  // stored files of an archive whose mapping is kept after the last handle closes (most recently used): reopening them reuses it
    uint64_t cache_bytes = 256ull << 20;        // rebuilt files kept for the next open; one bigger than this is rebuilt on every open
    // Measurements for the log (a phone's memory): every rebuild and every mapping of a stored entry at least `log_min_bytes` big is reported with its time and,
    // where the system tells it (Linux, Android), the process' resident memory and its peak during the operation. Called from the game's loader threads.
    std::function<void(const std::string&)> log;
    uint64_t log_min_bytes = 16ull << 20;
    // The GPU texture store (gpu_store_format.hpp; tools/make_astc_store.cpp): the archive's / package folder's file of this name (top level) is not a game file but the ASTC 4x4 data of
    // the game's texture levels, found by content with find_gpu_level. Empty: none. Its mapping is made at the first lookup and kept until the storage is destroyed.
    std::string gpu_store_name = "textures.astc4x4";
};

struct PackStats {
    uint64_t packages = 0;                      // packages found under the roots
    uint64_t archived_files = 0;                // the game's files stored as they are in an archive (.obb), served by mapping them
    uint64_t rebuilds = 0, cache_hits = 0, evictions = 0;
    uint64_t cached_bytes = 0, peak_cached_bytes = 0;
    uint64_t rebuild_microseconds = 0;          // all rebuilds together
    uint64_t last_rebuild_bytes = 0, last_rebuild_microseconds = 0;
    uint64_t mappings = 0, mapping_reuses = 0;  // stored files mapped, and opens that reused a mapping that was still alive
    uint64_t failures = 0;                      // packages that could not be rebuilt (damaged, or not exportable): their files come from the inner storage
    std::string last_failure;
    uint64_t gpu_store_levels = 0;              // levels the GPU texture store holds (0 = none found or not opened yet)
    uint64_t gpu_lookups = 0, gpu_hits = 0;     // find_gpu_level calls and the ones that found their level
};

// A level of the GPU texture store: ASTC 4x4 blocks (nue_tex_format ASTC_4x4_UNORM = 160), a pointer into the mapped store (see find_gpu_level for how long it stays valid).
struct GpuLevel {
    const void* data = nullptr;
    uint32_t size = 0;
    uint32_t format = 160;
    bool paletted = false;                      // made with the palette whose crc32 was asked for
};

class PackStorage : public Storage {
public:
    virtual PackStats stats() = 0;
    // True when `path` (the game's) has a package or a file of its own stored in an archive; a package's rebuilt size is not known without rebuilding it.
    virtual bool has_package(std::string_view path) = 0;
    virtual void drop_cache() = 0;
    // The ready GPU data of one mip level of a game texture, by the level's content (the Direct3D 9 layer's ReadyTextureHook asks per level). `d3d_format` is the D3DFMT of the game's
    // texture ('DXT1', 'DXT3', 21 = A8R8G8B8, 41 = P8), `size` the bytes of the level in that format, `crc32` their CRC-32 (IEEE: zlib's; 0 with `bytes` set computes it), `bytes` the level's
    // bytes to confirm a CRC hit with a second hash (null: trust crc, size and size), `palette_crc` the CRC-32 of the 1024 palette bytes as R, G, B, A for P8 (else 0).
    // The first call maps the store; the mapping is never released while the storage lives, so a returned pointer stays valid until the storage is destroyed (it is NOT under
    // kept_mappings). False: no store, not found, or the store is damaged (then it is reported once through `log` and every later call is false). Thread: [any].
    virtual bool find_gpu_level(uint32_t d3d_format, uint32_t width, uint32_t height, uint32_t size, uint32_t crc32, const void* bytes, uint32_t palette_crc, GpuLevel& out) = 0;
    virtual bool has_gpu_store() = 0;           // the archive / package folder has the store file (it may still turn out damaged at the first lookup)
};

// The first-level folders (GLOBAL, CARS...) that the entries of an archive (.obb) name, as stored: launcher64 recognises a game that only an archive holds by them.
std::vector<std::string> archive_top_folders(const std::string& archive_path);

// null when the package root cannot be read. `inner` is wrapped: mounts, writes and everything unpackaged go to it.
std::unique_ptr<PackStorage> make_pack_storage(std::unique_ptr<Storage> inner, const PackOptions& options, std::string* error = nullptr);

}  // namespace nfsu2::platform::nue_backend
