#include "platform/nue/nue_pack_storage.hpp"
#include "platform/nue/gpu_store.hpp"
#include "platform/storage_path.hpp"
#include "nue/assets.h"
#include "nue/nue.h"
#include "nue/storage.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstring>
#include <list>
#include <map>
#include <mutex>
#include <set>
#include <cstdio>
#include <string>

namespace nfsu2::platform::nue_backend {
namespace {

constexpr uint32_t kPackHandleBit = 0x80000000u;
constexpr const char* kSuffix = ".nuepack";

// The bytes of one file: rebuilt from a package (nue_alloc memory of the assets module), or a stored entry of an archive mapped in place.
struct Blob {
    void* data = nullptr;
    size_t size = 0;
    nue_file file = 0;                  // mapped: the archive, kept open for the mapping
    nue_file_map_info map{};
    bool mapped = false;
    ~Blob() {
        if (mapped) nue_file_unmap(file, &map);
        if (file) nue_file_close(file);
        if (!mapped && data) nue_free(data);
    }
};

struct Entry {
    std::string vfs_path;           // "nfsu2-pk-1:TRACKS/STREAML4RA.BUN.nuepack", or the path of the archive (.obb) that holds it
    uint64_t archive_offset = 0, archive_size = 0;   // with an archive: where the package's bytes are in it (stored, not compressed)
    bool in_archive = false;
    int root = 0;                   // the index of the package root it came from (0 = highest priority)
    bool raw = false;               // not a package: a file of the game stored as it is in the archive, served by mapping it
    std::shared_ptr<Entry> fallback;   // a package: the file of the same name stored raw (a lower root or the same archive), for when the package cannot be rebuilt
    std::string display;            // "TRACKS/STREAML4RA.BUN" as the package is named
    std::mutex rebuild;             // one rebuild of this file at a time; the others wait for its result
    std::shared_ptr<Blob> blob;     // the cache's reference (guarded by Impl::cache_mutex_)
    std::list<Entry*>::iterator lru;
    bool cached = false;
    std::weak_ptr<Blob> live;       // a raw entry's mapping while anything (a handle, the kept list) holds it: the next open reuses it instead of mapping again (guarded by cache_mutex_)
    std::shared_ptr<Blob> mapped;   // the kept mapping of a raw entry (guarded by cache_mutex_)
    std::list<Entry*>::iterator map_lru;
    bool map_kept = false, map_logged = false;
    std::atomic<bool> broken{false};            // a rebuild failed: the file is the inner storage's from now on (or an error when it has none)
    std::atomic<uint64_t> known_size{~0ull};   // the size of the rebuilt file once it has been rebuilt or measured (a stat does not need the bytes)
};

struct PackFile {
    std::shared_ptr<Entry> entry;
    std::shared_ptr<Blob> blob;     // taken at the first use that needs bytes
    uint64_t position = 0;
    std::mutex m;
};

// A package opened from its folder, or mapped out of an archive; closed in the right order by the destructor.
struct Opened {
    nue_pack pack = nullptr;
    nue_file file = 0;
    nue_file_map_info map{};
    bool mapped = false;
    ~Opened() {
        if (pack) nue_pack_close(pack);
        if (mapped) nue_file_unmap(file, &map);
        if (file) nue_file_close(file);
    }
};

uint16_t le16(const uint8_t* p) { return uint16_t(p[0] | (p[1] << 8)); }
uint32_t le32(const uint8_t* p) { return uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24); }

// The process' resident memory and its peak, in KiB (Linux and Android: /proc/self/status VmRSS / VmHWM); false elsewhere.
bool resident_kib(uint64_t& rss, uint64_t& peak) {
#if defined(__linux__)
    std::FILE* f = std::fopen("/proc/self/status", "r");
    if (!f) return false;
    char line[256];
    rss = peak = 0;
    while (std::fgets(line, sizeof line, f)) {
        unsigned long long v = 0;
        if (std::sscanf(line, "VmRSS: %llu", &v) == 1) rss = v;
        else if (std::sscanf(line, "VmHWM: %llu", &v) == 1) peak = v;
    }
    std::fclose(f);
    return rss != 0;
#else
    (void)rss; (void)peak;
    return false;
#endif
}
// Starts a new peak (Linux: "5" to /proc/self/clear_refs resets VmHWM to the current resident size); harmless where it is refused.
void reset_resident_peak() {
#if defined(__linux__)
    if (std::FILE* f = std::fopen("/proc/self/clear_refs", "w")) { std::fputs("5", f); std::fclose(f); }
#endif
}
std::string mib(uint64_t bytes) { return std::to_string((bytes + (1u << 19)) >> 20) + " MB"; }

int64_t micros_since(std::chrono::steady_clock::time_point t) {
    return std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t).count();
}

bool ends_with_folded(const std::string& name, const char* suffix) {
    const size_t n = std::strlen(suffix);
    return name.size() > n && path::fold(std::string_view(name).substr(name.size() - n)) == suffix;
}

struct ZipEntry { std::string name; uint16_t method = 0; uint64_t csize = 0, usize = 0, local = 0; };
uint64_t le64(const uint8_t* p) { return uint64_t(le32(p)) | (uint64_t(le32(p + 4)) << 32); }

