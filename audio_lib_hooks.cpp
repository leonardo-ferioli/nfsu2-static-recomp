// The platform's side of audio_lib_claim.hpp: the two hooks of the translated code over the guest arena, and the reference engine's equivalent.
#include "audio_lib_claim.hpp"
#include "guest_memory.hpp"
#include "guest_platform.hpp"
#include "host_os.hpp"
#include "runtime.hpp"
#ifdef NFSU2_FAST_BACKEND
#include "mods.hpp"
#endif
#include <atomic>
#include <string>

namespace nfsu2raw::audio_lib {
namespace {

std::atomic<uint64_t> g_races{0};
std::atomic<bool> g_enabled{true};

struct ArenaMemory final : Memory {
    uint32_t& word(uint32_t address) override { return *nfsu2::guest::ptr<uint32_t>(address); }
    uint8_t byte(uint32_t address) override { return *nfsu2::guest::ptr<uint8_t>(address); }
};
ArenaMemory g_arena;

void note_race(const char* where) {
    const uint64_t n = g_races.fetch_add(1, std::memory_order_relaxed) + 1;
    if (n <= 20)
        if (auto* platform = GuestPlatform::active())
            platform->log_line(std::string("audio library: ") + where + " found the library taken by the other thread after its own check (the game's race, closed here; " + std::to_string(n) + ")");
}

// The registers a hook sees: ESP points at the return address, the first argument above it.
uint32_t read_reg(Cpu& c, unsigned offset) { return uint32_t(r<4>(c, offset)); }
void write_reg(Cpu& c, unsigned offset, uint32_t value) { wr<4>(c, offset, value); }
constexpr unsigned kEax = 0, kEcx = 4, kEdx = 8, kEsp = 16;

// 0x73b620 as a function hook (the generated code performs the `ret`).
void select_hook(Cpu& c) {
    const uint32_t sp = read_reg(c, kEsp);
    const uint32_t ret = *nfsu2::guest::ptr<uint32_t>(sp);
    const int32_t index = *nfsu2::guest::ptr<int32_t>(sp + 4);
    const Selected s = select(g_arena, index, ret, read_reg(c, kEcx));
    write_reg(c, kEax, s.eax);
    write_reg(c, kEcx, s.ecx);
    write_reg(c, kEdx, s.edx);
    if (s.lost) note_race("the call that takes the library");
}
// 0x73b92e as a replacement: the store is a compare-exchange; when the library is taken the pump ends where the game's own check ends it.
void pump_take_hook(Cpu& c) {
    if (pump_take(g_arena)) return;                                   // c.pc stays: the generated code goes on after the store
    write_reg(c, kEsp, read_reg(c, kEsp) + 12);                       // the three registers the pump pushed before the store
    c.pc = kPumpBusyExit;
    note_race("the pump");
}

}  // namespace

void attach() {
    g_races = 0;
    g_enabled = true;
    // NFSU2_AUDIO_LIB_CLAIM=0 runs the game's own two-step lock (the comparison run: the crash this closes is back, about one boot in ten on a machine with free cores).
    if (host_os::environment("NFSU2_AUDIO_LIB_CLAIM") == "0") {
        g_enabled = false;
        if (auto* platform = GuestPlatform::active()) platform->log_line("audio library: NFSU2_AUDIO_LIB_CLAIM=0, the game's own lock (its race stays open)");
        return;
    }
#ifdef NFSU2_FAST_BACKEND
    const int a = mod_hook_index("snd_lib_select"), b = mod_hook_index("snd_pump_take");
    if (a < 0 || b < 0) {
        if (auto* platform = GuestPlatform::active())
            platform->log_line("audio library: the translated code has no snd_lib_select / snd_pump_take hooks (mods/platform_spec.json): its pages were generated before them, the game's race on the sound library is NOT closed");
        return;
    }
    mod_hook_table[a] = select_hook;
    mod_hook_table[b] = pump_take_hook;
    if (auto* platform = GuestPlatform::active()) platform->log_line("audio library: the lock of the sound library is taken atomically (hooks snd_lib_select, snd_pump_take)");
#endif
}

void detach() {
#ifdef NFSU2_FAST_BACKEND
    if (const int a = mod_hook_index("snd_lib_select"); a >= 0) mod_hook_table[a] = nullptr;
    if (const int b = mod_hook_index("snd_pump_take"); b >= 0) mod_hook_table[b] = nullptr;
#endif
    if (const uint64_t n = g_races.load())
        if (auto* platform = GuestPlatform::active())
            platform->log_line("audio library: " + std::to_string(n) + " time(s) a thread found the library taken after its own check (the game's race on 0x8b7bc0, closed)");
}

bool run_reference(Cpu& c) {
    if (!g_enabled.load(std::memory_order_relaxed)) return false;
    if (c.pc == kSelect) {
        select_hook(c);
        const uint32_t sp = read_reg(c, kEsp);
        c.pc = *nfsu2::guest::ptr<uint32_t>(sp);
        write_reg(c, kEsp, sp + 4);
        return true;
    }
    if (c.pc == kPumpTake) {
        pump_take_hook(c);
        if (c.pc == kPumpTake) c.pc = kPumpTakeEnd;
        return true;
    }
    return false;
}

uint64_t races_resolved() { return g_races.load(); }

}  // namespace nfsu2raw::audio_lib
