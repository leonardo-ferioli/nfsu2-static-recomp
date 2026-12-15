#include "mods_pacing.hpp"
#include "mods_internal.hpp"

namespace nfsu2raw {
namespace {
using namespace mods;

void (*g_wait)(int64_t) = nullptr;
uint32_t g_scale_address = 0;

// Replaces 0x57eb4e..0x57eb8b (tools/mods/pacing.py has the game's instructions). On entry, as there: [esp+8] holds `remaining`, the
// seconds left until the frame's deadline (a float the code before computed and found positive), and [esp+0x14] the frame's elapsed
// time. The game's loop reads the tick counter until `remaining` seconds have passed, leaves `remaining` * scale at [esp+0xc] (its
// comparison value) and adds `remaining` to [esp+0x14]; ebx is pushed and popped around it and the x87 stack is empty before and after.
void frame_wait(Cpu& c) {
    const uint32_t sp = reg(c, ESP);
    const float remaining = f32_at(sp + 8);
    if (g_wait && remaining > 0.0f) g_wait(int64_t(double(remaining) * 1e9));
    f32_at(sp + 0xc) = remaining * f32_at(g_scale_address);
    f32_at(sp + 0x14) = f32_at(sp + 0x14) + remaining;
}
}  // namespace

std::string install_frame_wait(void (*wait)(int64_t nanoseconds)) {
    if (!wait) return "frame pacing: the game's own wait (a loop on QueryPerformanceCounter)";
    g_wait = wait;
    g_scale_address = address_of("frame_wait_scale");
    install_hook("frame_wait", frame_wait);
    return "frame pacing: the end-of-frame wait sleeps instead of spinning on QueryPerformanceCounter";
}
}  // namespace nfsu2raw
