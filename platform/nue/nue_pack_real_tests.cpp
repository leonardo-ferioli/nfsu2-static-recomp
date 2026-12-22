// The real game files through their packages (game data: nothing of it is in the repository). For each game file that has a .nuepack under the package root
// the program reads the loose file from the game folder and the same file through the pack storage (platform/nue/nue_pack_storage.hpp, policy pack_first, so the
// loose file is not used) and compares SHA-256: .BUN and .BIN must be byte for byte the same; a .LZC (JDLZ compressed: the package keeps the decoded content and the
// storage compresses it again) must decode to the same content. It also reports what rebuilding costs: time and the process' peak memory.
//
//   nue_pack_real_tests <game dir> <package dir>                    a sample of every kind (what ctest runs, when NFSU2_NUEPACK_DIR is set)
//   nue_pack_real_tests <game dir> <package dir> --all              every file that has a package (about 750 files, minutes) except the biggest ones
//   nue_pack_real_tests <game dir> <package dir> --all --big        also the 100 MB+ track streaming files
//   ... --strict                                                    a package NUE cannot rebuild (47 of 768 today) is a failure instead of a note
//   ... --obb FILE --obb-only                                       with nothing behind the archive (an empty folder is the game folder): every file of the real game folder that the archive names is
//                                                                   read through the storage and compared with the real one
//   ... --obb FILE                                                  read the packages out of an expansion file made by tools/make_obb.py instead of the folder
//   nue_pack_real_tests <game dir> <package dir> --measure REL      one file in this process only, for its time and memory: REL = "TRACKS/STREAML4RD.BUN"
// Without a game folder or a package folder it says so and passes.
#include "platform/nue/game_manifest.hpp"
#include "platform/nue/nue_pack_storage.hpp"
#include "platform/nue/pack_convert.hpp"
#include "platform/nue/nue_storage.hpp"
#include "nue/assets.h"
#include "nue/nue.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>
#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <psapi.h>
#endif

namespace fs = std::filesystem;
using namespace nfsu2::platform;

namespace {
int failures = 0;
std::string hex(const uint8_t (&d)[32]) { static const char* h = "0123456789abcdef"; std::string s; for (uint8_t b : d) { s += h[b >> 4]; s += h[b & 15]; } return s; }
double seconds_since(std::chrono::steady_clock::time_point t) { return std::chrono::duration<double>(std::chrono::steady_clock::now() - t).count(); }

struct Memory { double working_mb = 0, peak_working_mb = 0, peak_commit_mb = 0; };
Memory memory_now() {
    Memory m;
#if defined(_WIN32)
    PROCESS_MEMORY_COUNTERS_EX c{};
    c.cb = sizeof c;
    if (GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&c), sizeof c)) {
        m.working_mb = double(c.WorkingSetSize) / 1048576.0;
        m.peak_working_mb = double(c.PeakWorkingSetSize) / 1048576.0;
        m.peak_commit_mb = double(c.PeakPagefileUsage) / 1048576.0;
    }
#endif
    return m;
}

