// main_menu_bar: the game's icon bars (option lists, vtable 0x79c0f4) read from a fake memory laid out as nfsu2-icon-bar.md describes; a tap
// on an icon is the number of enabled icons between it and the selected one.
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
    void set8(uint32_t a, uint8_t v) { bytes[a] = v; }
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

    static constexpr uint32_t head = 0x100000, node1 = 0x100100, node2 = 0x100200, pkg1 = 0x200000, pkg2 = 0x200100;
    static constexpr uint32_t help = 0x300000, screen = 0x310000, name = 0x320000;
    static constexpr uint32_t item(int i) { return 0x400000 + 0x100 * uint32_t(i); }
    static constexpr uint32_t object(int i) { return 0x500000 + 0x100 * uint32_t(i); }
    static constexpr uint32_t data(int i) { return 0x600000 + 0x100 * uint32_t(i); }

    // A help bar (no option list) and the main menu: 5 icons 160 apart on a horizontal bar, the middle one (#2) selected.
    void build(int count = 5, int selected = 2) {
        set32(kFEngPackageManager + 4, head);
        set32(head, node1 + 4);
        set32(node1 + 4, node2 + 4);
        set32(node2 + 4, head);
        set32(node1 + kFEngNodePackageOffset, pkg1);
        set32(node2 + kFEngNodePackageOffset, pkg2);
        set32(node1 + kFEngNodeScreenOffset, help);
        set32(node2 + kFEngNodeScreenOffset, screen);
        set32(help + kScreenList, 0x12345678);
        set32(screen, 0x797510);
        set32(screen + kScreenName, name);
        set_text(name, "UI_Main.fng");
        set32(screen + kScreenList, kOptionListVtable);
        set8(screen + kScreenWraps, 0);
        set8(screen + kScreenVertical, 0);
        set8(screen + kScreenInputOn, 1);
        set32(screen + kScreenCounter, uint32_t(count + 1));
        set32(screen + kScreenSelected, item(selected));
        set32(screen + kScreenIndex, uint32_t(selected + 1));
        const uint32_t end = screen + kScreenListHead;
        set32(end, item(0) + 4);
        for (int i = 0; i < count; ++i) {
            set32(item(i) + 4, i + 1 < count ? item(i + 1) + 4 : end);
            set32(item(i) + kItemId, 0xab000000u + uint32_t(i));
            set32(item(i) + kItemObject, object(i));
            set8(item(i) + kItemDisabled, 0);
            set32(object(i) + kObjectType, 1);
            set32(object(i) + kObjectData, data(i));
            set_float(data(i) + kDataX, -320.0f + 160.0f * float(i));   // the selected one in the middle
            set_float(data(i) + kDataY, -130.0f);
            set_float(data(i) + kDataW, 100.0f);
            set_float(data(i) + kDataH, 80.0f);
        }
        set_float(kInterfaceMiddleX, 426.67f);
        set_float(kInterfaceMiddleY, 240.0f);
        pointer(0, -130);
    }
    void pointer(float from_middle_x, float from_middle_y) {   // the game's mouse, from the interface's middle
        set32(kMouseX, uint32_t(int32_t(426.67f + from_middle_x)));
        set32(kMouseY, uint32_t(int32_t(240.0f + from_middle_y)));
    }
};
}  // namespace

int main() {
    {
        FakeGame g;
        g.build();
        const auto bars = icon_bars(g.reader());
        check(bars.size() == 1, "one screen with an option list (the help bar has none)");
        check(bars.size() == 1 && bars[0].name == "UI_Main.fng" && bars[0].icons.size() == 5 && bars[0].selected == 2 && !bars[0].vertical,
              "the main menu's bar: 5 icons, the middle one selected, horizontal");
        check(bars.size() == 1 && bars[0].icons[0].rect && bars[0].icons[0].rect->x0 == -370.0f && bars[0].icons[0].rect->y1 == -90.0f,
              "an image's rectangle is its centre plus or minus half its size");

        g.pointer(160, -130);
        check(icon_bar_step(g.reader()).steps == 1, "the next icon: one step");
        check(icon_bar_step(g.reader(), [](const Rect& r) { return Rect{r.x0 + 1000, r.y0, r.x1 + 1000, r.y1}; }).steps == 0, "the bar is drawn elsewhere: nothing here");
        g.pointer(-170, -110);
        check(icon_bar_step(g.reader()).steps == -1, "the icon before: one step back");
        g.pointer(320, -150);
        check(icon_bar_step(g.reader()).steps == 2, "two icons on: two steps");
        g.pointer(5, -130);
        check(icon_bar_step(g.reader()).steps == 0, "the selected icon: the game's own click");
        g.pointer(80, -130);
        check(icon_bar_step(g.reader()).steps == 0, "between two icons: nothing");
        g.pointer(160, 100);
        check(icon_bar_step(g.reader()).steps == 0, "below the bar: nothing");
    }
    {   // the disabled icons are skipped by the game's cursor: not counted; a disabled icon is not a target
        FakeGame g;
        g.build();
        g.set8(FakeGame::item(3) + kItemDisabled, 1);
        g.pointer(320, -130);
        check(icon_bar_step(g.reader()).steps == 1, "a disabled icon on the way is not a step");
        g.pointer(160, -130);
        check(icon_bar_step(g.reader()).steps == 0, "a disabled icon is not a target");
    }
    {   // a bar that takes no input, a vertical bar
        FakeGame g;
        g.build();
        g.set8(FakeGame::screen + kScreenInputOn, 0);
        g.pointer(160, -130);
        check(icon_bar_step(g.reader()).steps == 0, "input off: nothing");
        g.set8(FakeGame::screen + kScreenInputOn, 1);
        g.set8(FakeGame::screen + kScreenVertical, 1);
        const BarStep s = icon_bar_step(g.reader());
        check(s.steps == 1 && s.vertical, "a vertical bar says so (the caller uses up / down)");
    }
    {   // a group icon: its children's union moved by the group's position
        FakeGame g;
        g.build();
        const uint32_t group = FakeGame::object(1), gdata = FakeGame::data(1), child = 0x700000, cdata = 0x710000;
        g.set32(group + kObjectType, 5);
        g.set_float(gdata + kDataX, -160.0f);
        g.set_float(gdata + kDataY, -130.0f);
        g.set32(group + kObjectChildren, child);
        g.set32(child + kObjectType, 1);
        g.set32(child + kObjectData, cdata);
        g.set32(child + kObjectNext, 0);
        g.set_float(cdata + kDataX, 0.0f);
        g.set_float(cdata + kDataY, 0.0f);
        g.set_float(cdata + kDataW, 100.0f);
        g.set_float(cdata + kDataH, 80.0f);
        g.pointer(-170, -120);
        check(icon_bar_step(g.reader()).steps == -1, "a group's icon: its child moved by the group");
        g.set32(group + kObjectType, 2);   // text: not computed here
        check(icon_bar_step(g.reader()).steps == 0, "a type this does not compute: not tappable");
    }
    {   // a broken list, nothing loaded
        FakeGame g;
        g.build();
        g.set32(FakeGame::item(4) + 4, FakeGame::item(0) + 4);   // no end
        g.pointer(160, -130);
        check(icon_bar_step(g.reader()).steps == 0, "a list with no end: nothing");
        FakeGame empty;
        check(icon_bar_step(empty.reader()).steps == 0 && icon_bars(empty.reader()).empty(), "nothing loaded: nothing");
    }
    if (failures == 0) std::printf("main_menu_bar: all tests passed\n");
    return failures == 0 ? 0 : 1;
}