// The central directory of a zip file (no zip64).
bool read_zip_directory(const std::string& path, std::vector<ZipEntry>& out, std::string& why) {
    nue_file file = 0;
    if (nue_file_open(path.c_str(), NUE_OPEN_READ | NUE_OPEN_RANDOM, &file) < 0) { why = "cannot open the archive '" + path + "'"; return false; }
    struct Closer { nue_file f; ~Closer() { nue_file_close(f); } } closer{file};
    uint64_t total = 0;
    nue_file_size(file, &total);
    if (total < 22) { why = "'" + path + "' is not a zip archive"; return false; }
    const size_t tail = size_t(std::min<uint64_t>(total, 22 + 65535));
    std::vector<uint8_t> buf(tail);
    size_t got = 0;
    nue_file_read_at(file, total - tail, buf.data(), tail, &got);
    size_t eocd = std::string::npos;
    for (size_t i = got >= 22 ? got - 22 + 1 : 0; i-- > 0;) if (le32(&buf[i]) == 0x06054b50u) { eocd = i; break; }
    if (eocd == std::string::npos) { why = "'" + path + "' is not a zip archive (no end record)"; return false; }
    const uint32_t count = le16(&buf[eocd + 10]), cd_size = le32(&buf[eocd + 12]), cd_offset = le32(&buf[eocd + 16]);
    if (count == 0xFFFF || cd_size == 0xFFFFFFFFu || cd_offset == 0xFFFFFFFFu) { why = "'" + path + "' needs zip64 (over 4 GB or 65535 entries): not supported"; return false; }
    std::vector<uint8_t> cd(cd_size);
    if (cd_size && (nue_file_read_at(file, cd_offset, cd.data(), cd_size, &got) < 0 || got != cd_size)) { why = "'" + path + "': the central directory cannot be read"; return false; }
    size_t pos = 0;
    for (uint32_t i = 0; i < count; ++i) {
        if (pos + 46 > cd.size() || le32(&cd[pos]) != 0x02014b50u) { why = "'" + path + "': damaged central directory"; return false; }
        const uint16_t name_len = le16(&cd[pos + 28]), extra_len = le16(&cd[pos + 30]), comment_len = le16(&cd[pos + 32]);
        if (pos + 46 + name_len > cd.size()) { why = "'" + path + "': damaged central directory"; return false; }
        ZipEntry e;
        e.method = le16(&cd[pos + 10]);
        e.csize = le32(&cd[pos + 20]);
        e.usize = le32(&cd[pos + 24]);
        e.local = le32(&cd[pos + 42]);
        e.name.assign(reinterpret_cast<const char*>(&cd[pos + 46]), name_len);
        // A field that does not fit 32 bits is 0xFFFFFFFF and its value is in the entry's zip64 extra field (id 1: the sizes, then the offset, each only when it was 0xFFFFFFFF).
        // zip tools write it for an entry that starts past 2 GiB even when the file is under 4 GB.
        if (e.csize == 0xFFFFFFFFu || e.usize == 0xFFFFFFFFu || e.local == 0xFFFFFFFFu) {
            const uint8_t* x = &cd[pos + 46 + name_len];
            size_t left = extra_len;
            bool found = false;
            while (left >= 4 && !found) {
                const uint16_t id = le16(x), len = le16(x + 2);
                if (4u + len > left) break;
                if (id == 1) {
                    size_t at = 4;
                    auto take = [&](uint64_t& field) { if (field == 0xFFFFFFFFu && at + 8 <= 4u + len) { field = le64(x + at); at += 8; } };
                    take(e.usize);
                    take(e.csize);
                    take(e.local);
                    found = true;
                }
                x += 4 + len;
                left -= 4 + len;
            }
            if (!found || e.csize == 0xFFFFFFFFu || e.usize == 0xFFFFFFFFu || e.local == 0xFFFFFFFFu) { why = "'" + path + "': the zip64 field of '" + e.name + "' is missing or damaged"; return false; }
        }
        out.push_back(std::move(e));
        pos += 46 + size_t(name_len) + extra_len + comment_len;
    }
    return true;
}

class Impl final : public PackStorage {
public:
    Impl(std::unique_ptr<Storage> inner, const PackOptions& o) : inner_(std::move(inner)), options_(o), game_root_(path::fold(o.game_root)) {}
    ~Impl() override {
        {
            std::lock_guard lock(handles_mutex_);
            handles_.clear();
        }
        for (const auto& root : mount_roots_) nue_vfs_unmount(root.c_str(), nullptr);
        if (ctx_) nue_assets_context_destroy(ctx_);
    }

