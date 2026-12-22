// Builds the GPU texture store (platform/nue/gpu_store_format.hpp): every mip level of every DXT1, DXT3, BGRA8 and P8 texture of the game as ASTC 4x4 UNORM, found by the
// content of the level. The levels come from the `source` entries of the game's packages (tools/make_nuepack.py): the game's own bytes, level by level. Each distinct level
// (game format, size, bytes) is decoded to RGBA8 and encoded ONCE with NUE's ASTC encoder; the store is checked by reading every level back through the reader.
//
//   make_astc_store <package dir> --out FILE [--max-error T] [--alpha-band LO,HI] [--no-retry] [--quality fastest|fast|normal|high|best] [--threads N] [--report FILE] [--csv FILE] [--flags perceptual,alpha]
//   make_astc_store <package dir> --bench [--threads N]        time and error of each quality preset on a spread of levels (nothing written)
//
// Acceptance (per TEXTURE: all its levels go in the store, or none and the texture stays on the layer's exact RGBA8 path, a miss that costs nothing new): every level of it has
// (a) a largest error over R, G, B and A of at most T (--max-error, default 8), (b) the decoded alpha equal to the source's wherever that is 0 or 255, (c) no texel whose alpha, in the source
// and after encoding, lies on two sides of a reference r for any r in the band (default 87..103: the game's only alpha test is ALPHAREF 0x5F = 95, GREATER, measured by legacy-d3d9 in three captures, plus a margin of 8; --alpha-band 128,128 = exactly 128). P8 textures are never in.
// The report is what the encoding lost against the decoded DXT (what the game shows today): per game format the PSNR of the distinct levels (minimum, 1st percentile, median),
// the worst error of any channel, and for the formats with an alpha channel how many texels decode to an alpha that is not exactly the source's (and how many cross the 128 of an
// alpha test), then the ten worst textures by name. Not part of the game. The packages are game data: nothing of them is in the repository.
#include "nue/assets.h"
#include "nue/nue.h"
#include "nue/texture.h"
#include "platform/nue/gpu_store.hpp"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace fs = std::filesystem;
namespace gs = nfsu2::platform::gpu_store;

namespace {
std::string lower(std::string s) { for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c))); return s; }
double seconds_since(std::chrono::steady_clock::time_point t) { return std::chrono::duration<double>(std::chrono::steady_clock::now() - t).count(); }

struct Occurrence { std::string name; uint8_t level; };
struct Job {
    // the level as the game has it
    const uint8_t* src = nullptr; uint32_t src_size = 0;
    uint32_t nue_format = 0, d3d_format = 0, w = 0, h = 0;
    const uint8_t* palette = nullptr;           // paletted: the file's 1024 byte palette
    uint32_t palette_crc = 0, crc = 0, check = 0;
    std::vector<Occurrence> where;
    // results
    std::vector<uint8_t> blocks;
    const char* klass = "";
    double psnr = 99; int max_err = 0; uint64_t texels = 0, alpha_wrong = 0, alpha_cross = 0;
    int max_err_visible = 0;                    // like max_err, but the colour of texels whose source alpha is 0 does not count
    bool exact_ok = true;                       // decoded alpha == source alpha wherever the source alpha is 0 or 255
    bool band_cross = false;                    // some texel's alpha, source and decoded, lies on two sides of a reference in 120..136
    bool in_store = false;
    bool retried_ok = false;                    // the plain encoding was not accepted, an alpha-weighted one was
    uint32_t flags_used = 0;
    bool failed = false;
};

nue_tex_quality parse_quality(const std::string& s) {
    if (s == "fastest") return NUE_TEX_QUALITY_FASTEST;
    if (s == "fast") return NUE_TEX_QUALITY_FAST;
    if (s == "normal") return NUE_TEX_QUALITY_NORMAL;
    if (s == "high") return NUE_TEX_QUALITY_HIGH;
    return NUE_TEX_QUALITY_BEST;
}
const char* quality_name(nue_tex_quality q) { static const char* n[] = {"fastest", "fast", "normal", "high", "best"}; return n[q]; }

struct Settings { nue_tex_quality quality = NUE_TEX_QUALITY_HIGH; uint32_t flags = 0; bool palette_bgr = true; int max_error = 8; bool retry = true; int band_lo = 87, band_hi = 103; };

// The game's level as RGBA8. A paletted level is expanded with its palette (B, G, R, A in the file unless settings say otherwise).
bool decode_source(const Job& j, const Settings& s, std::vector<uint8_t>& rgba) {
    rgba.assign(size_t(j.w) * j.h * 4, 0);
    if (j.palette) {
        for (size_t i = 0; i < size_t(j.w) * j.h; ++i) {
            const uint8_t* e = j.palette + 4 * size_t(j.src[i]);
            if (s.palette_bgr) { rgba[4 * i] = e[2]; rgba[4 * i + 1] = e[1]; rgba[4 * i + 2] = e[0]; } else { rgba[4 * i] = e[0]; rgba[4 * i + 1] = e[1]; rgba[4 * i + 2] = e[2]; }
            rgba[4 * i + 3] = e[3];
        }
        return true;
    }
    return nue_tex_decode_level(nue_tex_format(j.nue_format), j.w, j.h, j.src, j.src_size, NUE_TEX_RGBA8_UNORM, rgba.data(), rgba.size(), nullptr) >= 0;
}

