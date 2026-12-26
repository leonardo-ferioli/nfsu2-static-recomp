// Which race HUD the game has on screen (single race, drag, drift, short track), read from the game's list of loaded FEng packages: each race
// type loads its own HUD package (HUD_SingleRace.fng, HUD_Drag.fng, HUD_Drift.fng, HUD_Short_Track.fng; names from SPEED2.EXE). The touch HUD
// uses it to pick a layout per race type. Plain logic over a guest-memory reader, so it is tested without the game.
//
// The list (found by the earlier recompilation's LogFEngPackages, NFSU2 REINGENIER/src/recompiled/subsystems/d3d9_video.cpp): the FEng package
// manager at 0x008637B0; its word at +4 is the head of a circular list of links; a link's word is the next link; the node starts 4 bytes before
// its link and holds the package pointer at +0x0C; a package starts with the tag 0xE76E4546 and its name (a C string) is at +0x28.
#pragma once
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace nfsu2::touchhud {

enum class RaceHud { none, single_race, drag, drift, short_track };

const char* name(RaceHud hud);                       // "none", "race", "drag", "drift", "short_track" (the layout names in touch_layout.ini)
RaceHud race_hud_from_package(std::string_view package_name);   // "HUD_Drag.fng" -> drag; a package that is no race HUD -> none

inline constexpr uint32_t kFEngPackageManager = 0x008637B0;
inline constexpr uint32_t kFEngPackageTag = 0xE76E4546;
inline constexpr uint32_t kFEngPackageNameOffset = 0x28;
inline constexpr uint32_t kFEngNodePackageOffset = 0x0C;
inline constexpr int kFEngMaxPackages = 64;          // a bound on the walk (the game has about 20 packages loaded)

// Reads the game's memory. `u32` answers nothing for an address it will not read (outside the guest, unaligned, not mapped).
struct GuestReader {
    std::function<std::optional<uint32_t>(uint32_t address)> u32;
    std::function<std::optional<uint8_t>(uint32_t address)> u8;
};

// Walks the package list and returns the race HUD loaded, or none (no list, a broken link, no race HUD package).
RaceHud active_race_hud(const GuestReader& read);

// Every package in the list, in list order: (package address, name; "" for a slot without a named package). For the diagnostic trace.
struct LoadedPackage { uint32_t address; std::string name; };
std::vector<LoadedPackage> loaded_packages(const GuestReader& read);

// The name of a package (at most `max` characters), empty when it cannot be read or does not carry the package tag.
std::string package_name(const GuestReader& read, uint32_t package);

// The touch layout file of a race type in the touch assets folder. Two modes (the user's choice): touch_layout_drag.ini in drag races,
// touch_layout.ini in everything else (single race, drift, short track, free roam). Drag without its own file uses touch_layout.ini.
// In portrait: touch_layout_portrait.ini and touch_layout_drag_portrait.ini.
std::string touch_layout_file_name(RaceHud hud, bool portrait = false);

}  // namespace nfsu2::touchhud
