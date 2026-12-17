#include "game_trace.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sstream>

#include "guest_arena.hpp"
#include "guest_memory.hpp"

namespace nfsu2::touchhud {
namespace {
// Addresses in SPEED2.EXE (the same in the port): the game's flow state (6 = racing; mods_frontend.cpp), its current step and the step's name,
// and the front-end flag the earlier recompilation called "FEng in-game mode" (NFSU2 REINGENIER/src/recompiled/subsystems/d3d9_video.cpp).
constexpr uint32_t kGameState = 0x008654A4, kFlowStep = 0x008654A8, kFlowStepName = 0x0086549C, kFrontEndFlag = 0x00850078;
constexpr uint32_t kHudWords = 24;   // the first words of the race HUD package that the trace shows

bool readable(uint32_t address, uint32_t size) {
    // The 64-bit port (the only build with the module): guest addresses are offsets into the arena; past its size nothing is the guest's.
    if (address == 0 || uint64_t(address) + size > nfsu2::guest::g_arena_size) return false;
#ifndef NFSU2_GUEST_IDENTITY
    // Inside the arena only committed pages can be read (a pointer the trace follows may land on reserved memory: an access violation).
    // The arena's page table answers through host(), its path without the lock (readable() takes the arena's lock on every call; the trace
    // reads many words a frame while the game's other threads commit and free).
    if (nfsu2::guest::AddressSpace* space = nfsu2::guest::current_address_space()) return space->host(address, size) != nullptr;
#endif
    return true;
}

std::string read_c_string(const GuestReader& r, uint32_t address, uint32_t max) {
    std::string out;
    for (uint32_t i = 0; i < max; ++i) {
        const auto c = r.u8(address + i);
        if (!c || *c == 0) break;
        out.push_back(*c >= 0x20 && *c < 0x7f ? char(*c) : '?');
    }
    return out;
}
}  // namespace

GuestReader live_guest_reader() {
    GuestReader r;
    r.u32 = [](uint32_t a) -> std::optional<uint32_t> {
        if (a % 4 || !readable(a, 4)) return std::nullopt;
        uint32_t v;
        std::memcpy(&v, nfsu2::guest::ptr<const void>(a), 4);
        return v;
    };
    r.u8 = [](uint32_t a) -> std::optional<uint8_t> {
        if (!readable(a, 1)) return std::nullopt;
        return *nfsu2::guest::ptr<const uint8_t>(a);
    };
    return r;
}

GuestMemory live_guest_memory() {
    GuestMemory m;
    const GuestReader r = live_guest_reader();
    m.read32 = r.u32;
    m.read8 = r.u8;
    m.write32 = [](uint32_t a, uint32_t v) {
        if (a % 4 || !readable(a, 4)) return false;
        std::memcpy(nfsu2::guest::ptr<void>(a), &v, 4);
        return true;
    };
    m.write8 = [](uint32_t a, uint8_t v) {
        if (!readable(a, 1)) return false;
        *nfsu2::guest::ptr<uint8_t>(a) = v;
        return true;
    };
    return m;
}

bool touch_trace_requested() {
    const char* v = std::getenv("NFSU2_TOUCH_TRACE");
    return v && *v && std::strcmp(v, "0") != 0;
}

void GameTrace::frame() {
    ++frame_;
    std::ostringstream line;
    const auto state = read_.u32(kGameState), step = read_.u32(kFlowStep), fe = read_.u32(kFrontEndFlag), name_ptr = read_.u32(kFlowStepName);
    line << "state " << (state ? std::to_string(int32_t(*state)) : "?") << ", step " << (step ? std::to_string(*step) : "?")
         << " \"" << (name_ptr ? read_c_string(read_, *name_ptr, 48) : "") << "\", fe flag " << (fe ? std::to_string(*fe) : "?");
    uint32_t hud_package = 0;
    RaceHud hud = RaceHud::none;
    std::string names;
    for (const auto& p : loaded_packages(read_)) {
        if (p.name.empty()) continue;
        names += (names.empty() ? "" : " ") + p.name;
        if (const RaceHud h = race_hud_from_package(p.name); h != RaceHud::none && hud == RaceHud::none) { hud = h; hud_package = p.address; }
    }
    line << ", race HUD " << name(hud) << ", packages: " << names;
    if (line.str() != last_line_) {
        last_line_ = line.str();
        say_("touch trace frame " + std::to_string(frame_) + ": " + last_line_);
    }
    // The race HUD package's first words (looking for its shown / hidden flag), at most twice a second.
    if (hud_package && frame_ - last_words_frame_ >= 30) {
        std::vector<uint32_t> words;
        for (uint32_t i = 0; i < kHudWords; ++i) {
            const auto w = read_.u32(hud_package + 4 * i);
            words.push_back(w ? *w : 0xDEADDEADu);
        }
        if (words != last_words_) {
            last_words_ = words;
            last_words_frame_ = frame_;
            std::ostringstream out;
            char buf[16];
            for (size_t i = 0; i < words.size(); ++i) { std::snprintf(buf, sizeof buf, "%s%08x", i ? " " : "", words[i]); out << buf; }
            char head[48];
            std::snprintf(head, sizeof head, "touch trace frame %u: HUD package %08x words: ", frame_, hud_package);
            say_(head + out.str());
        }
    }
}

}  // namespace nfsu2::touchhud