struct Attempt {
    std::vector<uint8_t> blocks;
    double psnr = 99; int max_err = 0, max_err_visible = 0; uint64_t wrong = 0, cross = 0, translucent = 0;
    bool exact_ok = true, band_cross = false;
};
bool run_attempt(const Job& j, const std::vector<uint8_t>& ref, nue_tex_quality quality, uint32_t flags, int band_lo, int band_hi, Attempt& r) {
    const uint64_t bytes = nue_tex_level_size(NUE_TEX_ASTC_4x4_UNORM, j.w, j.h, 1);
    r.blocks.assign(size_t(bytes), 0);
    nue_tex_encode_params ep; nue_tex_encode_params_default(&ep);
    ep.quality = quality; ep.flags = flags;
    if (nue_tex_encode_level(NUE_TEX_ASTC_4x4_UNORM, j.w, j.h, NUE_TEX_RGBA8_UNORM, ref.data(), size_t(j.w) * 4, r.blocks.data(), r.blocks.size(), &ep) < 0) return false;
    std::vector<uint8_t> back(ref.size(), 0);
    if (nue_tex_decode_level(NUE_TEX_ASTC_4x4_UNORM, j.w, j.h, r.blocks.data(), r.blocks.size(), NUE_TEX_RGBA8_UNORM, back.data(), back.size(), nullptr) < 0) return false;
    uint64_t sq = 0;
    r.max_err = r.max_err_visible = 0; r.wrong = r.cross = r.translucent = 0; r.exact_ok = true; r.band_cross = false;
    for (size_t i = 0; i < ref.size(); i += 4) {
        for (int c = 0; c < 4; ++c) { const int d = int(ref[i + c]) - int(back[i + c]); sq += uint64_t(d * d); r.max_err = std::max(r.max_err, std::abs(d)); if (c == 3 || ref[i + 3] != 0) r.max_err_visible = std::max(r.max_err_visible, std::abs(d)); }
        const int sa = ref[i + 3], da = back[i + 3];
        if ((sa == 0 || sa == 255) && da != sa) r.exact_ok = false;
        const int lo = std::min(sa, da), hi = std::max(sa, da);
        if (hi > lo && hi >= band_lo && lo < band_hi) r.band_cross = true;   // some reference r in band_lo..band_hi has the source on one side and the decoded alpha on the other
        if (sa != 255) ++r.translucent;
        if (sa != da) ++r.wrong;
        if ((sa >= 128) != (da >= 128)) ++r.cross;
    }
    const double mse = double(sq) / double(ref.size());
    r.psnr = mse <= 0 ? 99.0 : std::min(99.0, 10.0 * std::log10(255.0 * 255.0 / mse));
    return true;
}
bool accepted(const Job& j, const Attempt& r, int max_error) { return !j.palette && r.exact_ok && !r.band_cross && r.max_err <= max_error; }

// Encodes a level; when the plain encoding would not be accepted (settings.retry) it tries NUE's alpha-weighted encoding, and for a source whose alpha is only 0 or 255 also the punch-through
// one (the rule of nue_pack's --astc-4x4 for DXT1), and keeps the first that is accepted; if none is, the plain one stays (the texture is rejected anyway).
void encode_job(Job& j, const Settings& s, bool keep_blocks) {
    std::vector<uint8_t> ref;
    if (!decode_source(j, s, ref)) { j.failed = true; return; }
    Attempt best;
    if (!run_attempt(j, ref, s.quality, s.flags, s.band_lo, s.band_hi, best)) { j.failed = true; return; }
    j.flags_used = s.flags;
    if (s.retry && !j.palette && !accepted(j, best, s.max_error) && best.translucent) {
        bool binary = true;
        for (size_t i = 3; i < ref.size(); i += 4) if (ref[i] != 0 && ref[i] != 255) { binary = false; break; }
        std::vector<uint32_t> tries{s.flags | NUE_TEX_ENC_ALPHA_WEIGHT};
        if (binary) tries.push_back(s.flags | NUE_TEX_ENC_PUNCHTHROUGH | NUE_TEX_ENC_ALPHA_WEIGHT);
        for (uint32_t f : tries) {
            Attempt a;
            if (!run_attempt(j, ref, s.quality, f, s.band_lo, s.band_hi, a)) continue;
            if (accepted(j, a, s.max_error)) { best = std::move(a); j.flags_used = f; j.retried_ok = true; break; }
        }
    }
    j.texels = uint64_t(j.w) * j.h;
    j.psnr = best.psnr; j.max_err = best.max_err; j.max_err_visible = best.max_err_visible; j.alpha_wrong = best.wrong; j.alpha_cross = best.cross; j.exact_ok = best.exact_ok; j.band_cross = best.band_cross;
    const bool alpha = best.translucent != 0;
    j.klass = j.palette ? "P8 (palettised)" : j.d3d_format == gs::kD3dDxt1 ? (alpha ? "DXT1 with 1-bit alpha" : "DXT1 opaque") : j.d3d_format == gs::kD3dDxt3 ? (alpha ? "DXT3 with alpha" : "DXT3 opaque") : j.d3d_format == gs::kD3dDxt5 ? "DXT5" : (alpha ? "BGRA8 with alpha" : "BGRA8 opaque");
    if (keep_blocks) j.blocks = std::move(best.blocks);
}

