#include "platform/nue/nue_storage.hpp"
#include "platform/storage_path.hpp"
#include "nue/nue.h"
#include "nue/storage.h"
#include <atomic>
#include <cctype>
#include <map>
#include <mutex>
#include <set>
#include <vector>

namespace nfsu2::platform::nue_backend {
namespace {

Status to_status(nue_result r) {
    if (r >= 0) return Status::ok;
    switch (r) {
    case NUE_ERR_NOT_FOUND: return Status::not_found;
    case NUE_ERR_ALREADY_EXISTS: return Status::already_exists;
    case NUE_ERR_INVALID_ARGUMENT: case NUE_ERR_INVALID_HANDLE: case NUE_ERR_ACCESS_DENIED: return Status::invalid_argument;
    case NUE_ERR_UNSUPPORTED: return Status::unsupported;
    case NUE_ERR_OUT_OF_MEMORY: return Status::out_of_memory;
    case NUE_ERR_WOULD_BLOCK: case NUE_ERR_BUSY: return Status::would_block;
    case NUE_ERR_TIMEOUT: return Status::timed_out;
    default: return Status::io_error;
    }
}

// A NUE function that returns text through (buffer, capacity, out_size): grows the buffer until the text fits.
template <class Call> Result<std::string> text_of(Call&& call) {
    std::string out(512, '\0');
    for (int attempt = 0; attempt < 3; ++attempt) {
        size_t needed = 0;
        const nue_result r = call(out.data(), out.size(), &needed);
        if (r < 0) return {to_status(r), {}};
        if (needed <= out.size()) { out.resize(needed ? needed - 1 : 0); return {Status::ok, std::move(out)}; }
        out.assign(needed, '\0');
    }
    return {Status::io_error, {}};
}

uint32_t nue_open_flags_of(uint32_t flags) {
    uint32_t f = 0;
    if (flags & open_flags::read) f |= NUE_OPEN_READ;
    if (flags & open_flags::write) f |= NUE_OPEN_WRITE;
    if (flags & open_flags::create) f |= NUE_OPEN_CREATE;
    if (flags & open_flags::truncate) f |= NUE_OPEN_TRUNCATE;
    if (flags & open_flags::append) f |= NUE_OPEN_APPEND;
    if (flags & open_flags::exclusive) f |= NUE_OPEN_EXCLUSIVE;
    if (!(f & (NUE_OPEN_WRITE | NUE_OPEN_APPEND | NUE_OPEN_READ))) f |= NUE_OPEN_READ;
    return f;
}

EntryKind kind_of(nue_entry_kind k) {
    switch (k) {
    case NUE_ENTRY_FILE: return EntryKind::file;
    case NUE_ENTRY_DIRECTORY: return EntryKind::directory;
    case NUE_ENTRY_OTHER: return EntryKind::other;
    default: return EntryKind::none;
    }
}

struct OpenFile {
    nue_file file = 0;
    std::mutex m;               // one handle is not for concurrent use in NUE (except read_at): the port's contract is the std storage's, which serialises
    bool can_write = false;
    ~OpenFile() { if (file) nue_file_close(file); }
};

class Impl final : public NueStorage {
public:
    Impl() : id_(next_instance_.fetch_add(1)) {}
    ~Impl() override {
        std::lock_guard lock(m_);
        files_.clear();
        for (const auto& mount : mounts_) nue_vfs_unmount(mount.nue_root.c_str(), mount.native_path.c_str());
    }

    Status mount(const MountDesc& desc) override {
        const std::string root = path::fold(desc.root);
        if (root.empty()) return Status::invalid_argument;
        std::lock_guard lock(m_);
        std::string& nue_root = roots_[root];
        const bool fresh = nue_root.empty();
        if (fresh) nue_root = "nfsu2-" + std::to_string(id_) + "-" + safe_name(root);
        else if (!owned_.count(root)) return Status::invalid_argument;   // the root is a NUE root of the host's (use_nue_root): not stacked from here
        nue_mount_desc d;
        NUE_STRUCT_INIT(&d);
        d.root = nue_root.c_str();
        d.native_path = desc.native_path.c_str();
        d.flags = (desc.read_only ? NUE_MOUNT_READ_ONLY : 0) | (desc.create_directory ? NUE_MOUNT_CREATE_DIRECTORY : 0) | (desc.append ? NUE_MOUNT_APPEND : 0);
        // std::filesystem refuses a mount whose folder is missing: so does this one.
        if (!desc.create_directory && !directory_exists(desc.native_path)) { if (fresh) roots_.erase(root); return Status::not_found; }
        const nue_result r = nue_vfs_mount(&d);
        if (r < 0) { if (fresh) roots_.erase(root); return to_status(r); }
        owned_.insert(root);
        mounts_.push_back({nue_root, desc.native_path});
        return Status::ok;
    }
    Status use_nue_root(std::string_view root, std::string_view nue_root) override {
        const std::string folded = path::fold(root);
        const std::string target(nue_root);
        if (folded.empty() || !nue_vfs_has_root(target.c_str())) return Status::not_found;
        std::lock_guard lock(m_);
        if (owned_.count(folded)) return Status::already_exists;
        roots_[folded] = target;
        return Status::ok;
    }
    bool has_root(std::string_view root) override {
        std::lock_guard lock(m_);
        const auto it = roots_.find(path::fold(root));
        return it != roots_.end() && nue_vfs_has_root(it->second.c_str());
    }
    bool normalize(std::string_view p, std::string& out) override {
        const auto split = path::split_root(p);
        std::vector<std::string> segments;
        if (!path::normalize_relative(split.rest, segments)) return false;
        out = split.native ? path::join(segments) : split.root + ":" + path::join(segments);
        return true;
    }
    Result<std::string> resolve(std::string_view p, bool for_write) override {
        std::string v;
        const Status t = translate(p, v);
        if (t != Status::ok) return {t, {}};
        auto text = text_of([&](char* b, size_t c, size_t* n) { return nue_vfs_resolve(v.c_str(), for_write, b, c, n); });
        return text;
    }

