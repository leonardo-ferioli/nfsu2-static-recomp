// tap_click: the pointer first, the press and the release each some polls and some time later (the game's menus light the item under a
// pointer that moved on a poll with no press, and click the lit item on a press).
#include "tap_click.hpp"

#include <cstdio>

using namespace nfsu2::touchhud;

namespace {
int failures = 0;
void check(bool ok, const char* what) {
    if (!ok) { ++failures; std::printf("FAIL %s\n", what); }
}
constexpr int64_t ms = 1'000'000;
}  // namespace

int main() {
    {   // a tap that ends at once: no press on the poll that moved the pointer; press, then release, each later
        TapClick c;
        c.pointed(0);
        c.want_click();
        check(c.poll(1 * ms) == TapClick::Step::none, "the poll that sees the pointer move has no press");
        check(c.poll(16 * ms) == TapClick::Step::none, "two polls but too soon");
        check(c.poll(60 * ms) == TapClick::Step::press, "the press after two polls and the gap");
        check(c.pressed(), "the button is down");
        check(c.poll(61 * ms) == TapClick::Step::none, "no release on the poll that sees the press");
        check(c.poll(70 * ms) == TapClick::Step::none, "two polls but too soon for the release");
        check(c.poll(120 * ms) == TapClick::Step::release, "then the release");
        check(c.idle(), "done");
        check(c.poll(200 * ms) == TapClick::Step::none, "nothing more");
    }
    {   // a slow tap: the finger stays; the click comes when it lifts
        TapClick c;
        c.pointed(0);
        for (int i = 1; i < 30; ++i) check(c.poll(i * 16 * ms) == TapClick::Step::none, "no click while the finger only points");
        c.want_click();
        check(c.poll(500 * ms) == TapClick::Step::press, "the lift presses at once: the pointer was seen long ago");
        check(c.poll(510 * ms) == TapClick::Step::none, "the release waits");
        check(c.poll(530 * ms) == TapClick::Step::none, "two polls, too soon");
        check(c.poll(560 * ms) == TapClick::Step::release, "release");
    }
    {   // a finger that clicks when it touches, held: the release only when it lifts
        TapClick c;
        c.pointed(0);
        c.want_press();
        c.poll(10 * ms);
        check(c.poll(60 * ms) == TapClick::Step::press, "press");
        for (int i = 0; i < 10; ++i) check(c.poll((100 + 50 * i) * ms) == TapClick::Step::none, "held while the finger stays");
        c.want_click();
        check(c.poll(700 * ms) == TapClick::Step::release, "release when it lifts");
    }
    {   // cancel: before the press nothing to let go; after it, the button is let go
        TapClick c;
        c.pointed(0);
        c.want_click();
        check(!c.cancel(), "nothing pressed yet");
        check(c.poll(500 * ms) == TapClick::Step::none, "the click is gone");
        c.pointed(600 * ms);
        c.want_press();
        c.poll(610 * ms);
        c.poll(660 * ms);
        check(c.cancel(), "pressed: let it go");
        check(c.idle(), "idle");
    }
    {   // a swipe: pointed, no click asked
        TapClick c;
        c.pointed(0);
        for (int i = 1; i < 20; ++i) check(c.poll(i * 20 * ms) == TapClick::Step::none, "a swipe never clicks");
        c.pointed(500 * ms);   // a new finger starts over
        c.want_click();
        check(c.poll(501 * ms) == TapClick::Step::none, "a new finger waits again");
    }
    if (failures == 0) std::printf("tap_click: all tests passed\n");
    return failures == 0 ? 0 : 1;
}
