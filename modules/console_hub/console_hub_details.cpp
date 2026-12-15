#include "console_hub_details.hpp"

#include <atomic>

namespace nfsu2::consolehub {
namespace {
std::atomic<ConsolePlatform> g_platform{ConsolePlatform::pc};
std::atomic<int> g_configuration{1};
}  // namespace

uint32_t engage_dpad_texture(ConsolePlatform platform, int configuration) {
    const bool left = configuration >= 5;   // the Xbox code: configuration type below 5 -> the cross, from 5 up -> _LEFT
    switch (platform) {
        case ConsolePlatform::xbox: return left ? kDpadXboxLeft : kDpadXbox;
        case ConsolePlatform::ps2: return left ? kDpadPs2Left : kDpadPs2;
        case ConsolePlatform::pc: break;
    }
    return 0;
}

void set_detail_state(ConsolePlatform platform, int configuration) {
    g_configuration.store(configuration, std::memory_order_relaxed);
    g_platform.store(platform, std::memory_order_release);
}

uint32_t engage_dpad_now() {
    return engage_dpad_texture(g_platform.load(std::memory_order_acquire), g_configuration.load(std::memory_order_relaxed));
}

}  // namespace nfsu2::consolehub
