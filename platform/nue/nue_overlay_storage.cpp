#include "platform/nue/nue_overlay_storage.hpp"
#include "platform/nue/nue_storage.hpp"
#include "platform/storage_path.hpp"
#include <algorithm>

namespace nfsu2::platform::nue_backend {
namespace {
constexpr uint32_t kTopHandleBit = 0x40000000u;
constexpr uint32_t kPackHandleBit = 0x80000000u;

class Overlay final : public Storage {
public:
    Overlay(std::unique_ptr<Storage> below, std::unique_ptr<NueStorage> top, std::string game_root) : below_(std::move(below)), top_(std::move(top)), root_(path::fold(game_root)) {}

    Status mount(const MountDesc& d) override { return below_->mount(d); }
    bool has_root(std::string_view r) override { return below_->has_root(r); }
    bool normalize(std::string_view p, std::string& out) override { return below_->normalize(p, out); }
    Result<std::string> resolve(std::string_view p, bool w) override { return below_->resolve(p, w); }

    Result<FileHandle> open(std::string_view p, uint32_t flags) override {
        if (!(flags & (open_flags::write | open_flags::append | open_flags::create | open_flags::truncate))) {
            std::string t;
            StatInfo st;
            if (top_path(p, t) && top_->stat(t, st) == Status::ok && st.kind == EntryKind::file) {
                auto h = top_->open(t, flags);
                if (h) return {Status::ok, FileHandle{h.value.value | kTopHandleBit}};
            }
        }
        return below_->open(p, flags);
    }
    Status close(FileHandle h) override { return is_top(h) ? top_->close(untag(h)) : below_->close(h); }
    Status read(FileHandle h, MutableBytes out, size_t& n) override { return is_top(h) ? top_->read(untag(h), out, n) : below_->read(h, out, n); }
    Status write(FileHandle h, Bytes d, size_t& n) override { return is_top(h) ? (n = 0, Status::invalid_argument) : below_->write(h, d, n); }
    Status read_at(FileHandle h, uint64_t o, MutableBytes out, size_t& n) override { return is_top(h) ? top_->read_at(untag(h), o, out, n) : below_->read_at(h, o, out, n); }
    Status write_at(FileHandle h, uint64_t o, Bytes d, size_t& n) override { return is_top(h) ? (n = 0, Status::invalid_argument) : below_->write_at(h, o, d, n); }
    Status seek(FileHandle h, int64_t o, SeekOrigin w, uint64_t& pos) override { return is_top(h) ? top_->seek(untag(h), o, w, pos) : below_->seek(h, o, w, pos); }
    Status size(FileHandle h, uint64_t& out) override { return is_top(h) ? top_->size(untag(h), out) : below_->size(h, out); }
    Status set_size(FileHandle h, uint64_t s) override { return is_top(h) ? Status::invalid_argument : below_->set_size(h, s); }
    Status flush(FileHandle h) override { return is_top(h) ? Status::ok : below_->flush(h); }

    Status stat(std::string_view p, StatInfo& out) override {
        std::string t;
        StatInfo st;
        if (top_path(p, t) && top_->stat(t, st) == Status::ok && st.kind == EntryKind::file) { out = st; out.read_only = true; return Status::ok; }
        return below_->stat(p, out);
    }
    Status create_directory(std::string_view p) override { return below_->create_directory(p); }
    Status remove(std::string_view p) override { return below_->remove(p); }
    Status rename(std::string_view a, std::string_view b) override { return below_->rename(a, b); }
    Status list(std::string_view p, std::vector<DirEntry>& out) override {
        const Status s = below_->list(p, out);
        std::string t;
        std::vector<DirEntry> mine;
        if (!top_path(p, t) || top_->list(t, mine) != Status::ok) return s;
        if (s != Status::ok) out.clear();
        for (auto& e : mine) {
            const std::string key = path::fold(e.name);
            const auto same = std::find_if(out.begin(), out.end(), [&](const DirEntry& o) { return path::fold(o.name) == key; });
            if (same == out.end()) out.push_back(std::move(e));
            else if (e.info.kind == EntryKind::file && same->info.kind == EntryKind::file) *same = std::move(e);
        }
        return Status::ok;
    }

private:
    static bool is_top(FileHandle h) { return (h.value & kTopHandleBit) && !(h.value & kPackHandleBit); }
    static FileHandle untag(FileHandle h) { return FileHandle{h.value & ~kTopHandleBit}; }
    // The same relative path on the folder's own storage ("data:" there), for a path of the game's root.
    bool top_path(std::string_view p, std::string& out) const {
        const auto split = path::split_root(p);
        if (split.native || split.root != root_) return false;
        out = "data:" + split.rest;
        return true;
    }
    std::unique_ptr<Storage> below_;
    std::unique_ptr<NueStorage> top_;
    std::string root_;
};
}  // namespace

std::unique_ptr<Storage> make_overlay_storage(std::unique_ptr<Storage> below, const std::string& mods_folder, std::string* error, const std::string& game_root) {
    auto top = make_nue_storage();
    MountDesc m;
    m.root = "data";
    m.native_path = mods_folder;
    m.read_only = true;
    if (top->mount(m) != Status::ok) { if (error) *error = "the mods folder '" + mods_folder + "' is not a folder"; return nullptr; }
    return std::make_unique<Overlay>(std::move(below), std::move(top), game_root);
}

}  // namespace nfsu2::platform::nue_backend