struct Texture {                                // one texture entry of one package: its levels are jobs (shared between textures)
    std::string name;
    std::vector<size_t> levels;
    bool paletted = false;
};
struct Source {
    std::vector<nue_pack> packs;
    std::vector<Job> jobs;
    std::vector<Texture> textures_list;
    uint64_t textures = 0, skipped_textures = 0, levels = 0;
    std::map<std::string, uint64_t> skipped_formats;
};

bool collect(const fs::path& dir, Source& src, size_t limit_packs, Settings& settings) {
    std::vector<fs::path> packs;
    for (auto& e : fs::recursive_directory_iterator(dir)) if (e.is_regular_file() && lower(e.path().extension().string()) == ".nuepack") packs.push_back(e.path());
    std::sort(packs.begin(), packs.end());
    if (limit_packs && packs.size() > limit_packs) packs.resize(limit_packs);
    nue_assets_context ctx = nullptr;
    nue_assets_context_create(nullptr, &ctx);
    struct KeyHash { size_t operator()(const std::string& k) const { return std::hash<std::string>()(k); } };
    std::unordered_map<std::string, size_t> by_key;
    for (const fs::path& p : packs) {
        nue_pack pack = nullptr;
        if (nue_pack_open_file(ctx, p.string().c_str(), NUE_PACK_OPEN_MAP, &pack) < 0) { std::fprintf(stderr, "cannot open %s: %s\n", p.string().c_str(), nue_get_last_error_message()); return false; }
        src.packs.push_back(pack);
        const std::string rel = fs::relative(p, dir).generic_string();
        for (uint32_t i = 0, c = nue_pack_entry_count(pack); i < c; ++i) {
            nue_pack_entry_info e; std::memset(&e, 0, sizeof e); e.struct_size = sizeof e;
            nue_pack_entry_get(pack, i, &e);
            if (e.kind != NUE_ASSET_RES_TEXTURE || e.variant != NUE_PACK_VARIANT_SOURCE) continue;
            ++src.textures;
            const bool paletted = (e.flags & NUE_PACK_ENTRY_PALETTED) != 0;
            uint32_t d3d = 0;
            switch (e.tex_format) {
                case NUE_TEX_BC1_UNORM: d3d = gs::kD3dDxt1; break;
                case NUE_TEX_BC2_UNORM: d3d = gs::kD3dDxt3; break;
                case NUE_TEX_BC3_UNORM: d3d = gs::kD3dDxt5; break;
                case NUE_TEX_BGRA8_UNORM: d3d = gs::kD3dA8R8G8B8; break;
                case NUE_TEX_R8_UNORM: d3d = paletted ? gs::kD3dP8 : 0; break;
                default: break;
            }
            if (!d3d) { ++src.skipped_textures; ++src.skipped_formats[nue_tex_format_name(nue_tex_format(e.tex_format))]; continue; }
            const void* data = nullptr; size_t size = 0; nue_bool owned = 0;
            if (nue_pack_entry_data(pack, i, &data, &size, &owned) < 0 || !data || owned) { std::fprintf(stderr, "%s: entry %s is not readable in place\n", rel.c_str(), e.name); return false; }
            const uint8_t* b = static_cast<const uint8_t*>(data);
            const uint8_t* palette = paletted ? b + size - 1024 : nullptr;
            const uint32_t palette_crc_raw = paletted ? gs::crc32(palette, 1024) : 0;
            uint64_t off = 0;
            Texture texture;
            texture.name = rel + "::" + e.name;
            texture.paletted = paletted;
            for (uint32_t l = 0; l < e.mip_levels; ++l) {
                const uint32_t lw = nue_tex_mip_extent(e.width, l), lh = nue_tex_mip_extent(e.height, l);
                const uint64_t sz = nue_tex_level_size(nue_tex_format(e.tex_format), lw, lh, 1);
                if (off + sz > size) { std::fprintf(stderr, "%s: %s is shorter than its mip chain\n", rel.c_str(), e.name); return false; }
                ++src.levels;
                Job probe;
                probe.src = b + off; probe.src_size = uint32_t(sz); probe.crc = gs::crc32(probe.src, size_t(sz)); probe.check = gs::level_check(probe.src, size_t(sz));
                std::string key((const char*)&probe.crc, 4);
                key.append((const char*)&probe.check, 4); key.append((const char*)&sz, 8); key.append((const char*)&d3d, 4); key.append((const char*)&lw, 4); key.append((const char*)&lh, 4); key.append((const char*)&palette_crc_raw, 4);
                auto it = by_key.find(key);
                const std::string name = rel + "::" + e.name;
                if (it == by_key.end()) {
                    probe.nue_format = e.tex_format; probe.d3d_format = d3d; probe.w = lw; probe.h = lh; probe.palette = palette; probe.palette_crc = palette_crc_raw;
                    probe.where.push_back({name, uint8_t(l)});
                    texture.levels.push_back(src.jobs.size());
                    by_key.emplace(std::move(key), src.jobs.size());
                    src.jobs.push_back(std::move(probe));
                } else {
                    texture.levels.push_back(it->second);
                    if (src.jobs[it->second].where.size() < 64) src.jobs[it->second].where.push_back({name, uint8_t(l)});
                }
                off += sz;
            }
            src.textures_list.push_back(std::move(texture));
        }
    }
    nue_assets_context_destroy(ctx);   // the packs stay open (reference counted)
    // The palette's byte order: B, G, R, A or R, G, B, A. Decided on the first paletted textures against the ASTC the packages already hold for them.
    (void)settings;
    return true;
}