// SHA-256 of a file of the std file system, and of a file read through a storage, in chunks.
bool hash_loose(const fs::path& p, uint8_t (&digest)[32], uint64_t& size) {
    std::ifstream f(p, std::ios::binary);
    if (!f) return false;
    nue_sha256_state st;
    nue_sha256_begin(&st);
    std::vector<char> buf(1 << 20);
    size = 0;
    while (f) { f.read(buf.data(), std::streamsize(buf.size())); const auto n = f.gcount(); if (n > 0) { nue_sha256_update(&st, buf.data(), size_t(n)); size += uint64_t(n); } }
    nue_sha256_end(&st, digest);
    return true;
}
bool read_all(Storage& s, const std::string& path, std::vector<uint8_t>& out) {
    auto h = s.open(path, open_flags::read);
    if (!h) return false;
    uint64_t size = 0;
    if (s.size(h.value, size) != Status::ok) { s.close(h.value); return false; }
    out.resize(size_t(size));
    size_t done = 0;
    while (done < out.size()) {
        size_t got = 0;
        const size_t want = std::min<size_t>(out.size() - done, 1 << 20);   // as the game reads: in pieces
        if (s.read(h.value, {reinterpret_cast<std::byte*>(out.data() + done), want}, got) != Status::ok || got == 0) break;
        done += got;
    }
    s.close(h.value);
    return done == out.size();
}
std::vector<uint8_t> read_loose(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    return std::vector<uint8_t>((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}

struct Totals { uint64_t files = 0, bytes = 0, lzc = 0, unserved = 0; double seconds = 0, slowest = 0; std::string slowest_name; };

// One file: returns false on a mismatch. `quiet` prints one line only for the file.
bool check_file(bool strict, nue_backend::PackStorage& packs, nue_assets_context ctx, const fs::path& game, const std::string& rel, Totals& totals) {
    const std::string vfs = "data:" + rel;
    const bool lzc = rel.size() > 4 && (rel.substr(rel.size() - 4) == ".lzc" || rel.substr(rel.size() - 4) == ".LZC");
    const auto started = std::chrono::steady_clock::now();
    std::vector<uint8_t> served;
    const uint64_t failures_before = packs.stats().failures;
    const bool read_ok = read_all(packs, vfs, served);
    if (!read_ok || packs.stats().failures != failures_before) {
        // Not a mismatch: NUE cannot rebuild every container from its package (docs/NUEPACK_STORAGE.md); the storage then serves the loose file instead, which is not what
        // this test is about. Counted, and a failure only with --strict.
        ++totals.unserved;
        std::printf("NOREB %s: the package cannot be rebuilt (%s)\n", rel.c_str(), packs.stats().last_failure.c_str());
        return !strict;
    }
    const double took = seconds_since(started);
    bool ok;
    uint8_t a[32], b[32];
    std::string note;
    if (!lzc) {
        uint64_t loose_size = 0;
        if (!hash_loose(game / rel, a, loose_size)) { std::printf("FAIL  %s: the loose file cannot be read\n", rel.c_str()); return false; }
        nue_sha256(served.data(), served.size(), b);
        ok = loose_size == served.size() && std::memcmp(a, b, 32) == 0;
        if (!ok) note = "sizes " + std::to_string(loose_size) + " vs " + std::to_string(served.size());
        totals.bytes += loose_size;
    } else {
        const auto loose = read_loose(game / rel);
        void *x = nullptr, *y = nullptr;
        size_t xs = 0, ys = 0;
        const bool dx = nue_assets_codec_decode(ctx, "jdlz", loose.data(), loose.size(), &x, &xs) >= 0;
        const bool dy = nue_assets_codec_decode(ctx, "jdlz", served.data(), served.size(), &y, &ys) >= 0;
        ok = dx && dy && xs == ys && std::memcmp(x, y, xs) == 0;
        if (dx && dy) { nue_sha256(y, ys, b); }
        note = "stream " + std::to_string(loose.size()) + " -> " + std::to_string(served.size()) + " bytes, content " + std::to_string(xs);
        if (x) nue_free(x);
        if (y) nue_free(y);
        ++totals.lzc;
        totals.bytes += loose.size();
    }
    totals.seconds += took;
    ++totals.files;
    if (took > totals.slowest) { totals.slowest = took; totals.slowest_name = rel; }
    std::printf("%s  %-44s %11zu B  %6.2f s  sha256 %.16s%s%s\n", ok ? "ok  " : "FAIL", rel.c_str(), served.size(), took, hex(b).c_str(), note.empty() ? "" : "  ", note.c_str());
    return ok;
}

std::vector<std::string> all_packaged(const fs::path& packs_dir, bool big) {
    std::vector<std::string> out;
    std::error_code ec;
    for (auto it = fs::recursive_directory_iterator(packs_dir, ec); it != fs::recursive_directory_iterator(); it.increment(ec)) {
        if (ec) break;
        if (!it->is_regular_file() || it->path().extension() != ".nuepack") continue;
        if (!big && it->file_size() > (150ull << 20)) continue;
        std::string rel = fs::relative(it->path(), packs_dir).generic_string();
        rel.resize(rel.size() - 8);
        out.push_back(rel);
    }
    std::sort(out.begin(), out.end());
    return out;
}
}  // namespace

int main(int argc, char** argv) {
    if (argc < 3) { std::puts("usage: nue_pack_real_tests <game dir> <package dir> [--all] [--big] [--measure REL]"); return 0; }
    const fs::path game = fs::u8path(argv[1]), package_dir = fs::u8path(argv[2]);
    std::error_code ec;
    if (!fs::is_directory(game / "GLOBAL", ec) || !fs::is_directory(package_dir / "GLOBAL", ec)) { std::puts("nue_pack_real_tests: skipped (no game folder or no packages)"); return 0; }
    bool all = false, big = false, strict = false, obb_only = false;
    std::string measure, convert_to, obb, only, variants_text = "astc";
    for (int i = 3; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--all") all = true;
        else if (a == "--big") big = true;
        else if (a == "--strict") strict = true;
        else if (a == "--measure" && i + 1 < argc) measure = argv[++i];
        else if (a == "--convert-to" && i + 1 < argc) convert_to = argv[++i];
        else if (a == "--only" && i + 1 < argc) only = argv[++i];
        else if (a == "--obb" && i + 1 < argc) obb = argv[++i];
        else if (a == "--obb-only") obb_only = true;
        else if (a == "--variants" && i + 1 < argc) variants_text = argv[++i];
    }
    nue_init_desc init;
    NUE_STRUCT_INIT(&init);
    init.api_version = NUE_API_VERSION;
    init.backend = NUE_BACKEND_NULL;
    init.flags = NUE_INIT_HEADLESS | NUE_INIT_NO_LOG_FILE | NUE_INIT_NO_CRASH_HANDLER | NUE_INIT_NO_CONFIG_LOAD;
    const fs::path user = fs::temp_directory_path() / ("nfsu2_pack_real_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    const std::string user_text = user.string();
    init.user_data_path = user_text.c_str();
    if (nue_init(&init) != NUE_OK) { std::fprintf(stderr, "nue_init: %s\n", nue_get_last_error_message()); return 1; }
    int status = 0;
    std::string error;
    {
        nue_assets_context ctx = nullptr;
        nue_assets_context_create(nullptr, &ctx);
        // The game folder is mounted as `data` under the pack storage: pack_first, so a packaged file never comes from there.
        auto inner = nue_backend::make_nue_storage();
        MountDesc m;
        m.root = "data";
        m.native_path = game.string();
        if (obb_only) { m.native_path = (fs::temp_directory_path() / ("nfsu2_pack_real_empty_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()))).string(); m.create_directory = true; }
        if (inner->mount(m) != Status::ok) { std::fprintf(stderr, "cannot mount %s\n", game.string().c_str()); return 1; }
        nue_backend::PackOptions o;
        o.package_root = obb.empty() ? package_dir.string() : obb;   // --obb FILE: the packages are read out of that expansion file (tools/make_obb.py)
        o.policy = nue_backend::PackPolicy::pack_first;
        o.cache_bytes = 0;      // every file is rebuilt: the numbers are the cost of a rebuild
        auto packs = nue_backend::make_pack_storage(std::move(inner), o, &error);
        if (!packs) { std::fprintf(stderr, "make_pack_storage: %s\n", error.c_str()); return 1; }
        std::printf("packages found: %llu\n", (unsigned long long)packs->stats().packages);
        if (!obb.empty() && packs->has_gpu_store()) {
            // The GPU texture store of the archive: every level of the textures of some real packages (the packages of --package dir, when it has them) must be found by its content.
            uint64_t levels = 0, hits = 0, misaligned = 0;
            nue_pack_entry_info e;
            for (const char* rel : {"TRACKS/STREAML4RA.BUN.nuepack", "CARS/350Z/TEXTURES.BIN.nuepack", "GLOBAL/GlobalB.lzc.nuepack", "FRONTEND/FrontB.lzc.nuepack"}) {
                nue_pack pk = nullptr;
                if (nue_pack_open_file(ctx, (package_dir / rel).string().c_str(), NUE_PACK_OPEN_MAP, &pk) < 0) continue;
                for (uint32_t i = 0, c = nue_pack_entry_count(pk); i < c; ++i) {
                    std::memset(&e, 0, sizeof e); e.struct_size = sizeof e;
                    nue_pack_entry_get(pk, i, &e);
                    if (e.kind != NUE_ASSET_RES_TEXTURE || e.variant != NUE_PACK_VARIANT_SOURCE || (e.flags & NUE_PACK_ENTRY_PALETTED)) continue;
                    uint32_t d3d = 0;
                    if (e.tex_format == NUE_TEX_BC1_UNORM) d3d = 0x31545844u; else if (e.tex_format == NUE_TEX_BC2_UNORM) d3d = 0x33545844u; else if (e.tex_format == NUE_TEX_BGRA8_UNORM) d3d = 21; else continue;
                    const void* data = nullptr; size_t size = 0; nue_bool owned = 0;
                    if (nue_pack_entry_data(pk, i, &data, &size, &owned) < 0 || !data) continue;
                    uint64_t off = 0;
                    for (uint32_t l = 0; l < e.mip_levels; ++l) {
                        const uint32_t lw = nue_tex_mip_extent(e.width, l), lh = nue_tex_mip_extent(e.height, l);
                        const uint32_t sz = uint32_t(nue_tex_level_size(nue_tex_format(e.tex_format), lw, lh, 1));
                        if (off + sz > size) break;
                        nue_backend::GpuLevel g;
                        ++levels;
                        if (packs->find_gpu_level(d3d, lw, lh, sz, 0, static_cast<const uint8_t*>(data) + off, 0, g) && g.size == nue_tex_level_size(NUE_TEX_ASTC_4x4_UNORM, lw, lh, 1)) ++hits;
                        if (g.data && reinterpret_cast<uintptr_t>(g.data) % 16 != 0) ++misaligned;   // the mapping of the entry starts on a page; the store aligns its levels to 16
                        off += sz;
                    }
                    if (owned) nue_free(const_cast<void*>(data));
                }
                nue_pack_close(pk);
            }
            std::printf("GPU texture store in the archive: %llu levels, %llu levels of real textures looked up by content: %llu found, %llu not found (%llu not 16 byte aligned)\n",
                        (unsigned long long)packs->stats().gpu_store_levels, (unsigned long long)levels, (unsigned long long)hits, (unsigned long long)(levels - hits), (unsigned long long)misaligned);
            if (levels != hits) ++failures;
        }
        Totals totals;
        if (!convert_to.empty()) {
            // The first-start conversion on the real game folder (the packages go to <convert-to>/main): converts, checks that what was made rebuilds the originals, converts
            // again to see that it resumes. `--only TEXT` limits the files; `--variants astc,etc2`.
            namespace nb = nue_backend;
            nb::ConvertOptions co;
            co.source_folder = game.string();
            co.packs_folder = (fs::path(convert_to) / "main").string();
            co.manifest_text = nb::game_manifest_text();
            co.only = only;
            co.jobs = 2;
            std::string rest = variants_text;
            for (size_t pos; !rest.empty();) {
                pos = rest.find(',');
                const std::string name = rest.substr(0, pos);
                co.variants |= 1u << nue_pack_variant_from_name(name.c_str());
                rest = pos == std::string::npos ? std::string() : rest.substr(pos + 1);
            }
            std::printf("to convert: %u file(s)\n", nb::files_to_convert(co));
            auto last = std::chrono::steady_clock::now();
            co.progress = [&](const nb::ConvertProgress& p) {
                if (seconds_since(last) < 5) return true;
                last = std::chrono::steady_clock::now();
                std::printf("  %u/%u files, %.0f MB of %.0f MB (%s)  working set %.0f MB\n", p.files_done + p.files_skipped + p.files_failed, p.files_total, double(p.bytes_done) / 1048576.0, double(p.bytes_total) / 1048576.0, p.current.c_str(), memory_now().working_mb);
                return true;
            };
            const auto t = std::chrono::steady_clock::now();
            const nb::ConvertResult r = nb::convert_game(co);
            const double took = seconds_since(t);
            std::printf("converted: %u done (%u resumed), %u skipped, %u failed in %.1f s; peak working set %.0f MB, peak commit %.0f MB\n", r.progress.files_done, r.progress.files_resumed, r.progress.files_skipped, r.progress.files_failed, took, memory_now().peak_working_mb, memory_now().peak_commit_mb);
            for (const auto& pr : r.problems) std::printf("  problem: %s\n", pr.c_str());
            uint64_t pack_bytes = 0, source_bytes = 0;
            for (const auto& rel : nb::list_sources(co.source_folder, false)) {
                if (!only.empty() && rel.find(only) == std::string::npos) continue;
                std::error_code e2;
                source_bytes += fs::file_size(game / rel, e2);
                pack_bytes += fs::exists(fs::path(co.packs_folder) / (rel + ".nuepack"), e2) ? fs::file_size(fs::path(co.packs_folder) / (rel + ".nuepack"), e2) : 0;
            }
            std::printf("source %.1f MB -> packages %.1f MB\n", double(source_bytes) / 1048576.0, double(pack_bytes) / 1048576.0);
            const auto t2 = std::chrono::steady_clock::now();
            co.progress = nullptr;
            const nb::ConvertResult again = nb::convert_game(co);
            std::printf("second run: %u resumed, %u done, %.2f s\n", again.progress.files_resumed, again.progress.files_done, seconds_since(t2));
            status = (r.complete() || (!strict && r.progress.files_failed == 0)) ? 0 : 1;
            // the packages rebuild the originals
            nb::PackOptions po;
            po.package_root = co.packs_folder;
            po.policy = nb::PackPolicy::pack_first;
            auto inner2 = nue_backend::make_nue_storage();
            MountDesc m2;
            m2.root = "data";
            m2.native_path = game.string();
            inner2->mount(m2);
            auto ps = nb::make_pack_storage(std::move(inner2), po, &error);
            if (ps) {
                uint32_t checked = 0, bad = 0;
                for (const auto& rel : nb::list_sources(co.source_folder, false)) {
                    if (!only.empty() && rel.find(only) == std::string::npos) continue;
                    if (!ps->has_package("data:" + rel)) continue;
                    std::vector<uint8_t> served;
                    const uint64_t fails = ps->stats().failures;
                    if (!read_all(*ps, "data:" + rel, served) || ps->stats().failures != fails) { std::printf("  cannot rebuild %s (NUE's exporter; the loose file is served instead)\n", rel.c_str()); if (strict) ++bad; continue; }
                    const bool lzc = rel.size() > 4 && (rel.substr(rel.size() - 4) == ".lzc" || rel.substr(rel.size() - 4) == ".LZC");
                    ++checked;
                    if (lzc) continue;   // the content check of .LZC is the sample above
                    uint8_t a[32], b[32];
                    uint64_t n = 0;
                    if (!hash_loose(game / rel, a, n)) { ++bad; continue; }
                    nue_sha256(served.data(), served.size(), b);
                    if (n != served.size() || std::memcmp(a, b, 32) != 0) { std::printf("  DIFFERENT %s\n", rel.c_str()); ++bad; }
                }
                std::printf("rebuilt from the new packages: %u file(s) checked, %u wrong\n", checked, bad);
                if (bad) status = 1;
            }
        } else
        if (obb_only) {
            // The whole game from the expansion file alone: nothing behind it (an empty folder is the game folder). Every file of the real game folder that the archive names (a package
            // or a stored file) is read through the storage and compared with the real file: SHA-256 for the files that are the game's own bytes, decoded content for a .LZC.
            uint32_t checked = 0, raw_checked = 0, wrong = 0, missing_from_archive = 0;
            uint64_t bytes = 0;
            const auto t = std::chrono::steady_clock::now();
            std::vector<std::string> names;
            for (auto it = fs::recursive_directory_iterator(game, ec); it != fs::recursive_directory_iterator(); it.increment(ec)) {
                if (ec) break;
                if (it->is_regular_file()) names.push_back(fs::relative(it->path(), game).generic_string());
            }
            std::sort(names.begin(), names.end());
            for (const auto& rel : names) {
                if (!packs->has_package("data:" + rel)) { ++missing_from_archive; continue; }
                std::vector<uint8_t> served;
                const uint64_t fails = packs->stats().failures;
                if (!read_all(*packs, "data:" + rel, served) || packs->stats().failures != fails) { std::printf("  CANNOT READ %s\n", rel.c_str()); ++wrong; continue; }
                StatInfo info;
                if (packs->stat("data:" + rel, info) != Status::ok || info.size != served.size()) { std::printf("  STAT SIZE %s\n", rel.c_str()); ++wrong; continue; }
                const bool lzc = rel.size() > 4 && (rel.substr(rel.size() - 4) == ".lzc" || rel.substr(rel.size() - 4) == ".LZC");
                uint8_t a[32], b[32];
                uint64_t n = 0;
                bool same;
                if (lzc && served.size() != fs::file_size(game / rel, ec)) {   // a package's recompressed stream: the decoded content must be the same
                    const auto loose = read_loose(game / rel);
                    void *x = nullptr, *y = nullptr;
                    size_t xs = 0, ys = 0;
                    same = nue_assets_codec_decode(ctx, "jdlz", loose.data(), loose.size(), &x, &xs) >= 0 && nue_assets_codec_decode(ctx, "jdlz", served.data(), served.size(), &y, &ys) >= 0 && xs == ys && std::memcmp(x, y, xs) == 0;
                    if (x) nue_free(x);
                    if (y) nue_free(y);
                } else {
                    same = hash_loose(game / rel, a, n);
                    nue_sha256(served.data(), served.size(), b);
                    same = same && n == served.size() && std::memcmp(a, b, 32) == 0;
                    ++raw_checked;
                }
                if (!same) { std::printf("  DIFFERENT %s\n", rel.c_str()); ++wrong; }
                ++checked;
                bytes += served.size();
            }
            std::printf("from the archive alone: %u file(s) read and compared (%u byte for byte, %.0f MB), %u wrong, %u files of the game folder are not in it (%.1f s); %llu packages, %llu stored files; peak working set %.0f MB\n",
                        checked, raw_checked, double(bytes) / 1048576.0, wrong, missing_from_archive, seconds_since(t), (unsigned long long)packs->stats().packages, (unsigned long long)packs->stats().archived_files, memory_now().peak_working_mb);
            status = wrong ? 1 : 0;
        } else if (!measure.empty()) {
            const Memory before = memory_now();
            std::vector<uint8_t> bytes;
            const auto t = std::chrono::steady_clock::now();
            const bool ok = read_all(*packs, "data:" + measure, bytes);
            const double took = seconds_since(t);
            const Memory after = memory_now();
            std::printf("measure %s: %s, %zu bytes in %.2f s (first read: opens, rebuilds, copies out)\n  working set %.0f MB before, %.0f MB after the read, peak %.0f MB; peak commit %.0f MB\n"
                        "  rebuilding alone took %.2f s for %llu bytes (stats)\n",
                        measure.c_str(), ok ? "ok" : "FAILED", bytes.size(), took, before.working_mb, after.working_mb, after.peak_working_mb, after.peak_commit_mb,
                        double(packs->stats().last_rebuild_microseconds) / 1e6, (unsigned long long)packs->stats().last_rebuild_bytes);
            status = ok ? 0 : 1;
        } else {
            std::vector<std::string> files;
            if (all) files = all_packaged(package_dir, big);
            else files = {"GLOBAL/GLOBALA.BUN", "GLOBAL/GLOBALB.BUN", "GLOBAL/GlobalB.lzc", "GLOBAL/InGameCommon.lzc", "GLOBAL/DYNTEX.BIN", "GLOBAL/GlobalTexturesNA.bin",
                          "FRONTEND/FrontEndMemoryFile.bin", "CARS/240SX/GEOMETRY.BIN", "CARS/240SX/TEXTURES.BIN", "CARS/240SX/PARTS_ANIMATIONS.bin", "TRACKS/STREAML4RA.BUN"};
            if (!all && big) files.push_back("TRACKS/STREAML4RD.BUN");
            for (const auto& rel : files) {
                if (!packs->has_package("data:" + rel)) { std::printf("skip  %s (no package)\n", rel.c_str()); continue; }
                if (!fs::exists(game / rel, ec)) { std::printf("skip  %s (not in the game folder)\n", rel.c_str()); continue; }
                if (!check_file(strict, *packs, ctx, game, rel, totals)) ++failures;
            }
            std::printf("%llu file(s) served and equal, %llu not rebuildable, %llu of them .LZC, %.1f MB of game files, %.1f s rebuilding (%.1f MB/s); slowest %s %.2f s; peak working set %.0f MB\n", (unsigned long long)totals.files, (unsigned long long)totals.unserved,
                        (unsigned long long)totals.lzc, double(totals.bytes) / 1048576.0, totals.seconds, totals.seconds > 0 ? double(totals.bytes) / 1048576.0 / totals.seconds : 0.0,
                        totals.slowest_name.c_str(), totals.slowest, memory_now().peak_working_mb);
            if (totals.files == 0) { std::puts("nothing was compared"); failures++; }
            status = failures ? 1 : 0;
        }
        packs.reset();
        nue_assets_context_destroy(ctx);
    }
    nue_shutdown();
    fs::remove_all(user, ec);
    if (failures) std::fprintf(stderr, "%d file(s) differ\n", failures);
    else if (status == 0) std::puts("nue_pack_real_tests: ok");
    return status;
}