    bool init(std::string* error) {
        auto fail = [&](const std::string& why) { if (error) *error = why; return false; };
        nue_assets_context_desc cd;
        NUE_STRUCT_INIT(&cd);
        cd.flags = NUE_ASSETS_CTX_NO_BUDGET;    // the cache has a budget of its own; the engine's import staging budget is meant for the tools
        if (nue_assets_context_create(&cd, &ctx_) < 0) return fail(std::string("nue_assets_context_create: ") + nue_get_last_error_message());
        static std::atomic<uint32_t> instance{1};
        std::vector<std::string> roots = options_.package_roots;
        if (roots.empty() && !options_.package_root.empty()) roots.push_back(options_.package_root);
        if (roots.empty()) return fail("no package root given");
        std::string first_problem;
        bool any_root = false;
        for (const std::string& native : roots) {   // the first root wins for a file that several have (patch before main)
            current_root_ = int(&native - roots.data());
            {   // an archive (an Android OBB: a zip with the packages stored in it) instead of a folder
                nue_stat st;
                NUE_STRUCT_INIT(&st);
                if (nue_vfs_stat(native.c_str(), &st) == NUE_OK && st.kind == NUE_ENTRY_FILE) {
                    std::string why;
                    if (index_archive(native, why)) any_root = true;
                    else if (first_problem.empty()) first_problem = why;
                    continue;
                }
            }
            const std::string mount_root = "nfsu2-pk-" + std::to_string(instance.fetch_add(1));
            nue_mount_desc md;
            NUE_STRUCT_INIT(&md);
            md.root = mount_root.c_str();
            md.native_path = native.c_str();
            md.flags = NUE_MOUNT_READ_ONLY;
            if (nue_vfs_mount(&md) < 0) { if (first_problem.empty()) first_problem = "cannot mount the package root '" + native + "': " + nue_get_last_error_message(); continue; }
            mount_roots_.push_back(mount_root);
            std::vector<std::string> pending{""};
            bool listed = false;
            while (!pending.empty()) {
                const std::string dir = pending.back();
                pending.pop_back();
                struct Found { std::string name; bool directory; };
                std::vector<Found> found;
                const std::string where = mount_root + ":" + dir;
                const nue_result r = nue_vfs_list(where.c_str(), [](void* user, const nue_dir_entry* e) -> nue_bool {
                    static_cast<std::vector<Found>*>(user)->push_back({e->name, e->kind == NUE_ENTRY_DIRECTORY});
                    return NUE_TRUE;
                }, &found);
                if (r < 0) { if (dir.empty() && first_problem.empty()) first_problem = "cannot list the package root '" + native + "'"; continue; }
                if (dir.empty()) listed = true;
                for (const auto& f : found) {
                    const std::string rel = dir.empty() ? f.name : dir + "/" + f.name;
                    if (f.directory) { pending.push_back(rel); continue; }
                    if (dir.empty() && !options_.gpu_store_name.empty() && path::fold(f.name) == path::fold(options_.gpu_store_name)) {   // the GPU texture store, a plain file next to the packages
                        nue_stat st;
                        NUE_STRUCT_INIT(&st);
                        if (!gpu_entry_ && nue_vfs_stat((mount_root + ":" + rel).c_str(), &st) == NUE_OK) {
                            auto entry = std::make_shared<Entry>();
                            entry->vfs_path = mount_root + ":" + rel;
                            entry->raw = true;
                            entry->root = current_root_;
                            entry->archive_size = st.size;
                            entry->display = options_.gpu_store_name;
                            gpu_entry_ = std::move(entry);
                        }
                        continue;
                    }
                    if (!ends_with_folded(f.name, kSuffix)) continue;
                    const std::string display = rel.substr(0, rel.size() - std::strlen(kSuffix));
                    auto entry = std::make_shared<Entry>();
                    entry->vfs_path = mount_root + ":" + rel;
                    entry->display = display;
                    entry->root = current_root_;
                    add_source(std::move(entry));
                }
            }
            any_root = any_root || listed;
        }
        if (!any_root) return fail(first_problem.empty() ? "no readable package root" : first_problem);
        for (const auto& kv : packages_) for (const Entry* e = kv.second.get(); e; e = e->fallback.get()) (e->raw ? stats_.archived_files : stats_.packages)++;   // fallbacks count too
        return true;
    }

    // The entries of a zip file whose entries are stored, not compressed (tools/make_obb.py): packages (X.nuepack, rebuilt into the game's file when used) and the game's other
    // files as they are (served by mapping them). The central directory is read once; the bytes stay in the file. No zip64: the file is under 4 GB.
    bool index_archive(const std::string& path, std::string& why) {
        std::vector<ZipEntry> entries;
        if (!read_zip_directory(path, entries, why)) return false;
        nue_file file = 0;
        if (nue_file_open(path.c_str(), NUE_OPEN_READ | NUE_OPEN_RANDOM, &file) < 0) { why = "cannot open the archive '" + path + "'"; return false; }
        struct Closer { nue_file f; ~Closer() { nue_file_close(f); } } closer{file};
        for (const ZipEntry& e : entries) {
            if (e.name.empty() || e.name.back() == '/') continue;
            if (e.method != 0 || e.csize != e.usize) { if (why.empty()) why = "'" + path + "': '" + e.name + "' is compressed; the archive must store its entries (tools/make_obb.py)"; continue; }
            uint8_t local_header[30];
            size_t got = 0;
            if (nue_file_read_at(file, e.local, local_header, sizeof local_header, &got) < 0 || got != sizeof local_header || le32(local_header) != 0x04034b50u) { why = "'" + path + "': damaged entry '" + e.name + "'"; return false; }   // a file silently missing from the game is worse than no game
            const bool is_package = ends_with_folded(e.name, kSuffix);
            auto entry = std::make_shared<Entry>();
            const bool is_store = !options_.gpu_store_name.empty() && path::fold(e.name) == path::fold(options_.gpu_store_name);
            entry->vfs_path = path;
            entry->in_archive = true;
            entry->raw = !is_package;
            entry->root = current_root_;
            entry->archive_offset = uint64_t(e.local) + 30 + le16(local_header + 26) + le16(local_header + 28);
            entry->archive_size = e.usize;
            entry->display = is_package ? e.name.substr(0, e.name.size() - std::strlen(kSuffix)) : e.name;
            if (entry->raw) entry->known_size = e.usize;
            if (is_store) { if (!gpu_entry_) { entry->display = options_.gpu_store_name; gpu_entry_ = std::move(entry); } continue; }   // not a game file: the GPU texture store
            add_source(std::move(entry));
        }
        why.clear();
        return true;
    }
    // A package or a raw file by the game's name; the first root that has the name wins (patch before main), and a raw file of the same name behind a package is that package's fallback.
    void add_source(std::shared_ptr<Entry> entry) {
        const std::string key = path::fold(entry->display);
        const auto it = packages_.find(key);
        if (it == packages_.end()) {
            add_to_tree(entry->display, entry->raw ? entry->archive_size : 0);
            packages_[key] = std::move(entry);
            return;
        }
        Entry& have = *it->second;
        const bool same_root = have.root == entry->root;
        // One root holding both forms of a file (the game's own bytes, and a package made from them): with prefer_stored the stored bytes are served (a mapping: no rebuild, no
        // decompression, no CRC, no recompression of a .LZC) and the package backs them up; without it the package is served (rebuilt) and the stored file backs it up.
        // From different roots the higher one wins and a raw file of a lower root only backs a package up.
        if (!have.raw && entry->raw) {
            if (same_root && options_.prefer_stored) { entry->fallback = it->second; it->second = std::move(entry); }
            else if (!have.fallback) have.fallback = std::move(entry);
        } else if (have.raw && !entry->raw && same_root) {
            if (options_.prefer_stored) { if (!have.fallback) have.fallback = std::move(entry); }
            else { entry->fallback = it->second; it->second = std::move(entry); }
        }
    }

