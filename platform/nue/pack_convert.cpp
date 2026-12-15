#include "platform/nue/pack_convert.hpp"
#include "platform/storage_path.hpp"
#include "nue/assets.h"
#include "nue/nue.h"
#include "nue/storage.h"
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <sstream>
#include <thread>

namespace nfsu2::platform::nue_backend {
namespace fs = std::filesystem;
namespace {

constexpr const char* kStateFile = "convert_state.txt";
constexpr const char* kSuffix = ".nuepack";

std::string u8(const fs::path& p) { const auto t = p.generic_u8string(); return std::string(t.begin(), t.end()); }
fs::path from_u8(const std::string& s) { return fs::path(std::u8string(s.begin(), s.end())); }
std::string lower(std::string s) { for (auto& c : s) c = char(std::tolower(static_cast<unsigned char>(c))); return s; }

struct Record { std::string status; uint64_t size = 0; int64_t mtime = 0; uint32_t variants = 0; };

int64_t mtime_of(const fs::path& p) {
    std::error_code ec;
    const auto t = fs::last_write_time(p, ec);
    return ec ? 0 : int64_t(t.time_since_epoch().count());
}

std::map<std::string, Record> load_state(const fs::path& file) {
    std::map<std::string, Record> out;
    std::ifstream in(file, std::ios::binary);
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        std::istringstream ls(line);
        std::string status, size, mtime, variants, rel;
        if (!std::getline(ls, status, '\t') || !std::getline(ls, size, '\t') || !std::getline(ls, mtime, '\t') || !std::getline(ls, variants, '\t') || !std::getline(ls, rel)) continue;   // a line cut short by a crash
        try { out[lower(rel)] = {status, std::stoull(size), std::stoll(mtime), uint32_t(std::stoul(variants))}; } catch (...) {}
    }
    return out;
}

struct Expected { std::string sha256; uint64_t size = 0; std::string name; };
std::map<std::string, Expected> parse_manifest(const std::string& text) {
    std::map<std::string, Expected> out;
    std::istringstream in(text);
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line[0] == '#') continue;
        std::istringstream ls(line);
        std::string sha, size, rel;
        if (!(ls >> sha >> size)) continue;
        std::getline(ls, rel);
        const size_t start = rel.find_first_not_of(' ');
        if (start == std::string::npos) continue;
        try { const std::string name = rel.substr(start); out[lower(name)] = {lower(sha), std::stoull(size), name}; } catch (...) {}
    }
    return out;
}

std::string hex(const uint8_t (&d)[32]) { static const char* h = "0123456789abcdef"; std::string s; for (uint8_t b : d) { s += h[b >> 4]; s += h[b & 15]; } return s; }

bool matches(const Record& r, const fs::path& source, uint32_t variants) {
    std::error_code ec;
    return r.size == fs::file_size(source, ec) && !ec && r.mtime == mtime_of(source) && r.variants == variants;
}

}  // namespace

std::vector<std::string> list_sources(const std::string& source_folder, bool include_vinyls) {
    std::vector<std::string> out;
    const fs::path root = from_u8(source_folder);
    std::error_code ec;
    for (auto it = fs::recursive_directory_iterator(root, fs::directory_options::skip_permission_denied, ec); !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
        if (!it->is_regular_file(ec)) continue;
        const fs::path rel = fs::relative(it->path(), root, ec);
        if (ec) { ec.clear(); continue; }
        const std::string text = u8(rel);
        const std::string ext = lower(u8(rel.extension()));
        if (ext != ".bun" && ext != ".lzc" && ext != ".bin") continue;
        if (lower(text).rfind("userfiles/", 0) == 0) continue;
        if (!include_vinyls && lower(u8(rel.filename())) == "vinyls.bin") continue;
        out.push_back(text);
    }
    std::sort(out.begin(), out.end());
    return out;
}

namespace {
std::vector<std::string> selected(const ConvertOptions& o) {
    std::vector<std::string> files = list_sources(o.source_folder, o.include_vinyls);
    if (!o.only.empty()) files.erase(std::remove_if(files.begin(), files.end(), [&](const std::string& f) { return lower(f).find(lower(o.only)) == std::string::npos; }), files.end());
    return files;
}
}  // namespace