    Result<FileHandle> open(std::string_view p, uint32_t flags) override {
        std::string v;
        const Status t = translate(p, v);
        if (t != Status::ok) return {t, {}};
        const bool want_write = flags & (open_flags::write | open_flags::append);
        if (flags & open_flags::create) {   // CreateFile does not make folders: the parent has to exist
            const size_t colon = v.find(':');
            const size_t start = colon == std::string::npos ? 0 : colon + 1;
            const size_t slash = v.find_last_of("/\\");
            if (slash != std::string::npos && slash > start && !nue_vfs_exists(v.substr(0, slash).c_str())) return {Status::not_found, {}};
        }
        auto file = std::make_shared<OpenFile>();
        const nue_result r = nue_file_open(v.c_str(), nue_open_flags_of(flags), &file->file);
        if (r < 0) return {to_status(r), {}};
        file->can_write = want_write;
        std::lock_guard lock(m_);
        const uint32_t id = next_++;
        files_[id] = std::move(file);
        return {Status::ok, FileHandle{id}};
    }
    Status close(FileHandle h) override {
        std::lock_guard lock(m_);
        return files_.erase(h.value) ? Status::ok : Status::invalid_argument;
    }
    Status read(FileHandle h, MutableBytes out, size_t& read) override {
        read = 0;
        auto f = file_of(h);
        if (!f) return Status::invalid_argument;
        std::lock_guard lock(f->m);
        const nue_result r = nue_file_read(f->file, out.data(), out.size(), &read);
        return r == NUE_ERR_END_OF_DATA ? Status::ok : to_status(r);
    }
    Status write(FileHandle h, Bytes data, size_t& written) override {
        written = 0;
        auto f = file_of(h);
        if (!f || !f->can_write) return Status::invalid_argument;
        std::lock_guard lock(f->m);
        const nue_result r = nue_file_write(f->file, data.data(), data.size(), &written);
        return r < 0 ? to_status(r) : written == data.size() ? Status::ok : Status::io_error;
    }
    Status read_at(FileHandle h, uint64_t offset, MutableBytes out, size_t& read) override {
        read = 0;
        auto f = file_of(h);
        if (!f) return Status::invalid_argument;
        const nue_result r = nue_file_read_at(f->file, offset, out.data(), out.size(), &read);
        return r == NUE_ERR_END_OF_DATA ? Status::ok : to_status(r);
    }
    Status write_at(FileHandle h, uint64_t offset, Bytes data, size_t& written) override {
        written = 0;
        auto f = file_of(h);
        if (!f || !f->can_write) return Status::invalid_argument;
        std::lock_guard lock(f->m);
        const nue_result r = nue_file_write_at(f->file, offset, data.data(), data.size(), &written);
        return r < 0 ? to_status(r) : written == data.size() ? Status::ok : Status::io_error;
    }
    Status seek(FileHandle h, int64_t offset, SeekOrigin origin, uint64_t& position) override {
        auto f = file_of(h);
        if (!f) return Status::invalid_argument;
        std::lock_guard lock(f->m);
        return to_status(nue_file_seek(f->file, offset, origin == SeekOrigin::set ? NUE_SEEK_SET : origin == SeekOrigin::current ? NUE_SEEK_CUR : NUE_SEEK_END, &position));
    }
    Status size(FileHandle h, uint64_t& out) override {
        auto f = file_of(h);
        if (!f) return Status::invalid_argument;
        std::lock_guard lock(f->m);
        return to_status(nue_file_size(f->file, &out));
    }
    Status set_size(FileHandle h, uint64_t size) override {
        auto f = file_of(h);
        if (!f || !f->can_write) return Status::invalid_argument;
        std::lock_guard lock(f->m);
        return to_status(nue_file_set_size(f->file, size));
    }
    Status flush(FileHandle h) override {
        auto f = file_of(h);
        if (!f) return Status::invalid_argument;
        std::lock_guard lock(f->m);
        return to_status(nue_file_flush(f->file));
    }

