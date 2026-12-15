// A finger's click on the game's own menu buttons, in the order a mouse makes it: the pointer first, the button later.
//
// The game's menu mouse handler (0x52fc40) does one of two things on a poll: with the left button just pressed (mouse object 0x8763d0 +0x22) it
// clicks the item that is ALREADY lit (the screen's [+0x54]); with no press and a pointer that moved (+0x14 / +0x18 not 0) it lights the item under
// the pointer (0x51fea0 finds it, 0x50db10 lights it). A tap that moves the pointer and presses on the same poll clicks the old item, which is not
// under the finger, and nothing happens. So the pointer goes to the finger on its own poll, and the press comes some polls later.
#pragma once

#include <cstdint>

namespace nfsu2::touchhud {

class TapClick {
public:
    enum class Step { none, press, release };

    static constexpr int kPolls = 2;                    // the game's input polls between two steps (one at least sees the step before)
    static constexpr int64_t kGapNs = 50'000'000;       // and at least this long: a few of the game's frames

    // The pointer went to a finger (with no button): the next step waits for the game to light the item under it.
    void pointed(int64_t now_ns);
    // The left button goes down when it is ready (a finger that clicks when it touches).
    void want_press();
    // A whole click: the press (if not made yet), then the release, each when it is ready.
    void want_click();
    // The finger is gone with no click: true when the button is down and must be let go now.
    bool cancel();
    // On every poll of the game's input: what to do with the left button now.
    Step poll(int64_t now_ns);

    bool pressed() const { return stage_ == Stage::pressed; }
    bool idle() const { return stage_ == Stage::idle; }

private:
    enum class Stage { idle, pointed, pressed };
    Stage stage_ = Stage::idle;
    bool press_ = false, release_ = false;
    int polls_ = 0;
    int64_t since_ns_ = 0;
};

}  // namespace nfsu2::touchhud
