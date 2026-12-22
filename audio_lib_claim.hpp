#pragma once
// The game's sound library takes its lock in two steps; two threads call it; this makes the taking atomic (docs/AUDIO_LIB_RACE.md).
//
// The library (0x738e00..0x73c700: four contexts of 0x928 bytes at 0x8b5710, an "initialised" byte at 0x8b7bbc) guards itself with one word, 0x8b7bc0:
// every entry point reads it, returns -18 ("busy") when it is not zero, and otherwise takes the library with `push -1; call 0x73b620`, whose first
// lines store -1 in the word. That is a check and a set, and between them another thread can do the same. The game calls the library from the main
// thread (the sound manager, once per frame and on events) and from its audio thread (the pump, 0x73b90d, every 10 ms, which takes the word with a
// plain `mov [0x8b7bc0], -1`). When both pass the check before either has stored, both are inside; the first to leave stores 0 in the word and in
// 0x8b7bb0 (the current context) and the other reads a null context: `mov edx, [eax + 0x38]` with eax = 0 (guest address 0x38), which ended the
// process about one boot in ten on a 64-bit host with the cores to run the two threads at once. On the hardware the game was made for (one core,
// the audio thread preempting the main one) the two instructions are hardly ever split.
//
// The fix keeps the game's protocol and closes the window: the call that takes the library, and the pump's store, become a compare-exchange of the
// word (0 -> -1). The thread that loses gets what the game already gives a caller that finds the library busy: eax = 0 from 0x73b620 (every call
// site returns -18 to its caller without touching the lock), or the pump returning at once. Everything else 0x73b620 does is unchanged.
//
// Two hooks of the translated code (mods/platform_spec.json): "snd_lib_select" (a function hook on 0x73b620) and "snd_pump_take" (a replacement of the
// store at 0x73b92e). The reference engine reaches the same code through `run_reference`.
#include <cstdint>

namespace nfsu2raw {
struct Cpu;
namespace audio_lib {

constexpr uint32_t kLockWord = 0x8b7bc0u;          // 0: free; -1: taken by an entry point; [context + 0x30] while a context is selected
constexpr uint32_t kCurrentContext = 0x8b7bb0u;    // the selected context (0 when none)
constexpr uint32_t kContexts = 0x8b5710u;          // four contexts, kContextSize bytes each; +0x30 lock value, +0x34 the first word of its state (0: unused)
constexpr uint32_t kContextSize = 0x928u;
constexpr uint32_t kContextCount = 4u;
constexpr uint32_t kSelect = 0x73b620u;            // int select(int index): index -1 takes the library, 0..3 selects a context
constexpr uint32_t kPumpTake = 0x73b92eu;          // mov dword ptr [0x8b7bc0], 0xffffffff   (10 bytes)
constexpr uint32_t kPumpTakeEnd = 0x73b938u;
constexpr uint32_t kPumpBusyExit = 0x73b9a7u;      // the pump's `ret` for the case the library is busy (three registers were pushed before kPumpTake)

// The guest memory the logic touches: one word and one byte at a guest address. The platform's is the arena; the tests' is a few arrays.
class Memory {
public:
    virtual ~Memory() = default;
    virtual uint32_t& word(uint32_t guest_address) = 0;
    virtual uint8_t byte(uint32_t guest_address) = 0;
};

// What 0x73b620 returns and leaves in the registers it changes (the others are the caller's).
struct Selected {
    uint32_t eax = 0, ecx = 0, edx = 0;
    bool lost = false;          // the library was taken by the other thread between the caller's check and this call (the game's race)
};
// The game's 0x73b620 with `index` and the caller's ecx; `returns_to` is the address the call returns to (the caller tells which of its two calls this is).
Selected select(Memory& memory, int32_t index, uint32_t return_address, uint32_t ecx);

// True when the call that returns to `return_address` is the one that takes the library: `push -1; call 0x73b620`, or `or edi, -1; push edi; call`.
bool takes_library(Memory& memory, uint32_t return_address);

// The pump's `mov [0x8b7bc0], -1` as a compare-exchange: true when the word was free (and is now -1).
bool pump_take(Memory& memory);

// The platform's side (platform64.cpp). attach() installs the hooks of the translated code (a build whose pages predate them says so in the log and
// runs the game's own code), detach() removes them and says how many times the race was met.
void attach();
void detach();
// Reference engine: when c.pc is at kSelect or kPumpTake runs what the hook would, moves c.pc on and returns true.
bool run_reference(Cpu& c);
// How many times a thread lost the race since attach().
uint64_t races_resolved();

}  // namespace audio_lib
}  // namespace nfsu2raw