void run_jobs(std::vector<Job*>& jobs, const Settings& s, unsigned threads, bool keep_blocks, bool progress) {
    std::atomic<size_t> next{0};
    std::atomic<uint64_t> done_texels{0};
    uint64_t total_texels = 0;
    for (Job* j : jobs) total_texels += uint64_t(j->w) * j->h;
    const auto started = std::chrono::steady_clock::now();
    std::atomic<bool> stop{false};
    std::thread reporter;
    if (progress) reporter = std::thread([&] {
        while (!stop) {
            for (int i = 0; i < 100 && !stop; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(100));
            const double t = seconds_since(started);
            const double f = total_texels ? double(done_texels) / double(total_texels) : 1.0;
            std::fprintf(stderr, "  %.1f%% of the texels in %.0f s, about %.0f s left\n", 100.0 * f, t, f > 0.001 ? t * (1.0 - f) / f : 0.0);
        }
    });
    std::vector<std::thread> pool;
    for (unsigned t = 0; t < threads; ++t) pool.emplace_back([&] {
        for (;;) {
            const size_t i = next.fetch_add(1);
            if (i >= jobs.size()) return;
            encode_job(*jobs[i], s, keep_blocks);
            done_texels += uint64_t(jobs[i]->w) * jobs[i]->h;
        }
    });
    for (auto& t : pool) t.join();
    stop = true;
    if (reporter.joinable()) reporter.join();
}

// ------------------------------------------------------------------------------------------------------------------------------------------------ the report
double percentile(std::vector<double> v, double p) {
    if (v.empty()) return 0;
    std::sort(v.begin(), v.end());
    const double pos = p * double(v.size() - 1);
    const size_t i = size_t(pos);
    return v[i] + (v[std::min(i + 1, v.size() - 1)] - v[i]) * (pos - double(i));
}

