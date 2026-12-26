// Tests for race_hud.hpp without the game: a fake guest memory with a circular FEng package list laid out as the game's.
#include "race_hud.hpp"

#include <cstdio>
#include <map>
#include <string>
#include <vector>

using namespace nfsu2::touchhud;

namespace {
int failures = 0;
void check(bool ok, const char* what) {
    if (!ok) { std::printf("FAIL %s\n", what); ++failures; }
}

// Byte-addressed fake memory; reads outside what was written answer nothing.
struct FakeMemory {
    std::map<uint32_t, uint8_t> bytes;
    void put32(uint32_t a, uint32_t v) { for (int i = 0; i < 4; ++i) bytes[a + i] = uint8_t(v >> (8 * i)); }
    void put_string(uint32_t a, const std::string& s) { for (size_t i = 0; i <= s.size(); ++i) bytes[a + uint32_t(i)] = i < s.size() ? uint8_t(s[i]) : 0; }
    GuestReader reader() const {
        GuestReader r;
        r.u8 = [this](uint32_t a) -> std::optional<uint8_t> {
            const auto it = bytes.find(a);
            if (it == bytes.end()) return std::nullopt;
            return it->second;
        };
        r.u32 = [this](uint32_t a) -> std::optional<uint32_t> {
            if (a % 4) return std::nullopt;
            uint32_t v = 0;
            for (int i = 0; i < 4; ++i) {
                const auto it = bytes.find(a + i);
                if (it == bytes.end()) return std::nullopt;
                v |= uint32_t(it->second) << (8 * i);
            }
            return v;
        };
        return r;
    }
};

// The game's layout: manager+4 -> head link; each link's word is the next link; node = link - 4; package at node+0x0C; tag, name at +0x28.
void build_list(FakeMemory& m, const std::vector<std::string>& packages) {
    const uint32_t head = 0x10000000;            // the list's own head link (not a package node)
    m.put32(kFEngPackageManager + 4, head);
    std::vector<uint32_t> links;
    for (size_t i = 0; i < packages.size(); ++i) links.push_back(0x11000000 + uint32_t(i) * 0x100 + 4);
    m.put32(head, links.empty() ? head : links[0]);
    for (size_t i = 0; i < packages.size(); ++i) {
        const uint32_t link = links[i], node = link - 4, package = 0x12000000 + uint32_t(i) * 0x100;
        m.put32(link, i + 1 < links.size() ? links[i + 1] : head);
        if (packages[i].empty()) { m.put32(node + kFEngNodePackageOffset, 0); continue; }   // an unnamed slot (no package)
        m.put32(node + kFEngNodePackageOffset, package);
        m.put32(package, kFEngPackageTag);
        m.put_string(package + kFEngPackageNameOffset, packages[i]);
    }
}
}  // namespace

int main() {
    // ---- names
    check(race_hud_from_package("HUD_SingleRace.fng") == RaceHud::single_race, "HUD_SingleRace is the race HUD");
    check(touch_layout_file_name(RaceHud::drag) == "touch_layout_drag.ini", "the drag race has its own touch layout file");
    check(touch_layout_file_name(RaceHud::drift) == "touch_layout.ini", "drift uses the general layout (two modes: general and drag)");
    check(touch_layout_file_name(RaceHud::short_track) == "touch_layout.ini", "short track uses the general layout");
    check(touch_layout_file_name(RaceHud::single_race) == "touch_layout.ini", "a single race uses the normal layout");
    check(touch_layout_file_name(RaceHud::none) == "touch_layout.ini", "free roam uses the normal layout");
    check(touch_layout_file_name(RaceHud::none, true) == "touch_layout_portrait.ini" && touch_layout_file_name(RaceHud::drag, true) == "touch_layout_drag_portrait.ini",
          "portrait has its own two layouts");
    check(race_hud_from_package("HUD_Drag.fng") == RaceHud::drag, "HUD_Drag");
    check(race_hud_from_package("HUD_Drift.fng") == RaceHud::drift, "HUD_Drift");
    check(race_hud_from_package("HUD_Short_Track.fng") == RaceHud::short_track, "HUD_Short_Track");
    check(race_hud_from_package("2PHudTop_DRAG.fng") == RaceHud::drag && race_hud_from_package("2PHudBot_DRIFT.fng") == RaceHud::drift &&
              race_hud_from_package("2PHudTop.fng") == RaceHud::single_race, "split-screen HUDs");
    check(race_hud_from_package("HUD_World_Loading.fng") == RaceHud::none && race_hud_from_package("UI_ChooseCustomHUD.fng") == RaceHud::none &&
              race_hud_from_package("GarageMain.fng") == RaceHud::none && race_hud_from_package("") == RaceHud::none,
          "loading screens, the HUD chooser and menus are not race HUDs");
    check(std::string(name(RaceHud::drag)) == "drag" && std::string(name(RaceHud::single_race)) == "race" && std::string(name(RaceHud::none)) == "none",
          "layout names");

    // ---- the list, as in the game during a drag race (the log of the earlier recompilation shows these packages loaded together)
    {
        FakeMemory m;
        build_list(m, {"PC_Loading.fng", "DiscError.fng", "", "ScreenPrintf.fng", "HUD_Drag.fng", "Chyron_IG.fng"});
        check(active_race_hud(m.reader()) == RaceHud::drag, "drag race: HUD_Drag found in the list");
        const auto all = loaded_packages(m.reader());
        check(all.size() == 6 && all[0].name == "PC_Loading.fng" && all[2].address == 0 && all[2].name.empty() && all[4].name == "HUD_Drag.fng",
              "every package listed in order, unnamed slots included");
    }
    {
        FakeMemory m;
        build_list(m, {"UI_Main.fng", "GarageMain.fng", "UI_PC_Help_Bar.fng"});
        check(active_race_hud(m.reader()) == RaceHud::none, "front end: no race HUD");
    }
    {
        FakeMemory m;
        build_list(m, {"HUD_SingleRace.fng", "UI_pause.fng"});
        check(active_race_hud(m.reader()) == RaceHud::single_race, "free roam / circuit: HUD_SingleRace");
    }
    {
        FakeMemory m;
        build_list(m, {});
        check(active_race_hud(m.reader()) == RaceHud::none, "an empty list");
    }
    {
        FakeMemory m;   // no manager at all (the game not started)
        check(active_race_hud(m.reader()) == RaceHud::none, "no manager");
    }
    {
        FakeMemory m;   // a broken link: the walk stops, nothing is read past it
        build_list(m, {"UI_Main.fng", "HUD_Drift.fng"});
        m.put32(0x11000000 + 4, 0x7fff0000);                     // first link points into unmapped memory
        check(active_race_hud(m.reader()) == RaceHud::none, "a broken link ends the walk");
    }
    {
        FakeMemory m;   // a package without the tag is not read as a name
        build_list(m, {"HUD_Drift.fng"});
        m.put32(0x12000000, 0x12345678);
        check(active_race_hud(m.reader()) == RaceHud::none && package_name(m.reader(), 0x12000000).empty(), "a package needs its tag");
    }
    {
        FakeMemory m;   // a list that never comes back to its head: the walk is bounded
        const uint32_t head = 0x10000000, link = 0x11000004;
        m.put32(kFEngPackageManager + 4, head);
        m.put32(head, link);
        m.put32(link, link);                                        // links to itself forever
        m.put32(link - 4 + kFEngNodePackageOffset, 0);
        check(active_race_hud(m.reader()) == RaceHud::none, "a loop that never returns to the head is bounded");
    }

    if (failures == 0) std::printf("PASS race_hud\n");
    return failures == 0 ? 0 : 1;
}
