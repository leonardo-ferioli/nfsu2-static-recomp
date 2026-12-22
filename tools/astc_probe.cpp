// What the packages of the game say about their ASTC textures, and how good they look (a developer tool; reads game data, writes only what --out names).
//
//   astc_probe census <package dir> [--names FILE] [--limit N]
//       every package: the formats of the source and of the astc variant, the mip chains, whether the entry hashes are those of the raw bytes, the bytes of each variant,
//       and how many levels / chains are unique by content (what a combined index would hold)
//   astc_probe compare <package dir> --out DIR ITEM...        ITEM = "<package path relative to the folder, without .nuepack>::<texture name>"  (name case-insensitive)
//       decodes the texture's level 0 from its source variant (DXT) and from the astc variant of the package, and encodes it again as ASTC 4x4, 5x5, 6x6 and 8x8 at two
//       qualities; prints PSNR, SSIM and the largest channel error of each against the decoded DXT; writes DIR/sample<n>.png (DXT | the pack's variant | ASTC 4x4 | 6x6 | 8x8) of the busiest 128x128 area
//
// Not part of the game or of the tests.
#include "nue/assets.h"
#include "nue/nue.h"
#include "nue/texture.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <map>
#include <string>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace fs = std::filesystem;

namespace {
uint32_t crc32_of(const void* data, size_t size) {
    static uint32_t table[256];
    static bool ready = false;
    if (!ready) { for (uint32_t i = 0; i < 256; ++i) { uint32_t c = i; for (int k = 0; k < 8; ++k) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1; table[i] = c; } ready = true; }
    uint32_t c = 0xFFFFFFFFu;
    const uint8_t* p = static_cast<const uint8_t*>(data);
    for (size_t i = 0; i < size; ++i) c = table[(c ^ p[i]) & 255] ^ (c >> 8);
    return ~c;
}
uint64_t fnv64(const void* data, size_t size) {
    uint64_t h = 1469598103934665603ull;
    const uint8_t* p = static_cast<const uint8_t*>(data);
    for (size_t i = 0; i < size; ++i) { h ^= p[i]; h *= 1099511628211ull; }
    return h;
}
std::string lower(std::string s) { for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c))); return s; }
const char* fname(uint32_t f) { return nue_tex_format_name(nue_tex_format(f)); }

struct Data {   // the raw bytes of an entry
    const void* data = nullptr; size_t size = 0; nue_bool owned = 0;
    ~Data() { if (owned) nue_free(const_cast<void*>(data)); }
};
bool entry_data(nue_pack pack, uint32_t index, Data& d) { return nue_pack_entry_data(pack, index, &d.data, &d.size, &d.owned) >= 0 && d.data; }

nue_pack_entry_info info_of(nue_pack pack, uint32_t i) { nue_pack_entry_info e; std::memset(&e, 0, sizeof e); e.struct_size = sizeof e; nue_pack_entry_get(pack, i, &e); return e; }

// ---------------------------------------------------------------------------------------------------------------------------------- census
struct Totals {
    uint64_t packs = 0, packs_without_textures = 0, textures = 0, textures_with_astc = 0, textures_without_astc = 0;
    uint64_t source_bytes = 0, astc_bytes = 0, other_entries = 0;
    uint64_t hash_ok = 0, hash_bad = 0, size_matches_chain = 0, size_differs_chain = 0, astc_chain_equal = 0, astc_chain_differs = 0;
    uint64_t full_chain = 0, partial_chain = 0, single_level = 0;
    uint64_t punch_bc1 = 0, punch_bc1_astc_4x4 = 0, alpha_bc2_bc3 = 0;
    uint64_t levels = 0, unique_levels = 0, unique_level_astc_bytes = 0, level_astc_bytes = 0;
    uint64_t chains_unique = 0, astc_compressed = 0, astc_compressed_stored = 0, astc_compressed_raw = 0, source_compressed = 0, astc_stored = 0;
    std::map<std::string, uint64_t> pair_count, pair_src_bytes, pair_astc_bytes;
    std::map<uint32_t, uint64_t> level_count_hist;
};

