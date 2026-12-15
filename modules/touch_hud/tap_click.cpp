#include "tap_click.hpp"

namespace nfsu2::touchhud {

void TapClick::pointed(int64_t now_ns) {
    stage_ = Stage::pointed;
    press_ = release_ = false;
    polls_ = 0;
    since_ns_ = now_ns;
}

void TapClick::want_press() {
    if (stage_ == Stage::pointed) press_ = true;
}

void TapClick::want_click() {
    if (stage_ == Stage::pointed) press_ = release_ = true;
    else if (stage_ == Stage::pressed) release_ = true;
}

bool TapClick::cancel() {
    const bool down = stage_ == Stage::pressed;
    stage_ = Stage::idle;
    press_ = release_ = false;
    return down;
}

TapClick::Step TapClick::poll(int64_t now_ns) {
    if (stage_ == Stage::idle) return Step::none;
    if (polls_ < kPolls) ++polls_;
    const bool ready = polls_ >= kPolls && now_ns - since_ns_ >= kGapNs;
    if (!ready) return Step::none;
    if (stage_ == Stage::pointed && press_) {
        stage_ = Stage::pressed;
        polls_ = 0;
        since_ns_ = now_ns;
        return Step::press;
    }
    if (stage_ == Stage::pressed && release_) {
        stage_ = Stage::idle;
        press_ = release_ = false;
        return Step::release;
    }
    return Step::none;
}

}  // namespace nfsu2::touchhud