    Status stat(std::string_view p, StatInfo& out) override {
        std::string v;
        const Status t = translate(p, v);
        if (t != Status::ok) return t;
        nue_stat st;
        NUE_STRUCT_INIT(&st);
        const nue_result r = nue_vfs_stat(v.c_str(), &st);
        if (r < 0) return to_status(r);
        out = StatInfo{};
        out.kind = kind_of(st.kind);
        out.size = out.kind == EntryKind::file ? st.size : 0;
        out.modified_unix_ms = st.modified_unix_ms;
        out.created_unix_ms = st.created_unix_ms;
        out.accessed_unix_ms = st.modified_unix_ms;
        out.read_only = st.read_only;
        return Status::ok;
    }
    Status create_directory(std::string_view p) override {
        std::string v;
        const Status t = translate(p, v);
        return t != Status::ok ? t : to_status(nue_vfs_create_directory(v.c_str()));
    }
    Status remove(std::string_view p) override {
        std::string v;
        const Status t = translate(p, v);
        if (t != Status::ok) return t;
        const nue_result r = nue_vfs_remove(v.c_str());
        if (r < 0) {   // a folder that still has entries is refused as the std storage refuses it
            nue_stat st;
            NUE_STRUCT_INIT(&st);
            if (nue_vfs_stat(v.c_str(), &st) == NUE_OK && st.kind == NUE_ENTRY_DIRECTORY) {
                bool any = false;
                nue_vfs_list(v.c_str(), [](void* user, const nue_dir_entry*) -> nue_bool { *static_cast<bool*>(user) = true; return NUE_FALSE; }, &any);
                if (any) return Status::invalid_argument;
            }
        }
        return to_status(r);
    }
    Status rename(std::string_view from, std::string_view to) override {
        std::string a, b;
        Status t = translate(from, a);
        if (t == Status::ok) t = translate(to, b);
        return t != Status::ok ? t : to_status(nue_vfs_rename(a.c_str(), b.c_str()));
    }
    Status list(std::string_view p, std::vector<DirEntry>& out) override {
        out.clear();
        std::string v;
        const Status t = translate(p, v);
        if (t != Status::ok) return t;
        struct Sink { std::vector<DirEntry>* out; } sink{&out};
        const nue_result r = nue_vfs_list(v.c_str(), [](void* user, const nue_dir_entry* e) -> nue_bool {
            DirEntry entry;
            entry.name = e->name;
            entry.info.kind = kind_of(e->kind);
            entry.info.size = e->kind == NUE_ENTRY_FILE ? e->size : 0;
            entry.info.modified_unix_ms = entry.info.created_unix_ms = entry.info.accessed_unix_ms = e->modified_unix_ms;
            static_cast<Sink*>(user)->out->push_back(std::move(entry));
            return NUE_TRUE;
        }, &sink);
        return to_status(r);
    }

private:
    struct MountRecord { std::string nue_root, native_path; };

    static std::string safe_name(const std::string& root) {
        std::string s;
        for (char c : root) s += (std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-') ? c : '_';
        return s;
    }
    static bool directory_exists(const std::string& native) {
        nue_stat st;
        NUE_STRUCT_INIT(&st);
        return nue_vfs_stat(native.c_str(), &st) == NUE_OK && st.kind == NUE_ENTRY_DIRECTORY;   // a native path: stat passes it through
    }
    // The port's path as NUE's: the root renamed to this storage's own; a native path as it is.
    Status translate(std::string_view p, std::string& out) {
        const auto split = path::split_root(p);
        if (split.native) { out = std::string(p); return Status::ok; }
        std::lock_guard lock(m_);
        const auto it = roots_.find(split.root);
        if (it == roots_.end()) return Status::not_found;
        out = it->second + ":" + split.rest;
        return Status::ok;
    }
    std::shared_ptr<OpenFile> file_of(FileHandle h) {
        std::lock_guard lock(m_);
        const auto it = files_.find(h.value);
        return it == files_.end() ? nullptr : it->second;
    }

    static inline std::atomic<uint32_t> next_instance_{1};
    const uint32_t id_;
    std::mutex m_;
    std::map<std::string, std::string> roots_;      // folded root of the port -> NUE root
    std::set<std::string> owned_;                   // the roots this storage mounted itself
    std::vector<MountRecord> mounts_;
    std::map<uint32_t, std::shared_ptr<OpenFile>> files_;
    uint32_t next_ = 1;
};

}  // namespace

std::unique_ptr<NueStorage> make_nue_storage() { return std::make_unique<Impl>(); }

}  // namespace nfsu2::platform::nue_backend