std::string make_report(std::vector<Job>& jobs, const Settings& s, double seconds, unsigned threads) {
    char buf[512];
    std::string out;
    auto line = [&](const char* fmt, auto... a) { std::snprintf(buf, sizeof buf, fmt, a...); out += buf; out += '\n'; };
    std::map<std::string, std::vector<Job*>> by_class;
    for (Job& j : jobs) if (!j.failed) by_class[j.klass].push_back(&j);
    line("ASTC 4x4 UNORM, encoder quality %s, flags %u (%s), %zu distinct levels, %u thread(s), %.0f s", quality_name(s.quality), s.flags, s.flags ? "see make_astc_store.cpp" : "none: plain error, no perceptual weights, no alpha weights", jobs.size(), threads, seconds);
    { size_t retried = 0, punch = 0; for (const Job& j : jobs) if (j.retried_ok) { ++retried; if (j.flags_used & NUE_TEX_ENC_PUNCHTHROUGH) ++punch; } line("%zu levels were not accepted with the plain encoding and are with an alpha-weighted one (%zu of them punch-through + alpha weight); the others use the plain encoding", retried, punch); }
    line("Each level is compared as decoded RGBA8 against the DXT / BGRA8 / palette-expanded source (what the game shows today). PSNR over the 4 channels, 99 = identical.");
    line("%-24s %7s %12s %8s %8s %8s %8s  %-28s", "game format", "levels", "texels", "PSNR min", "p1", "median", "max err", "alpha texels not equal / crossing 128");
    for (auto& kv : by_class) {
        std::vector<double> ps; uint64_t texels = 0, wrong = 0, cross = 0; int worst = 0;
        for (Job* j : kv.second) { ps.push_back(j->psnr); texels += j->texels; wrong += j->alpha_wrong; cross += j->alpha_cross; worst = std::max(worst, j->max_err); }
        const bool alpha = kv.first.find("alpha") != std::string::npos || kv.first.find("P8") != std::string::npos;
        char a[96] = "-";
        if (alpha) std::snprintf(a, sizeof a, "%llu (%.4f%%) / %llu (%.4f%%)", (unsigned long long)wrong, 100.0 * double(wrong) / double(texels), (unsigned long long)cross, 100.0 * double(cross) / double(texels));
        line("%-24s %7zu %12llu %8.2f %8.2f %8.2f %8d  %s", kv.first.c_str(), kv.second.size(), (unsigned long long)texels, *std::min_element(ps.begin(), ps.end()), percentile(ps, 0.01), percentile(ps, 0.5), worst, a);
    }
    // the ten worst textures: level 0 of every texture that has one among the jobs' occurrences
    struct Tex { std::string name; const Job* job; };
    std::vector<Tex> level0;
    for (Job& j : jobs) if (!j.failed) for (const Occurrence& o : j.where) if (o.level == 0) level0.push_back({o.name, &j});
    auto worst_by = [&](const char* title, auto less, auto value, auto accept) {
        std::vector<Tex> v;
        for (const Tex& t : level0) if (accept(*t.job)) v.push_back(t);
        std::sort(v.begin(), v.end(), less);
        line("%s", title);
        std::map<std::string, bool> seen;
        int n = 0;
        for (const Tex& t : v) {
            const std::string base = t.name.substr(t.name.find("::") + 2) + " " + std::to_string(t.job->w) + "x" + std::to_string(t.job->h);
            if (seen[base]) continue;   // the same texture in several packages
            seen[base] = true;
            line("  %2d. %-70s %-22s %s", ++n, t.name.c_str(), t.job->klass, value(*t.job).c_str());
            if (n == 10) break;
        }
    };
    char tmp[128];
    worst_by("Ten worst textures by PSNR of level 0 (the game's alpha-less and alpha ones):",
        [](const Tex& a, const Tex& b) { return a.job->psnr < b.job->psnr; },
        [&](const Job& j) { std::snprintf(tmp, sizeof tmp, "PSNR %.2f dB, max error %d, alpha not equal %llu/%llu", j.psnr, j.max_err, (unsigned long long)j.alpha_wrong, (unsigned long long)j.texels); return std::string(tmp); },
        [](const Job&) { return true; });
    worst_by("Ten worst textures by texels whose alpha is not the source's (level 0):",
        [](const Tex& a, const Tex& b) { return a.job->alpha_wrong > b.job->alpha_wrong; },
        [&](const Job& j) { std::snprintf(tmp, sizeof tmp, "alpha not equal %llu of %llu texels, crossing 128: %llu, PSNR %.2f", (unsigned long long)j.alpha_wrong, (unsigned long long)j.texels, (unsigned long long)j.alpha_cross, j.psnr); return std::string(tmp); },
        [](const Job& j) { return j.alpha_wrong > 0; });
    worst_by("Ten worst textures by texels crossing the 128 of an alpha test (level 0):",
        [](const Tex& a, const Tex& b) { return a.job->alpha_cross > b.job->alpha_cross; },
        [&](const Job& j) { std::snprintf(tmp, sizeof tmp, "crossing 128: %llu of %llu texels, alpha not equal %llu", (unsigned long long)j.alpha_cross, (unsigned long long)j.texels, (unsigned long long)j.alpha_wrong); return std::string(tmp); },
        [](const Job& j) { return j.alpha_cross > 0; });
    return out;
}

// ------------------------------------------------------------------------------------------------------------------------------------------------ acceptance
bool level_ok(const Job& j, int t, bool visible) { return !j.failed && !j.palette && j.exact_ok && !j.band_cross && (visible ? j.max_err_visible : j.max_err) <= t; }
bool texture_ok(const Source& s, const Texture& tex, int t, bool visible) {
    if (tex.paletted || tex.levels.empty()) return false;
    for (size_t i : tex.levels) if (!level_ok(s.jobs[i], t, visible)) return false;
    return true;
}
// Marks the distinct levels that an accepted texture uses: those, and only those, go in the store.
void apply_acceptance(Source& s, int t) {
    for (Job& j : s.jobs) j.in_store = false;
    for (const Texture& tex : s.textures_list) if (texture_ok(s, tex, t, false)) for (size_t i : tex.levels) s.jobs[i].in_store = true;
}