    // ------------------------------------------------------------------------------------------------------------ PackStorage
    PackStats stats() override {
        std::lock_guard lock(cache_mutex_);
        PackStats s = stats_;
        s.gpu_store_levels = gpu_state_.load() == 2 ? gpu_view_.count() : 0;
        s.gpu_lookups = gpu_lookups_.load(); s.gpu_hits = gpu_hits_.load();
        return s;
    }
    bool has_package(std::string_view p) override { return find(p) != nullptr; }
    bool has_gpu_store() override { return gpu_entry_ != nullptr; }
    bool find_gpu_level(uint32_t d3d_format, uint32_t width, uint32_t height, uint32_t size, uint32_t crc32, const void* bytes, uint32_t palette_crc, GpuLevel& out) override {
        if (!gpu_entry_) return false;
        if (!gpu_state_.load(std::memory_order_acquire)) open_gpu_store();
        if (gpu_state_.load(std::memory_order_acquire) != 2) return false;
        gpu_lookups_.fetch_add(1, std::memory_order_relaxed);
        gpu_store::Found f;
        if (!gpu_view_.find(d3d_format, width, height, size, crc32, bytes, palette_crc, f)) return false;
        gpu_hits_.fetch_add(1, std::memory_order_relaxed);
        out.data = f.data; out.size = f.size; out.format = f.format; out.paletted = f.paletted;
        return true;
    }
    // Maps the store once (state 1 = failed, 2 = ready) and keeps the mapping for the life of the storage.
    void open_gpu_store() {
        std::lock_guard lock(gpu_mutex_);
        if (gpu_state_.load() != 0) return;
        std::string why;
        const auto started = std::chrono::steady_clock::now();
        gpu_blob_ = map_raw(*gpu_entry_, why);
        if (gpu_blob_ && gpu_view_.open(gpu_blob_->data, gpu_blob_->size, &why)) {
            gpu_state_.store(2, std::memory_order_release);
            if (options_.log) options_.log("pack: GPU texture store " + mib(gpu_blob_->size) + ", " + std::to_string(gpu_view_.count()) + " levels, mapped in " + std::to_string(micros_since(started) / 1000) + " ms");
            return;
        }
        gpu_blob_.reset();
        if (options_.log) options_.log("pack: the GPU texture store cannot be used: " + why);
        gpu_state_.store(1, std::memory_order_release);
    }
    void drop_cache() override {
        std::lock_guard lock(cache_mutex_);
        for (Entry* e : map_lru_) { e->mapped.reset(); e->map_kept = false; }
        map_lru_.clear();
        for (Entry* e : lru_) { e->blob.reset(); e->cached = false; }
        lru_.clear();
        stats_.cached_bytes = 0;
    }

    // ------------------------------------------------------------------------------------------------------------ Storage
    Status mount(const MountDesc& d) override { return inner_->mount(d); }
    bool has_root(std::string_view root) override { return inner_->has_root(root); }
    bool normalize(std::string_view p, std::string& out) override { return inner_->normalize(p, out); }
    Result<std::string> resolve(std::string_view p, bool for_write) override { return inner_->resolve(p, for_write); }

