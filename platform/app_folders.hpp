// The folders of the app, one set per game, on every host (docs/APP_FOLDERS.md).
//
//   <app data>/<game>/        what the app owns
//       saves/                profiles and settings (the saves session's: save_location.hpp decides how the game's own folder maps onto it)
//       mods/                 ASSET mods: loose files in the game's own folder layout that win over the packages (like GTA SA Android's Android/data/<package>/files
//                             over the OBB). Not the launcher's native mods (widescreen, detail...), which are compiled in and set in launcher.ini.
//       packs/                the converted, compressed assets (.nuepack): packs/main/ and packs/patch/ (patch wins), the equivalent of the OBB
//   <documents>/NUE Recomp/<game>/    the user's own copy of the PC game's files (read only for the app: never modified, never deleted)
//
// Load order for a game file: mods/ (loose) > packs/patch > packs/main > <documents> (the unconverted PC copy, as the fallback).
//
// Where the two folders are:
//   Windows  %LOCALAPPDATA%\NUE Recomp\<game>\            %USERPROFILE%\Documents\NUE Recomp\<game>\
//   macOS    ~/Library/Application Support/NUE Recomp/<game>/    ~/Documents/NUE Recomp/<game>/
//   Linux    $XDG_DATA_HOME (~/.local/share)/NUE Recomp/<game>/   $XDG_DOCUMENTS_DIR (~/Documents)/NUE Recomp/<game>/
//   Android  Android/data/<package>/files/<game>/ (NUE's "user" root)    shared storage Documents/NUE Recomp/<game>/ (a permission: SAF, docs/APP_FOLDERS.md)
//   iOS      <Application Support of the app>/<game>/ (NUE's "user" root)   the app's Documents/NUE Recomp/<game>/ (visible in Files)
// The two folders can be named by the user (command line, launcher.ini); a host that knows the folders better than the environment (NUE's roots: the user root today, a
// documents root when the engine has one) passes them in. Pure functions on strings and paths: nothing here touches the disk, except create().
#pragma once
#include <filesystem>
#include <functional>
#include <string>

namespace nfsu2::platform::folders {
namespace fs = std::filesystem;

inline constexpr const char* kVendorFolder = "NUE Recomp";
inline constexpr const char* kSavesFolder = "saves";
inline constexpr const char* kModsFolder = "mods";
inline constexpr const char* kPacksFolder = "packs";
inline constexpr const char* kPatchFolder = "patch";     // below packs/
inline constexpr const char* kMainFolder = "main";       // below packs/

enum class Host { windows, macos, linux_desktop, android, ios };
Host current_host();
const char* host_name(Host);

struct Inputs {
    std::string game = "nfsu2";                          // the one constant that names the game's folders ([launcher] game_id=)
    Host host = current_host();
    fs::path app_data_override;                          // --app-data-dir / app_data_dir=: replaces <app data>/<game> (the folder that holds saves/, mods/, packs/)
    fs::path documents_override;                         // --source-dir / source_dir=: replaces <documents>/NUE Recomp/<game>
    fs::path nue_user_root;                              // NUE's "user" root, when the host has it (the base of Android and iOS)
    fs::path nue_documents_root;                         // NUE's "documents" root, when the engine has one (shared Documents on Android, the app's Documents on iOS)
    std::function<std::string(const char*)> environment; // getenv; empty: the process' environment
};

enum class Origin { override_value, nue_root, environment, none };
const char* origin_name(Origin);

struct AppFolders {
    fs::path app_data;                                   // <app data>/<game>
    fs::path saves, mods, packs, packs_main, packs_patch;
    fs::path documents;                                  // the user's copy of the PC files
    Origin app_data_origin = Origin::none, documents_origin = Origin::none;
    bool valid() const { return !app_data.empty(); }
};

// false (and `error`) for a game name that cannot be a folder name ([A-Za-z0-9_-] only, 1..40 characters).
bool valid_game_name(const std::string& game);
// The folders for these inputs. app_data is empty when the host gives no base at all (no LOCALAPPDATA, no HOME, no NUE user root); documents may be empty alone.
AppFolders resolve(const Inputs&, std::string* error = nullptr);
// Makes app_data, saves, mods, packs/main and packs/patch (never `documents`, the user's own). Returns the first path that could not be made, empty on success.
fs::path create(const AppFolders&);

}  // namespace nfsu2::platform::folders