int census(const fs::path& dir, const fs::path& names_out, size_t limit) {
    std::vector<fs::path> packs;
    for (auto& e : fs::recursive_directory_iterator(dir)) if (e.is_regular_file() && lower(e.path().extension().string()) == ".nuepack") packs.push_back(e.path());
    std::sort(packs.begin(), packs.end());
    if (limit && packs.size() > limit) packs.resize(limit);
    nue_assets_context ctx = nullptr;
    nue_assets_context_create(nullptr, &ctx);
    Totals t;
    FILE* names = names_out.empty() ? nullptr : std::fopen(names_out.string().c_str(), "w");
    struct LevelKey { uint32_t fmt, w, h; uint64_t hash, size; bool operator==(const LevelKey& o) const { return fmt == o.fmt && w == o.w && h == o.h && hash == o.hash && size == o.size; } };
    struct LevelHash { size_t operator()(const LevelKey& k) const { return size_t(k.hash ^ (uint64_t(k.fmt) << 56) ^ (uint64_t(k.w) << 20) ^ k.h); } };
    std::unordered_set<LevelKey, LevelHash> seen_levels;
    std::unordered_set<uint64_t> seen_chains;
    std::vector<std::string> bad_examples;
    const auto begin = std::chrono::steady_clock::now();
    for (const fs::path& p : packs) {
        nue_pack pack = nullptr;
        if (nue_pack_open_file(ctx, p.string().c_str(), NUE_PACK_OPEN_MAP, &pack) < 0) { std::fprintf(stderr, "cannot open %s: %s\n", p.string().c_str(), nue_get_last_error_message()); continue; }
        ++t.packs;
        const std::string rel = fs::relative(p, dir).generic_string();
        const uint32_t count = nue_pack_entry_count(pack);
        std::unordered_map<std::string, uint32_t> source, astc;
        uint64_t textures_here = 0;
        for (uint32_t i = 0; i < count; ++i) {
            nue_pack_entry_info e = info_of(pack, i);
            if (e.kind != NUE_ASSET_RES_TEXTURE) { ++t.other_entries; continue; }
            if (e.variant == NUE_PACK_VARIANT_SOURCE) source[lower(e.name)] = i;
            else if (e.variant == NUE_PACK_VARIANT_ASTC) astc[lower(e.name)] = i;
        }
        for (auto& kv : source) {
            nue_pack_entry_info s = info_of(pack, kv.second);
            ++t.textures; ++textures_here;
            t.source_bytes += s.raw_size;
            Data sd;
            if (!entry_data(pack, kv.second, sd)) continue;
            if (crc32_of(sd.data, sd.size) == s.crc32 && sd.size == s.raw_size) ++t.hash_ok; else { ++t.hash_bad; if (bad_examples.size() < 5) bad_examples.push_back(rel + "::" + s.name); }
            const uint64_t chain = nue_tex_chain_size(nue_tex_format(s.tex_format), s.width, s.height, 1, s.mip_levels, 1, 1);
            if (chain == s.raw_size) ++t.size_matches_chain; else ++t.size_differs_chain;
            const uint32_t full = nue_tex_mip_count(s.width, s.height, 1);
            if (s.mip_levels <= 1) ++t.single_level; else if (s.mip_levels >= full) ++t.full_chain; else ++t.partial_chain;
            ++t.level_count_hist[s.mip_levels];
            if (seen_chains.insert((uint64_t(s.crc32) << 32) ^ s.raw_size ^ (uint64_t(s.tex_format) << 56)).second) ++t.chains_unique;
            // the levels of the chain, one by one
            const uint8_t* base = static_cast<const uint8_t*>(sd.data);
            uint64_t off = 0;
            std::vector<uint64_t> level_bytes;
            for (uint32_t l = 0; l < s.mip_levels; ++l) {
                const uint32_t lw = nue_tex_mip_extent(s.width, l), lh = nue_tex_mip_extent(s.height, l);
                const uint64_t sz = nue_tex_level_size(nue_tex_format(s.tex_format), lw, lh, 1);
                if (off + sz > sd.size) break;
                ++t.levels;
                LevelKey k{s.tex_format, lw, lh, fnv64(base + off, size_t(sz)), sz};
                if (seen_levels.insert(k).second) ++t.unique_levels;
                level_bytes.push_back(sz);
                off += sz;
            }
            // BC1 with 1 bit alpha
            const bool bc1 = s.tex_format == NUE_TEX_BC1_UNORM || s.tex_format == NUE_TEX_BC1_SRGB;
            bool punch = false;
            if (bc1) {
                nue_tex_scan_result sr; std::memset(&sr, 0, sizeof sr); sr.struct_size = sizeof sr;
                if (nue_tex_scan_level(nue_tex_format(s.tex_format), s.width, s.height, sd.data, size_t(nue_tex_level_size(nue_tex_format(s.tex_format), s.width, s.height, 1)), &sr) >= 0 && sr.uses_punchthrough) punch = true;
                if (punch) ++t.punch_bc1;
            }
            if (s.tex_format == NUE_TEX_BC2_UNORM || s.tex_format == NUE_TEX_BC3_UNORM) ++t.alpha_bc2_bc3;
            auto it = astc.find(kv.first);
            if (it == astc.end()) { ++t.textures_without_astc; if (names) std::fprintf(names, "%s\t%s\t%s\t%ux%u\t%u\t-\n", rel.c_str(), s.name, fname(s.tex_format), s.width, s.height, s.mip_levels); continue; }
            nue_pack_entry_info a = info_of(pack, it->second);
            ++t.textures_with_astc;
            t.astc_bytes += a.raw_size;
            t.astc_stored += a.stored_size;
            if (a.codec) { ++t.astc_compressed; t.astc_compressed_stored += a.stored_size; t.astc_compressed_raw += a.raw_size; }
            if (s.codec) ++t.source_compressed;
            if (a.mip_levels == s.mip_levels) ++t.astc_chain_equal; else ++t.astc_chain_differs;
            const std::string pair = std::string(fname(s.tex_format)) + " -> " + fname(a.tex_format);
            ++t.pair_count[pair]; t.pair_src_bytes[pair] += s.raw_size; t.pair_astc_bytes[pair] += a.raw_size;
            if (punch && a.tex_format == NUE_TEX_ASTC_4x4_UNORM) ++t.punch_bc1_astc_4x4;
            // the astc levels: sizes per level, and unique ones
            uint64_t aoff = 0;
            Data ad;
            const bool have_astc_data = entry_data(pack, it->second, ad);
            for (uint32_t l = 0; l < a.mip_levels && have_astc_data; ++l) {
                const uint32_t lw = nue_tex_mip_extent(a.width, l), lh = nue_tex_mip_extent(a.height, l);
                const uint64_t sz = nue_tex_level_size(nue_tex_format(a.tex_format), lw, lh, 1);
                t.level_astc_bytes += sz;
                aoff += sz;
            }
            (void)aoff;
            if (names) std::fprintf(names, "%s\t%s\t%s\t%ux%u\t%u\t%s\t%u\n", rel.c_str(), s.name, fname(s.tex_format), s.width, s.height, s.mip_levels, fname(a.tex_format), a.mip_levels);
        }
        if (!textures_here) ++t.packs_without_textures;
        nue_pack_close(pack);
    }
    if (names) std::fclose(names);
    nue_assets_context_destroy(ctx);
    std::printf("packages read: %llu (%llu without any texture entry), %.1f s\n", (unsigned long long)t.packs, (unsigned long long)t.packs_without_textures,
                std::chrono::duration<double>(std::chrono::steady_clock::now() - begin).count());
    std::printf("texture entries (source variant): %llu; with an astc sibling: %llu; without: %llu\n", (unsigned long long)t.textures, (unsigned long long)t.textures_with_astc, (unsigned long long)t.textures_without_astc);
    std::printf("bytes: source %.1f MiB, astc %.1f MiB (non texture entries: %llu)\n", t.source_bytes / 1048576.0, t.astc_bytes / 1048576.0, (unsigned long long)t.other_entries);
    std::printf("astc entries stored compressed (jdlz, so a read has to decode them): %llu (%.1f MiB stored -> %.1f MiB raw); source entries stored compressed: %llu; astc bytes in the packs %.1f MiB\n", (unsigned long long)t.astc_compressed, t.astc_compressed_stored / 1048576.0, t.astc_compressed_raw / 1048576.0, (unsigned long long)t.source_compressed, t.astc_stored / 1048576.0);
    std::printf("entry hashes: crc32 of the raw bytes equals the entry's: %llu ok, %llu bad", (unsigned long long)t.hash_ok, (unsigned long long)t.hash_bad);
    for (auto& s : bad_examples) std::printf("  [%s]", s.c_str());
    std::printf("\nsource raw size == chain size (all levels back to back, tight rows): %llu, differs: %llu\n", (unsigned long long)t.size_matches_chain, (unsigned long long)t.size_differs_chain);
    std::printf("mip chains of the source: full %llu, partial %llu, single level %llu; astc variant with the same level count: %llu, different: %llu\n", (unsigned long long)t.full_chain, (unsigned long long)t.partial_chain,
                (unsigned long long)t.single_level, (unsigned long long)t.astc_chain_equal, (unsigned long long)t.astc_chain_differs);
    std::printf("level counts:"); for (auto& kv : t.level_count_hist) std::printf(" %u:%llu", kv.first, (unsigned long long)kv.second); std::printf("\n");
    std::printf("source format -> astc format:\n");
    for (auto& kv : t.pair_count) std::printf("  %-34s %7llu textures, source %9.1f MiB, astc %9.1f MiB\n", kv.first.c_str(), (unsigned long long)kv.second, t.pair_src_bytes[kv.first] / 1048576.0, t.pair_astc_bytes[kv.first] / 1048576.0);
    std::printf("BC1 with 1 bit alpha (3 colour blocks) level 0: %llu textures, of them astc 4x4 unorm: %llu; BC2/BC3 with an alpha channel: %llu\n", (unsigned long long)t.punch_bc1, (unsigned long long)t.punch_bc1_astc_4x4, (unsigned long long)t.alpha_bc2_bc3);
    std::printf("chains: %llu textures, %llu unique by (crc32, size, format); levels: %llu, unique by content (format, size, bytes): %llu\n", (unsigned long long)t.textures, (unsigned long long)t.chains_unique, (unsigned long long)t.levels, (unsigned long long)t.unique_levels);
    return 0;
}