    Result<FileHandle> open(std::string_view p, uint32_t flags) override {
        const bool writing = flags & (open_flags::write | open_flags::append | open_flags::create | open_flags::truncate);
        std::shared_ptr<Entry> entry = writing ? nullptr : find(p);
        if (!entry) return inner_->open(p, flags);
        if (options_.policy == PackPolicy::loose_first) {
            auto loose = inner_->open(p, flags);
            if (loose.status != Status::not_found) return loose;
        }
        auto file = std::make_shared<PackFile>();
        // Rebuilt (or mapped) now, not at the first read: a package that cannot be rebuilt is found out here, where the raw file of the same name in the archive, or the inner storage's
        // file, can still take over.
        for (entry = usable(entry); entry; entry = usable(entry->fallback)) {
            file->entry = entry;
            file->blob.reset();
            if (ensure(*file) == Status::ok) break;
        }
        if (!entry) {
            auto loose = inner_->open(p, flags);
            return loose.status == Status::not_found ? Result<FileHandle>{Status::io_error, {}} : loose;
        }
        std::lock_guard lock(handles_mutex_);
        const uint32_t id = kPackHandleBit | next_++;
        handles_[id] = std::move(file);
        return {Status::ok, FileHandle{id}};
    }
    Status close(FileHandle h) override {
        if (!(h.value & kPackHandleBit)) return inner_->close(h);
        std::lock_guard lock(handles_mutex_);
        return handles_.erase(h.value) ? Status::ok : Status::invalid_argument;
    }
    Status read(FileHandle h, MutableBytes out, size_t& read) override {
        if (!(h.value & kPackHandleBit)) return inner_->read(h, out, read);
        read = 0;
        auto f = pack_file(h);
        if (!f) return Status::invalid_argument;
        std::lock_guard lock(f->m);
        const Status s = ensure(*f);
        if (s != Status::ok) return s;
        read = copy_out(*f->blob, f->position, out);
        f->position += read;
        return Status::ok;
    }
    Status write(FileHandle h, Bytes data, size_t& written) override { return h.value & kPackHandleBit ? (written = 0, Status::invalid_argument) : inner_->write(h, data, written); }
    Status read_at(FileHandle h, uint64_t offset, MutableBytes out, size_t& read) override {
        if (!(h.value & kPackHandleBit)) return inner_->read_at(h, offset, out, read);
        read = 0;
        auto f = pack_file(h);
        if (!f) return Status::invalid_argument;
        std::lock_guard lock(f->m);
        const Status s = ensure(*f);
        if (s != Status::ok) return s;
        read = copy_out(*f->blob, offset, out);
        return Status::ok;
    }
    Status write_at(FileHandle h, uint64_t offset, Bytes data, size_t& written) override { return h.value & kPackHandleBit ? (written = 0, Status::invalid_argument) : inner_->write_at(h, offset, data, written); }
    Status seek(FileHandle h, int64_t offset, SeekOrigin origin, uint64_t& position) override {
        if (!(h.value & kPackHandleBit)) return inner_->seek(h, offset, origin, position);
        auto f = pack_file(h);
        if (!f) return Status::invalid_argument;
        std::lock_guard lock(f->m);
        int64_t base = 0;
        if (origin == SeekOrigin::current) base = int64_t(f->position);
        else if (origin == SeekOrigin::end) {
            const Status s = ensure(*f);
            if (s != Status::ok) return s;
            base = int64_t(f->blob->size);
        }
        const int64_t target = base + offset;
        if (target < 0) return Status::invalid_argument;
        f->position = uint64_t(target);
        position = f->position;
        return Status::ok;
    }
    Status size(FileHandle h, uint64_t& out) override {
        if (!(h.value & kPackHandleBit)) return inner_->size(h, out);
        auto f = pack_file(h);
        if (!f) return Status::invalid_argument;
        std::lock_guard lock(f->m);
        const Status s = ensure(*f);
        if (s != Status::ok) return s;
        out = f->blob->size;
        return Status::ok;
    }
    Status set_size(FileHandle h, uint64_t size) override { return h.value & kPackHandleBit ? Status::invalid_argument : inner_->set_size(h, size); }
    Status flush(FileHandle h) override { return h.value & kPackHandleBit ? Status::ok : inner_->flush(h); }

    Status stat(std::string_view p, StatInfo& out) override {
        std::shared_ptr<Entry> entry = usable(find(p));
        if (entry && options_.policy == PackPolicy::pack_first) {
            for (; entry; entry = usable(entry->fallback)) if (stat_pack(*entry, out) == Status::ok) return Status::ok;
            return inner_->stat(p, out);
        }
        const Status s = inner_->stat(p, out);
        if (s != Status::not_found) return s;
        if (entry) return stat_pack(*entry, out);
        if (is_synthetic_directory(p)) { out = StatInfo{}; out.kind = EntryKind::directory; out.read_only = true; return Status::ok; }
        return s;
    }
    Status create_directory(std::string_view p) override { return inner_->create_directory(p); }
    Status remove(std::string_view p) override { return inner_->remove(p); }
    Status rename(std::string_view from, std::string_view to) override { return inner_->rename(from, to); }
    Status list(std::string_view p, std::vector<DirEntry>& out) override {
        Status s = inner_->list(p, out);
        std::string dir;
        if (!directory_key(p, dir)) return s;
        const auto it = tree_.find(dir);
        if (it == tree_.end()) return s;
        if (s != Status::ok) out.clear();
        for (const auto& child : it->second) {
            const std::string key = path::fold(child.name);
            const auto same = std::find_if(out.begin(), out.end(), [&](const DirEntry& e) { return path::fold(e.name) == key; });
            if (same != out.end()) continue;
            DirEntry e;
            e.name = child.name;
            e.info.kind = child.directory ? EntryKind::directory : EntryKind::file;
            e.info.read_only = true;
            if (!child.directory) e.info.size = child.size ? child.size : cached_size(dir.empty() ? child.name : dir + "/" + child.name);
            out.push_back(std::move(e));
        }
        return Status::ok;
    }

private:
    struct Child { std::string name; bool directory; uint64_t size = 0; };