uint32_t files_to_convert(const ConvertOptions& o) {
    const fs::path packs = from_u8(o.packs_folder), source = from_u8(o.source_folder);
    const auto state = load_state(packs / kStateFile);
    uint32_t n = 0;
    for (const std::string& rel : selected(o)) {
        const auto it = state.find(lower(rel));
        std::error_code ec;
        if (it != state.end() && matches(it->second, source / from_u8(rel), o.variants) &&
            (it->second.status == "skip" || (it->second.status == "ok" && fs::exists(packs / from_u8(rel + kSuffix), ec)))) continue;
        ++n;
    }
    return n;
}

ConvertResult convert_game(const ConvertOptions& o) {
    ConvertResult result;
    ConvertProgress& pr = result.progress;
    const fs::path source = from_u8(o.source_folder), packs = from_u8(o.packs_folder);
    std::error_code ec;
    fs::create_directories(packs, ec);
    if (ec || !fs::is_directory(packs, ec)) { result.problems.push_back("cannot make the package folder " + o.packs_folder); pr.files_failed = 1; pr.files_total = 1; return result; }
    const auto expected = parse_manifest(o.manifest_text);
    const auto state = load_state(packs / kStateFile);
    std::vector<std::string> files = selected(o);
    // what the manifest expects and the folder does not have
    std::vector<std::string> missing;
    {
        std::vector<std::string> have;
        for (const auto& f : files) have.push_back(lower(f));
        std::sort(have.begin(), have.end());
        for (const auto& [key, e] : expected) {
            if (!o.only.empty()) break;
            if (key.rfind("userfiles/", 0) == 0) continue;
            if (!std::binary_search(have.begin(), have.end(), key)) missing.push_back(e.name);
        }
    }
    pr.files_total = uint32_t(files.size() + missing.size());
    for (const auto& rel : files) { std::error_code e2; pr.bytes_total += fs::file_size(source / from_u8(rel), e2); }
    for (const auto& rel : missing) { result.problems.push_back("missing from the source folder: " + rel); ++pr.files_failed; }
    // biggest first: the long jobs start early and the small ones fill the gaps
    std::vector<std::pair<uint64_t, std::string>> order;
    for (const auto& rel : files) { std::error_code e2; order.emplace_back(fs::file_size(source / from_u8(rel), e2), rel); }
    std::sort(order.begin(), order.end(), [](const auto& a, const auto& b) { return a.first != b.first ? a.first > b.first : a.second < b.second; });

    nue_assets_context ctx = nullptr;
    nue_assets_context_desc cd;
    NUE_STRUCT_INIT(&cd);
    cd.flags = NUE_ASSETS_CTX_NO_BUDGET;
    if (nue_assets_context_create(&cd, &ctx) < 0) { result.problems.push_back(std::string("nue_assets_context_create: ") + nue_get_last_error_message()); pr.files_failed = pr.files_total; return result; }

    std::mutex m;
    std::ofstream state_out(packs / kStateFile, std::ios::binary | std::ios::app);
    std::atomic<size_t> next{0};
    std::atomic<bool> stop{false};
    auto report = [&](const std::string& current) {   // m held
        if (!current.empty()) pr.current = current;
        if (o.progress && !o.progress(pr)) { stop = true; result.cancelled = true; }
    };
    auto finish = [&](const std::string& rel, uint64_t size, const char* status, const fs::path& src) {   // m held
        state_out << status << '\t' << size << '\t' << mtime_of(src) << '\t' << o.variants << '\t' << rel << '\n';
        state_out.flush();
    };
    auto work = [&] {
        for (;;) {
            const size_t i = next.fetch_add(1);
            if (i >= order.size() || stop) return;
            const std::string& rel = order[i].second;
            const uint64_t size = order[i].first;
            const fs::path src = source / from_u8(rel), dest = packs / from_u8(rel + kSuffix), part = packs / from_u8(rel + kSuffix + std::string(".part"));
            {
                std::lock_guard lock(m);
                const auto it = state.find(lower(rel));
                std::error_code e2;
                if (it != state.end() && matches(it->second, src, o.variants)) {
                    if (it->second.status == "skip") { ++pr.files_skipped; pr.bytes_done += size; report(rel); continue; }
                    if (it->second.status == "ok" && fs::exists(dest, e2)) { ++pr.files_resumed; ++pr.files_done; pr.bytes_done += size; report(rel); continue; }
                }
                report(rel);
            }
            // verify the source against the manifest
            std::string failure, note;
            bool skipped = false;
            if (!expected.empty()) {
                const auto it = expected.find(lower(rel));
                if (it == expected.end()) { skipped = true; note = "not a file of the game this port was made for: left alone"; }
                else if (it->second.size != size) failure = "size " + std::to_string(size) + " instead of " + std::to_string(it->second.size);
                else {
                    uint8_t digest[32];
                    const std::string native = src.string();
                    if (nue_file_hash_sha256(native.c_str(), digest) < 0) failure = "cannot be read";
                    else if (hex(digest) != it->second.sha256) failure = "its SHA-256 is not the expected one";
                }
            }
            if (failure.empty() && !skipped) {
                fs::create_directories(dest.parent_path(), ec);
                nue_asset_open_desc od;
                NUE_STRUCT_INIT(&od);
                const std::string native = src.string();
                od.path = native.c_str();
                od.name_hint = native.c_str();
                nue_asset_container container = nullptr;
                const nue_result opened = nue_asset_container_open(ctx, &od, &container);
                if (opened == NUE_ERR_UNSUPPORTED) skipped = true;   // not a resource container (ps_active.bin, ereg.bin...)
                else if (opened < 0) failure = std::string("cannot be opened: ") + nue_get_last_error_message();
                else {
                    nue_pack_builder builder = nullptr;
                    nue_pack_builder_desc bd;
                    NUE_STRUCT_INIT(&bd);
                    const std::string name = rel;
                    bd.source_name = name.c_str();
                    nue_pack_builder_create(ctx, &bd, &builder);
                    nue_pack_convert_options co;
                    NUE_STRUCT_INIT(&co);
                    co.variants = o.variants;
                    co.quality = nue_tex_quality(std::clamp(o.quality, 0, 4));
                    const nue_result added = nue_pack_builder_add_container(builder, container, &co);
                    if (added < 0) failure = std::string("conversion failed: ") + nue_get_last_error_message();
                    else {
                        const std::string part_native = part.string();
                        if (nue_pack_builder_write(builder, part_native.c_str(), nullptr, nullptr) < 0) failure = std::string("cannot write the package: ") + nue_get_last_error_message();
                    }
                    nue_pack_builder_destroy(builder);
                    nue_asset_container_close(container);
                    if (failure.empty()) {
                        std::error_code e3;
                        fs::rename(part, dest, e3);
                        if (e3) { fs::remove(dest, e3); fs::rename(part, dest, e3); }
                        if (e3) failure = "cannot move the package into place: " + e3.message();
                    }
                    if (!failure.empty()) { std::error_code e3; fs::remove(part, e3); }
                }
            }
            std::lock_guard lock(m);
            pr.bytes_done += size;
            if (!failure.empty()) { ++pr.files_failed; result.problems.push_back(rel + ": " + failure); }
            else if (skipped) { ++pr.files_skipped; if (!note.empty()) result.problems.push_back(rel + ": " + note); finish(rel, size, "skip", src); }
            else { ++pr.files_done; finish(rel, size, "ok", src); }
            report("");
        }
    };
    std::vector<std::thread> workers;
    const unsigned jobs = std::max(1u, o.jobs);
    for (unsigned k = 0; k < jobs; ++k) workers.emplace_back(work);
    for (auto& w : workers) w.join();
    nue_assets_context_destroy(ctx);
    return result;
}

}  // namespace nfsu2::platform::nue_backend
