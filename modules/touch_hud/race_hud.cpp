#include "race_hud.hpp"

#include <algorithm>
#include <cctype>

namespace nfsu2::touchhud {

const char* name(RaceHud hud) {
    switch (hud) {
        case RaceHud::single_race: return "race";
        case RaceHud::drag: return "drag";
        case RaceHud::drift: return "drift";
        case RaceHud::short_track: return "short_track";
        case RaceHud::none: break;
    }
    return "none";
}

RaceHud race_hud_from_package(std::string_view package_name) {
    std::string n(package_name);
    std::transform(n.begin(), n.end(), n.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    // The one-player race HUDs and the split-screen ones (2PHudTop_DRAG.fng ...); loading screens and the HUD chooser are not race HUDs.
    const bool hud = n.rfind("hud_", 0) == 0 || n.rfind("2phud", 0) == 0;
    if (!hud || n.find("loading") != std::string::npos) return RaceHud::none;
    if (n.find("drag") != std::string::npos) return RaceHud::drag;
    if (n.find("drift") != std::string::npos) return RaceHud::drift;
    if (n.find("short_track") != std::string::npos) return RaceHud::short_track;
    if (n.find("singlerace") != std::string::npos || n.rfind("2phud", 0) == 0) return RaceHud::single_race;
    return RaceHud::none;
}

std::string package_name(const GuestReader& read, uint32_t package) {
    const auto tag = read.u32(package);
    if (!tag || *tag != kFEngPackageTag) return {};
    std::string out;
    for (uint32_t i = 0; i < 64; ++i) {
        const auto c = read.u8(package + kFEngPackageNameOffset + i);
        if (!c || *c == 0) break;
        if (*c < 0x20 || *c > 0x7e) return {};       // not a name
        out.push_back(char(*c));
    }
    return out;
}

std::vector<LoadedPackage> loaded_packages(const GuestReader& read) {
    std::vector<LoadedPackage> out;
    const auto head = read.u32(kFEngPackageManager + 4);
    if (!head || *head == 0) return out;
    auto link = read.u32(*head);
    for (int count = 0; link && *link != 0 && *link != *head && count < kFEngMaxPackages; ++count) {
        const auto package = read.u32(*link - 4 + kFEngNodePackageOffset);
        const uint32_t p = package ? *package : 0;
        out.push_back({p, p ? package_name(read, p) : std::string()});
        link = read.u32(*link);
    }
    return out;
}

std::string touch_layout_file_name(RaceHud hud, bool portrait) {
    return std::string("touch_layout") + (hud == RaceHud::drag ? "_drag" : "") + (portrait ? "_portrait" : "") + ".ini";
}

RaceHud active_race_hud(const GuestReader& read) {
    const auto head = read.u32(kFEngPackageManager + 4);
    if (!head || *head == 0) return RaceHud::none;
    auto link = read.u32(*head);
    for (int count = 0; link && *link != 0 && *link != *head && count < kFEngMaxPackages; ++count) {
        const uint32_t node = *link - 4;
        if (const auto package = read.u32(node + kFEngNodePackageOffset); package && *package != 0) {
            const RaceHud hud = race_hud_from_package(package_name(read, *package));
            if (hud != RaceHud::none) return hud;
        }
        link = read.u32(*link);
    }
    return RaceHud::none;
}

}  // namespace nfsu2::touchhud