    // The entry itself, or the first of its fallbacks that has not failed; null when none is left.
    static std::shared_ptr<Entry> usable(std::shared_ptr<Entry> e) {
        while (e && e->broken) e = e->fallback;
        return e;
    }
    void add_to_tree(const std::string& display, uint64_t size = 0) {
        std::vector<std::string> segments;
        path::normalize_relative(display, segments);
        std::string dir;
        for (size_t i = 0; i < segments.size(); ++i) {
            auto& children = tree_[path::fold(dir)];
            const bool last = i + 1 == segments.size();
            const std::string key = path::fold(segments[i]);
            if (std::none_of(children.begin(), children.end(), [&](const Child& c) { return path::fold(c.name) == key; })) children.push_back({segments[i], !last, last ? size : 0});
            if (!last) dir = dir.empty() ? segments[i] : dir + "/" + segments[i];
        }
        // every folder with children is a key of tree_ even when only its children are packaged
    }
    // The relative, folded key of a path of the game's root; false for another root or a native path.
    bool relative_key(std::string_view p, std::string& key) const {
        const auto split = path::split_root(p);
        if (split.native || split.root != game_root_) return false;
        std::vector<std::string> segments;
        if (!path::normalize_relative(split.rest, segments)) return false;
        key = path::fold(path::join(segments));
        return true;
    }
    bool directory_key(std::string_view p, std::string& key) const { return relative_key(p, key); }
    std::shared_ptr<Entry> find(std::string_view p) const {
        std::string key;
        if (!relative_key(p, key)) return nullptr;
        const auto it = packages_.find(key);
        return it == packages_.end() ? nullptr : it->second;
    }
    bool is_synthetic_directory(std::string_view p) const {
        std::string key;
        return relative_key(p, key) && tree_.count(key);
    }
    uint64_t cached_size(const std::string& display) {
        std::lock_guard lock(cache_mutex_);
        const auto it = packages_.find(path::fold(display));
        if (it == packages_.end()) return 0;
        const uint64_t known = it->second->known_size.load();
        if (known != ~0ull) return known;
        return it->second->blob ? it->second->blob->size : 0;
    }
    std::shared_ptr<PackFile> pack_file(FileHandle h) {
        std::lock_guard lock(handles_mutex_);
        const auto it = handles_.find(h.value);
        return it == handles_.end() ? nullptr : it->second;
    }
    static size_t copy_out(const Blob& blob, uint64_t offset, MutableBytes out) {
        if (offset >= blob.size) return 0;
        const size_t n = size_t(std::min<uint64_t>(out.size(), blob.size - offset));
        std::memcpy(out.data(), static_cast<const uint8_t*>(blob.data) + offset, n);
        return n;
    }
    Status ensure(PackFile& f) {
        if (f.blob) return Status::ok;
        std::string why;
        f.blob = acquire(*f.entry, why);
        return f.blob ? Status::ok : Status::io_error;
    }
    Status stat_pack(Entry& entry, StatInfo& out) {
        uint64_t size = entry.known_size.load();
        if (size == ~0ull && !measure(entry, size)) {
            std::string why;
            const auto blob = acquire(entry, why);   // a file whose size is only known once it is rebuilt (.LZC: compressed again)
            if (!blob) return Status::io_error;
            size = blob->size;
        }
        nue_stat st;
        NUE_STRUCT_INIT(&st);
        out = StatInfo{};
        out.kind = EntryKind::file;
        out.size = size;
        if (nue_vfs_stat(entry.vfs_path.c_str(), &st) == NUE_OK) out.modified_unix_ms = out.created_unix_ms = out.accessed_unix_ms = st.modified_unix_ms;
        out.read_only = true;
        return Status::ok;
    }

    // The size of the file without building it: the decoded size of the container, which is the file's size when the original was not compressed.
    bool measure(Entry& entry, uint64_t& size) {
        Opened opened;
        if (open_entry(entry, opened) < 0) return false;
        const nue_pack pack = opened.pack;
        nue_pack_info info;
        NUE_STRUCT_INIT(&info);
        bool ok = false;
        if (nue_pack_get_info(pack, &info) >= 0 && info.has_tree && info.codec_name[0] == 0) {
            nue_asset_container container = nullptr;
            if (nue_pack_export_container(pack, &container) >= 0) {
                nue_asset_container_info ci;
                NUE_STRUCT_INIT(&ci);
                if (nue_asset_container_get_info(container, &ci) >= 0) { size = ci.content_size; entry.known_size = size; ok = true; }
                nue_asset_container_close(container);
            }
        }
        return ok;
    }

    // Opens the package of an entry: from its file, or from the part of an archive (an OBB) that holds it, mapped (the OS pages it in as the package is read).
    nue_result open_entry(const Entry& entry, Opened& out) {
        if (!entry.in_archive) return nue_pack_open_file(ctx_, entry.vfs_path.c_str(), 0, &out.pack);
        nue_result r = nue_file_open(entry.vfs_path.c_str(), NUE_OPEN_READ | NUE_OPEN_RANDOM, &out.file);
        if (r < 0) return r;
        NUE_STRUCT_INIT(&out.map);
        r = nue_file_map(out.file, entry.archive_offset, size_t(entry.archive_size), &out.map);
        if (r < 0) return r;
        out.mapped = true;
        return nue_pack_open_memory(ctx_, out.map.data, out.map.size, 0, &out.pack);
    }