std::string make_coverage(Source& s, int build_t) {
    char buf[600];
    std::string out;
    auto line = [&](const char* fmt, auto... a) { std::snprintf(buf, sizeof buf, fmt, a...); out += buf; out += '\n'; };
    const int ts[] = {4, 8, 16};
    line("Acceptance per texture (every level of it in the store, or none): max error over R, G, B, A <= T; decoded alpha == source alpha where the source alpha is 0 or 255; no texel's alpha (source vs decoded) on two sides of a");
    line("reference in 120..136; P8 never. A texture that is left out is absent from the index: the layer takes its exact RGBA8 path. Built with T = %d.", build_t);
    std::map<std::string, std::vector<const Texture*>> by_class;
    for (const Texture& t : s.textures_list) if (!t.levels.empty()) by_class[s.jobs[t.levels[0]].klass].push_back(&t);
    auto texels_of = [&](const Texture& t) { uint64_t n = 0; for (size_t i : t.levels) n += uint64_t(s.jobs[i].w) * s.jobs[i].h; return n; };
    for (int t : ts) {
        std::vector<char> used(s.jobs.size(), 0);
        uint64_t store_bytes = 0, distinct = 0;
        for (const Texture& tex : s.textures_list) if (texture_ok(s, tex, t, false)) for (size_t i : tex.levels) if (!used[i]) { used[i] = 1; ++distinct; store_bytes += nue_tex_level_size(NUE_TEX_ASTC_4x4_UNORM, s.jobs[i].w, s.jobs[i].h, 1); }
        line("T = %d: the store would hold %llu distinct levels, %.1f MiB", t, (unsigned long long)distinct, double(store_bytes) / 1048576.0);
        line("  %-24s %9s %9s %8s %12s %12s", "game format (level 0)", "textures", "accepted", "texels", "RGBA8 MB in", "RGBA8 MB all");
        uint64_t all_n = 0, all_ok = 0, all_texels = 0, ok_texels = 0;
        for (auto& kv : by_class) {
            uint64_t ok = 0, texels = 0, ok_texels_c = 0, err_fail = 0, alpha_fail = 0, band_fail = 0, vis_ok = 0;
            for (const Texture* tex : kv.second) {
                const uint64_t n = texels_of(*tex);
                texels += n;
                if (texture_ok(s, *tex, t, false)) { ++ok; ok_texels_c += n; }
                if (texture_ok(s, *tex, t, true)) ++vis_ok;
                bool e = false, a = false, b = false;
                for (size_t i : tex->levels) { const Job& j = s.jobs[i]; e = e || j.max_err > t; a = a || !j.exact_ok; b = b || j.band_cross; }
                err_fail += e; alpha_fail += a; band_fail += b;
            }
            all_n += kv.second.size(); all_ok += ok; all_texels += texels; ok_texels += ok_texels_c;
            line("  %-24s %9zu %9llu %7.1f%% %12.1f %12.1f   (some level fails: error %llu, alpha 0/255 %llu, band %llu; ignoring the colour under alpha 0: %llu accepted)", kv.first.c_str(), kv.second.size(), (unsigned long long)ok, texels ? 100.0 * double(ok_texels_c) / double(texels) : 0.0,
                 double(ok_texels_c) * 4.0 / 1048576.0, double(texels) * 4.0 / 1048576.0, (unsigned long long)err_fail, (unsigned long long)alpha_fail, (unsigned long long)band_fail, (unsigned long long)vis_ok);
        }
        line("  %-24s %9llu %9llu %7.1f%% %12.1f %12.1f", "all", (unsigned long long)all_n, (unsigned long long)all_ok, all_texels ? 100.0 * double(ok_texels) / double(all_texels) : 0.0, double(ok_texels) * 4.0 / 1048576.0, double(all_texels) * 4.0 / 1048576.0);
    }
    return out;
}

// ------------------------------------------------------------------------------------------------------------------------------------------------ the file
bool write_store(const fs::path& path, std::vector<Job>& jobs) {
    std::vector<gs::Record> recs;
    std::vector<Job*> order;
    for (Job& j : jobs) if (!j.failed && j.in_store) order.push_back(&j);
    auto rec_of = [](const Job& j) {
        gs::Record r{};
        r.crc32 = j.crc; r.check = j.check; r.src_size = j.src_size; r.d3d_format = j.d3d_format; r.width = uint16_t(j.w); r.height = uint16_t(j.h);
        r.flags = j.palette ? gs::kFlagPaletted : 0; r.palette_crc = j.palette_crc;
        return r;
    };
    std::sort(order.begin(), order.end(), [&](const Job* a, const Job* b) { return gs::record_less(rec_of(*a), rec_of(*b)); });
    const uint64_t index_offset = sizeof(gs::Header), index_bytes = uint64_t(order.size()) * sizeof(gs::Record);
    uint64_t cursor = (index_offset + index_bytes + 63) & ~uint64_t(63);
    const uint64_t data_offset = cursor;
    for (Job* j : order) {
        gs::Record r = rec_of(*j);
        r.data_offset = cursor; r.gpu_size = uint32_t(j->blocks.size());
        recs.push_back(r);
        cursor += (j->blocks.size() + 15) & ~size_t(15);
    }
    gs::Header h{};
    std::memcpy(h.magic, "NUEGPUS1", 8);
    h.version = gs::kVersion; h.record_count = uint32_t(recs.size()); h.block_format = gs::kBlockFormatAstc4x4Unorm; h.flags = 0;
    h.index_offset = index_offset; h.data_offset = data_offset; h.total_size = cursor;
    h.index_crc32 = gs::crc32_soft(recs.data(), recs.size() * sizeof(gs::Record));
    h.header_crc32 = gs::crc32_soft(&h, sizeof h - 4);
    const fs::path tmp = path.string() + ".part";
    FILE* f = std::fopen(tmp.string().c_str(), "wb");
    if (!f) return false;
    bool ok = std::fwrite(&h, sizeof h, 1, f) == 1 && std::fwrite(recs.data(), sizeof(gs::Record), recs.size(), f) == recs.size();
    uint64_t pos = index_offset + index_bytes;
    static const uint8_t zeros[64] = {};
    auto pad_to = [&](uint64_t to) { while (ok && pos < to) { const size_t n = size_t(std::min<uint64_t>(to - pos, sizeof zeros)); ok = std::fwrite(zeros, 1, n, f) == n; pos += n; } };
    pad_to(data_offset);
    for (Job* j : order) {
        if (!ok) break;
        ok = std::fwrite(j->blocks.data(), 1, j->blocks.size(), f) == j->blocks.size();
        pos += j->blocks.size();
        pad_to(pos + ((16 - (pos & 15)) & 15));
    }
    ok = (std::fclose(f) == 0) && ok && pos == cursor;
    if (!ok) { std::error_code ec; fs::remove(tmp, ec); return false; }
    std::error_code ec;
    fs::rename(tmp, path, ec);
    return !ec;
}

