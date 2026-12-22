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
#ifdef NFSU2_FAST_BACKEND
constexpr const char* kReadHooks[] = {"stream_queue_read", "stream_queue_read_2", "stream_queue_read_3"};   // at kReads, in that order
#endif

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
    const int add = mod_hook_index("stream_queue_add");
    if (add < 0) {
        say("stream queues: the translated code has no stream_queue_add hook (mods/platform_spec.json): its pages were generated before it, the game's race stays open");
        return;
    }
    mod_hook_table[add] = before_add;
    bool all = true;
    for (const char* name : kReadHooks) {
        const int read = mod_hook_index(name);
        if (read >= 0) mod_hook_table[read] = before_read;
        else all = false;
    }
    if (!all) say("stream queues: the translated code lacks some of the stream_queue_read hooks: the readers are in order on x86 hosts only");
#endif
    say("stream queues: a chunk is stored before the count that announces it (hooks stream_queue_add, stream_queue_read)");
}

void detach() {
#ifdef NFSU2_FAST_BACKEND
    if (const int i = mod_hook_index("stream_queue_add"); i >= 0) mod_hook_table[i] = nullptr;
    for (const char* name : kReadHooks)
        if (const int i = mod_hook_index(name); i >= 0) mod_hook_table[i] = nullptr;
#endif
}

void run_reference(Cpu& c) {
    if (!g_enabled) return;
    if (c.pc == kAdd) before_add(c);
    else for (uint32_t read : kReads) if (c.pc == read) before_read(c);
}
}  // namespace nfsu2raw::stream_queue
