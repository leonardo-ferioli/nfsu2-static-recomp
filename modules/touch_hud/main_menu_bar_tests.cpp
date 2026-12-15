// main_menu_bar: the main menu's mouse regions read from a fake memory of the game; a tap beside the selected icon is a step of the bar
// only when the game lit none of them.
#include "main_menu_bar.hpp"

#include <cstdio>
#include <cstring>
#include <map>
#include <string>

using namespace nfsu2::touchhud;

namespace {
int failures = 0;
void check(bool ok, const char* what) {
    if (!ok) { ++failures; std::printf("FAIL %s\n", what); }
}

struct FakeGame {
    std::map<uint32_t, uint8_t> bytes;
    void set32(uint32_t a, uint32_t v) { for (int i = 0; i < 4; ++i) bytes[a + i] = uint8_t(v >> (8 * i)); }
    void set_float(uint32_t a, float f) { uint32_t v; std::memcpy(&v, &f, 4); set32(a, v); }
    void set_text(uint32_t a, const std::string& s) { for (size_t i = 0; i <= s.size(); ++i) bytes[a + uint32_t(i)] = i < s.size() ? uint8_t(s[i]) : 0; }
    GuestReader reader() {
        GuestReader r;
        r.u32 = [this](uint32_t a) -> std::optional<uint32_t> {
            if (!bytes.count(a)) return std::nullopt;
            return bytes[a] | bytes[a + 1] << 8 | bytes[a + 2] << 16 | uint32_t(bytes[a + 3]) << 24;
        };
        r.u8 = [this](uint32_t a) -> std::optional<uint8_t> {
            if (!bytes.count(a)) return std::nullopt;
            return bytes[a];
        };
        return r;
    }

    // Two packages: a help bar and the main menu, whose screen has three regions (left arrow, selected icon, right arrow).
    static constexpr uint32_t head = 0x100000, node1 = 0x100100, node2 = 0x100200, pkg1 = 0x200000, pkg2 = 0x200100, screen = 0x300000;
    static constexpr uint32_t regions[3] = {0x300100, 0x300200, 0x300300};
    void build(const char* menu_name = "UI_Main.fng") {
        set32(kFEngPackageManager + 4, head);
        set32(head, node1 + 4);                 // the head's link: the first node's +4
        set32(node1 + 4, node2 + 4);
        set32(node2 + 4, head);                 // back to the head: the end
        set32(node1 + kFEngNodePackageOffset, pkg1);
        set32(node2 + kFEngNodePackageOffset, pkg2);
        set32(node1 + kFEngNodeScreenOffset, 0x310000);
        set32(node2 + kFEngNodeScreenOffset, screen);
        set32(pkg1, kFEngPackageTag);
        set_text(pkg1 + kFEngPackageNameOffset, "UI_PC_Help_Bar.fng");
        set32(pkg2, kFEngPackageTag);
        set_text(pkg2 + kFEngPackageNameOffset, menu_name);
        const uint32_t end = screen + kScreenRegionsOffset;
        set32(end, regions[0] + 4);
        const uint32_t flags[3] = {2, 0, 1};
        for (int i = 0; i < 3; ++i) {
            set32(regions[i] + kRegionNextOffset, i < 2 ? regions[i + 1] + 4 : end);
            bytes[regions[i] + kRegionLitOffset] = 0;
            bytes[regions[i] + kRegionEnabledOffset] = 1;
            set32(regions[i] + kRegionFlagsOffset, flags[i]);
        }
        set_float(kInterfaceMiddleX, 426.67f);
        set32(kMouseX, 427);
    }
};
}  // namespace

int main() {
    {
        FakeGame g;
        g.build();
        const MainMenuBar bar = main_menu_bar(g.reader());
        check(bar.loaded, "the main menu with its arrows is found");
        check(!bar.lit, "nothing lit");
        g.set32(kMouseX, 584);                 // the next icon, to the right of the middle
        check(main_menu_bar_step(g.reader()) == 1, "a finger on the next icon: one step right");
        g.set32(kMouseX, 270);
        check(main_menu_bar_step(g.reader()) == -1, "a finger on the icon to the left: one step left");
        g.set32(kMouseX, 440);
        check(main_menu_bar_step(g.reader()) == 0, "a finger on the selected icon: the game's own click");
        g.set32(kMouseX, 700);
        g.bytes[FakeGame::regions[2] + kRegionLitOffset] = 1;
        check(main_menu_bar_step(g.reader()) == 0, "the right arrow lit: the game's own click (no double step)");
        g.bytes[FakeGame::regions[2] + kRegionLitOffset] = 0;
        g.bytes[FakeGame::regions[1] + kRegionLitOffset] = 1;
        g.set32(kMouseX, 584);
        check(main_menu_bar_step(g.reader()) == 0, "the selected icon lit: the game's click opens it");
    }
    {
        FakeGame g;
        g.build("UI_QRModeSelect.fng");
        g.set32(kMouseX, 584);
        check(!main_menu_bar(g.reader()).loaded, "another screen: not the main menu");
        check(main_menu_bar_step(g.reader()) == 0, "another screen: no step");
    }
    {
        FakeGame g;
        g.build();
        g.set32(FakeGame::regions[0] + kRegionFlagsOffset, 0);
        g.set32(FakeGame::regions[2] + kRegionFlagsOffset, 0);
        g.set32(kMouseX, 584);
        check(main_menu_bar_step(g.reader()) == 0, "no arrows: not the bar this expects");
    }
    {
        FakeGame g;
        g.build();
        g.set32(FakeGame::regions[2] + kRegionNextOffset, FakeGame::regions[0] + 4);   // a loop with no end
        g.set32(kMouseX, 584);
        check(main_menu_bar_step(g.reader()) == 0, "a list with no end: no step");
    }
    {
        FakeGame g;
        check(main_menu_bar_step(g.reader()) == 0, "nothing loaded: no step");
    }
    if (failures == 0) std::printf("main_menu_bar: all tests passed\n");
    return failures == 0 ? 0 : 1;
}