// ---------------------------------------------------------------------------------------------------------------------------------- compare
struct Rgba { uint32_t w = 0, h = 0; std::vector<uint8_t> px; };
bool decode_level0(nue_tex_format f, uint32_t w, uint32_t h, const void* src, size_t src_size, Rgba& out) {
    out.w = w; out.h = h; out.px.assign(size_t(w) * h * 4, 0);
    return nue_tex_decode_level(f, w, h, src, src_size, NUE_TEX_RGBA8_UNORM, out.px.data(), out.px.size(), nullptr) >= 0;
}
struct Metric { double psnr = 0, psnr_rgb = 0, psnr_alpha = 0, ssim = 0, max_err = 0; };
Metric measure(const Rgba& ref, const Rgba& test) {
    Metric m;
    nue_tex_metrics q; std::memset(&q, 0, sizeof q); q.struct_size = sizeof q;
    if (nue_tex_compare_level(NUE_TEX_RGBA8_UNORM, ref.px.data(), NUE_TEX_RGBA8_UNORM, test.px.data(), ref.w, ref.h, 0, &q) >= 0) { m.psnr = q.psnr_db; m.psnr_rgb = q.psnr_rgb_db; m.psnr_alpha = q.psnr_alpha_db; m.ssim = q.ssim; m.max_err = q.max_abs_error; }
    return m;
}
bool encode_decode(const Rgba& ref, nue_tex_format astc, nue_tex_quality quality, Rgba& out, uint64_t& bytes, double& seconds) {
    nue_tex_encode_params ep; nue_tex_encode_params_default(&ep);
    ep.quality = quality;
    ep.flags = NUE_TEX_ENC_PERCEPTUAL;
    bytes = nue_tex_level_size(astc, ref.w, ref.h, 1);
    std::vector<uint8_t> blocks; blocks.resize(size_t(bytes));
    const auto t0 = std::chrono::steady_clock::now();
    if (nue_tex_encode_level(astc, ref.w, ref.h, NUE_TEX_RGBA8_UNORM, ref.px.data(), size_t(ref.w) * 4, blocks.data(), blocks.size(), &ep) < 0) return false;
    seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    return decode_level0(astc, ref.w, ref.h, blocks.data(), blocks.size(), out);
}
// The busiest 128x128 window (sum of absolute horizontal and vertical luma steps) on a 32 pixel grid.
void busiest(const Rgba& img, uint32_t crop, uint32_t& bx, uint32_t& by) {
    bx = by = 0;
    if (img.w <= crop && img.h <= crop) return;
    auto luma = [&](uint32_t x, uint32_t y) { const uint8_t* p = &img.px[(size_t(y) * img.w + x) * 4]; return int(p[0]) * 3 + int(p[1]) * 6 + int(p[2]); };
    uint64_t best = 0;
    for (uint32_t y = 0; y + crop <= img.h; y += 32)
        for (uint32_t x = 0; x + crop <= img.w; x += 32) {
            uint64_t e = 0;
            for (uint32_t j = 0; j < crop; j += 2) for (uint32_t i = 0; i < crop; i += 2) { e += uint64_t(std::abs(luma(x + i, y + j) - luma(x + i + 1, y + j))) + uint64_t(std::abs(luma(x + i, y + j) - luma(x + i, y + j + 1))); }
            if (e > best) { best = e; bx = x; by = y; }
        }
}
bool save_panels(const std::vector<const Rgba*>& panels, uint32_t crop, uint32_t scale, const fs::path& path) {
    const uint32_t cw = std::min(crop, panels[0]->w), ch = std::min(crop, panels[0]->h);
    uint32_t bx, by; busiest(*panels[0], crop, bx, by);
    const uint32_t pw = cw * scale, ph = ch * scale, gap = 4;
    nue_tex_image_desc d; std::memset(&d, 0, sizeof d); d.struct_size = sizeof d; d.format = NUE_TEX_RGBA8_UNORM;
    d.width = uint32_t(panels.size()) * pw + (uint32_t(panels.size()) - 1) * gap; d.height = ph; d.mip_levels = 1;
    nue_tex_image img = nullptr;
    if (nue_tex_image_create(&d, &img) < 0) return false;
    nue_tex_level_view v; std::memset(&v, 0, sizeof v); v.struct_size = sizeof v;
    nue_tex_image_get_level(img, 0, 0, 0, &v);
    uint8_t* dst = static_cast<uint8_t*>(v.data);
    for (uint32_t y = 0; y < d.height; ++y) for (uint32_t x = 0; x < d.width; ++x) { uint8_t* o = dst + size_t(y) * v.row_pitch + size_t(x) * 4; o[0] = o[1] = o[2] = 40; o[3] = 255; }
    for (size_t k = 0; k < panels.size(); ++k) {
        const Rgba& src = *panels[k];
        for (uint32_t y = 0; y < ph; ++y) for (uint32_t x = 0; x < pw; ++x) {
            const uint8_t* s = &src.px[(size_t(by + y / scale) * src.w + (bx + x / scale)) * 4];
            uint8_t* o = dst + size_t(y) * v.row_pitch + size_t(uint32_t(k) * (pw + gap) + x) * 4;
            // a texture with alpha is shown over a checkerboard, so a lost alpha is visible
            const uint32_t a = s[3];
            const uint32_t chk = (((x / 8) + (y / 8)) & 1) ? 200 : 120;
            for (int c = 0; c < 3; ++c) o[c] = uint8_t((s[c] * a + chk * (255 - a)) / 255);
            o[3] = 255;
        }
    }
    const bool ok = nue_tex_image_save_file(img, path.string().c_str(), NUE_TEX_FILE_PNG, 0) >= 0;
    nue_tex_image_destroy(img);
    return ok;
}

