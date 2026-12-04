// Platform API storage over NUE's virtual file system (include/nue/storage.h): the game's files through nue_vfs_* / nue_file_* instead of std::filesystem.
// 64-bit hosts with NUE only; links nue::nue. NUE must be initialised (nue_init) before the first call.
//
// Roots. The port's paths are "data:GLOBAL/GLOBALA.BUN" (platform/storage.hpp). NUE's VFS is process wide, with its own "data" root (the folder of the
// program, or the imported game data on a phone), so this storage does not mount the game's folder on that root: every root of its own is mounted under a private
// name ("nfsu2-<instance>-<root>") and the paths are rewritten on the way in. Two instances (a test, a second facade) never see each other's mounts, and the
// game's folder never shows up in a lookup of the launcher's. A host whose game data already is a NUE root (Android: the imported copy, an OBB) names it with
// use_nue_root("data", "data") and nothing is mounted.
#pragma once
#include "platform/storage.hpp"
#include <memory>
#include <string>

namespace nfsu2::platform::nue_backend {

class NueStorage : public Storage {
public:
    // Serve `root` (as the port names it: "data", "user") from the NUE root `nue_root` that already exists. Call before the first path of that root is used.
    virtual Status use_nue_root(std::string_view root, std::string_view nue_root) = 0;
};

std::unique_ptr<NueStorage> make_nue_storage();

}  // namespace nfsu2::platform::nue_backend
