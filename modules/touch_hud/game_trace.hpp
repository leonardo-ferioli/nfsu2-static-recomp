// Reading the running game's memory for the touch HUD, and a diagnostic trace of the game's state (NFSU2_TOUCH_TRACE=1). Read only: nothing is
// written to the game. The trace is how the signal "the player can drive now" (after the race intro, the talking, at the countdown) is looked
// for: it logs, when they change, the game's flow state and step, the front-end flag, the FEng packages loaded and the first words of the race
// HUD package. Called once a frame from the overlay (the render thread, the game's thread).
#pragma once
#include "game_actions.hpp"
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "race_hud.hpp"

namespace nfsu2::touchhud {

// A reader of the game's memory as it runs: only non-null, aligned addresses inside the guest's arena are read.
GuestReader live_guest_reader();
// The live game's memory to read and write (game_actions.hpp), within the guest arena.
GuestMemory live_guest_memory();

class GameTrace {
public:
    using Say = std::function<void(const std::string&)>;
    explicit GameTrace(Say say) : say_(std::move(say)) {}
    void frame();                                   // looks at the game once; logs what changed

private:
    Say say_;
    GuestReader read_ = live_guest_reader();
    std::string last_line_;
    std::vector<uint32_t> last_words_;
    uint32_t frame_ = 0, last_words_frame_ = 0;
};

// True when NFSU2_TOUCH_TRACE is set to something other than 0.
bool touch_trace_requested();

}  // namespace nfsu2::touchhud
