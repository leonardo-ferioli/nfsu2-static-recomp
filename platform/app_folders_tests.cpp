// platform/app_folders: where the app's folders are on each host, from a made-up environment (no disk, no NUE).
#include "platform/app_folders.hpp"
#include <cstdio>
#include <map>
#include <string>

using namespace nfsu2::platform::folders;
namespace {
int failures = 0;
void check(bool ok, const std::string& what) { if (!ok) { ++failures; std::fprintf(stderr, "FAIL: %s\n", what.c_str()); } }
std::string g(const fs::path& p) { return p.generic_string(); }

Inputs with(Host host, std::map<std::string, std::string> env) {
    Inputs in;
    in.host = host;
    in.environment = [env](const char* name) { const auto it = env.find(name); return it == env.end() ? std::string() : it->second; };
    return in;
}
}  // namespace

int main() {
    {   // Windows
        const auto f = resolve(with(Host::windows, {{"LOCALAPPDATA", "C:/Users/Ana/AppData/Local"}, {"USERPROFILE", "C:/Users/Ana"}}));
        check(g(f.app_data) == "C:/Users/Ana/AppData/Local/NUE Recomp/nfsu2", "windows app data: " + g(f.app_data));
        check(g(f.saves) == g(f.app_data) + "/saves" && g(f.mods) == g(f.app_data) + "/mods" && g(f.packs_main) == g(f.app_data) + "/packs/main" && g(f.packs_patch) == g(f.app_data) + "/packs/patch", "windows subfolders");
        check(g(f.documents) == "C:/Users/Ana/Documents/NUE Recomp/nfsu2", "windows documents: " + g(f.documents));
        check(f.app_data_origin == Origin::environment && f.documents_origin == Origin::environment, "origins");
    }
    {   // macOS
        const auto f = resolve(with(Host::macos, {{"HOME", "/Users/ana"}}));
        check(g(f.app_data) == "/Users/ana/Library/Application Support/NUE Recomp/nfsu2", "macos app data: " + g(f.app_data));
        check(g(f.documents) == "/Users/ana/Documents/NUE Recomp/nfsu2", "macos documents");
    }
    {   // Linux: XDG variables, then HOME
        auto f = resolve(with(Host::linux_desktop, {{"HOME", "/home/ana"}}));
        check(g(f.app_data) == "/home/ana/.local/share/NUE Recomp/nfsu2" && g(f.documents) == "/home/ana/Documents/NUE Recomp/nfsu2", "linux defaults");
        f = resolve(with(Host::linux_desktop, {{"HOME", "/home/ana"}, {"XDG_DATA_HOME", "/data/xdg"}, {"XDG_DOCUMENTS_DIR", "/docs"}}));
        check(g(f.app_data) == "/data/xdg/NUE Recomp/nfsu2" && g(f.documents) == "/docs/NUE Recomp/nfsu2", "linux XDG");
    }
    {   // Android: NUE's user root (the app's files dir) is the base; the shared Documents
        auto in = with(Host::android, {});
        in.nue_user_root = "/sdcard/Android/data/org.nue.recomp/files";
        const auto f = resolve(in);
        check(g(f.app_data) == "/sdcard/Android/data/org.nue.recomp/files/nfsu2" && f.app_data_origin == Origin::nue_root, "android app data: " + g(f.app_data));
        check(g(f.documents) == "/storage/emulated/0/Documents/NUE Recomp/nfsu2", "android documents: " + g(f.documents));
        in.nue_documents_root = "/storage/1234-5678/Documents";
        check(g(resolve(in).documents) == "/storage/1234-5678/Documents/NUE Recomp/nfsu2" && resolve(in).documents_origin == Origin::nue_root, "android documents from NUE");
    }
    {   // iOS: Application Support of the app, the app's Documents from NUE only
        auto in = with(Host::ios, {{"HOME", "/var/mobile/Containers/Data/Application/X"}});
        in.nue_user_root = "/var/mobile/Containers/Data/Application/X/Library/Application Support";
        auto f = resolve(in);
        check(g(f.app_data) == "/var/mobile/Containers/Data/Application/X/Library/Application Support/nfsu2", "ios app data: " + g(f.app_data));
        check(f.documents.empty(), "ios documents need NUE's root");
        in.nue_documents_root = "/var/mobile/Containers/Data/Application/X/Documents";
        check(g(resolve(in).documents) == "/var/mobile/Containers/Data/Application/X/Documents/NUE Recomp/nfsu2", "ios documents from NUE");
    }
    {   // overrides win; a host with nothing gives nothing; the game name is checked
        auto in = with(Host::windows, {{"LOCALAPPDATA", "C:/L"}, {"USERPROFILE", "C:/U"}});
        in.app_data_override = "D:/Game Data";
        in.documents_override = "E:/My PC copy";
        const auto f = resolve(in);
        check(g(f.app_data) == "D:/Game Data" && g(f.packs_main) == "D:/Game Data/packs/main" && g(f.documents) == "E:/My PC copy" && f.app_data_origin == Origin::override_value, "overrides");
        std::string error;
        check(!resolve(with(Host::windows, {}), &error).valid() && !error.empty(), "no LOCALAPPDATA: no folder, with a reason");
        auto nue_only = with(Host::windows, {});
        nue_only.nue_user_root = "C:/nue/user";
        check(g(resolve(nue_only).app_data) == "C:/nue/user/nfsu2", "NUE's user root when the environment has nothing");
        auto bad = with(Host::windows, {{"LOCALAPPDATA", "C:/L"}});
        bad.game = "../etc";
        check(!resolve(bad, &error).valid() && error.find("folder name") != std::string::npos, "a game name with separators is refused");
        bad.game = "nfsu2-port_2";
        check(resolve(bad).valid(), "letters, digits, - and _");
        check(!valid_game_name("") && !valid_game_name(std::string(41, 'a')) && !valid_game_name("a b"), "game name rules");
    }
    {   // create(): everything but the documents
        const fs::path base = fs::temp_directory_path() / "nfsu2_app_folders_test";
        std::error_code ec;
        fs::remove_all(base, ec);
        Inputs in = with(Host::windows, {{"LOCALAPPDATA", (base / "local").generic_string()}, {"USERPROFILE", (base / "user").generic_string()}});
        const auto f = resolve(in);
        check(create(f).empty(), "create succeeds");
        check(fs::is_directory(f.saves) && fs::is_directory(f.mods) && fs::is_directory(f.packs_main) && fs::is_directory(f.packs_patch), "the app's folders exist");
        check(!fs::exists(f.documents), "the user's folder is never made");
        fs::remove_all(base, ec);
    }
    {   // which hosts use the tree
        check(default_layout(Host::windows, false) == Layout::system && default_layout(Host::windows, true) == Layout::system, "windows: system");
        check(default_layout(Host::linux_desktop, false) == Layout::system && default_layout(Host::linux_desktop, true) == Layout::app, "linux: system on x86_64, app on arm");
        check(default_layout(Host::android, false) == Layout::app && default_layout(Host::ios, true) == Layout::app && default_layout(Host::macos, false) == Layout::app && default_layout(Host::macos, true) == Layout::app, "android, ios, macos: app");
        Layout l = Layout::app;
        check(parse_layout("system", l) && l == Layout::system && parse_layout("app", l) && l == Layout::app && !parse_layout("auto", l) && !parse_layout("", l), "parse_layout");
        auto in = with(Host::windows, {{"LOCALAPPDATA", "C:/L"}});
        check(resolve(in).layout == default_layout(), "the layout of the inputs is the build's by default");
        in.layout = Layout::app;
        check(resolve(in).layout == Layout::app, "and can be forced");
    }
    if (failures) return 1;
    std::puts("app_folders_tests: ok");
    return 0;
}
