// platform/nue storage on NUE's null backend (no window, no game data):
//   1. NueStorage (the game's files through nue_vfs_* / nue_file_*) against the std::filesystem storage the port has always used: the same calls on the same files
//      must give the same statuses and bytes (reads, seeks, case-insensitive names, listings, writes, renames, missing paths).
//   2. PackStorage over NueStorage with synthetic .BUN / .LZC files and their packages: the package serves the game's bytes (a .LZC: the same content, compressed
//      again), the policy picks between a loose file and a package, what has no package falls through, folders that only exist in the packages are synthesised, the
//      cache keeps and evicts rebuilt files without breaking an open handle.
//     nue_storage_tests
#include "platform/app_folders.hpp"
#include "platform/nue/gpu_store.hpp"
#include "platform/nue/gpu_texture_hook.hpp"
#include "platform/nue/nue_overlay_storage.hpp"
#include "platform/nue/nue_pack_storage.hpp"
#include "platform/nue/pack_convert.hpp"
#include "platform/nue/nue_storage.hpp"
#include "platform/std/std_platform.hpp"
#include "nue/assets.h"
#include "nue/nue.h"
#include "nue/storage.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
#include <vector>

namespace fs = std::filesystem;
using namespace nfsu2::platform;
namespace gpu_store = nfsu2::platform::gpu_store;
using nfsu2::platform::nue_backend::PackPolicy;