int compare(const fs::path& dir, const fs::path& out_dir, const std::vector<std::string>& items) {
    fs::create_directories(out_dir);
    nue_assets_context ctx = nullptr;
    nue_assets_context_create(nullptr, &ctx);
    int n = 0;
    struct Row { const char* label; nue_tex_format fmt; nue_tex_quality q; };
    const Row rows[] = {
        {"4x4 fast", NUE_TEX_ASTC_4x4_UNORM, NUE_TEX_QUALITY_FAST}, {"4x4 high", NUE_TEX_ASTC_4x4_UNORM, NUE_TEX_QUALITY_HIGH},
        {"5x5 fast", nue_tex_format(162), NUE_TEX_QUALITY_FAST}, {"6x6 fast", nue_tex_format(164), NUE_TEX_QUALITY_FAST},
        {"6x6 high", nue_tex_format(164), NUE_TEX_QUALITY_HIGH}, {"8x8 fast", nue_tex_format(167), NUE_TEX_QUALITY_FAST}, {"8x8 high", nue_tex_format(167), NUE_TEX_QUALITY_HIGH}};
    for (const std::string& item : items) {
        ++n;
        const size_t sep = item.find("::");
        if (sep == std::string::npos) { std::fprintf(stderr, "bad item %s\n", item.c_str()); continue; }
        const std::string pack_rel = item.substr(0, sep), name = lower(item.substr(sep + 2));
        nue_pack pack = nullptr;
        const fs::path pp = dir / (pack_rel + ".nuepack");
        if (nue_pack_open_file(ctx, pp.string().c_str(), NUE_PACK_OPEN_MAP, &pack) < 0) { std::fprintf(stderr, "cannot open %s\n", pp.string().c_str()); continue; }
        uint32_t src_i = NUE_ASSET_NO_NODE, astc_i = NUE_ASSET_NO_NODE;
        for (uint32_t i = 0, c = nue_pack_entry_count(pack); i < c; ++i) {
            nue_pack_entry_info e = info_of(pack, i);
            if (e.kind != NUE_ASSET_RES_TEXTURE || lower(e.name) != name) continue;
            if (e.variant == NUE_PACK_VARIANT_SOURCE) src_i = i; else if (e.variant == NUE_PACK_VARIANT_ASTC) astc_i = i;
        }
        if (src_i == NUE_ASSET_NO_NODE || astc_i == NUE_ASSET_NO_NODE) { std::fprintf(stderr, "%s: no source/astc pair\n", item.c_str()); nue_pack_close(pack); continue; }
        nue_pack_entry_info s = info_of(pack, src_i), a = info_of(pack, astc_i);
        Data sd, ad;
        if (!entry_data(pack, src_i, sd) || !entry_data(pack, astc_i, ad)) { nue_pack_close(pack); continue; }
        Rgba ref, packed;
        if (s.flags & NUE_PACK_ENTRY_PALETTED) {   // indices (the whole chain) followed by a 256 entry palette (B, G, R, A); the game's P8 textures
            const uint8_t* idx = static_cast<const uint8_t*>(sd.data);
            const uint8_t* pal = idx + sd.size - 1024;
            ref.w = s.width; ref.h = s.height; ref.px.assign(size_t(s.width) * s.height * 4, 0);
            for (size_t i = 0; i < size_t(s.width) * s.height; ++i) { const uint8_t* e = pal + 4 * size_t(idx[i]); ref.px[4 * i] = e[2]; ref.px[4 * i + 1] = e[1]; ref.px[4 * i + 2] = e[0]; ref.px[4 * i + 3] = e[3]; }
        } else decode_level0(nue_tex_format(s.tex_format), s.width, s.height, sd.data, sd.size, ref);
        decode_level0(nue_tex_format(a.tex_format), a.width, a.height, ad.data, ad.size, packed);
        std::printf("\n#%d %s :: %s   %s %ux%u, %u levels -> %s (%u levels)\n", n, pack_rel.c_str(), s.name, fname(s.tex_format), s.width, s.height, s.mip_levels, fname(a.tex_format), a.mip_levels);
        std::printf("  %-28s %7s %7s %7s %6s %7s %s\n", "level 0 against decoded DXT", "PSNR", "rgb", "alpha", "SSIM", "maxErr", "bits/px");
        const Metric pm = measure(ref, packed);
        std::printf("  %-28s %7.2f %7.2f %7.2f %6.4f %7.0f %.2f\n", (std::string("pack: ") + fname(a.tex_format)).c_str(), pm.psnr, pm.psnr_rgb, pm.psnr_alpha, pm.ssim, pm.max_err, 8.0 * nue_tex_level_size(nue_tex_format(a.tex_format), s.width, s.height, 1) / (double(s.width) * s.height));
        std::vector<Rgba> decoded(sizeof rows / sizeof rows[0]);
        for (size_t r = 0; r < sizeof rows / sizeof rows[0]; ++r) {
            uint64_t bytes = 0; double secs = 0;
            if (!encode_decode(ref, rows[r].fmt, rows[r].q, decoded[r], bytes, secs)) { std::printf("  %-28s failed\n", rows[r].label); continue; }
            const Metric m = measure(ref, decoded[r]);
            std::printf("  %-28s %7.2f %7.2f %7.2f %6.4f %7.0f %.2f   (encode %.2f s)\n", rows[r].label, m.psnr, m.psnr_rgb, m.psnr_alpha, m.ssim, m.max_err, 8.0 * double(bytes) / (double(s.width) * s.height), secs);
        }
        const fs::path png = out_dir / ("sample" + std::to_string(n) + ".png");
        // DXT | what the pack holds | ASTC 4x4 fast | 6x6 fast | 8x8 fast
        std::vector<const Rgba*> panels{&ref, &packed, &decoded[0], &decoded[3], &decoded[5]};
        if (save_panels(panels, 128, 3, png)) std::printf("  crop (DXT | the pack's variant | ASTC 4x4 | 6x6 | 8x8): %s\n", png.string().c_str());
        nue_pack_close(pack);
    }
    nue_assets_context_destroy(ctx);
    return 0;
}