    std::shared_ptr<Blob> map_raw(const Entry& entry, std::string& why) {
        auto blob = std::make_shared<Blob>();
        if (entry.archive_size == 0) return blob;   // an empty file: nothing to map (a size of 0 would mean "to the end")
        nue_result r = nue_file_open(entry.vfs_path.c_str(), NUE_OPEN_READ | NUE_OPEN_RANDOM, &blob->file);
        if (r < 0) { why = std::string("cannot open the archive: ") + nue_get_last_error_message(); return nullptr; }
        NUE_STRUCT_INIT(&blob->map);
        r = nue_file_map(blob->file, entry.archive_offset, size_t(entry.archive_size), &blob->map);
        if (r < 0) { why = std::string("cannot map the entry: ") + nue_get_last_error_message(); return nullptr; }
        blob->mapped = true;
        blob->data = const_cast<void*>(blob->map.data);
        blob->size = blob->map.size;
        return blob;
    }

    // A stored file of an archive: its mapping is made once and reused by every open while anything holds it (a handle) or while it is among the most recently used
    // `kept_mappings` ones. A mapping costs no resident memory (the operating system's page cache is the cache) but each is a mapping of the process: the games opens the
    // big streaming files over and over, and a new mmap + munmap of 100 MB on the game's thread for every open is what this avoids; the cap keeps the count of mappings bounded.
    std::shared_ptr<Blob> acquire_raw(Entry& entry, std::string& why) {
        {
            std::lock_guard lock(cache_mutex_);
            if (auto live = entry.live.lock()) { ++stats_.mapping_reuses; keep_mapping(entry, live); return live; }
        }
        std::lock_guard map_lock(entry.rebuild);   // one mapping at a time of this entry: a second opener waits for it and reuses it
        {
            std::lock_guard lock(cache_mutex_);
            if (auto live = entry.live.lock()) { ++stats_.mapping_reuses; keep_mapping(entry, live); return live; }
        }
        const auto started = std::chrono::steady_clock::now();
        auto mapped = map_raw(entry, why);
        if (!mapped) {
            entry.broken = true;
            if (options_.log) options_.log("pack: " + entry.display + " (stored, " + mib(entry.archive_size) + ") cannot be mapped: " + why);
            std::lock_guard lock(cache_mutex_);
            ++stats_.failures;
            stats_.last_failure = entry.display + ": " + why;
            return nullptr;
        }
        bool first = false;
        {
            std::lock_guard lock(cache_mutex_);
            ++stats_.mappings;
            entry.live = mapped;
            keep_mapping(entry, mapped);
            first = !entry.map_logged;
            entry.map_logged = true;
        }
        if (first && options_.log && entry.archive_size >= options_.log_min_bytes)   // once per file, not on every open
            options_.log("pack: mapped " + entry.display + " (stored, " + mib(entry.archive_size) + ") in " + std::to_string(micros_since(started) / 1000) + " ms");
        return mapped;
    }
    void keep_mapping(Entry& entry, const std::shared_ptr<Blob>& blob) {   // cache_mutex_ held
        entry.mapped = blob;
        if (entry.map_kept) map_lru_.splice(map_lru_.end(), map_lru_, entry.map_lru);
        else { map_lru_.push_back(&entry); entry.map_lru = std::prev(map_lru_.end()); entry.map_kept = true; }
        while (map_lru_.size() > std::max<size_t>(1, options_.kept_mappings)) {
            Entry* victim = map_lru_.front();
            map_lru_.pop_front();
            victim->mapped.reset();   // still mapped while a handle holds it (live), unmapped when the last one closes
            victim->map_kept = false;
        }
    }