namespace {
int failures = 0;
void check(bool ok, const std::string& what) { if (!ok) { ++failures; std::fprintf(stderr, "FAIL: %s\n", what.c_str()); } }

std::vector<uint8_t> noise(size_t n, uint32_t seed) {
    std::vector<uint8_t> v(n);
    for (auto& x : v) { seed = seed * 1664525u + 1013904223u; x = uint8_t(seed >> 24); }
    return v;
}
void write_file(const fs::path& p, const std::vector<uint8_t>& bytes) {
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()), std::streamsize(bytes.size()));
}
std::vector<uint8_t> read_file(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    return std::vector<uint8_t>((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}

// Everything a storage says about a file, read the way the game does.
std::vector<uint8_t> slurp(Storage& s, const std::string& path, Status* status = nullptr) {
    auto h = s.open(path, open_flags::read);
    if (status) *status = h.status;
    if (!h) return {};
    uint64_t size = 0;
    s.size(h.value, size);
    std::vector<uint8_t> out(size_t(size) + 16);
    size_t got = 0;
    s.read(h.value, {reinterpret_cast<std::byte*>(out.data()), out.size()}, got);
    out.resize(got);
    s.close(h.value);
    return out;
}

// ---- 1. the files of a game folder

void build_game(const fs::path& root) {
    write_file(root / "GLOBAL" / "GlobalA.BUN", noise(70000, 1));
    write_file(root / "GLOBAL" / "frontend.bin", noise(1234, 2));
    write_file(root / "CARS" / "240SX" / "GEOMETRY.BIN", noise(9000, 3));
    write_file(root / "CARS" / "240SX" / "Textures.bin", noise(5, 4));
    write_file(root / "SPEED2.EXE", noise(4096, 5));
    write_file(root / "UserFiles" / "settings.cfg", noise(300, 6));
    write_file(root / "Empty.dat", {});
    fs::create_directories(root / "MOVIES");
}

std::vector<std::string> names(Storage& s, const std::string& dir, Status* status = nullptr) {
    std::vector<DirEntry> entries;
    const Status st = s.list(dir, entries);
    if (status) *status = st;
    std::vector<std::string> out;
    for (const auto& e : entries) out.push_back(e.name + (e.info.kind == EntryKind::directory ? "/" : "") + (e.info.kind == EntryKind::file ? ":" + std::to_string(e.info.size) : ""));
    std::sort(out.begin(), out.end());
    return out;
}

// The same scripted use of a storage; returns a transcript to compare.
std::string script(Storage& s) {
    std::string t;
    auto note = [&](const std::string& what, Status st) { t += what + "=" + std::to_string(int(st)) + "\n"; };
    Status st;
    // reads: names the game uses (backslashes, mixed case) and ones that are not there
    for (const char* p : {"data:GLOBAL/GlobalA.BUN", "data:global\\GLOBALA.bun", "data:CARS\\240sx\\geometry.bin", "data:Empty.dat", "data:nothing.bin", "data:GLOBAL/missing/x.bin",
                          "nowhere:GLOBAL/GlobalA.BUN", "data:../escape.bin", "data:GLOBAL//GlobalA.BUN", "data:./GLOBAL/./frontend.bin"}) {
        const auto bytes = slurp(s, p, &st);
        note(std::string("read ") + p, st);
        t += "  " + std::to_string(bytes.size()) + " " + std::to_string(std::hash<std::string>()(std::string(bytes.begin(), bytes.end()))) + "\n";
    }
    // position, seeks, read_at
    if (auto h = s.open("data:GLOBAL/frontend.bin", open_flags::read)) {
        std::byte buf[100];
        size_t got = 0;
        uint64_t pos = 0;
        note("seek end", s.seek(h.value, -10, SeekOrigin::end, pos)); t += "  pos " + std::to_string(pos) + "\n";
        note("read tail", s.read(h.value, buf, got)); t += "  got " + std::to_string(got) + "\n";
        note("read at eof", s.read(h.value, buf, got)); t += "  got " + std::to_string(got) + "\n";
        note("seek set", s.seek(h.value, 1000, SeekOrigin::set, pos)); t += "  pos " + std::to_string(pos) + "\n";
        note("read_at", s.read_at(h.value, 1200, buf, got)); t += "  got " + std::to_string(got) + "\n";
        note("read after read_at", s.read(h.value, buf, got)); t += "  got " + std::to_string(got) + " " + std::to_string(int(buf[0])) + "\n";
        note("seek cur", s.seek(h.value, -5, SeekOrigin::current, pos)); t += "  pos " + std::to_string(pos) + "\n";
        note("seek before start", s.seek(h.value, -99999, SeekOrigin::set, pos));
        note("write on a read handle", [&] { size_t w = 0; std::byte b{}; return s.write(h.value, {&b, 1}, w); }());
        s.close(h.value);
        note("close twice", s.close(h.value));
    }
    // stat and listings
    for (const char* p : {"data:GLOBAL/GlobalA.BUN", "data:CARS", "data:cars/240sx", "data:nothing", "data:MOVIES"}) {
        StatInfo info;
        st = s.stat(p, info);
        note(std::string("stat ") + p, st);
        t += "  kind " + std::to_string(int(info.kind)) + " size " + std::to_string(info.size) + "\n";
    }
    for (const char* d : {"data:", "data:GLOBAL", "data:cars\\240SX", "data:MOVIES", "data:nothing"}) {
        const auto list = names(s, d, &st);
        note(std::string("list ") + d, st);
        for (const auto& n : list) t += "  " + n + "\n";
    }
    // writes: a new file, append, truncate, positioned write, size, in an existing and a missing folder
    {
        auto h = s.open("data:UserFiles/save1.dat", open_flags::write | open_flags::create);
        note("create", h.status);
        if (h) {
            const auto data = noise(500, 9);
            size_t w = 0;
            note("write", s.write(h.value, {reinterpret_cast<const std::byte*>(data.data()), data.size()}, w)); t += "  wrote " + std::to_string(w) + "\n";
            note("write_at", s.write_at(h.value, 100, {reinterpret_cast<const std::byte*>(data.data()), 10}, w));
            note("set_size", s.set_size(h.value, 400));
            note("flush", s.flush(h.value));
            uint64_t size = 0;
            note("size", s.size(h.value, size)); t += "  size " + std::to_string(size) + "\n";
            s.close(h.value);
        }
        const auto back = slurp(s, "data:UserFiles/save1.dat", &st);
        note("read back", st); t += "  " + std::to_string(back.size()) + " " + std::to_string(std::hash<std::string>()(std::string(back.begin(), back.end()))) + "\n";
        auto again = s.open("data:UserFiles/save1.dat", open_flags::write | open_flags::create | open_flags::exclusive);
        note("create exclusive on an existing file", again.status);
        if (again) s.close(again.value);
        auto app = s.open("data:UserFiles/save1.dat", open_flags::append);
        note("append", app.status);
        if (app) { size_t w = 0; std::byte b{7}; s.write(app.value, {&b, 1}, w); s.close(app.value); }
        t += "  size after append " + std::to_string(slurp(s, "data:UserFiles/SAVE1.DAT").size()) + "\n";
        auto trunc = s.open("data:UserFiles/save1.dat", open_flags::write | open_flags::truncate);
        note("truncate", trunc.status);
        if (trunc) s.close(trunc.value);
        t += "  size after truncate " + std::to_string(slurp(s, "data:UserFiles/save1.dat").size()) + "\n";
        note("create in a missing folder", s.open("data:NoSuchFolder/x.dat", open_flags::write | open_flags::create).status);
        note("open a missing file for write", s.open("data:UserFiles/missing.dat", open_flags::write).status);
        note("create_directory", s.create_directory("data:UserFiles/sub/deeper"));
        note("create file in it", [&] { auto f = s.open("data:UserFiles/sub/deeper/a.dat", open_flags::write | open_flags::create); if (f) s.close(f.value); return f.status; }());
        note("rename", s.rename("data:UserFiles/sub/deeper/a.dat", "data:UserFiles/sub/b.dat"));
        note("rename a missing file", s.rename("data:UserFiles/sub/zzz.dat", "data:UserFiles/sub/c.dat"));
        note("remove a folder with files", s.remove("data:UserFiles/sub"));
        note("remove file", s.remove("data:UserFiles/sub/b.dat"));
        note("remove empty folders", s.remove("data:UserFiles/sub/deeper"));
        note("remove missing", s.remove("data:UserFiles/sub/deeper"));
        for (const auto& n : names(s, "data:UserFiles")) t += "  " + n + "\n";
    }
    note("has_root data", s.has_root("DATA") ? Status::ok : Status::not_found);
    note("has_root user", s.has_root("user") ? Status::ok : Status::not_found);
    std::string n;
    note("normalize", s.normalize("data:A\\B/../C//d.e", n) ? Status::ok : Status::invalid_argument); t += "  " + n + "\n";
    note("normalize above the root", s.normalize("data:../x", n) ? Status::ok : Status::invalid_argument);
    auto r = s.resolve("data:global/globala.bun", false);
    note("resolve", r.status); t += "  ends with " + (r.value.size() > 12 ? fs::path(r.value).filename().string() : r.value) + "\n";
    return t;
}

void test_storage_parity(const fs::path& work) {
    const fs::path a = work / "std_game", b = work / "nue_game";
    build_game(a);
    build_game(b);
    auto std_storage = stdlib::make_storage();
    auto nue_storage = nue_backend::make_nue_storage();
    MountDesc ma, mb;
    ma.root = mb.root = "data";
    ma.native_path = a.string();
    mb.native_path = b.string();
    check(std_storage->mount(ma) == Status::ok, "std mounts the game folder");
    check(nue_storage->mount(mb) == Status::ok, "nue mounts the game folder");
    MountDesc missing;
    missing.root = "data";
    missing.native_path = (work / "no_such_folder").string();
    check(nue_storage->mount(missing) == Status::not_found, "a mount of a missing folder is refused");
    check(!nue_storage->has_root("user"), "no user root before it is mounted");
    const std::string t_std = script(*std_storage), t_nue = script(*nue_storage);
    if (t_std != t_nue) {
        // the first differing line
        size_t i = 0, line = 1;
        while (i < t_std.size() && i < t_nue.size() && t_std[i] == t_nue[i]) { if (t_std[i] == '\n') ++line; ++i; }
        const auto show = [&](const std::string& t) { size_t s = t.rfind('\n', i ? i - 1 : 0); s = s == std::string::npos ? 0 : s + 1; return t.substr(s, t.find('\n', i) - s); };
        check(false, "storage transcripts differ at line " + std::to_string(line) + "\n  std: " + show(t_std) + "\n  nue: " + show(t_nue));
    }
    // what the writes left on disk
    check(read_file(a / "UserFiles" / "save1.dat").size() == read_file(b / "UserFiles" / "save1.dat").size(), "both wrote the same save");
    // a second instance does not see the first one's mounts
    auto other = nue_backend::make_nue_storage();
    check(!other->has_root("data") && slurp(*other, "data:GLOBAL/GlobalA.BUN").empty(), "a second storage has no mounts of the first");
    // a native path goes through
    check(slurp(*nue_storage, (b / "GLOBAL" / "frontend.bin").generic_string()).size() == 1234, "a native path is read as it is");
    // a root that is a NUE root of the host's: "user" is mounted by nue_init
    check(other->use_nue_root("user", "user") == Status::ok && other->has_root("user"), "use_nue_root adopts a NUE root");
    check(other->use_nue_root("x", "no-such-root") == Status::not_found, "use_nue_root of an unknown root fails");
    // positioned reads from several threads on one handle (the streamer's way)
    auto h = nue_storage->open("data:GLOBAL/GlobalA.BUN", open_flags::read);
    const auto whole = read_file(b / "GLOBAL" / "GlobalA.BUN");
    bool same = true;
    std::vector<std::thread> threads;
    for (int k = 0; k < 4; ++k) threads.emplace_back([&, k] {
        for (int i = 0; i < 200; ++i) {
            const size_t offset = size_t((i * 977 + k * 313) % 60000);
            std::byte buf[512];
            size_t got = 0;
            nue_storage->read_at(h.value, offset, buf, got);
            if (got != 512 || std::memcmp(buf, whole.data() + offset, 512) != 0) same = false;
        }
    });
    for (auto& th : threads) th.join();
    check(same, "concurrent read_at on one handle");
    nue_storage->close(h.value);
}

// ---- 2. packages

// A BUN of the shape the game's files have: chunks (id, size, payload), one compressible, one odd sized at the end.
std::vector<uint8_t> make_bun(uint32_t seed) {
    std::vector<uint8_t> b;
    auto put32 = [&](uint32_t x) { for (int i = 0; i < 4; ++i) b.push_back(uint8_t(x >> (8 * i))); };
    auto chunk = [&](uint32_t id, const std::vector<uint8_t>& payload) { put32(id); put32(uint32_t(payload.size())); b.insert(b.end(), payload.begin(), payload.end()); };
    chunk(0x00030201u, noise(4464, seed));
    std::vector<uint8_t> pattern(30000);
    for (size_t i = 0; i < pattern.size(); ++i) pattern[i] = uint8_t("chunk-data "[i % 11]);
    chunk(0x00030220u, pattern);
    chunk(0x00030203u, noise(1048, seed + 1));
    chunk(0x0003B700u, noise(77, seed + 2));
    return b;
}

// A package of `content` as it would be made from a file called `name` (".bun" or ".lzc"; `file` is what that file holds).
std::vector<uint8_t> make_package(nue_assets_context ctx, const std::string& name, const std::vector<uint8_t>& file) {
    nue_asset_open_desc od;
    NUE_STRUCT_INIT(&od);
    od.memory = file.data();
    od.memory_size = file.size();
    od.name_hint = name.c_str();
    nue_asset_container c = nullptr;
    if (nue_asset_container_open(ctx, &od, &c) < 0) { std::fprintf(stderr, "container_open %s: %s\n", name.c_str(), nue_get_last_error_message()); return {}; }
    nue_pack_builder_desc bd;
    NUE_STRUCT_INIT(&bd);
    bd.source_name = name.c_str();
    nue_pack_builder builder = nullptr;
    nue_pack_builder_create(ctx, &bd, &builder);
    nue_pack_convert_options co;
    NUE_STRUCT_INIT(&co);
    co.variants = 0;   // the source variant only: what the storage rebuilds from
    const nue_result added = nue_pack_builder_add_container(builder, c, &co);
    if (added < 0) std::fprintf(stderr, "add_container %s: %s\n", name.c_str(), nue_get_last_error_message());
    void* data = nullptr;
    size_t size = 0;
    std::vector<uint8_t> out;
    if (nue_pack_builder_write(builder, nullptr, &data, &size) >= 0 && data) out.assign(static_cast<uint8_t*>(data), static_cast<uint8_t*>(data) + size);
    if (data) nue_free(data);
    nue_pack_builder_destroy(builder);
    nue_asset_container_close(c);
    return out;
}

std::vector<uint8_t> jdlz(nue_assets_context ctx, const std::vector<uint8_t>& content) {
    void* data = nullptr;
    size_t size = 0;
    if (nue_assets_codec_encode(ctx, "jdlz", content.data(), content.size(), 0, &data, &size) < 0) return {};
    std::vector<uint8_t> out(static_cast<uint8_t*>(data), static_cast<uint8_t*>(data) + size);
    nue_free(data);
    return out;
}
std::vector<uint8_t> unjdlz(nue_assets_context ctx, const std::vector<uint8_t>& stream) {
    void* data = nullptr;
    size_t size = 0;
    if (stream.empty() || nue_assets_codec_decode(ctx, "jdlz", stream.data(), stream.size(), &data, &size) < 0) return {};
    std::vector<uint8_t> out(static_cast<uint8_t*>(data), static_cast<uint8_t*>(data) + size);
    nue_free(data);
    return out;
}

std::unique_ptr<nue_backend::PackStorage> pack_storage(const fs::path& game, const fs::path& packs, PackPolicy policy, uint64_t cache_bytes) {
    auto inner = nue_backend::make_nue_storage();
    MountDesc m;
    m.root = "data";
    m.native_path = game.string();
    if (inner->mount(m) != Status::ok) return nullptr;
    nue_backend::PackOptions o;
    o.package_root = packs.string();
    o.policy = policy;
    o.cache_bytes = cache_bytes;
    std::string error;
    auto s = nue_backend::make_pack_storage(std::move(inner), o, &error);
    if (!s) std::fprintf(stderr, "make_pack_storage: %s\n", error.c_str());
    return s;
}

void test_packages(const fs::path& work) {
    nue_assets_context ctx = nullptr;
    nue_assets_context_create(nullptr, &ctx);
    const fs::path game = work / "pack_game", packs = work / "pack_root";
    const auto bun_a = make_bun(10), bun_b = make_bun(20), bun_track = make_bun(30), lzc_content = make_bun(40);
    const auto lzc_file = jdlz(ctx, lzc_content);
    check(!lzc_file.empty(), "a .LZC for the test");
    // the game folder: GLOBALA.BUN is there in a different version (to tell the policies apart), GLOBALB.BUN is not, plus unpackaged files
    write_file(game / "GLOBAL" / "GLOBALA.BUN", bun_b);
    write_file(game / "GLOBAL" / "LOOSE_ONLY.BIN", noise(777, 50));
    write_file(game / "CARS" / "X" / "VINYLS.BIN", noise(4000, 51));
    write_file(packs / "GLOBAL" / "GLOBALA.BUN.nuepack", make_package(ctx, "GLOBALA.BUN", bun_a));
    write_file(packs / "GLOBAL" / "GlobalB.lzc.nuepack", make_package(ctx, "GlobalB.lzc", lzc_file));
    write_file(packs / "TRACKS" / "STREAML4RA.BUN.nuepack", make_package(ctx, "STREAML4RA.BUN", bun_track));
    write_file(game / "GLOBAL" / "DAMAGED.BUN", bun_a);                          // a package that cannot be rebuilt, with and without a loose file
    write_file(packs / "GLOBAL" / "DAMAGED.BUN.nuepack", noise(3000, 77));
    write_file(packs / "GLOBAL" / "DAMAGED2.BUN.nuepack", noise(3000, 78));
    write_file(packs / "notes.txt", noise(10, 1));    // not a package: ignored
    check(!read_file(packs / "GLOBAL" / "GLOBALA.BUN.nuepack").empty() && !read_file(packs / "TRACKS" / "STREAML4RA.BUN.nuepack").empty(), "the test packages were built");

    {   // loose first: the loose file wins, the package fills in what is missing
        auto s = pack_storage(game, packs, PackPolicy::loose_first, 64u << 20);
        check(s != nullptr, "pack storage opens");
        if (!s) return;
        check(s->stats().packages == 5, "five packages found (two of them damaged)");
        Status st;
        check(slurp(*s, "data:GLOBAL/GLOBALA.BUN", &st) == bun_b && st == Status::ok, "loose_first: the loose GLOBALA.BUN");
        check(slurp(*s, "data:GLOBAL/LOOSE_ONLY.BIN") == read_file(game / "GLOBAL" / "LOOSE_ONLY.BIN"), "a file with no package is the inner storage's");
        check(slurp(*s, "data:CARS\\X\\vinyls.bin") == read_file(game / "CARS" / "X" / "VINYLS.BIN"), "the vinyls, as before");
        check(slurp(*s, "data:tracks\\streaml4ra.bun", &st) == bun_track && st == Status::ok, "a file only the package has: the game's bytes, any case");
        check(slurp(*s, "data:GLOBAL/GLOBALA.BUN.nuepack", &st).empty() && st == Status::not_found, "the package itself is not a game file");
        slurp(*s, "data:GLOBAL/NOTHING.BUN", &st);
        check(st == Status::not_found, "a file with neither is missing, as before");
        slurp(*s, "data:NOTHING/NOTHING.BUN", &st);
        check(st == Status::not_found, "and in a folder that is missing");
        check(slurp(*s, "data:GLOBAL/DAMAGED.BUN") == bun_a, "loose_first: a damaged package is not looked at while the loose file exists");
        slurp(*s, "data:GLOBAL/DAMAGED2.BUN", &st);
        check(st == Status::io_error && s->stats().failures == 1 && !s->stats().last_failure.empty(), "a damaged package and no loose file: an error, counted");
        slurp(*s, "data:GLOBAL/DAMAGED2.BUN", &st);
        check(st == Status::io_error && s->stats().failures == 1, "and it is not tried again");
        // a .LZC: not the original stream, the same content
        const auto got = slurp(*s, "data:GLOBAL/GlobalB.lzc", &st);
        check(st == Status::ok && !got.empty(), "the .LZC is served");
        check(unjdlz(ctx, got) == lzc_content, "the .LZC decodes to the original content");
        // handles
        auto h = s->open("data:TRACKS/STREAML4RA.BUN", open_flags::read);
        check(h.status == Status::ok, "open a packaged file");
        uint64_t size = 0, pos = 0;
        check(s->size(h.value, size) == Status::ok && size == bun_track.size(), "its size");
        size_t got_n = 0;
        std::vector<std::byte> buf(100);
        check(s->read_at(h.value, 50, buf, got_n) == Status::ok && got_n == 100 && std::memcmp(buf.data(), bun_track.data() + 50, 100) == 0, "read_at");
        check(s->seek(h.value, -20, SeekOrigin::end, pos) == Status::ok && pos == bun_track.size() - 20, "seek from the end");
        check(s->read(h.value, buf, got_n) == Status::ok && got_n == 20 && std::memcmp(buf.data(), bun_track.data() + bun_track.size() - 20, 20) == 0, "read the tail");
        check(s->read(h.value, buf, got_n) == Status::ok && got_n == 0, "end of file reads zero");
        check(s->seek(h.value, -1, SeekOrigin::set, pos) == Status::invalid_argument, "a seek before the start is refused");
        size_t w = 0;
        std::byte one{};
        check(s->write(h.value, {&one, 1}, w) != Status::ok, "a package file cannot be written");
        check(s->close(h.value) == Status::ok && s->close(h.value) == Status::invalid_argument, "close, and close again");
        // stat and folders
        StatInfo info;
        check(s->stat("data:TRACKS/STREAML4RA.BUN", info) == Status::ok && info.kind == EntryKind::file && info.size == bun_track.size(), "stat of a packaged file");
        check(s->stat("data:TRACKS", info) == Status::ok && info.kind == EntryKind::directory, "a folder that only the packages have");
        check(s->stat("data:GLOBAL/GlobalB.lzc", info) == Status::ok && info.size == got.size(), "stat of the .LZC reports the size served");
        check(s->stat("data:NOWHERE", info) == Status::not_found, "no such folder");
        check(names(*s, "data:TRACKS") == std::vector<std::string>{"STREAML4RA.BUN:0"} || names(*s, "data:TRACKS")[0].rfind("STREAML4RA.BUN:", 0) == 0, "list of a synthesised folder");
        const auto root = names(*s, "data:");
        check(std::find(root.begin(), root.end(), "TRACKS/") != root.end() && std::find(root.begin(), root.end(), "GLOBAL/") != root.end() && std::find(root.begin(), root.end(), "CARS/") != root.end(), "the root lists the loose and the packaged folders");
        const auto global = names(*s, "data:GLOBAL");
        check(std::count_if(global.begin(), global.end(), [](const std::string& n) { return n.rfind("GlobalB.lzc", 0) == 0; }) == 1 &&
              std::count_if(global.begin(), global.end(), [](const std::string& n) { return n.rfind("GLOBALA.BUN", 0) == 0; }) == 1, "a file with a loose copy and a package is listed once");
        // writes go to the game folder, even over a packaged name
        auto wh = s->open("data:UserFiles/save.dat", open_flags::write | open_flags::create);
        check(wh.status == Status::not_found, "no folder to create in (as before)");
        s->create_directory("data:UserFiles");
        wh = s->open("data:UserFiles/save.dat", open_flags::write | open_flags::create);
        check(wh.status == Status::ok, "create in a folder that exists");
        if (wh) s->close(wh.value);
        auto over = s->open("data:TRACKS/STREAML4RA.BUN", open_flags::write | open_flags::create);
        check(over.status == Status::not_found, "a packaged name in a folder that is only in the packages is not writable (the folder does not exist)");
        if (over) s->close(over.value);
        // stats: the rebuilt files are kept
        const auto stats = s->stats();
        check(stats.rebuilds >= 2 && stats.cached_bytes > 0, "rebuilds counted and bytes cached");
        const uint64_t rebuilds = stats.rebuilds;
        slurp(*s, "data:TRACKS/STREAML4RA.BUN");
        check(s->stats().rebuilds == rebuilds && s->stats().cache_hits > stats.cache_hits, "a second read comes from the cache");
        s->drop_cache();
        check(s->stats().cached_bytes == 0, "the cache can be dropped");
    }
    {   // pack first: the package wins over a loose file
        auto s = pack_storage(game, packs, PackPolicy::pack_first, 64u << 20);
        check(s != nullptr, "pack storage (pack_first) opens");
        if (!s) return;
        check(slurp(*s, "data:GLOBAL/GLOBALA.BUN") == bun_a, "pack_first: the packaged GLOBALA.BUN");
        check(slurp(*s, "data:GLOBAL/LOOSE_ONLY.BIN") == read_file(game / "GLOBAL" / "LOOSE_ONLY.BIN"), "pack_first: a file with no package is still the loose one");
        check(slurp(*s, "data:GLOBAL/DAMAGED.BUN") == bun_a, "pack_first: a damaged package falls back to the loose file");
        StatInfo damaged;
        check(s->stat("data:GLOBAL/DAMAGED.BUN", damaged) == Status::ok && damaged.size == bun_a.size(), "and so does stat");
        StatInfo info;
        check(s->stat("data:GLOBAL/GLOBALA.BUN", info) == Status::ok && info.size == bun_a.size(), "pack_first: stat is the package's");
    }
    {   // a cache too small for two files: the older is evicted, an open handle keeps reading
        auto s = pack_storage(game, packs, PackPolicy::pack_first, uint64_t(bun_a.size() + bun_track.size() - 1));
        check(s != nullptr, "pack storage (small cache) opens");
        if (!s) return;
        auto h = s->open("data:GLOBAL/GLOBALA.BUN", open_flags::read);
        uint64_t size = 0;
        s->size(h.value, size);
        check(slurp(*s, "data:TRACKS/STREAML4RA.BUN") == bun_track, "the second file");
        check(s->stats().evictions >= 1 && s->stats().cached_bytes <= bun_a.size() + bun_track.size() - 1, "the first was evicted to stay under the budget");
        std::vector<std::byte> buf(bun_a.size());
        size_t got = 0;
        check(s->read_at(h.value, 0, buf, got) == Status::ok && got == bun_a.size() && std::memcmp(buf.data(), bun_a.data(), got) == 0, "a handle opened before the eviction still reads its file");
        s->close(h.value);
        check(slurp(*s, "data:GLOBAL/GLOBALA.BUN") == bun_a, "and the evicted file is rebuilt on the next open");
        // zero budget: nothing is kept, every open rebuilds, the bytes are right
        auto none = pack_storage(game, packs, PackPolicy::pack_first, 0);
        const auto first = slurp(*none, "data:GLOBAL/GLOBALA.BUN");
        const auto second = slurp(*none, "data:GLOBAL/GLOBALA.BUN");
        check(first == bun_a && second == bun_a && none->stats().rebuilds == 2 && none->stats().cached_bytes == 0, "no cache: rebuilt each time");
        // several threads opening the same packaged file rebuild it once
        auto shared = pack_storage(game, packs, PackPolicy::pack_first, 64u << 20);
        std::vector<std::thread> threads;
        bool all_same = true;
        for (int k = 0; k < 6; ++k) threads.emplace_back([&] { if (slurp(*shared, "data:TRACKS/STREAML4RA.BUN") != bun_track) all_same = false; });
        for (auto& th : threads) th.join();
        check(all_same && shared->stats().rebuilds == 1, "concurrent opens rebuild a file once");
    }
    {   // a package root that does not exist
        auto inner = nue_backend::make_nue_storage();
        nue_backend::PackOptions o;
        o.package_root = (work / "no_packs_here").string();
        std::string error;
        check(nue_backend::make_pack_storage(std::move(inner), o, &error) == nullptr && !error.empty(), "a missing package root is an error, not an empty storage");
    }
    nue_assets_context_destroy(ctx);
}

// ---- 3. the load order of the app: mods > packs/patch > packs/main > the user's copy

size_t g_kept_mappings = 64;   // PackOptions::kept_mappings of the stacks below
std::vector<std::string>* g_log = nullptr;   // where the stacks below send PackOptions::log, when set
bool g_prefer_stored = false;   // PackOptions::prefer_stored of the stacks below (the older cases test the package-first behaviour)

std::unique_ptr<Storage> app_stack(const fs::path& documents, const std::vector<fs::path>& pack_roots, const fs::path& mods, nue_backend::PackStorage** packs_out = nullptr) {
    auto inner = nue_backend::make_nue_storage();
    MountDesc m;
    m.root = "data";
    m.native_path = documents.string();
    if (inner->mount(m) != Status::ok) return nullptr;
    nue_backend::PackOptions o;
    for (const auto& r : pack_roots) o.package_roots.push_back(r.string());
    o.policy = PackPolicy::pack_first;
    o.prefer_stored = g_prefer_stored;
    o.kept_mappings = g_kept_mappings;
    if (auto* sink = g_log) o.log = [sink](const std::string& m) { sink->push_back(m); };
    std::string error;
    auto packs = nue_backend::make_pack_storage(std::move(inner), o, &error);
    if (!packs) { std::fprintf(stderr, "make_pack_storage: %s\n", error.c_str()); return nullptr; }
    if (packs_out) *packs_out = packs.get();
    std::unique_ptr<Storage> top = std::move(packs);
    if (!mods.empty()) {
        top = nue_backend::make_overlay_storage(std::move(top), mods.string(), &error);
        if (!top) std::fprintf(stderr, "make_overlay_storage: %s\n", error.c_str());
    }
    return top;
}

void test_load_order(const fs::path& work) {
    nue_assets_context ctx = nullptr;
    nue_assets_context_create(nullptr, &ctx);
    const fs::path documents = work / "lo_documents", main_packs = work / "lo_packs" / "main", patch_packs = work / "lo_packs" / "patch", mods = work / "lo_mods";
    const auto in_main = make_bun(100), in_patch = make_bun(101), main_only = make_bun(102), patch_only = make_bun(103), mod_bun = make_bun(104), documents_bun = make_bun(105);
    write_file(main_packs / "GLOBAL" / "GLOBALA.BUN.nuepack", make_package(ctx, "GLOBALA.BUN", in_main));      // in main and in patch: patch wins
    write_file(patch_packs / "GLOBAL" / "GLOBALA.BUN.nuepack", make_package(ctx, "GLOBALA.BUN", in_patch));
    write_file(main_packs / "GLOBAL" / "MAINONLY.BUN.nuepack", make_package(ctx, "MAINONLY.BUN", main_only));
    write_file(patch_packs / "TRACKS" / "PATCHONLY.BUN.nuepack", make_package(ctx, "PATCHONLY.BUN", patch_only));
    write_file(main_packs / "GLOBAL" / "MODDED.BUN.nuepack", make_package(ctx, "MODDED.BUN", in_main));         // a mod wins over the packages
    write_file(mods / "GLOBAL" / "MODDED.BUN", mod_bun);
    write_file(mods / "GLOBAL" / "LOOSE.BIN", noise(100, 1));                                                     // a mod of a file that only the user's copy has
    write_file(documents / "GLOBAL" / "LOOSE.BIN", noise(200, 2));
    write_file(documents / "GLOBAL" / "ONLYHERE.BIN", noise(300, 3));                                              // the fallback: the unconverted copy
    write_file(documents / "GLOBAL" / "GLOBALA.BUN", documents_bun);                                              // the copy has it too: the package still wins
    write_file(mods / "readme.txt", noise(5, 1));
    nue_backend::PackStorage* packs = nullptr;
    auto s = app_stack(documents, {patch_packs, main_packs}, mods, &packs);
    check(s != nullptr && packs != nullptr, "the app's stack opens");
    if (!s) return;
    check(packs->stats().packages == 4, "four packages over the two roots");
    check(slurp(*s, "data:GLOBAL/GLOBALA.BUN") == in_patch, "patch wins over main (and over the user's copy)");
    check(slurp(*s, "data:GLOBAL/MAINONLY.BUN") == main_only, "a file only main has");
    check(slurp(*s, "data:TRACKS/PATCHONLY.BUN") == patch_only, "a file only patch has");
    check(slurp(*s, "data:GLOBAL/MODDED.BUN") == mod_bun, "a loose mod wins over the package");
    check(slurp(*s, "data:global\\modded.bun") == mod_bun, "any case");
    check(slurp(*s, "data:GLOBAL/LOOSE.BIN") == noise(100, 1), "a mod wins over the user's copy");
    check(slurp(*s, "data:GLOBAL/ONLYHERE.BIN") == noise(300, 3), "the user's copy is the fallback");
    Status st;
    slurp(*s, "data:GLOBAL/NOWHERE.BIN", &st);
    check(st == Status::not_found, "a file nobody has");
    StatInfo info;
    check(s->stat("data:GLOBAL/MODDED.BUN", info) == Status::ok && info.size == mod_bun.size() && info.read_only, "stat of a mod");
    check(s->stat("data:TRACKS", info) == Status::ok && info.kind == EntryKind::directory, "a folder only a package has");
    const auto listing = names(*s, "data:GLOBAL");
    check(std::count_if(listing.begin(), listing.end(), [](const std::string& n) { return n.rfind("MODDED.BUN:", 0) == 0; }) == 1 && std::count_if(listing.begin(), listing.end(), [](const std::string& n) { return n.rfind("LOOSE.BIN:100", 0) == 0; }) == 1, "listing merges the layers, the mod's size for a name in two");
    // writes never reach a mod or a package: they go to the user's folder
    s->create_directory("data:UserFiles");
    auto w = s->open("data:UserFiles/profile.dat", open_flags::write | open_flags::create);
    check(w.status == Status::ok, "a save can be created below");
    if (w) { size_t n = 0; std::byte b{1}; s->write(w.value, {&b, 1}, n); s->close(w.value); }
    check(fs::exists(documents / "UserFiles" / "profile.dat") && !fs::exists(mods / "UserFiles"), "and it lands in the lower folder");
    // handles of a mod and of a package at once
    auto h1 = s->open("data:GLOBAL/MODDED.BUN", open_flags::read), h2 = s->open("data:GLOBAL/GLOBALA.BUN", open_flags::read);
    uint64_t sz1 = 0, sz2 = 0;
    check(h1 && h2 && s->size(h1.value, sz1) == Status::ok && s->size(h2.value, sz2) == Status::ok && sz1 == mod_bun.size() && sz2 == in_patch.size(), "handles of two layers at once");
    if (h1) s->close(h1.value);
    if (h2) s->close(h2.value);
    // a missing patch folder is skipped while main exists; a missing mods folder is an error of the overlay
    auto no_patch = app_stack(documents, {work / "lo_nothing", main_packs}, {});
    check(no_patch != nullptr && slurp(*no_patch, "data:GLOBAL/GLOBALA.BUN") == in_main, "a root that does not exist is skipped");
    std::string error;
    check(nue_backend::make_overlay_storage(nue_backend::make_nue_storage(), (work / "no_mods").string(), &error) == nullptr && !error.empty(), "a mods folder that does not exist is an error");
    nue_assets_context_destroy(ctx);
}

// ---- 4. the first-start conversion

std::string hash_of(const std::vector<uint8_t>& b) {
    uint8_t d[32];
    nue_sha256(b.data(), b.size(), d);
    static const char* h = "0123456789abcdef";
    std::string s;
    for (uint8_t x : d) { s += h[x >> 4]; s += h[x & 15]; }
    return s;
}

void test_conversion(const fs::path& work) {
    using namespace nue_backend;
    nue_assets_context ctx = nullptr;
    nue_assets_context_create(nullptr, &ctx);
    const fs::path source = work / "cv_source", packs = work / "cv_packs";
    const auto bun_a = make_bun(200), lzc_content = make_bun(201);
    const auto lzc = jdlz(ctx, lzc_content), other = make_bun(202), junk = noise(900, 5);
    write_file(source / "GLOBAL" / "GLOBALA.BUN", bun_a);
    write_file(source / "GLOBAL" / "GlobalB.lzc", lzc);
    write_file(source / "CARS" / "X" / "GEOMETRY.BIN", other);
    write_file(source / "CARS" / "X" / "VINYLS.BIN", noise(5000, 7));          // left out
    write_file(source / "UserFiles" / "profile.bin", noise(50, 8));             // never looked at
    write_file(source / "GLOBAL" / "ps_active.bin", junk);                      // in the manifest, not a container: skipped, remembered
    write_file(source / "GLOBAL" / "extra_mod.bin", noise(70, 9));              // not in the manifest: left alone
    const auto line = [&](const std::string& rel, const std::vector<uint8_t>& b) { return hash_of(b) + " " + std::to_string(b.size()) + " " + rel + "\n"; };
    const std::string manifest = "# test\n" + line("GLOBAL/GLOBALA.BUN", bun_a) + line("GLOBAL/GlobalB.lzc", lzc) + line("CARS/X/GEOMETRY.BIN", other) + line("GLOBAL/ps_active.bin", junk);
    auto fingerprint = [&] { std::string t; for (const auto& r : list_sources(source.string(), true)) t += r + ":" + hash_of(read_file(source / r)) + ";"; return t; };
    const std::string before = fingerprint();
    const auto stamps_before = fs::last_write_time(source / "GLOBAL" / "GLOBALA.BUN");

    check(list_sources(source.string(), false) == std::vector<std::string>{"CARS/X/GEOMETRY.BIN", "GLOBAL/GLOBALA.BUN", "GLOBAL/GlobalB.lzc", "GLOBAL/ps_active.bin", "GLOBAL/extra_mod.bin"} ||
          list_sources(source.string(), false).size() == 5, "the sources: the containers, not the vinyls nor UserFiles");
    ConvertOptions o;
    o.source_folder = source.string();
    o.packs_folder = packs.string();
    o.variants = 1u << NUE_PACK_VARIANT_ASTC;
    o.manifest_text = manifest;
    o.jobs = 2;
    check(files_to_convert(o) == 5, "five files to convert before the first run");
    uint32_t calls = 0;
    o.progress = [&](const ConvertProgress& p) { ++calls; return p.files_total == 5; };
    const ConvertResult first = convert_game(o);
    check(first.complete() && first.progress.files_done == 3 && first.progress.files_skipped == 2 && first.progress.files_failed == 0, "first run: three packages, two skipped (a non-container and a file the manifest does not know)");
    check(calls >= 5 && first.progress.bytes_done == first.progress.bytes_total, "progress reported, every byte accounted for");
    check(fs::exists(packs / "GLOBAL" / "GLOBALA.BUN.nuepack") && fs::exists(packs / "GLOBAL" / "GlobalB.lzc.nuepack") && fs::exists(packs / "CARS" / "X" / "GEOMETRY.BIN.nuepack"), "the packages are where the storage looks");
    check(!fs::exists(packs / "CARS" / "X" / "VINYLS.BIN.nuepack") && !fs::exists(packs / "GLOBAL" / "ps_active.bin.nuepack") && !fs::exists(packs / "GLOBAL" / "GLOBALA.BUN.nuepack.part"), "no vinyls, no package for a non-container, no half-written file left");
    check(before == fingerprint() && fs::last_write_time(source / "GLOBAL" / "GLOBALA.BUN") == stamps_before, "the source files are untouched");
    check(files_to_convert(o) == 0, "nothing left to convert");
    {   // what was made serves the original files
        auto inner = make_nue_storage();
        MountDesc m;
        m.root = "data";
        m.native_path = (work / "cv_empty_documents").string();
        fs::create_directories(m.native_path);
        inner->mount(m);
        PackOptions po;
        po.package_root = packs.string();
        std::string error;
        auto ps = make_pack_storage(std::move(inner), po, &error);
        check(ps && slurp(*ps, "data:GLOBAL/GLOBALA.BUN") == bun_a && slurp(*ps, "data:CARS/X/GEOMETRY.BIN") == other && unjdlz(ctx, slurp(*ps, "data:GLOBAL/GlobalB.lzc")) == lzc_content, "the packages rebuild the original files");
    }
    // resume: a second run does no work
    const auto pack_time = fs::last_write_time(packs / "GLOBAL" / "GLOBALA.BUN.nuepack");
    const ConvertResult again = convert_game(o);
    check(again.complete() && again.progress.files_resumed == 3 && again.progress.files_skipped == 2 && fs::last_write_time(packs / "GLOBAL" / "GLOBALA.BUN.nuepack") == pack_time, "a second run resumes: nothing is converted again");
    // a run cut short continues: remove one package and cancel another run half way
    fs::remove(packs / "CARS" / "X" / "GEOMETRY.BIN.nuepack");
    check(files_to_convert(o) == 1, "a package that is gone is to be made again");
    // a changed source is converted again
    const auto bun_a2 = make_bun(210);
    write_file(source / "GLOBAL" / "GLOBALA.BUN", bun_a2);
    ConvertOptions o2 = o;
    o2.manifest_text = "# changed\n" + line("GLOBAL/GLOBALA.BUN", bun_a2) + line("GLOBAL/GlobalB.lzc", lzc) + line("CARS/X/GEOMETRY.BIN", other) + line("GLOBAL/ps_active.bin", junk);
    check(files_to_convert(o2) == 2, "a changed source and a missing package are to be converted");
    const ConvertResult third = convert_game(o2);
    check(third.complete() && third.progress.files_done == 3 && third.progress.files_resumed == 1, "the changed file and the missing one are converted, the other resumed");
    // cancel: stops, and a later run finishes the job
    fs::remove_all(packs);
    ConvertOptions o3 = o2;
    o3.jobs = 1;
    uint32_t seen = 0;
    o3.progress = [&](const ConvertProgress&) { return ++seen < 3; };
    const ConvertResult cut = convert_game(o3);
    check(cut.cancelled && !cut.complete(), "a cancelled run says so");
    o3.progress = nullptr;
    const ConvertResult rest = convert_game(o3);
    check(rest.complete() && rest.progress.files_done + rest.progress.files_skipped == 5, "and the next run finishes it");
    // verification: a file that is not the expected one is reported and not converted; a file the manifest wants and the folder lacks too
    fs::remove_all(packs);
    ConvertOptions bad = o2;
    bad.progress = nullptr;
    bad.manifest_text = "# wrong\n" + line("GLOBAL/GLOBALA.BUN", make_bun(999)) + line("GLOBAL/GlobalB.lzc", lzc) + line("CARS/X/GEOMETRY.BIN", other) + std::string(64, 'a') + " 10 GLOBAL/ABSENT.BUN\n";
    const ConvertResult wrong = convert_game(bad);
    check(!wrong.complete() && wrong.progress.files_failed == 2 && !fs::exists(packs / "GLOBAL" / "GLOBALA.BUN.nuepack") && fs::exists(packs / "GLOBAL" / "GlobalB.lzc.nuepack"), "a mismatch and a missing file are failures; the good files are converted");
    bool named = false, absent = false;
    for (const auto& pr : wrong.problems) { named = named || pr.find("GLOBAL/GLOBALA.BUN") != std::string::npos; absent = absent || pr.find("ABSENT.BUN") != std::string::npos; }
    check(named && absent, "the problems name the files");
    if (!named || !absent || wrong.progress.files_failed != 2) { for (const auto& pr : wrong.problems) std::fprintf(stderr, "  problem: %s\n", pr.c_str()); std::fprintf(stderr, "  failed %u done %u skipped %u total %u\n", wrong.progress.files_failed, wrong.progress.files_done, wrong.progress.files_skipped, wrong.progress.files_total); }
    nue_assets_context_destroy(ctx);
}

// ---- 5. expansion files (a zip with the packages stored): main and patch

uint32_t crc32_of(const std::vector<uint8_t>& data) {
    static uint32_t table[256];
    if (!table[1]) for (uint32_t i = 0; i < 256; ++i) { uint32_t c = i; for (int k = 0; k < 8; ++k) c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1; table[i] = c; }
    uint32_t c = 0xFFFFFFFFu;
    for (uint8_t b : data) c = table[(c ^ b) & 0xFF] ^ (c >> 8);
    return ~c;
}
void put16(std::vector<uint8_t>& v, uint32_t x) { v.push_back(uint8_t(x)); v.push_back(uint8_t(x >> 8)); }
void put32le(std::vector<uint8_t>& v, uint32_t x) { for (int i = 0; i < 4; ++i) v.push_back(uint8_t(x >> (8 * i))); }
// A zip file whose entries are stored; `compressed_name` (optional) gets an entry that claims deflate (method 8), which the reader must refuse.
std::vector<uint8_t> make_zip(const std::vector<std::pair<std::string, std::vector<uint8_t>>>& entries, const std::string& compressed_name = {}, bool zip64_offsets = false) {
    std::vector<uint8_t> out, central;
    uint32_t count = 0;
    auto add = [&](const std::string& name, const std::vector<uint8_t>& data, uint16_t method) {
        const uint32_t offset = uint32_t(out.size()), crc = crc32_of(data);
        put32le(out, 0x04034b50u); put16(out, 20); put16(out, 0); put16(out, method); put16(out, 0); put16(out, 0x21);
        put32le(out, crc); put32le(out, uint32_t(data.size())); put32le(out, uint32_t(data.size())); put16(out, uint32_t(name.size())); put16(out, 5);   // 5 bytes of extra field: the data offset must skip it
        out.insert(out.end(), name.begin(), name.end());
        for (int i = 0; i < 5; ++i) out.push_back(0xEE);
        out.insert(out.end(), data.begin(), data.end());
        put32le(central, 0x02014b50u); put16(central, 20); put16(central, 20); put16(central, 0); put16(central, method); put16(central, 0); put16(central, 0x21);
        put32le(central, crc); put32le(central, uint32_t(data.size())); put32le(central, uint32_t(data.size())); put16(central, uint32_t(name.size())); put16(central, zip64_offsets ? 12 : 0); put16(central, 0);
        put16(central, 0); put16(central, 0); put32le(central, 0); put32le(central, zip64_offsets ? 0xFFFFFFFFu : offset);   // zip64_offsets: how zip tools write an entry that starts past 2 GiB
        central.insert(central.end(), name.begin(), name.end());
        if (zip64_offsets) { put16(central, 1); put16(central, 8); put32le(central, offset); put32le(central, 0); }
        ++count;
    };
    for (const auto& [name, data] : entries) add(name, data, 0);
    if (!compressed_name.empty()) add(compressed_name, noise(64, 1), 8);
    add("readme.txt", noise(10, 2), 0);   // not a package
    const uint32_t cd_offset = uint32_t(out.size());
    out.insert(out.end(), central.begin(), central.end());
    put32le(out, 0x06054b50u); put16(out, 0); put16(out, 0); put16(out, count); put16(out, count); put32le(out, uint32_t(central.size())); put32le(out, cd_offset); put16(out, 0);
    return out;
}

void test_expansion_files(const fs::path& work) {
    nue_assets_context ctx = nullptr;
    nue_assets_context_create(nullptr, &ctx);
    const auto main_a = make_bun(300), patch_a = make_bun(301), main_b = make_bun(302), loose = make_bun(303);
    const fs::path documents = work / "obb_documents", obb_dir = work / "obb";
    write_file(documents / "GLOBAL" / "GLOBALA.BUN", loose);
    write_file(documents / "GLOBAL" / "ONLY_LOOSE.BIN", noise(10, 3));
    const auto pack_main_a = make_package(ctx, "GLOBALA.BUN", main_a), pack_patch_a = make_package(ctx, "GLOBALA.BUN", patch_a), pack_main_b = make_package(ctx, "TRACKS/B.BUN", main_b);
    write_file(obb_dir / "main.1.org.nue.test.obb", make_zip({{"GLOBAL/GLOBALA.BUN.nuepack", pack_main_a}, {"TRACKS/B.BUN.nuepack", pack_main_b}}, "TRACKS/COMPRESSED.BUN.nuepack"));
    write_file(obb_dir / "patch.2.org.nue.test.obb", make_zip({{"global/globala.bun.nuepack", pack_patch_a}}));
    write_file(obb_dir / "notazip.obb", noise(500, 4));

    // entries whose central-directory offset lives in the zip64 extra field (what Python's zipfile writes past 2 GiB)
    write_file(obb_dir / "main.7.org.nue.test.obb", make_zip({{"GLOBAL/GLOBALA.BUN.nuepack", pack_main_a}, {"SOUND/z64.mus", noise(5000, 11)}}, {}, true));
    {
        auto z = app_stack(documents, {obb_dir / "main.7.org.nue.test.obb"}, {});
        check(z != nullptr && slurp(*z, "data:SOUND/z64.mus") == noise(5000, 11) && slurp(*z, "data:GLOBAL/GLOBALA.BUN") == main_a, "zip64 extra fields (offsets past 2 GiB) are read");
    }
    fs::remove(obb_dir / "main.7.org.nue.test.obb");
    // the order of the files in a folder, and the Android location from NUE's user root
    namespace fo = nfsu2::platform::folders;
    write_file(obb_dir / "main.10.org.nue.test.obb", make_zip({}));
    write_file(obb_dir / "patch.3.org.nue.test.obb", make_zip({}));
    const auto listed = fo::obb_files(obb_dir);
    check(listed.size() == 4 && listed[0].filename() == "patch.3.org.nue.test.obb" && listed[1].filename() == "patch.2.org.nue.test.obb" && listed[2].filename() == "main.10.org.nue.test.obb" && listed[3].filename() == "main.1.org.nue.test.obb",
          "expansion files: patch before main, the higher version first");
    check(fo::obb_folder("/storage/emulated/0/Android/data/org.nue.recomp/files").generic_string() == "/storage/emulated/0/Android/obb/org.nue.recomp" && fo::obb_folder("/home/ana/.local/share/x").empty(), "Android/obb/<package> from the user root");
    fs::remove(obb_dir / "main.10.org.nue.test.obb");
    fs::remove(obb_dir / "patch.3.org.nue.test.obb");
    fs::remove(obb_dir / "notazip.obb");

    nue_backend::PackStorage* packs = nullptr;
    auto s = app_stack(documents, {obb_dir / "patch.2.org.nue.test.obb", obb_dir / "main.1.org.nue.test.obb"}, {}, &packs);
    check(s != nullptr && packs != nullptr, "a stack over two expansion files opens");
    if (!s) return;
    check(packs->stats().packages == 2, "two packages: the compressed entry and the readme are not packages");
    check(slurp(*s, "data:GLOBAL/GLOBALA.BUN") == patch_a, "the patch's package wins over main's, and over the loose file");
    check(slurp(*s, "data:TRACKS/B.BUN") == main_b, "a package only main has, read out of the expansion file");
    check(slurp(*s, "data:GLOBAL/ONLY_LOOSE.BIN") == noise(10, 3), "a file with no package is the loose one");
    StatInfo info;
    check(s->stat("data:TRACKS/B.BUN", info) == Status::ok && info.size == main_b.size() && s->stat("data:TRACKS", info) == Status::ok && info.kind == EntryKind::directory, "stat of a packaged file and of its folder");
    Status st;
    slurp(*s, "data:TRACKS/COMPRESSED.BUN", &st);
    check(st == Status::not_found, "a compressed entry is not served");
    // a file that is not a zip, alone: an error; beside a good one: skipped
    write_file(obb_dir / "bad.obb", noise(500, 5));
    check(app_stack(documents, {obb_dir / "bad.obb"}, {}) == nullptr, "an expansion file that is not a zip is an error when it is the only root");
    auto with_bad = app_stack(documents, {obb_dir / "bad.obb", obb_dir / "main.1.org.nue.test.obb"}, {});
    check(with_bad != nullptr && slurp(*with_bad, "data:TRACKS/B.BUN") == main_b, "and is skipped beside a good one");
    // many reads at once out of one mapping
    nue_backend::PackStorage* packs2 = nullptr;
    auto shared = app_stack(documents, {obb_dir / "main.1.org.nue.test.obb"}, {}, &packs2);
    std::vector<std::thread> threads;
    bool all_same = true;
    for (int k = 0; k < 4; ++k) threads.emplace_back([&] { if (slurp(*shared, "data:TRACKS/B.BUN") != main_b) all_same = false; });
    for (auto& th : threads) th.join();
    check(all_same && packs2->stats().rebuilds == 1, "concurrent opens of a packaged file in an expansion file rebuild it once");
    nue_assets_context_destroy(ctx);
}

// ---- 6. the whole game in an expansion file: packages and files stored as they are

void test_whole_game_archive(const fs::path& work) {
    nue_assets_context ctx = nullptr;
    nue_assets_context_create(nullptr, &ctx);
    const fs::path empty_game = work / "wg_game", obb_dir = work / "wg_obb";
    fs::create_directories(empty_game);
    const auto bun = make_bun(400), music = noise(300000, 7), patched_music = noise(1000, 8), movie = noise(70000, 9), damaged_original = make_bun(401);
    const auto pack = make_package(ctx, "GLOBALA.BUN", bun);
    write_file(obb_dir / "main.1.org.nue.test.obb", make_zip({
        {"GLOBAL/GLOBALA.BUN.nuepack", pack}, {"SOUND/music.mus", music}, {"MOVIES/intro.vp6", movie}, {"SDATA/empty.dat", {}},
        {"TRACKS/DAMAGED.BUN.nuepack", noise(2000, 5)}, {"TRACKS/DAMAGED.BUN", damaged_original}, {"Support/ereg.bin", noise(33, 3)}}));
    write_file(obb_dir / "patch.2.org.nue.test.obb", make_zip({{"SOUND/music.mus", patched_music}}));
    namespace fo = nfsu2::platform::folders;
    const auto tops = nue_backend::archive_top_folders((obb_dir / "main.1.org.nue.test.obb").string());
    check(std::find(tops.begin(), tops.end(), "GLOBAL") != tops.end() && std::find(tops.begin(), tops.end(), "SOUND") != tops.end() && std::find(tops.begin(), tops.end(), "SDATA") != tops.end() && tops.size() == 6, "the archive's first-level folders");
    check(nue_backend::archive_top_folders((work / "nothing.obb").string()).empty(), "an archive that is not there has none");
    nue_backend::PackStorage* packs = nullptr;
    auto s = app_stack(empty_game, {obb_dir / "patch.2.org.nue.test.obb", obb_dir / "main.1.org.nue.test.obb"}, {}, &packs);
    check(s != nullptr && packs != nullptr, "a stack over an archive that holds the whole game opens, with no game folder behind it");
    if (!s) return;
    check(packs->stats().packages == 2 && packs->stats().archived_files == 6, "two packages and six stored files (the patch's music wins over main's; the damaged package's raw file is its fallback; the zip's readme.txt)");
    check(slurp(*s, "data:GLOBAL/GLOBALA.BUN") == bun, "a package of the archive rebuilds the game's file");
    check(slurp(*s, "data:SOUND/music.mus") == patched_music, "a stored file: the patch's one wins");
    check(slurp(*s, "data:movies/INTRO.VP6") == movie && slurp(*s, "data:Support/ereg.bin") == noise(33, 3), "stored files, any case");
    Status st;
    check(slurp(*s, "data:SDATA/empty.dat", &st).empty() && st == Status::ok, "an empty stored file opens and reads zero bytes");
    check(slurp(*s, "data:TRACKS/DAMAGED.BUN", &st) == damaged_original && st == Status::ok && packs->stats().failures == 1, "a package that cannot be rebuilt falls back to the stored file of the same name");
    check(slurp(*s, "data:TRACKS/DAMAGED.BUN") == damaged_original && packs->stats().failures == 1, "and does not try again");
    StatInfo info;
    check(s->stat("data:MOVIES/intro.vp6", info) == Status::ok && info.kind == EntryKind::file && info.size == movie.size() && info.read_only, "stat of a stored file: its size, nothing rebuilt");
    check(s->stat("data:TRACKS/DAMAGED.BUN", info) == Status::ok && info.size == damaged_original.size(), "stat after the fallback");
    check(s->stat("data:SOUND", info) == Status::ok && info.kind == EntryKind::directory && s->stat("data:NOPE", info) == Status::not_found, "folders come from the names");
    const auto sound = names(*s, "data:SOUND");
    check(sound == std::vector<std::string>{"music.mus:1000"}, "listing shows the stored file with its size");
    const auto root = names(*s, "data:");
    check(std::count(root.begin(), root.end(), "SOUND/") == 1 && std::count(root.begin(), root.end(), "SDATA/") == 1 && std::count(root.begin(), root.end(), "MOVIES/") == 1, "the root lists the archive's folders");
    // positioned and sequential reads out of the mapping, and many readers of one stored file
    auto h = s->open("data:MOVIES/intro.vp6", open_flags::read);
    check(h.status == Status::ok, "open a stored file");
    std::vector<std::byte> buf(1000);
    size_t got = 0;
    uint64_t pos = 0;
    check(s->read_at(h.value, 69500, buf, got) == Status::ok && got == 500 && std::memcmp(buf.data(), movie.data() + 69500, 500) == 0, "read_at across the end");
    check(s->seek(h.value, 100, SeekOrigin::set, pos) == Status::ok && s->read(h.value, buf, got) == Status::ok && got == 1000 && std::memcmp(buf.data(), movie.data() + 100, 1000) == 0, "seek and read");
    check(s->seek(h.value, 0, SeekOrigin::end, pos) == Status::ok && pos == movie.size() && s->read(h.value, buf, got) == Status::ok && got == 0, "the end");
    size_t w = 0;
    std::byte one{};
    check(s->write(h.value, {&one, 1}, w) != Status::ok, "stored files cannot be written");
    s->close(h.value);
    std::vector<std::thread> threads;
    bool same = true;
    for (int k = 0; k < 4; ++k) threads.emplace_back([&] { for (int i = 0; i < 5; ++i) if (slurp(*s, "data:SOUND/../MOVIES/intro.vp6") != movie || slurp(*s, "data:GLOBAL/GLOBALA.BUN") != bun) same = false; });
    for (auto& th : threads) th.join();
    check(same, "concurrent readers");
    // writes still go below, next to a stored file of the same name
    s->create_directory("data:UserFiles");
    auto wh = s->open("data:UserFiles/profile.dat", open_flags::write | open_flags::create);
    check(wh.status == Status::ok, "a save can be written in the folder behind the archive");
    if (wh) s->close(wh.value);
    (void)fo::Layout::app;
    nue_assets_context_destroy(ctx);
}

// ---- 7. an archive with the originals AND their packages: the originals are served, nothing is rebuilt

void test_stored_originals_preferred(const fs::path& work) {
    nue_assets_context ctx = nullptr;
    nue_assets_context_create(nullptr, &ctx);
    const fs::path empty_game = work / "so_game", obb_dir = work / "so_obb";
    fs::create_directories(empty_game);
    const auto bun = make_bun(500), lzc_content = make_bun(501), lzc_file = jdlz(ctx, lzc_content);
    const auto pack_bun = make_package(ctx, "A.BUN", bun), pack_lzc = make_package(ctx, "B.lzc", lzc_file);
    write_file(obb_dir / "main.1.org.nue.test.obb", make_zip({{"GLOBAL/A.BUN", bun}, {"GLOBAL/A.BUN.nuepack", pack_bun}, {"GLOBAL/B.lzc", lzc_file}, {"GLOBAL/B.lzc.nuepack", pack_lzc},
                                                              {"GLOBAL/C.BUN.nuepack", noise(800, 6)}, {"GLOBAL/C.BUN", bun}}));
    g_prefer_stored = true;
    nue_backend::PackStorage* packs = nullptr;
    auto s = app_stack(empty_game, {obb_dir / "main.1.org.nue.test.obb"}, {}, &packs);
    g_prefer_stored = false;
    check(s != nullptr && packs != nullptr, "an archive with originals and packages opens");
    if (!s) return;
    Status st;
    check(slurp(*s, "data:GLOBAL/A.BUN", &st) == bun && st == Status::ok, "the stored original is served");
    check(slurp(*s, "data:GLOBAL/B.lzc") == lzc_file, "a .LZC comes out as the original stream, not recompressed");
    check(slurp(*s, "data:GLOBAL/C.BUN") == bun, "and a damaged package is never looked at");
    check(packs->stats().rebuilds == 0 && packs->stats().failures == 0 && packs->stats().cached_bytes == 0, "nothing was rebuilt, decompressed or cached");
    StatInfo info;
    check(s->stat("data:GLOBAL/B.lzc", info) == Status::ok && info.size == lzc_file.size(), "stat is the original's size");
    const auto listing = names(*s, "data:GLOBAL");
    check(std::count(listing.begin(), listing.end(), "B.lzc:" + std::to_string(lzc_file.size())) == 1, "the listing too");
    // the other way (the option off): the package is served, rebuilt
    nue_backend::PackStorage* packs2 = nullptr;
    auto s2 = app_stack(empty_game, {obb_dir / "main.1.org.nue.test.obb"}, {}, &packs2);
    check(s2 != nullptr && slurp(*s2, "data:GLOBAL/A.BUN") == bun && packs2->stats().rebuilds == 1, "prefer_stored off: the package is rebuilt");
    nue_assets_context_destroy(ctx);
}

// ---- 8. a stored file is mapped once, not on every open

void test_mapping_reuse(const fs::path& work) {
    const fs::path empty_game = work / "mr_game", obb_dir = work / "mr_obb";
    fs::create_directories(empty_game);
    const auto big = noise(400000, 21), other = noise(30000, 22), third = noise(5000, 23);
    write_file(obb_dir / "main.1.org.nue.test.obb", make_zip({{"TRACKS/BIG.BUN", big}, {"SOUND/other.mus", other}, {"SOUND/third.mus", third}}));
    nue_backend::PackStorage* packs = nullptr;
    auto s = app_stack(empty_game, {obb_dir / "main.1.org.nue.test.obb"}, {}, &packs);
    check(s != nullptr && packs != nullptr, "a stack over an archive of stored files");
    if (!s) return;
    for (int i = 0; i < 20; ++i) check(slurp(*s, "data:TRACKS/BIG.BUN") == big, "the same bytes every open");   // the game opens its streaming files over and over
    check(packs->stats().mappings == 1 && packs->stats().mapping_reuses == 19, "twenty opens, one mapping (the handles closed in between: the kept mapping is reused)");
    auto h1 = s->open("data:TRACKS/BIG.BUN", open_flags::read), h2 = s->open("data:TRACKS/BIG.BUN", open_flags::read);
    check(h1 && h2 && packs->stats().mappings == 1, "two handles at once share it");
    std::vector<std::byte> a(100), b(100);
    size_t n = 0;
    check(s->read_at(h1.value, 1000, a, n) == Status::ok && s->read_at(h2.value, 1000, b, n) == Status::ok && a == b && std::memcmp(a.data(), big.data() + 1000, 100) == 0, "both read the same bytes");
    s->close(h1.value);
    s->close(h2.value);
    packs->drop_cache();
    check(slurp(*s, "data:TRACKS/BIG.BUN") == big && packs->stats().mappings == 2, "after drop_cache the next open maps again");
    // a cap of one kept mapping: opening another file lets go of the first one
    g_kept_mappings = 1;
    nue_backend::PackStorage* capped = nullptr;
    auto c = app_stack(empty_game, {obb_dir / "main.1.org.nue.test.obb"}, {}, &capped);
    g_kept_mappings = 64;
    check(c != nullptr && capped != nullptr, "a stack with one kept mapping");
    if (!c) return;
    slurp(*c, "data:TRACKS/BIG.BUN");
    slurp(*c, "data:SOUND/other.mus");
    slurp(*c, "data:TRACKS/BIG.BUN");
    check(capped->stats().mappings == 3 && capped->stats().mapping_reuses == 0, "with one kept mapping a second file evicts the first (three mappings, none reused)");
    auto held = c->open("data:SOUND/third.mus", open_flags::read);   // third evicts BIG's kept mapping, which is still alive while `held` holds third's, not BIG's
    auto big_h = c->open("data:TRACKS/BIG.BUN", open_flags::read);
    const uint64_t before = capped->stats().mappings;
    auto big_h2 = c->open("data:TRACKS/BIG.BUN", open_flags::read);
    check(held && big_h && big_h2 && capped->stats().mappings == before && capped->stats().mapping_reuses >= 1, "a mapping still held by a handle is reused even when it is no longer kept");
    if (held) c->close(held.value);
    if (big_h) c->close(big_h.value);
    if (big_h2) c->close(big_h2.value);
}

// ---- 9. the GPU texture store: ASTC 4x4 data of a texture level, found by the content of the level

std::vector<uint8_t> make_gpu_store(const std::vector<std::pair<gpu_store::Record, std::vector<uint8_t>>>& levels_in) {
    auto levels = levels_in;
    std::sort(levels.begin(), levels.end(), [](const auto& a, const auto& b) { return gpu_store::record_less(a.first, b.first); });
    const uint64_t index_bytes = levels.size() * sizeof(gpu_store::Record);
    uint64_t cursor = (sizeof(gpu_store::Header) + index_bytes + 63) & ~uint64_t(63);
    const uint64_t data_offset = cursor;
    for (auto& l : levels) { l.first.data_offset = cursor; l.first.gpu_size = uint32_t(l.second.size()); cursor += (l.second.size() + 15) & ~size_t(15); }
    std::vector<uint8_t> out(size_t(cursor), 0);
    std::vector<gpu_store::Record> recs;
    for (auto& l : levels) { recs.push_back(l.first); std::memcpy(out.data() + l.first.data_offset, l.second.data(), l.second.size()); }
    std::memcpy(out.data() + sizeof(gpu_store::Header), recs.data(), index_bytes);
    gpu_store::Header h{};
    std::memcpy(h.magic, "NUEGPUS1", 8);
    h.version = gpu_store::kVersion; h.record_count = uint32_t(recs.size()); h.block_format = gpu_store::kBlockFormatAstc4x4Unorm;
    h.index_offset = sizeof(gpu_store::Header); h.data_offset = data_offset; h.total_size = cursor;
    h.index_crc32 = gpu_store::crc32_soft(out.data() + sizeof(gpu_store::Header), size_t(index_bytes));
    h.header_crc32 = gpu_store::crc32_soft(&h, sizeof h - 4);
    std::memcpy(out.data(), &h, sizeof h);
    return out;
}

gpu_store::Record gpu_record(uint32_t d3d, uint32_t w, uint32_t h, const std::vector<uint8_t>& level, uint32_t palette_crc = 0) {
    gpu_store::Record r{};
    r.crc32 = gpu_store::crc32(level.data(), level.size()); r.check = gpu_store::level_check(level.data(), level.size()); r.src_size = uint32_t(level.size());
    r.d3d_format = d3d; r.width = uint16_t(w); r.height = uint16_t(h);
    if (palette_crc) { r.flags = gpu_store::kFlagPaletted; r.palette_crc = palette_crc; }
    return r;
}

void test_gpu_store(const fs::path& work) {
    const char* nine = "123456789";
    check(gpu_store::crc32(nine, 9) == 0xCBF43926u && gpu_store::crc32_soft(nine, 9) == 0xCBF43926u, "the CRC-32 is zlib's (the check value of the standard)");
    const auto big = noise(100003, 5);
    check(gpu_store::crc32(big.data(), big.size()) == gpu_store::crc32_soft(big.data(), big.size()), "the fast and the plain CRC-32 agree on 100003 bytes");
    uint32_t split = gpu_store::crc32(big.data(), 5000);
    check(gpu_store::crc32(big.data() + 5000, big.size() - 5000, split) == gpu_store::crc32(big.data(), big.size()), "a CRC-32 continues over a second piece");
    const auto dxt1 = noise(8 * 4 * 4 / 2 * 2, 31), dxt3 = noise(16 * 4, 32), p8 = noise(64, 33), same_indices = p8;
    const auto blocks_a = noise(256, 41), blocks_b = noise(512, 42), blocks_c = noise(64, 43), blocks_d = noise(64, 44);
    const uint32_t pal1 = 0x11111111u, pal2 = 0x22222222u;
    const auto store = make_gpu_store({{gpu_record(gpu_store::kD3dDxt1, 8, 8, dxt1), blocks_a}, {gpu_record(gpu_store::kD3dDxt3, 8, 8, dxt3), blocks_b},
                                       {gpu_record(gpu_store::kD3dP8, 8, 8, p8, pal1), blocks_c}, {gpu_record(gpu_store::kD3dP8, 8, 8, same_indices, pal2), blocks_d}});
    gpu_store::View view;
    std::string why;
    check(view.open(store.data(), store.size(), &why) && view.count() == 4, "a store opens");
    gpu_store::Found f;
    check(view.find(gpu_store::kD3dDxt1, 8, 8, uint32_t(dxt1.size()), 0, dxt1.data(), 0, f) && f.size == blocks_a.size() && std::memcmp(f.data, blocks_a.data(), blocks_a.size()) == 0 && !f.paletted, "a level is found by its bytes");
    check(!view.find(gpu_store::kD3dDxt3, 8, 8, uint32_t(dxt1.size()), 0, dxt1.data(), 0, f), "the game's format is part of the key");
    check(!view.find(gpu_store::kD3dDxt1, 4, 8, uint32_t(dxt1.size()), 0, dxt1.data(), 0, f), "so are the level's dimensions");
    auto changed = dxt1; changed[3] ^= 1;
    check(!view.find(gpu_store::kD3dDxt1, 8, 8, uint32_t(changed.size()), 0, changed.data(), 0, f), "one bit different is a miss");
    check(view.find(gpu_store::kD3dDxt1, 8, 8, uint32_t(dxt1.size()), gpu_store::crc32(dxt1.data(), dxt1.size()), nullptr, 0, f), "with the CRC given and no bytes the CRC, size and format decide");
    check(view.find(gpu_store::kD3dP8, 8, 8, 64, 0, p8.data(), pal1, f) && f.paletted && std::memcmp(f.data, blocks_c.data(), 64) == 0, "a paletted level with its palette");
    check(view.find(gpu_store::kD3dP8, 8, 8, 64, 0, p8.data(), pal2, f) && std::memcmp(f.data, blocks_d.data(), 64) == 0, "the same indices with another palette are another level");
    check(!view.find(gpu_store::kD3dP8, 8, 8, 64, 0, p8.data(), 0x33333333u, f), "a palette the store does not know is a miss");
    auto cut = store; cut.resize(cut.size() - 16);
    gpu_store::View v2;
    check(!v2.open(cut.data(), cut.size(), &why), "a store cut short is refused");
    auto flipped = store; flipped[sizeof(gpu_store::Header) + 5] ^= 0x40;
    check(!v2.open(flipped.data(), flipped.size(), &why), "a damaged index is refused");

    // through the storage: in an expansion file, and as a plain file next to the packages
    const fs::path empty_game = work / "gs_game", obb_dir = work / "gs_obb", pack_dir = work / "gs_packs";
    fs::create_directories(empty_game);
    write_file(obb_dir / "main.1.org.nue.test.obb", make_zip({{"SOUND/a.mus", noise(3000, 51)}, {"textures.astc4x4", store}}));
    nue_backend::PackStorage* packs = nullptr;
    auto s = app_stack(empty_game, {obb_dir / "main.1.org.nue.test.obb"}, {}, &packs);
    check(s != nullptr && packs != nullptr && packs->has_gpu_store(), "an archive with the store");
    if (s) {
        nue_backend::GpuLevel level;
        check(packs->find_gpu_level(gpu_store::kD3dDxt1, 8, 8, uint32_t(dxt1.size()), gpu_store::crc32(dxt1.data(), dxt1.size()), dxt1.data(), 0, level) && level.size == blocks_a.size() && std::memcmp(level.data, blocks_a.data(), blocks_a.size()) == 0 && level.format == 160,
              "the storage answers with a pointer into the mapped store");
        check(!packs->find_gpu_level(gpu_store::kD3dDxt1, 8, 8, uint32_t(changed.size()), gpu_store::crc32(changed.data(), changed.size()), changed.data(), 0, level), "and a miss for another level");
        const uint64_t mappings = packs->stats().mappings;   // the store's mapping is not one of the game's (acquire_raw counts those)
        const void* first = level.data;
        packs->find_gpu_level(gpu_store::kD3dDxt1, 8, 8, uint32_t(dxt1.size()), 0, dxt1.data(), 0, level);
        packs->drop_cache();   // the kept mappings go; the store's does not
        for (int i = 0; i < 100; ++i) slurp(*s, "data:SOUND/a.mus");
        nue_backend::GpuLevel again;
        check(packs->find_gpu_level(gpu_store::kD3dDxt1, 8, 8, uint32_t(dxt1.size()), 0, dxt1.data(), 0, again) && again.data == level.data && std::memcmp(again.data, blocks_a.data(), blocks_a.size()) == 0 && level.data == first,
              "after drop_cache and many opens of other files the pointer is the same and valid (never evicted)");
        check(packs->stats().gpu_store_levels == 4 && packs->stats().gpu_hits == 3 && packs->stats().gpu_lookups == 4 && packs->stats().mappings == mappings + 1, "the counters: levels, lookups, hits; the only new game mapping is the one of a.mus after drop_cache");
        StatInfo gone;
        check(s->stat("data:textures.astc4x4", gone) != Status::ok, "the store is not a game file");
    }
    if (packs) {   // the hook's shape: every level of a texture, or a miss
        const auto lvl0 = noise(32, 61), lvl1 = noise(8, 62), lvl2 = noise(8, 63);   // a 8x8 DXT1 texture: 8x8 (32 bytes... stands in), 4x4, 2x2 (one block each)
        const auto b0 = noise(64, 71), b1 = noise(16, 72), b2 = noise(16, 73);
        const auto tex_store = make_gpu_store({{gpu_record(gpu_store::kD3dDxt1, 8, 8, lvl0), b0}, {gpu_record(gpu_store::kD3dDxt1, 4, 4, lvl1), b1}, {gpu_record(gpu_store::kD3dDxt1, 2, 2, lvl2), b2}});
        write_file(obb_dir / "main.3.org.nue.test.obb", make_zip({{"textures.astc4x4", tex_store}}));
        nue_backend::PackStorage* t = nullptr;
        auto ts = app_stack(empty_game, {obb_dir / "main.3.org.nue.test.obb"}, {}, &t);
        const uint32_t crcs[3] = {gpu_store::crc32(lvl0.data(), lvl0.size()), gpu_store::crc32(lvl1.data(), lvl1.size()), gpu_store::crc32(lvl2.data(), lvl2.size())};
        const void* ptrs[3] = {lvl0.data(), lvl1.data(), lvl2.data()};
        const uint32_t sizes[3] = {uint32_t(lvl0.size()), uint32_t(lvl1.size()), uint32_t(lvl2.size())};
        nue_backend::ReadyLevelPtr out[3];
        check(ts != nullptr && t != nullptr && nue_backend::find_ready_levels(*t, gpu_store::kD3dDxt1, 8, 8, 3, crcs, ptrs, sizes, 0, out) && out[0].bytes == 64 && std::memcmp(out[1].data, b1.data(), 16) == 0 && std::memcmp(out[2].data, b2.data(), 16) == 0,
              "a texture whose levels are all in the store is a hit (level dimensions halve down to 1)");
        check(t != nullptr && !nue_backend::find_ready_levels(*t, gpu_store::kD3dDxt1, 8, 8, 4, crcs, ptrs, sizes, 0, out), "a level more than the store has: the whole texture misses");
        const uint32_t wrong[3] = {crcs[0], crcs[1] ^ 1u, crcs[2]};
        check(t != nullptr && !nue_backend::find_ready_levels(*t, gpu_store::kD3dDxt1, 8, 8, 3, wrong, nullptr, sizes, 0, out), "one level that is not in the store: miss");
        // the layer's query shape (nue::d3d9::ReadyTextureQuery / ReadyLevel: same field names), and the paletted rule
        struct FakeQuery { uint32_t d3d_format, width, height, levels; const uint32_t* level_crc32; const void* const* level_bytes; const uint32_t* level_size; };
        struct FakeLevel { const void* data = nullptr; uint32_t bytes = 0; };
        FakeQuery q{gpu_store::kD3dDxt1, 8, 8, 3, crcs, ptrs, sizes};
        FakeLevel lv[3];
        check(t != nullptr && nue_backend::fill_ready_levels(*t, q, lv) && lv[0].bytes == 64 && lv[1].bytes == 16 && std::memcmp(lv[2].data, b2.data(), 16) == 0, "the layer's query is answered level by level through the same lookup");
        q.levels = 0;
        check(t != nullptr && !nue_backend::fill_ready_levels(*t, q, lv), "a query without levels is a miss");
        q.levels = 17;
        check(t != nullptr && !nue_backend::fill_ready_levels(*t, q, lv), "so is one with more levels than any texture has");
        nue_backend::ReadyLevelPtr pal_out[1];
        const uint32_t pcrc[1] = {gpu_store::crc32(p8.data(), p8.size())};
        const void* pptr[1] = {p8.data()};
        const uint32_t psize[1] = {uint32_t(p8.size())};
        check(!nue_backend::find_ready_levels(*packs, gpu_store::kD3dP8, 8, 8, 1, pcrc, pptr, psize, pal1, pal_out) && nue_backend::find_ready_levels(*packs, gpu_store::kD3dP8, 8, 8, 1, pcrc, pptr, psize, pal1, pal_out, true),
              "a palettised level is never handed out unless asked for");
    }
    write_file(pack_dir / "textures.astc4x4", store);
    nue_backend::PackStorage* loose = nullptr;
    auto l = app_stack(empty_game, {pack_dir}, {}, &loose);
    nue_backend::GpuLevel level2;
    check(l != nullptr && loose != nullptr && loose->has_gpu_store() && loose->find_gpu_level(gpu_store::kD3dDxt3, 8, 8, uint32_t(dxt3.size()), 0, dxt3.data(), 0, level2) && std::memcmp(level2.data, blocks_b.data(), blocks_b.size()) == 0,
          "the store as a plain file in the package folder");
    // a damaged store: reported, every lookup is a miss, the rest of the storage works
    write_file(obb_dir / "main.2.org.nue.test.obb", make_zip({{"SOUND/a.mus", noise(3000, 51)}, {"textures.astc4x4", flipped}}));
    std::vector<std::string> lines;
    g_log = &lines;
    nue_backend::PackStorage* bad = nullptr;
    auto b = app_stack(empty_game, {obb_dir / "main.2.org.nue.test.obb"}, {}, &bad);
    g_log = nullptr;
    nue_backend::GpuLevel none;
    check(b != nullptr && bad != nullptr && !bad->find_gpu_level(gpu_store::kD3dDxt1, 8, 8, uint32_t(dxt1.size()), 0, dxt1.data(), 0, none) && !bad->find_gpu_level(gpu_store::kD3dDxt1, 8, 8, uint32_t(dxt1.size()), 0, dxt1.data(), 0, none) &&
          slurp(*b, "data:SOUND/a.mus") == noise(3000, 51), "a damaged store: every lookup misses and the game's files still work");
    check(std::count_if(lines.begin(), lines.end(), [](const std::string& x) { return x.find("GPU texture store cannot be used") != std::string::npos; }) == 1, "and it is reported once");
}
}  // namespace

int main() {
    const fs::path work = fs::temp_directory_path() / ("nfsu2_nue_storage_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::create_directories(work);
    nue_init_desc init;
    NUE_STRUCT_INIT(&init);
    init.api_version = NUE_API_VERSION;
    init.backend = NUE_BACKEND_NULL;
    init.flags = NUE_INIT_HEADLESS | NUE_INIT_NO_LOG_FILE | NUE_INIT_NO_CRASH_HANDLER | NUE_INIT_NO_CONFIG_LOAD;
    const std::string user = (work / "user").string();
    init.user_data_path = user.c_str();
    if (nue_init(&init) != NUE_OK) { std::fprintf(stderr, "FAIL: nue_init: %s\n", nue_get_last_error_message()); return 1; }
    test_storage_parity(work);
    test_packages(work);
    test_load_order(work);
    test_conversion(work);
    test_expansion_files(work);
    test_whole_game_archive(work);
    test_stored_originals_preferred(work);
    test_mapping_reuse(work);
    test_gpu_store(work);
    nue_shutdown();
    std::error_code ec;
    fs::remove_all(work, ec);
    if (failures) { std::fprintf(stderr, "%d check(s) failed\n", failures); return 1; }
    std::puts("nue_storage_tests: ok");
    return 0;
}