// ---------------------------------------------------------------------------------------------------------------------------------- index
// One record per distinct level of DXT/BGRA8/P8 data (format, size, crc32, 32 bit check): where its GPU data (the astc variant's level) lies in its package.
#pragma pack(push, 1)
struct IndexRecord {
    uint32_t crc;            // crc32 of the level's bytes in the game's format
    uint32_t check;          // fnv-1a (folded to 32 bits) of the same bytes
    uint32_t src_size;       // bytes of the level in the game's format
    uint16_t width, height;  // of the level
    uint8_t src_format;      // nue_tex_format of the game's level
    uint8_t level;           // mip level it came from (first texture that had it)
    uint8_t gpu_format;      // nue_tex_format of the GPU data
    uint8_t flags;           // 1 = palettised (key is the indices; the GPU data was made with the palette of the file)
    uint32_t pack;           // index in the package table
    uint32_t gpu_size;       // bytes of the GPU level
    uint64_t gpu_offset;     // offset of the GPU level inside the package file
    uint32_t palette_crc;    // crc32 of the 1024 byte palette (palettised), else 0
    uint32_t reserved;
};
#pragma pack(pop)
static_assert(sizeof(IndexRecord) == 44, "record size");

int build_index(const fs::path& dir, const fs::path& out_file) {
    std::vector<fs::path> packs;
    for (auto& e : fs::recursive_directory_iterator(dir)) if (e.is_regular_file() && lower(e.path().extension().string()) == ".nuepack") packs.push_back(e.path());
    std::sort(packs.begin(), packs.end());
    nue_assets_context ctx = nullptr;
    nue_assets_context_create(nullptr, &ctx);
    struct Key { uint32_t crc, check, size; uint16_t w, h; uint8_t fmt, pal; bool operator<(const Key& o) const { return std::tie(crc, check, size, w, h, fmt, pal) < std::tie(o.crc, o.check, o.size, o.w, o.h, o.fmt, o.pal); } };
    std::map<Key, IndexRecord> records;
    std::vector<std::string> pack_names;
    uint64_t uniform44 = 0, unique_source = 0, unique_rgba8 = 0, seen = 0, conflicts_format = 0, conflicts_bytes = 0, gpu_level_bytes_unique = 0, gpu_level_bytes_all = 0, odd_astc_size = 0;
    std::map<uint32_t, uint64_t> gpu_format_unique;
    for (const fs::path& p : packs) {
        nue_pack pack = nullptr;
        if (nue_pack_open_file(ctx, p.string().c_str(), NUE_PACK_OPEN_MAP, &pack) < 0) continue;
        std::unordered_map<std::string, uint32_t> source, astc;
        for (uint32_t i = 0, c = nue_pack_entry_count(pack); i < c; ++i) {
            nue_pack_entry_info e = info_of(pack, i);
            if (e.kind != NUE_ASSET_RES_TEXTURE) continue;
            if (e.variant == NUE_PACK_VARIANT_SOURCE) source[lower(e.name)] = i; else if (e.variant == NUE_PACK_VARIANT_ASTC) astc[lower(e.name)] = i;
        }
        const uint32_t pack_id = uint32_t(pack_names.size());
        pack_names.push_back(fs::relative(p, dir).generic_string());
        bool used = false;
        for (auto& kv : source) {
            auto it = astc.find(kv.first);
            if (it == astc.end()) continue;
            nue_pack_entry_info s = info_of(pack, kv.second), a = info_of(pack, it->second);
            Data sd, ad;
            if (!entry_data(pack, kv.second, sd) || !entry_data(pack, it->second, ad) || s.codec || a.codec) continue;
            const bool paletted = (s.flags & NUE_PACK_ENTRY_PALETTED) != 0;
            const uint32_t pal_crc = paletted ? crc32_of(static_cast<const uint8_t*>(sd.data) + sd.size - 1024, 1024) : 0;
            uint64_t soff = 0, aoff = 0;
            for (uint32_t l = 0; l < s.mip_levels; ++l) {
                const uint32_t lw = nue_tex_mip_extent(s.width, l), lh = nue_tex_mip_extent(s.height, l);
                const uint64_t ssz = nue_tex_level_size(nue_tex_format(s.tex_format), lw, lh, 1), asz = nue_tex_level_size(nue_tex_format(a.tex_format), lw, lh, 1);
                if (soff + ssz > sd.size || aoff + asz > ad.size) { ++odd_astc_size; break; }
                const uint8_t* lb = static_cast<const uint8_t*>(sd.data) + soff;
                Key k{crc32_of(lb, size_t(ssz)), uint32_t(fnv64(lb, size_t(ssz)) ^ (fnv64(lb, size_t(ssz)) >> 32)), uint32_t(ssz), uint16_t(lw), uint16_t(lh), uint8_t(s.tex_format), uint8_t(paletted ? 1 : 0)};
                ++seen; gpu_level_bytes_all += asz;
                const uint8_t* gb = static_cast<const uint8_t*>(ad.data) + aoff;
                auto f = records.find(k);
                if (f == records.end()) {
                    IndexRecord r{};
                    r.crc = k.crc; r.check = k.check; r.src_size = k.size; r.width = k.w; r.height = k.h; r.src_format = k.fmt; r.level = uint8_t(l); r.gpu_format = uint8_t(a.tex_format); r.flags = k.pal;
                    r.pack = pack_id; r.gpu_size = uint32_t(asz); r.gpu_offset = a.offset + aoff; r.palette_crc = pal_crc;
                    records.emplace(k, r);
                    gpu_level_bytes_unique += asz; ++gpu_format_unique[a.tex_format];
                    uniform44 += nue_tex_level_size(NUE_TEX_ASTC_4x4_UNORM, lw, lh, 1); unique_source += ssz; unique_rgba8 += uint64_t(lw) * lh * 4;
                    used = true;
                } else {
                    if (f->second.gpu_format != a.tex_format) ++conflicts_format;
                    else if (f->second.gpu_size != asz) ++conflicts_bytes;
                    else {   // same format and size: are the bytes the same? (read them back from the package that holds the first one)
                        // (the first holder may be a package already closed: compare through the checksum kept in palette_crc only for the paletted case; otherwise compare the bytes of this pack's own copy later)
                        (void)gb;
                    }
                }
                soff += ssz; aoff += asz;
            }
        }
        (void)used;
        nue_pack_close(pack);
    }
    nue_assets_context_destroy(ctx);
    // write: "ASTCIDX1", u32 pack count, u32 record count, pack table (u16 length + bytes), records sorted by key
    FILE* f = std::fopen(out_file.string().c_str(), "wb");
    if (!f) return 1;
    const uint32_t np = uint32_t(pack_names.size()), nr = uint32_t(records.size());
    std::fwrite("ASTCIDX1", 1, 8, f); std::fwrite(&np, 4, 1, f); std::fwrite(&nr, 4, 1, f);
    for (auto& n : pack_names) { const uint16_t l = uint16_t(n.size()); std::fwrite(&l, 2, 1, f); std::fwrite(n.data(), 1, n.size(), f); }
    for (auto& kv : records) std::fwrite(&kv.second, sizeof(IndexRecord), 1, f);
    std::fclose(f);
    std::error_code ec;
    std::printf("index: %zu packages with textures, %llu levels seen, %zu distinct levels; file %.1f KiB (%zu bytes per record)\n", pack_names.size(), (unsigned long long)seen, records.size(), double(fs::file_size(out_file, ec)) / 1024.0, sizeof(IndexRecord));
    std::printf("same key, other gpu format: %llu; other gpu size: %llu; levels cut short (odd sizes): %llu\n", (unsigned long long)conflicts_format, (unsigned long long)conflicts_bytes, (unsigned long long)odd_astc_size);
    std::printf("gpu bytes of the distinct levels: %.1f MiB (all levels counted once per texture: %.1f MiB)\n", gpu_level_bytes_unique / 1048576.0, gpu_level_bytes_all / 1048576.0);
    std::printf("distinct levels, bytes: game format %.1f MiB, variant in the packages %.1f MiB, all of them ASTC 4x4 %.1f MiB, RGBA8 (what the phone uploads today) %.1f MiB\n", unique_source / 1048576.0, gpu_level_bytes_unique / 1048576.0, uniform44 / 1048576.0, unique_rgba8 / 1048576.0);
    for (auto& kv : gpu_format_unique) std::printf("  distinct levels with gpu format %s: %llu\n", fname(kv.first), (unsigned long long)kv.second);
    return 0;
}
}  // namespace

