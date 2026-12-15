// First start: converts the user's copy of the PC game (the loose .BUN / .LZC / .BIN files) into .nuepack packages for this GPU (docs/APP_FOLDERS.md), the way
// tools/make_nuepack.py does it with NUE's nue_pack tool, but inside the program: one package per resource file under packs/main, in the game's folder layout, holding the
// source pixels (so the original file can be rebuilt from it: PackStorage) and the variant the GPU samples (ASTC on Mali, ETC2, PVRTC...).
//
//   * The source files are never modified or deleted: they are only read.
//   * Verified: every file is checked against the manifest (SHA-256 and size of the files of the game this port was made for) before it is converted; a file that does not match is
//     reported and left alone (the loose file stays the fallback).
//   * Resumable: a package is written as "<name>.nuepack.part" and renamed when complete; packs/main/convert_state.txt records every finished file (size, time, variants), so a
//     run that is cut short continues with the files that are left, and a changed source or a different variant set converts that file again.
//   * Progress: a callback on the thread that calls convert_game's workers (return false to stop); the launcher writes it to its log.
// Links nue::assets. NUE must be initialised. Thread: the caller's; it runs `jobs` worker threads inside.
#pragma once
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace nfsu2::platform::nue_backend {

struct ConvertProgress {
    uint32_t files_total = 0, files_done = 0;     // done: converted now or found finished by an earlier run
    uint32_t files_resumed = 0, files_skipped = 0, files_failed = 0;   // skipped: not a resource container; failed: mismatch, unreadable, not convertible
    uint64_t bytes_total = 0, bytes_done = 0;     // of the source files
    std::string current;                          // the file a worker has just started
};

struct ConvertOptions {
    std::string source_folder;                    // the user's copy of the PC game (native path)
    std::string packs_folder;                     // packs/main (native path); made when missing
    uint32_t variants = 0;                        // bit mask of 1 << nue_pack_variant for the GPU (never SOURCE: always written); 0 = SOURCE only
    int quality = 1;                              // nue_tex_quality: 0 fastest .. 4 best; 1 = fast
    unsigned jobs = 2;                            // files converted at the same time
    std::string manifest_text;                    // "<sha256> <size> <relative path>" per line; empty = no verification
    std::string only;                             // tests and tools: only the files whose path contains this text (case-insensitive); the manifest's missing files are then not reported
    bool include_vinyls = false;                  // VINYLS.BIN (640 MB a car): left out as the packs of tools/make_nuepack.py leave them
    std::function<bool(const ConvertProgress&)> progress;   // false = cancel
};

struct ConvertResult {
    ConvertProgress progress;
    bool cancelled = false;
    std::vector<std::string> problems;            // one line per file that failed, was missing or did not match
    bool complete() const { return !cancelled && progress.files_failed == 0 && progress.files_done + progress.files_skipped == progress.files_total; }
};

// The resource files of the source folder (relative, '/' separators) that this module converts: .bun .lzc .bin, never below UserFiles, VINYLS.BIN only when asked.
std::vector<std::string> list_sources(const std::string& source_folder, bool include_vinyls);

// How many of those files have no finished package for these options (0: nothing to convert). Reads the state file; opens no source.
uint32_t files_to_convert(const ConvertOptions& options);

ConvertResult convert_game(const ConvertOptions& options);

}  // namespace nfsu2::platform::nue_backend
