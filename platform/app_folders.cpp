#include "platform/app_folders.hpp"
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <system_error>
#if defined(__APPLE__)
#include <TargetConditionals.h>
#endif

namespace nfsu2::platform::folders {
namespace {
fs::path u8path(const std::string& text) { return fs::path(std::u8string(text.begin(), text.end())); }
}  // namespace

Host current_host() {
#if defined(__ANDROID__)
    return Host::android;
#elif defined(__APPLE__)
#if TARGET_OS_IPHONE
    return Host::ios;
#else
    return Host::macos;
#endif
#elif defined(_WIN32)
    return Host::windows;
#else
    return Host::linux_desktop;
#endif
}

const char* host_name(Host h) {
    switch (h) {
    case Host::windows: return "windows";
    case Host::macos: return "macos";
    case Host::linux_desktop: return "linux";
    case Host::android: return "android";
    case Host::ios: return "ios";
    }
    return "?";
}

const char* origin_name(Origin o) {
    switch (o) {
    case Origin::override_value: return "command line / launcher.ini";
    case Origin::nue_root: return "NUE root";
    case Origin::environment: return "environment";
    case Origin::none: return "none";
    }
    return "?";
}

const char* layout_name(Layout l) { return l == Layout::app ? "app" : "system"; }
bool parse_layout(const std::string& text, Layout& out) {
    if (text == "system") { out = Layout::system; return true; }
    if (text == "app") { out = Layout::app; return true; }
    return false;
}
bool host_is_arm() {
#if defined(__aarch64__) || defined(_M_ARM64)
    return true;
#else
    return false;
#endif
}
Layout default_layout(Host host, bool arm) {
    switch (host) {
    case Host::android: case Host::ios: case Host::macos: return Layout::app;
    case Host::linux_desktop: return arm ? Layout::app : Layout::system;
    case Host::windows: return Layout::system;
    }
    return Layout::system;
}
Layout default_layout() { return default_layout(current_host(), host_is_arm()); }

bool valid_game_name(const std::string& game) {
    if (game.empty() || game.size() > 40) return false;
    for (unsigned char c : game) if (!(std::isalnum(c) || c == '_' || c == '-')) return false;
    return true;
}

AppFolders resolve(const Inputs& in, std::string* error) {
    AppFolders f;
    f.layout = in.layout;
    if (!valid_game_name(in.game)) { if (error) *error = "the game name '" + in.game + "' cannot be a folder name (letters, digits, '_' and '-', up to 40)"; return f; }
    auto env = [&](const char* name) -> std::string {
        if (in.environment) return in.environment(name);
        const char* v = std::getenv(name);   // NOLINT: the process' environment is the default source
        return v ? v : "";
    };
    const std::string game = in.game;
    // ---- <app data>/<game>
    if (!in.app_data_override.empty()) { f.app_data = in.app_data_override; f.app_data_origin = Origin::override_value; }
    else {
        fs::path base;
        bool vendor = true;   // desktops share one "NUE Recomp" folder between games; NUE's user root of a phone (or of a host without the variables) is the app's already
        switch (in.host) {
        case Host::windows:
            if (const std::string v = env("LOCALAPPDATA"); !v.empty()) base = u8path(v);
            break;
        case Host::macos:
            if (const std::string v = env("HOME"); !v.empty()) base = u8path(v) / "Library" / "Application Support";
            break;
        case Host::linux_desktop:
            if (const std::string v = env("XDG_DATA_HOME"); !v.empty()) base = u8path(v);
            else if (const std::string h = env("HOME"); !h.empty()) base = u8path(h) / ".local" / "share";
            break;
        case Host::android:
        case Host::ios:
            break;
        }
        if (!base.empty() && in.host != Host::android && in.host != Host::ios) f.app_data_origin = Origin::environment;
        else if (!in.nue_user_root.empty()) { base = in.nue_user_root; vendor = false; f.app_data_origin = Origin::nue_root; }
        else base.clear();
        if (!base.empty()) f.app_data = (vendor ? base / kVendorFolder : base) / u8path(game);
    }
    if (f.app_data.empty()) { if (error) *error = "no folder for the app's data: the host gives none (LOCALAPPDATA / HOME / NUE's user root), name one with --app-data-dir"; }
    // ---- <documents>/NUE Recomp/<game>
    if (!in.documents_override.empty()) { f.documents = in.documents_override; f.documents_origin = Origin::override_value; }
    else {
        fs::path base;
        if (!in.nue_documents_root.empty()) { base = in.nue_documents_root; f.documents_origin = Origin::nue_root; }
        else {
            switch (in.host) {
            case Host::windows:
                if (const std::string v = env("USERPROFILE"); !v.empty()) base = u8path(v) / "Documents";
                break;
            case Host::macos:
                if (const std::string v = env("HOME"); !v.empty()) base = u8path(v) / "Documents";
                break;
            case Host::linux_desktop:
                if (const std::string v = env("XDG_DOCUMENTS_DIR"); !v.empty()) base = u8path(v);
                else if (const std::string h = env("HOME"); !h.empty()) base = u8path(h) / "Documents";
                break;
            case Host::android:
                base = fs::path("/storage/emulated/0/Documents");   // the shared storage's Documents; reading it needs the user's grant (SAF) from Android 11
                break;
            case Host::ios:
                break;   // the app's own Documents folder: only NUE knows it (nue_documents_root)
            }
            if (!base.empty()) f.documents_origin = Origin::environment;
        }
        if (!base.empty()) f.documents = base / kVendorFolder / u8path(game);
    }
    if (f.app_data.empty()) return f;
    f.saves = f.app_data / kSavesFolder;
    f.mods = f.app_data / kModsFolder;
    f.packs = f.app_data / kPacksFolder;
    f.packs_main = f.packs / kMainFolder;
    f.packs_patch = f.packs / kPatchFolder;
    return f;
}

fs::path create(const AppFolders& f) {
    if (!f.valid()) return f.app_data;
    for (const fs::path* p : {&f.app_data, &f.saves, &f.mods, &f.packs_main, &f.packs_patch}) {
        std::error_code ec;
        fs::create_directories(*p, ec);
        if (ec || !fs::is_directory(*p, ec)) return *p;
    }
    return {};
}

fs::path obb_folder(const fs::path& user_root) {
    // .../Android/data/<package>/files[/...] -> .../Android/obb/<package>
    std::vector<fs::path> parts(user_root.begin(), user_root.end());
    for (size_t i = 0; i + 2 < parts.size(); ++i) {
        if (parts[i] == "Android" && parts[i + 1] == "data") {
            fs::path out;
            for (size_t k = 0; k < i; ++k) out /= parts[k];
            return out / "Android" / "obb" / parts[i + 2];
        }
    }
    return {};
}

std::vector<fs::path> obb_files(const fs::path& folder) {
    struct Item { int rank; unsigned long version; fs::path path; };
    std::vector<Item> items;
    std::error_code ec;
    for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
        const std::string name = it->path().filename().string();
        const bool patch = name.rfind("patch.", 0) == 0, main_file = name.rfind("main.", 0) == 0;
        if ((!patch && !main_file) || name.size() < 4 || name.substr(name.size() - 4) != ".obb") continue;
        const size_t start = patch ? 6 : 5, dot = name.find('.', start);
        unsigned long version = 0;
        try { version = std::stoul(name.substr(start, dot == std::string::npos ? std::string::npos : dot - start)); } catch (...) {}
        items.push_back({patch ? 0 : 1, version, it->path()});
    }
    std::sort(items.begin(), items.end(), [](const Item& a, const Item& b) { return a.rank != b.rank ? a.rank < b.rank : a.version > b.version; });
    std::vector<fs::path> out;
    for (auto& i : items) out.push_back(std::move(i.path));
    return out;
}

}  // namespace nfsu2::platform::folders
