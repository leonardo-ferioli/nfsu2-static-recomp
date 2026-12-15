// Where the game keeps its saves on every host (docs/SAVES.md), and how the 64-bit launcher protects and moves them.
//
// What the game does (SPEED2.EXE, the function at 0x4a9c40, the only caller of SHGetFolderPathA in the program):
//   SHGetFolderPathA(NULL, CSIDL_LOCAL_APPDATA | CSIDL_FLAG_CREATE, NULL, 0, buffer); CreateDirectoryA(buffer);
//   appends "\" and "NFS Underground 2" (the string at 0x78e8f4, through the pointer at 0x7f66a0); CreateDirectoryA again;
//   then counts the entries of "<that folder>\*" with FindFirstFileA / FindNextFileA (more than "." and ".." means there are saves).
// The profiles live in that folder, one folder per profile holding a file of the same name ("NAME\NAME"). The game's settings are not
// there: the original keeps them in the registry, the port in its registry file (registry64.txt).
//
// The launcher decides which native folder the game's "local application data" is (Location::app_data); the Win32 layer shows it to the
// guest as a drive (Win32LayerOptions::app_data_path), so the native path, its separators and its encoding never reach the game.
#pragma once
#include <filesystem>
#include <string>
#include <vector>

namespace nfsu2raw::saves {
namespace fs = std::filesystem;

inline constexpr const char* kGameFolder = "NFS Underground 2";   // the folder the game adds below its local application data
inline constexpr const char* kBackupsFolder = "save-backups";     // below NUE's "user" root
inline constexpr const char* kMigrationRecord = "save-migration.txt";

// Where the app-data folder comes from, in the order they win.
enum class Origin { command_line, launcher_ini, mod_setting, app_saves, system_folder, nue_user_root, none };
const char* origin_name(Origin);

// Two layouts (the user's rule, docs/SAVES.md): "system" on Windows and Linux x86_64, where the saves are where the system's usual folder for
// them is; "app" on Android, iOS, macOS and Linux aarch64, where the app owns <app data>/<game>/saves|mods|packs (platform/app_folders.hpp)
// and the saves are its saves/. The layout itself is decided with the app folders (one switch for both); here it only picks the candidate.
struct Candidates {
    fs::path command_line;            // --save-dir
    fs::path launcher_ini;            // [launcher] save_dir=
    fs::path mod_setting;             // [MISC] CustomUserFilesDirectoryInGameDir, joined to the game folder
    fs::path app_saves;               // app layout: <app data>/<game>/saves (empty in the system layout)
    fs::path system_folder;           // system layout: Windows FOLDERID_LocalAppData (the original game's), Linux $XDG_DATA_HOME or ~/.local/share
    fs::path nue_user_root;           // last resort: NUE's "user" root
};
// The system layout's folder from the environment, for a host that is not Windows (Windows asks the shell): $XDG_DATA_HOME, else $HOME/.local/share.
fs::path xdg_data_home(const char* xdg_data_home, const char* home);

struct Location {
    fs::path app_data;                // what SHGetFolderPathA(CSIDL_LOCAL_APPDATA) names for the game; empty with Origin::none
    Origin origin = Origin::none;
    fs::path profiles() const { return app_data / kGameFolder; }
};

// A --save-dir / save_dir= value may name the folder of the profiles itself ("...\NFS Underground 2", any case): the app-data folder is then
// its parent, so the game does not make a second "NFS Underground 2" inside it.
fs::path app_data_from_save_dir(const fs::path& value);
Location choose(const Candidates&);

// ---- backups: before the port writes into the folder of the profiles, a dated copy of it, never overwritten
struct BackupResult {
    enum Kind { nothing_to_back_up, unchanged, created, failed } kind = nothing_to_back_up;
    fs::path folder;                  // created: the new copy; unchanged: the latest copy, equal to the folder now
    std::string error;
};
// `stamp` names the copy ("2026-12-15 153000"): <backups>/NFS Underground 2 <stamp>. A copy is made when the folder has entries and differs
// from the latest copy; a name already in use gets " (2)", " (3)"... A copy is written as "<name>.partial" and renamed when complete.
BackupResult back_up(const fs::path& profiles, const fs::path& backups, const std::string& stamp);
std::string timestamp_now();          // local time, "YYYY-MM-DD HHMMSS"

// ---- migration: profiles an earlier port build left in the game folder
struct MigrationResult {
    bool already_done = false;        // the record lists the source: nothing was looked at
    std::vector<std::string> copied, identical, conflicts;   // names of the entries of the source
    std::string error;
};
// Copies every entry of `source` that `profiles` does not have. An entry both have with different contents is a conflict: neither is
// touched. Nothing is deleted. A source with entries is written to `record` (one UTF-8 path per line) and is not looked at again.
MigrationResult migrate(const fs::path& source, const fs::path& profiles, const fs::path& record);

bool same_tree(const fs::path& a, const fs::path& b);   // same names (exactly), same bytes
std::string utf8(const fs::path&);
fs::path from_utf8(const std::string&);

}  // namespace nfsu2raw::saves
