// The sound library's lock (audio_lib_claim.hpp): the game's 0x73b620 against a transcription of its instructions, and the mutual exclusion of the
// compare-exchange against threads that would otherwise both be inside.
#include "audio_lib_claim.hpp"
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <thread>
#include <vector>

using namespace nfsu2raw::audio_lib;

namespace {
int g_failures = 0, g_checks = 0;
#define CHECK(condition) do { ++g_checks; if (!(condition)) { ++g_failures; std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition); } } while (0)

// Guest memory for the tests: every address the logic can touch exists before a thread starts, so the map is only read afterwards.
struct FakeMemory final : Memory {
    std::map<uint32_t, uint32_t> words;
    std::map<uint32_t, uint8_t> bytes;
    FakeMemory() {
        words[kLockWord] = 0;
        words[kCurrentContext] = 0;
        for (uint32_t i = 0; i < kContextCount; ++i) { words[kContexts + i * kContextSize + 0x30] = 0; words[kContexts + i * kContextSize + 0x34] = 0; }
    }
    uint32_t& word(uint32_t address) override { return words.at(address); }
    uint8_t byte(uint32_t address) override { auto it = bytes.find(address); return it == bytes.end() ? 0x90 : it->second; }
    void code(uint32_t at, std::initializer_list<uint8_t> list) { for (uint8_t b : list) bytes[at++] = b; }
};

// The game's 0x73b620, instruction by instruction (see the disassembly in docs/AUDIO_LIB_RACE.md); `ecx` and `eax` as the caller left them.
struct Original { uint32_t eax, ecx, edx; };
Original original_select(FakeMemory& m, int32_t index, uint32_t ecx) {
    uint32_t& lock = m.words[kLockWord];
    uint32_t eax = lock;                                         // mov eax, [lock]; test eax, eax; jne L1
    if (eax == 0) { eax = 0xffffffffu; lock = eax; }             // or eax, -1; mov [lock], eax
    const uint32_t edx = uint32_t(index);                        // L1: mov edx, [esp + 4]; test edx, edx; jl L2; cmp edx, 4; jge L2
    if (index >= 0 && index < 4) {
        ecx = uint32_t(index) * kContextSize;                    // imul ecx, ecx, 0x928
        if (m.words[kContexts + 0x34 + ecx] != 0) {              // mov esi, [ecx + 0x8b5744]; test esi, esi; je L2
            eax = m.words[kContexts + 0x30 + ecx];               // mov eax, [ecx + 0x8b5740]
            ecx = kContexts + ecx;                               // lea ecx, [ecx + 0x8b5710]
            m.words[kCurrentContext] = ecx;                      // mov [0x8b7bb0], ecx
            lock = eax;                                          // mov [lock], eax
            return {eax, ecx, edx};
        }
    }
    if (index != -1) { eax = 0; lock = 0; }                      // L2: cmp edx, -1; je done; xor eax, eax; mov [lock], eax
    return {eax, ecx, edx};
}

void fill(FakeMemory& m, uint32_t lock, uint32_t used_mask, uint32_t lock_values) {
    m.words[kLockWord] = lock;
    m.words[kCurrentContext] = 0x1234;
    for (uint32_t i = 0; i < kContextCount; ++i) {
        m.words[kContexts + i * kContextSize + 0x34] = (used_mask >> i & 1) ? 0x8b9000u + i : 0;
        m.words[kContexts + i * kContextSize + 0x30] = 0x11000000u * (i + 1) + lock_values;
    }
}

void test_patterns() {
    FakeMemory m;
    m.code(0x1000, {0x6a, 0xff, 0xe8, 1, 2, 3, 4});                 // push -1; call
    CHECK(takes_library(m, 0x1007));
    m.code(0x2000, {0x83, 0xcf, 0xff, 0x57, 0xe8, 1, 2, 3, 4});     // or edi, -1; push edi; call
    CHECK(takes_library(m, 0x2009));
    m.code(0x3000, {0x0f, 0xb6, 0xc3, 0x50, 0xe8, 1, 2, 3, 4});     // movzx eax, bl; push eax; call
    CHECK(!takes_library(m, 0x3009));
    m.code(0x4000, {0x6a, 0x00, 0xe8, 1, 2, 3, 4});                 // push 0; call
    CHECK(!takes_library(m, 0x4007));
    m.code(0x5000, {0x6a, 0xff, 0x90, 1, 2, 3, 4});                 // not a call
    CHECK(!takes_library(m, 0x5007));
}

// Everything the function does that the race fix does not touch is the game's: the same registers and words for every lock word, context set and index.
void test_same_as_the_game() {
    const int32_t indexes[] = {-1, 0, 1, 2, 3, 4, 5, 100, -2, -100, 0x7fffffff, int32_t(0x80000000)};
    const uint32_t locks[] = {0, 0xffffffffu, 5, 0x11000000u};
    for (uint32_t lock : locks)
        for (uint32_t mask = 0; mask < 16; ++mask)
            for (int32_t index : indexes) {
                FakeMemory a, b;
                fill(a, lock, mask, 7);
                fill(b, lock, mask, 7);
                const uint32_t caller_ecx = 0xabcdef01u;
                const Original o = original_select(a, index, caller_ecx);
                const Selected s = select(b, index, 0x9000 /* a call that does not take the library: no code bytes there */, caller_ecx);
                CHECK(!s.lost);
                CHECK(s.eax == o.eax);
                CHECK(s.ecx == o.ecx);
                CHECK(s.edx == o.edx);
                CHECK(a.words == b.words);
            }
}

// The call that takes the library: free -> -1 and success, as the game; taken -> eax 0 and the word untouched (the game went on as if it were its own).
void test_take() {
    FakeMemory m;
    m.code(0x1000, {0x6a, 0xff, 0xe8, 1, 2, 3, 4});
    fill(m, 0, 0xf, 3);
    Selected s = select(m, -1, 0x1007, 0x55);
    CHECK(!s.lost && s.eax == 0xffffffffu && m.words[kLockWord] == 0xffffffffu && m.words[kCurrentContext] == 0x1234);
    s = select(m, -1, 0x1007, 0x55);
    CHECK(s.lost && s.eax == 0 && m.words[kLockWord] == 0xffffffffu);
    // the lock a context selection leaves is not -1 but the context's value: that is taken as well
    fill(m, 0x11000000u, 0xf, 3);
    s = select(m, -1, 0x1007, 0x55);
    CHECK(s.lost && s.eax == 0 && m.words[kLockWord] == 0x11000000u);
    // the second call of an entry point (a context index) after the first took the library: the game's behaviour, the lock word becomes the context's
    fill(m, 0xffffffffu, 0xf, 3);
    s = select(m, 2, 0x9000, 0x55);
    CHECK(!s.lost && s.ecx == kContexts + 2 * kContextSize && m.words[kCurrentContext] == s.ecx && m.words[kLockWord] == s.eax && s.eax != 0);
    // the pump
    fill(m, 0, 0, 0);
    CHECK(pump_take(m) && m.words[kLockWord] == 0xffffffffu);
    CHECK(!pump_take(m) && m.words[kLockWord] == 0xffffffffu);
    fill(m, 0x11000000u, 0, 0);
    CHECK(!pump_take(m));
}

// Threads that each do what an entry point does: take the library (the game's check first), work, release as the game does (the context word, then the lock).
// With the compare-exchange never two are inside; the loser leaves as the game's busy path does.
void test_exclusion() {
    FakeMemory m;
    m.code(0x1000, {0x6a, 0xff, 0xe8, 1, 2, 3, 4});
    fill(m, 0, 0xf, 1);
    std::atomic<int> inside{0};
    std::atomic<int> max_inside{0}, entered{0}, lost{0}, violations{0};
    constexpr int kThreads = 6, kRounds = 300000;
    auto body = [&](bool pump) {
        for (int i = 0; i < kRounds; ++i) {
            if (m.words[kLockWord] != 0) continue;                       // the game's own check (a plain read, as in the translated code)
            bool got;
            if (pump) got = pump_take(m);
            else { const Selected s = select(m, -1, 0x1007, 0); got = s.eax != 0; if (s.lost) ++lost; }
            if (!got) { if (pump) ++lost; continue; }
            const int now = ++inside;
            int seen = max_inside.load();
            while (now > seen && !max_inside.compare_exchange_weak(seen, now)) {}
            if (now != 1) ++violations;
            ++entered;
            for (volatile int spin = 0; spin < 20; spin = spin + 1) {}
            --inside;
            m.words[kCurrentContext] = 0;                                // the exit: the current context, then the lock word
            std::atomic_thread_fence(std::memory_order_release);
            m.words[kLockWord] = 0;
        }
    };
    std::vector<std::thread> threads;
    for (int t = 0; t < kThreads; ++t) threads.emplace_back(body, t == 0);
    for (auto& t : threads) t.join();
    std::printf("exclusion: %d entries, %d lost races, most threads inside at once: %d\n", entered.load(), lost.load(), max_inside.load());
    CHECK(violations.load() == 0);
    CHECK(max_inside.load() == 1);
    CHECK(entered.load() > 0);
}

// The game's own two steps under the same load, to show the test can see the race (printed, not asserted: it depends on the machine).
void demonstrate_game_race() {
    std::atomic<uint32_t> word{0};
    std::atomic<int> inside{0}, violations{0};
    constexpr int kThreads = 6, kRounds = 300000;
    std::vector<std::thread> threads;
    for (int t = 0; t < kThreads; ++t)
        threads.emplace_back([&] {
            for (int i = 0; i < kRounds; ++i) {
                if (word.load(std::memory_order_relaxed) != 0) continue;       // cmp [lock], 0; jne busy
                word.store(0xffffffffu, std::memory_order_relaxed);            // ... mov [lock], -1
                if (++inside != 1) ++violations;
                for (volatile int spin = 0; spin < 20; spin = spin + 1) {}
                --inside;
                word.store(0, std::memory_order_relaxed);
            }
        });
    for (auto& t : threads) t.join();
    std::printf("the game's check and set, same load: %d times two or more threads inside (the race the fix closes)\n", violations.load());
}
}  // namespace

int main() {
    test_patterns();
    test_same_as_the_game();
    test_take();
    test_exclusion();
    demonstrate_game_race();
    std::printf("audio_lib_claim_tests: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}
