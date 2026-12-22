// Hooks the GPU texture store of a PackStorage into NUE's Direct3D 9 layer (nue-engine legacy-d3d9: LayerOptions::ready_texture_hook). One call where the launcher fills the layer's options:
//
//     const std::string line = nfsu2::platform::nue_backend::install_ready_texture_hook(*pack_storage, layer_options);   // log it
//
// It sets `ready_texture_hook` and `ready_texture_user` when the storage has a GPU store (PackStorage::has_gpu_store) and leaves them alone otherwise. The layer then asks, once per DXT /
// A8R8G8B8 texture the game has filled, for ready ASTC 4x4 levels by the content of the levels; a hit is uploaded without a copy (the pointers are into the store's mapping, which the
// PackStorage keeps until it is destroyed: it must outlive the layer and every device made with these options). A miss, and a texture the store left out, take the layer's own path.
// Needs a NUE with nue/d3d9_layer.hpp that has ReadyTextureHook (legacy-d3d9 c237f63 and later). Thread: the hook runs on the layer's thread and only reads.
#pragma once
#include "nue/d3d9_layer.hpp"
#include "platform/nue/gpu_texture_hook.hpp"
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace nfsu2::platform::nue_backend {

namespace detail {
struct ReadyBinding { PackStorage* storage = nullptr; };
inline bool ready_texture_hook_thunk(void* user, const nue::d3d9::ReadyTextureQuery& q, nue::d3d9::ReadyLevel* out) {
    return fill_ready_levels(*static_cast<ReadyBinding*>(user)->storage, q, out);
}
// The bindings live as long as the process (a handful of bytes per call): the layer keeps the user pointer for the life of the device.
inline ReadyBinding* new_ready_binding(PackStorage& storage) {
    static std::mutex m;
    static std::vector<std::unique_ptr<ReadyBinding>> all;
    std::lock_guard lock(m);
    all.push_back(std::make_unique<ReadyBinding>());
    all.back()->storage = &storage;
    return all.back().get();
}
}  // namespace detail

// Returns a line for the log: whether the store is there and what it holds.
inline std::string install_ready_texture_hook(PackStorage& storage, nue::d3d9::LayerOptions& options) {
    if (!storage.has_gpu_store()) return "GPU texture store: none (no textures.astc4x4 in the archive / package folder): textures are made as before";
    options.ready_texture_hook = &detail::ready_texture_hook_thunk;
    options.ready_texture_user = detail::new_ready_binding(storage);
    return "GPU texture store: found, ready textures hooked into the Direct3D 9 layer (ASTC 4x4 by content; the store is mapped at the first lookup)";
}

}  // namespace nfsu2::platform::nue_backend
