// Asset mods: a folder of loose files in the game's own layout that win over everything below (docs/APP_FOLDERS.md, mods/). A file the folder has for a path of the game's
// root is served from it (reads only); everything else, and every write, is the storage below's. Folders merge in listings; the folder wins a duplicate name.
// The folder is read through NUE's virtual file system (a NueStorage of its own), so it can be an Android files dir or anything NUE can mount. Thread: [any].
#pragma once
#include "platform/storage.hpp"
#include <memory>
#include <string>

namespace nfsu2::platform::nue_backend {

// null when `mods_folder` is not a folder. `game_root` is the root of `below` the folder stands for.
std::unique_ptr<Storage> make_overlay_storage(std::unique_ptr<Storage> below, const std::string& mods_folder, std::string* error = nullptr, const std::string& game_root = "data");

}  // namespace nfsu2::platform::nue_backend