int main(int argc, char** argv) {
    if (argc < 3) { std::fprintf(stderr, "astc_probe census <package dir> [--names FILE] [--limit N]\nastc_probe compare <package dir> --out DIR ITEM...\n"); return 2; }
    nue_init_desc init;
    NUE_STRUCT_INIT(&init);
    init.api_version = NUE_API_VERSION;
    init.backend = NUE_BACKEND_NULL;
    init.flags = NUE_INIT_HEADLESS | NUE_INIT_NO_LOG_FILE | NUE_INIT_NO_CRASH_HANDLER | NUE_INIT_NO_CONFIG_LOAD;
    const fs::path user = fs::temp_directory_path() / ("astc_probe_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    const std::string user_text = user.string();
    init.user_data_path = user_text.c_str();
    if (nue_init(&init) != NUE_OK) { std::fprintf(stderr, "nue_init: %s\n", nue_get_last_error_message()); return 1; }
    const std::string mode = argv[1];
    const fs::path dir = argv[2];
    fs::path names_out, out_dir;
    size_t limit = 0;
    std::vector<std::string> items;
    for (int i = 3; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--names" && i + 1 < argc) names_out = argv[++i];
        else if (a == "--limit" && i + 1 < argc) limit = size_t(std::atoll(argv[++i]));
        else if (a == "--out" && i + 1 < argc) out_dir = argv[++i];
        else items.push_back(a);
    }
    int status = 2;
    if (mode == "census") status = census(dir, names_out, limit);
    else if (mode == "compare") status = compare(dir, out_dir, items);
    else if (mode == "index") status = build_index(dir, out_dir);
    nue_shutdown();
    std::error_code ec;
    fs::remove_all(user, ec);
    return status;
}