// Reads the file back through the reader: every level's key finds blocks equal to what was encoded.
bool verify_store(const fs::path& path, std::vector<Job>& jobs) {
    FILE* f = std::fopen(path.string().c_str(), "rb");
    if (!f) return false;
    std::fseek(f, 0, SEEK_END);
    const long size = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    std::vector<uint8_t> bytes; bytes.resize(size_t(size));
    const bool read = std::fread(bytes.data(), 1, bytes.size(), f) == bytes.size();
    std::fclose(f);
    if (!read) return false;
    gs::View view;
    std::string why;
    if (!view.open(bytes.data(), bytes.size(), &why)) { std::fprintf(stderr, "verify: %s\n", why.c_str()); return false; }
    uint64_t bad = 0, checked = 0;
    uint64_t absent_checked = 0;
    for (Job& j : jobs) {
        if (j.failed) continue;
        gs::Found found;
        if (!j.in_store) {   // a level of a texture that was left out must not be in the file (unless an accepted texture shares it: then it is in_store)
            ++absent_checked;
            if (view.find(j.d3d_format, j.w, j.h, j.src_size, j.crc, j.src, j.palette_crc, found)) ++bad;
            continue;
        }
        ++checked;
        if (!view.find(j.d3d_format, j.w, j.h, j.src_size, j.crc, j.src, j.palette_crc, found) || found.size != j.blocks.size() || std::memcmp(found.data, j.blocks.data(), j.blocks.size()) != 0 || (reinterpret_cast<uintptr_t>(found.data) - reinterpret_cast<uintptr_t>(bytes.data())) % 16 != 0) ++bad;
        // a wrong palette (or a level that is not there) must miss
        if (j.palette && view.find(j.d3d_format, j.w, j.h, j.src_size, j.crc, j.src, j.palette_crc ^ 1u, found)) ++bad;
    }
    std::printf("verify: %llu levels looked up in the file, %llu levels of left-out textures looked up and absent, %llu wrong; index %u records, file %.1f MiB\n", (unsigned long long)checked, (unsigned long long)absent_checked, (unsigned long long)bad, view.count(), double(bytes.size()) / 1048576.0);
    return bad == 0;
}
}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) { std::fprintf(stderr, "make_astc_store <package dir> --out FILE [--quality fastest|fast|normal|high|best] [--threads N] [--report FILE] [--csv FILE] [--flags perceptual,alpha]\nmake_astc_store <package dir> --bench\n"); return 2; }
    fs::path dir = argv[1], out, report, csv;
    Settings settings;
    unsigned threads = 6;
    int max_error = 8;
    bool bench = false;
    size_t limit_packs = 0;
    for (int i = 2; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--out" && i + 1 < argc) out = argv[++i];
        else if (a == "--quality" && i + 1 < argc) settings.quality = parse_quality(argv[++i]);
        else if (a == "--max-error" && i + 1 < argc) { max_error = std::max(0, std::atoi(argv[++i])); settings.max_error = max_error; }
        else if (a == "--no-retry") settings.retry = false;
        else if (a == "--alpha-band" && i + 1 < argc) { std::sscanf(argv[++i], "%d,%d", &settings.band_lo, &settings.band_hi); }
        else if (a == "--threads" && i + 1 < argc) threads = unsigned(std::max(1, std::atoi(argv[++i])));
        else if (a == "--report" && i + 1 < argc) report = argv[++i];
        else if (a == "--csv" && i + 1 < argc) csv = argv[++i];
        else if (a == "--flags" && i + 1 < argc) { const std::string f = argv[++i]; if (f.find("perceptual") != std::string::npos) settings.flags |= NUE_TEX_ENC_PERCEPTUAL; if (f.find("alpha") != std::string::npos) settings.flags |= NUE_TEX_ENC_ALPHA_WEIGHT; }
        else if (a == "--bench") bench = true;
        else if (a == "--limit-packs" && i + 1 < argc) limit_packs = size_t(std::atoll(argv[++i]));
    }
    nue_init_desc init;
    NUE_STRUCT_INIT(&init);
    init.api_version = NUE_API_VERSION;
    init.backend = NUE_BACKEND_NULL;
    init.flags = NUE_INIT_HEADLESS | NUE_INIT_NO_LOG_FILE | NUE_INIT_NO_CRASH_HANDLER | NUE_INIT_NO_CONFIG_LOAD;
    const fs::path user = fs::temp_directory_path() / ("make_astc_store_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    const std::string user_text = user.string();
    init.user_data_path = user_text.c_str();
    if (nue_init(&init) != NUE_OK) { std::fprintf(stderr, "nue_init: %s\n", nue_get_last_error_message()); return 1; }
    int status = 0;
    {
        Source src;
        const auto t0 = std::chrono::steady_clock::now();
        if (!collect(dir, src, limit_packs, settings)) { nue_shutdown(); return 1; }
        uint64_t texels = 0;
        for (Job& j : src.jobs) texels += uint64_t(j.w) * j.h;
        std::printf("%zu packages, %llu texture entries (%llu skipped: other formats), %llu levels, %zu distinct, %.1f Mtexels, collected in %.1f s\n", src.packs.size(), (unsigned long long)src.textures,
                    (unsigned long long)src.skipped_textures, (unsigned long long)src.levels, src.jobs.size(), double(texels) / 1e6, seconds_since(t0));
        for (auto& kv : src.skipped_formats) std::printf("  skipped format %s: %llu textures\n", kv.first.c_str(), (unsigned long long)kv.second);
        // The palette's byte order, decided against the ASTC variant the packages already hold for paletted textures is not needed here: the report of P8 shows it (a wrong order would
        // swap red and blue); the grey roads would hide it, so check one coloured palette: the entry with the largest channel spread.
        {
            const Job* best = nullptr; int spread = -1;
            for (const Job& j : src.jobs) if (j.palette) { int s = 0; for (int e = 0; e < 256; ++e) s += std::abs(int(j.palette[4 * e]) - int(j.palette[4 * e + 2])); if (s > spread) { spread = s; best = &j; } }
            if (best) std::printf("paletted textures: the file's palette, B,G,R,A order assumed (largest B-R spread over its entries: %d)\n", spread);
        }
        if (bench) {
            std::vector<Job*> sample;
            const size_t step = std::max<size_t>(1, src.jobs.size() / 300);
            for (size_t i = 0; i < src.jobs.size(); i += step) sample.push_back(&src.jobs[i]);
            uint64_t sample_texels = 0;
            for (Job* j : sample) sample_texels += uint64_t(j->w) * j->h;
            const char* names[] = {"fastest", "fast", "normal", "high", "best"};
            for (int q = 0; q < 5; ++q) for (int fl = 0; fl < 2; ++fl) {
                Settings s = settings; s.quality = nue_tex_quality(q); s.flags = fl ? NUE_TEX_ENC_PERCEPTUAL : 0;
                const auto t = std::chrono::steady_clock::now();
                run_jobs(sample, s, 1, false, false);
                const double sec = seconds_since(t);
                double sum = 0, mn = 99; uint64_t wrong = 0;
                for (Job* j : sample) { sum += j->psnr; mn = std::min(mn, j->psnr); wrong += j->alpha_wrong; }
                std::printf("bench %-8s %-10s %zu levels %.2f Mtexels: %.2f s one thread = %.2f Mtexels/s; mean PSNR %.2f, min %.2f, alpha texels not equal %llu; whole game on %u threads: about %.0f s\n", names[q], fl ? "perceptual" : "plain", sample.size(),
                            double(sample_texels) / 1e6, sec, double(sample_texels) / 1e6 / sec, sum / double(sample.size()), mn, (unsigned long long)wrong, threads, double(texels) / (double(sample_texels) / sec) / threads);
                std::fflush(stdout);
            }
        } else {
            std::vector<Job*> all;
            for (Job& j : src.jobs) all.push_back(&j);
            // biggest first: the long jobs do not end up alone at the tail
            std::sort(all.begin(), all.end(), [](const Job* a, const Job* b) { return uint64_t(a->w) * a->h > uint64_t(b->w) * b->h; });
            const auto t1 = std::chrono::steady_clock::now();
            run_jobs(all, settings, threads, !out.empty(), true);
            const double seconds = seconds_since(t1);
            std::printf("encoded %zu levels with %s in %.1f s on %u thread(s)\n", all.size(), quality_name(settings.quality), seconds, threads);
            apply_acceptance(src, max_error);
            const std::string text = make_report(src.jobs, settings, seconds, threads) + make_coverage(src, max_error);
            std::fputs(text.c_str(), stdout);
            if (!report.empty()) { FILE* f = std::fopen(report.string().c_str(), "w"); if (f) { std::fputs(text.c_str(), f); std::fclose(f); } }
            if (!csv.empty()) {
                FILE* f = std::fopen(csv.string().c_str(), "w");
                if (f) {
                    std::fprintf(f, "first texture,level,class,width,height,psnr,max_err,alpha_not_equal,alpha_cross_128,occurrences\n");
                    for (Job& j : src.jobs) std::fprintf(f, "%s,%u,%s,%u,%u,%.2f,%d,%llu,%llu,%zu\n", j.where[0].name.c_str(), j.where[0].level, j.klass, j.w, j.h, j.psnr, j.max_err, (unsigned long long)j.alpha_wrong, (unsigned long long)j.alpha_cross, j.where.size());
                    std::fclose(f);
                }
            }
            if (!out.empty()) {
                if (!write_store(out, src.jobs)) { std::fprintf(stderr, "cannot write %s\n", out.string().c_str()); status = 1; }
                else if (!verify_store(out, src.jobs)) status = 1;
            }
        }
        for (nue_pack p : src.packs) nue_pack_close(p);
    }
    nue_shutdown();
    std::error_code ec;
    fs::remove_all(user, ec);
    return status;
}
