// The logic of audio_lib_claim.hpp: what the game's 0x73b620 and the audio pump's lock store do, with the taking of the lock atomic. Pure: guest memory is the
// Memory it is given (the platform's hooks are in audio_lib_hooks.cpp).
#include "audio_lib_claim.hpp"
#include "atomic_ref_compat.hpp"

namespace nfsu2raw::audio_lib {
namespace {
constexpr uint32_t kTaken = 0xffffffffu;
bool take(uint32_t& word) {
    uint32_t expected = 0;
    return nfsu2::atomic_ref<uint32_t>(word).compare_exchange_strong(expected, kTaken);
}
}  // namespace

bool takes_library(Memory& m, uint32_t ret) {
    // `6a ff e8 rel32` (push -1; call) or `83 cf ff 57 e8 rel32` (or edi, -1; push edi; call)
    if (m.byte(ret - 5) != 0xe8) return false;
    if (m.byte(ret - 6) == 0xff && m.byte(ret - 7) == 0x6a) return true;
    return m.byte(ret - 6) == 0x57 && m.byte(ret - 7) == 0xff && m.byte(ret - 8) == 0xcf && m.byte(ret - 9) == 0x83;
}

bool pump_take(Memory& m) { return take(m.word(kLockWord)); }

Selected select(Memory& m, int32_t index, uint32_t return_address, uint32_t ecx) {
    uint32_t& lock = m.word(kLockWord);
    Selected s;
    s.ecx = ecx;
    s.edx = uint32_t(index);
    if (index == -1 && takes_library(m, return_address)) {
        // The game: `if (lock == 0) lock = -1; return lock` for index -1, so a caller that found the word set by someone else went on as if it owned it.
        if (take(lock)) { s.eax = kTaken; return s; }
        s.eax = 0;
        s.lost = true;
        return s;
    }
    uint32_t eax = lock;
    if (eax == 0) { eax = kTaken; lock = eax; }
    if (index >= 0 && uint32_t(index) < kContextCount) {
        const uint32_t offset = uint32_t(index) * kContextSize;
        s.ecx = offset;
        if (m.word(kContexts + 0x34 + offset) != 0) {
            s.eax = m.word(kContexts + 0x30 + offset);
            s.ecx = kContexts + offset;
            m.word(kCurrentContext) = s.ecx;
            lock = s.eax;
            return s;
        }
    }
    if (index != -1) { eax = 0; lock = 0; }
    s.eax = eax;
    return s;
}

}  // namespace nfsu2raw::audio_lib
