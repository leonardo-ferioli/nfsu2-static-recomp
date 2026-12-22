// The game's stream queues: the chunk is stored before the count (stream_queue.hpp).
#include "stream_queue.hpp"
#include "guest_memory.hpp"
#include "guest_platform.hpp"
#include "host_os.hpp"
#include "runtime.hpp"
#ifdef NFSU2_FAST_BACKEND
#include "mods.hpp"
#endif
#include <atomic>

namespace nfsu2raw::stream_queue {
namespace {
bool g_enabled = false;
constexpr unsigned kEax = 0, kEsp = 16;

void before_add(Cpu& c) {
    const uint32_t queue = uint32_t(r<4>(c, kEax));
    if (*nfsu2::guest::ptr<uint32_t>(queue + kCount)) return;       // not empty: the reader owns the chunk
    *nfsu2::guest::ptr<uint32_t>(queue + kChunk) = *nfsu2::guest::ptr<uint32_t>(uint32_t(r<4>(c, kEsp)) + 0x14);
    std::atomic_thread_fence(std::memory_order_release);           // before the store of the count that the game does next
}
void before_read(Cpu&) { std::atomic_thread_fence(std::memory_order_acquire); }

void say(const char* text) { if (auto* platform = GuestPlatform::active()) platform->log_line(text); }
}  // namespace

void attach() {
    g_enabled = host_os::environment("NFSU2_STREAM_QUEUE_ORDER") != "0";
    if (!g_enabled) { say("stream queues: NFSU2_STREAM_QUEUE_ORDER=0, the game's own order (its race stays open)"); return; }
#ifdef NFSU2_FAST_BACKEND
    const int add = mod_hook_index("stream_queue_add"), read = mod_hook_index("stream_queue_read");
    if (add < 0 || read < 0) {
        say("stream queues: the translated code has no stream_queue_add / stream_queue_read hooks (mods/platform_spec.json): its pages were generated before them, the game's race stays open");
        return;
    }
    mod_hook_table[add] = before_add;
    mod_hook_table[read] = before_read;
#endif
    say("stream queues: a chunk is stored before the count that announces it (hooks stream_queue_add, stream_queue_read)");
}

void detach() {
#ifdef NFSU2_FAST_BACKEND
    for (const char* name : {"stream_queue_add", "stream_queue_read"})
        if (const int i = mod_hook_index(name); i >= 0) mod_hook_table[i] = nullptr;
#endif
}

void run_reference(Cpu& c) {
    if (!g_enabled) return;
    if (c.pc == kAdd) before_add(c);
    else if (c.pc == kRead) before_read(c);
}
}  // namespace nfsu2raw::stream_queue
