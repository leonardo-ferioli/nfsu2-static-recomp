// Every frontend screen of the game, and which platforms carry it.
//
// The table is console_catalog.inc, written by tools/gen_console_catalog.py from the user's own discs and PC install, so it is evidence rather than a
// guess: 197 screens over the eight bundles that hold any, from the boot screens to the street prompts you drive up to. The module asks it what a
// profile has to provide and whether a given screen exists on the platform the user just switched to.
//
// What the table shows, and the reason a console skin maps onto the PC's screens one to one: the PlayStation 2 disc holds no screen the PC build
// lacks, the Xbox one adds only its Xbox Live screens and the PC build only its LAN and PC-controller ones. So switching profile is a matter of where
// a screen's package and textures are read from, not of which screens there are.
//
// Plain data: no window, no files read at run time.
#pragma once
#include <cstdint>
#include <string_view>
#include <vector>

#include "console_profile.hpp"

namespace nfsu2::consolehub {

// What part of the game a screen belongs to, so a profile can be filled in and checked by areas.
enum class ScreenCategory : uint8_t {
    boot, memcard, profile, hub, selection, customize, magazine, options, dialog, online,
    race_hud, street, postrace, tuning, jukebox, system, demo, debug, other,
};

const char* name(ScreenCategory);
// The category's name as the generator writes it ("race_hud", "street", ...); false for anything else.
bool parse_category(std::string_view text, ScreenCategory& out);

struct ScreenInfo {
    std::string_view name;      // without the .fng, as the game's own package names it
    std::string_view bundle;    // the bundle it lives in, e.g. "GLOBAL/INGAMECOMMON.BUN"
    ScreenCategory category = ScreenCategory::other;
    uint32_t size_ps2 = 0;      // the unpacked package on each platform; 0 = that platform does not carry the screen
    uint32_t size_xbox = 0;
    uint32_t size_pc = 0;

    uint32_t size_on(ConsolePlatform) const;
    bool on(ConsolePlatform platform) const { return size_on(platform) != 0; }
};

// The whole table, sorted by name (case-insensitively, as the generator writes it).
const std::vector<ScreenInfo>& catalog();

// The screen of that name, or nullptr. The name may carry the .fng or not.
const ScreenInfo* find_screen(std::string_view name);

// How many screens a platform carries, in all or of one category.
uint32_t screen_count(ConsolePlatform);
uint32_t screen_count(ConsolePlatform, ScreenCategory);

// The screens one platform has and another does not, for a log line or a report.
std::vector<const ScreenInfo*> screens_only_on(ConsolePlatform have, ConsolePlatform lack);

}  // namespace nfsu2::consolehub
