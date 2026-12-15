// Where the game keeps its saves on every host: see save_location.hpp and docs/SAVES.md.
#include "save_location.hpp"
#include <algorithm>
#include <cctype>
#include <ctime>
#include <fstream>
#include <iterator>
#include <set>
#include <sstream>

namespace nfsu2raw::saves {

std::string utf8(const fs::path& p) {
    const std::u8string s = p.u8string();
    return std::string(s.begin(), s.end());
}
fs::path from_utf8(const std::string& s) { return fs::path(std::u8string(s.begin(), s.end())); }

const char* origin_name(Origin o) {
    switch (o) {
    case Origin::command_line: return "--save-dir";
    case Origin::launcher_ini: return "launcher.ini save_dir";
    case Origin::mod_setting: return "launcher.ini CustomUserFilesDirectoryInGameDir";
    case Origin::app_saves: return "the app's saves folder";
#ifdef _WIN32
    case Origin::system_folder: return "the user's Local AppData, as the original game";
#else
    case Origin::system_folder: return "the user's XDG data folder";
#endif
    case Origin::nue_user_root: return "NUE's user folder";
    case Origin::none: break;
    }
    return "none";
}

namespace {
std::string lower_ascii(std::string s) {
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
fs::path without_trailing_separator(fs::path p) {
    while (!p.empty() && !p.has_filename() && p.has_relative_path()) p = p.parent_path();
    return p;
}
}  // namespace

fs::path app_data_from_save_dir(const fs::path& value) {
    const fs::path p = without_trailing_separator(value);
    if (lower_ascii(utf8(p.filename())) == lower_ascii(kGameFolder) && p.has_parent_path()) return p.parent_path();
    return p;
}

Location choose(const Candidates& c) {
    if (!c.command_line.empty()) return {app_data_from_save_dir(c.command_line), Origin::command_line};
    if (!c.launcher_ini.empty()) return {app_data_from_save_dir(c.launcher_ini), Origin::launcher_ini};
    if (!c.mod_setting.empty()) return {c.mod_setting, Origin::mod_setting};
    if (!c.app_saves.empty()) return {c.app_saves, Origin::app_saves};
    if (!c.system_folder.empty()) return {c.system_folder, Origin::system_folder};
    if (!c.nue_user_root.empty()) return {c.nue_user_root, Origin::nue_user_root};
    return {};
}

fs::path xdg_data_home(const char* xdg, const char* home) {
    if (xdg && *xdg && from_utf8(xdg).is_absolute()) return from_utf8(xdg);   // XDG: a relative value is invalid and ignored
    if (home && *home) return from_utf8(home) / ".local" / "share";
    return {};
}

// ---- comparing and copying folders
namespace {
bool same_file(const fs::path& a, const fs::path& b) {
    std::error_code ec;
    if (fs::file_size(a, ec) != fs::file_size(b, ec) || ec) return false;
    std::ifstream fa(a, std::ios::binary), fb(b, std::ios::binary);
    if (!fa || !fb) return false;
    return std::equal(std::istreambuf_iterator<char>(fa), std::istreambuf_iterator<char>(), std::istreambuf_iterator<char>(fb));
}
std::set<fs::path> names_in(const fs::path& dir, std::error_code& ec) {
    std::set<fs::path> names;
    for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) names.insert(it->path().filename());
    return names;
}
bool same_entry(const fs::path& a, const fs::path& b) {
    std::error_code ec;
    const bool da = fs::is_directory(a, ec), db = fs::is_directory(b, ec);
    if (da != db) return false;
    return da ? same_tree(a, b) : same_file(a, b);
}
bool has_entries(const fs::path& dir) {
    std::error_code ec;
    return fs::is_directory(dir, ec) && !fs::is_empty(dir, ec) && !ec;
}
}  // namespace

bool same_tree(const fs::path& a, const fs::path& b) {
    std::error_code ea, eb;
    if (!fs::is_directory(a, ea) || !fs::is_directory(b, eb)) return false;
    const auto na = names_in(a, ea), nb = names_in(b, eb);
    if (ea || eb || na != nb) return false;
    for (const auto& name : na)
        if (!same_entry(a / name, b / name)) return false;
    return true;
}

// ---- backups
std::string timestamp_now() {
    const std::time_t now = std::time(nullptr);
    std::tm local{};
#ifdef _WIN32
    localtime_s(&local, &now);
#else
    localtime_r(&now, &local);
#endif
    char text[32];
    std::strftime(text, sizeof text, "%Y-%m-%d %H%M%S", &local);
    return text;
}

BackupResult back_up(const fs::path& profiles, const fs::path& backups, const std::string& stamp) {
    BackupResult r;
    if (!has_entries(profiles)) return r;
    std::error_code ec;
    const std::string prefix = std::string(kGameFolder) + " ";
    // The latest complete copy: the names sort by their stamp ("YYYY-MM-DD HHMMSS", then " (n)").
    fs::path latest;
    std::string latest_name;
    for (fs::directory_iterator it(backups, ec), end; !ec && it != end; it.increment(ec)) {
        const std::string name = utf8(it->path().filename());
        if (name.rfind(prefix, 0) != 0 || (name.size() >= 8 && name.compare(name.size() - 8, 8, ".partial") == 0)) continue;
        if (!fs::is_directory(it->path())) continue;
        if (latest.empty() || name > latest_name) { latest = it->path(); latest_name = name; }
    }
    if (!latest.empty() && same_tree(profiles, latest)) {
        r.kind = BackupResult::unchanged;
        r.folder = latest;
        return r;
    }
    ec.clear();
    fs::create_directories(backups, ec);
    if (ec) { r.kind = BackupResult::failed; r.error = "cannot create " + utf8(backups) + ": " + ec.message(); return r; }
    fs::path target = backups / from_utf8(prefix + stamp);
    for (int n = 2; fs::exists(target, ec) || fs::exists(fs::path(target) += ".partial", ec); ++n) target = backups / from_utf8(prefix + stamp + " (" + std::to_string(n) + ")");
    const fs::path partial = fs::path(target) += ".partial";
    fs::copy(profiles, partial, fs::copy_options::recursive, ec);
    if (!ec && !same_tree(profiles, partial)) ec = std::make_error_code(std::errc::io_error);
    if (!ec) fs::rename(partial, target, ec);
    if (ec) {
        r.kind = BackupResult::failed;
        r.error = "cannot copy " + utf8(profiles) + " to " + utf8(partial) + ": " + ec.message();
        return r;
    }
    r.kind = BackupResult::created;
    r.folder = target;
    return r;
}

// ---- migration
MigrationResult migrate(const fs::path& source, const fs::path& profiles, const fs::path& record) {
    MigrationResult r;
    if (!has_entries(source)) return r;
    const std::string key = utf8(fs::absolute(source).lexically_normal());
    {
        std::ifstream in(record, std::ios::binary);
        for (std::string line; std::getline(in, line);) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (line == key) { r.already_done = true; return r; }
        }
    }
    std::error_code ec;
    fs::create_directories(profiles, ec);
    if (ec) { r.error = "cannot create " + utf8(profiles) + ": " + ec.message(); return r; }
    std::vector<fs::path> entries;
    for (fs::directory_iterator it(source, ec), end; !ec && it != end; it.increment(ec)) entries.push_back(it->path().filename());
    if (ec) { r.error = "cannot list " + utf8(source) + ": " + ec.message(); return r; }
    std::sort(entries.begin(), entries.end());
    for (const auto& name : entries) {
        const fs::path from = source / name, to = profiles / name;
        if (!fs::exists(to, ec)) {
            ec.clear();
            fs::copy(from, to, fs::copy_options::recursive, ec);
            if (ec) { r.error = "cannot copy " + utf8(from) + " to " + utf8(to) + ": " + ec.message(); return r; }
            r.copied.push_back(utf8(name));
        } else if (same_entry(from, to)) {
            r.identical.push_back(utf8(name));
        } else {
            r.conflicts.push_back(utf8(name));
        }
    }
    fs::create_directories(record.parent_path(), ec);
    std::ofstream(record, std::ios::binary | std::ios::app) << key << '\n';
    return r;
}

}  // namespace nfsu2raw::saves
