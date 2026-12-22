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
};

class PackStorage : public Storage {
public:
    virtual PackStats stats() = 0;
    // True when `path` (the game's) has a package or a file of its own stored in an archive; a package's rebuilt size is not known without rebuilding it.
    virtual bool has_package(std::string_view path) = 0;
    virtual void drop_cache() = 0;
};

// The first-level folders (GLOBAL, CARS...) that the entries of an archive (.obb) name, as stored: launcher64 recognises a game that only an archive holds by them.
std::vector<std::string> archive_top_folders(const std::string& archive_path);

// null when the package root cannot be read. `inner` is wrapped: mounts, writes and everything unpackaged go to it.
std::unique_ptr<PackStorage> make_pack_storage(std::unique_ptr<Storage> inner, const PackOptions& options, std::string* error = nullptr);

}  // namespace nfsu2::platform::nue_backend