    // The game's file from its package: from the cache, or rebuilt (and cached when it fits the budget).
    std::shared_ptr<Blob> acquire(Entry& entry, std::string& why) {
        if (entry.raw) return acquire_raw(entry, why);
        {
            std::lock_guard lock(cache_mutex_);
            if (entry.blob) { ++stats_.cache_hits; touch(entry); return entry.blob; }
        }
        std::lock_guard rebuild_lock(entry.rebuild);
        {
            std::lock_guard lock(cache_mutex_);
            if (entry.blob) { ++stats_.cache_hits; touch(entry); return entry.blob; }
        }
        const auto started = std::chrono::steady_clock::now();
        uint64_t rss_before = 0, peak_before = 0;
        const bool measure_memory = options_.log && resident_kib(rss_before, peak_before);
        if (measure_memory) reset_resident_peak();
        auto blob = std::make_shared<Blob>();
        if (!rebuild(entry, *blob, why)) {
            entry.broken = true;
            if (options_.log) options_.log("pack: " + entry.display + " cannot be rebuilt (" + why + "): the stored or loose file of that name is used if there is one");
            std::lock_guard lock(cache_mutex_);
            ++stats_.failures;
            stats_.last_failure = entry.display + ": " + why;
            return nullptr;
        }
        const uint64_t micros = uint64_t(micros_since(started));
        if (options_.log && blob->size >= options_.log_min_bytes) {
            uint64_t rss = 0, peak = 0;
            const bool known = measure_memory && resident_kib(rss, peak);
            options_.log("pack: rebuilt " + entry.display + " (" + mib(blob->size) + ") in " + std::to_string(micros / 1000) + " ms" +
                         (known ? "; process resident " + mib(rss_before << 10) + " before, " + mib(rss << 10) + " after, peak " + mib(peak << 10) + " during (" +
                                      mib(peak > rss_before ? (peak - rss_before) << 10 : 0) + " over the start; other threads count too)"
                                : std::string()) +
                         (blob->size <= options_.cache_bytes ? ", cached" : ", bigger than the cache: rebuilt on every open"));
        }
        std::lock_guard lock(cache_mutex_);
        entry.known_size = blob->size;
        ++stats_.rebuilds;
        stats_.rebuild_microseconds += micros;
        stats_.last_rebuild_bytes = blob->size;
        stats_.last_rebuild_microseconds = micros;
        if (blob->size <= options_.cache_bytes) {
            entry.blob = blob;
            entry.cached = true;
            lru_.push_back(&entry);
            entry.lru = std::prev(lru_.end());
            stats_.cached_bytes += blob->size;
            while (stats_.cached_bytes > options_.cache_bytes && lru_.size() > 1) {
                Entry* victim = lru_.front();
                lru_.pop_front();
                stats_.cached_bytes -= victim->blob ? victim->blob->size : 0;
                victim->blob.reset();
                victim->cached = false;
                ++stats_.evictions;
            }
            stats_.peak_cached_bytes = std::max(stats_.peak_cached_bytes, stats_.cached_bytes);
        }
        return blob;
    }
    void touch(Entry& entry) {   // cache_mutex_ held
        if (!entry.cached) return;
        lru_.splice(lru_.end(), lru_, entry.lru);
    }
    bool rebuild(const Entry& entry, Blob& out, std::string& why) {
        Opened opened;
        nue_result r = open_entry(entry, opened);
        if (r < 0) { why = std::string("cannot open the package: ") + nue_get_last_error_message(); return false; }
        const nue_pack pack = opened.pack;
        nue_pack_info info;
        NUE_STRUCT_INIT(&info);
        nue_pack_get_info(pack, &info);
        bool ok = false;
        if (!info.has_tree) why = "the package has no container tree (it was not made from a game file)";
        else {
            nue_asset_container container = nullptr;
            r = nue_pack_export_container(pack, &container);
            if (r < 0) why = std::string("export: ") + nue_get_last_error_message();
            else {
                nue_asset_write_desc w;
                NUE_STRUCT_INIT(&w);
                const bool coded = info.codec_name[0] != 0;
                w.flags = coded ? NUE_ASSET_WRITE_FORCE_CODEC : NUE_ASSET_WRITE_NO_CODEC;
                w.codec = coded ? info.codec_name : nullptr;
                w.out_data = &out.data;
                w.out_size = &out.size;
                r = nue_asset_container_write(container, &w);
                if (r < 0) why = std::string("write: ") + nue_get_last_error_message();
                ok = r >= 0 && out.data;
                nue_asset_container_close(container);
            }
        }
        return ok;
    }

    std::unique_ptr<Storage> inner_;
    PackOptions options_;
    std::string game_root_;
    nue_assets_context ctx_ = nullptr;
    std::vector<std::string> mount_roots_;
    int current_root_ = 0;
    std::map<std::string, std::shared_ptr<Entry>> packages_;        // folded relative path of the game's file -> its package
    std::map<std::string, std::vector<Child>> tree_;                 // folded folder -> what the packages put in it
    std::mutex cache_mutex_;
    std::list<Entry*> map_lru_;                                      // raw entries whose mapping is kept, least recently used first
    std::list<Entry*> lru_;                                          // entries holding a blob, least recently used first
    PackStats stats_;
    std::shared_ptr<Entry> gpu_entry_;                               // the GPU texture store's file (not a game file)
    std::mutex gpu_mutex_;
    std::atomic<int> gpu_state_{0};                                  // 0 not opened, 1 unusable, 2 ready
    std::shared_ptr<Blob> gpu_blob_;                                 // its mapping, held until the storage is destroyed
    gpu_store::View gpu_view_;
    std::atomic<uint64_t> gpu_lookups_{0}, gpu_hits_{0};
    std::mutex handles_mutex_;
    std::map<uint32_t, std::shared_ptr<PackFile>> handles_;
    uint32_t next_ = 1;
};

}  // namespace

std::unique_ptr<PackStorage> make_pack_storage(std::unique_ptr<Storage> inner, const PackOptions& options, std::string* error) {
    auto impl = std::make_unique<Impl>(std::move(inner), options);
    if (!impl->init(error)) return nullptr;
    return impl;
}

std::vector<std::string> archive_top_folders(const std::string& archive_path) {
    std::vector<ZipEntry> entries;
    std::string why;
    std::vector<std::string> out;
    if (!read_zip_directory(archive_path, entries, why)) return out;
    for (const ZipEntry& e : entries) {
        const size_t slash = e.name.find('/');
        if (slash == std::string::npos || slash == 0) continue;
        const std::string top = e.name.substr(0, slash);
        if (std::find(out.begin(), out.end(), top) == out.end()) out.push_back(top);
    }
    return out;
}

}  // namespace nfsu2::platform::nue_backend
