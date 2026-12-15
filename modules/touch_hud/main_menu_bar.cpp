#include "main_menu_bar.hpp"

#include <cstdio>
#include <cstring>
#include <string>

namespace nfsu2::touchhud {

namespace {
bool is_main_menu(const std::string& name) {
    if (name.size() != 11) return false;
    for (size_t i = 0; i < name.size(); ++i) {
        char c = name[i];
        if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
        if (c != "ui_main.fng"[i]) return false;
    }
    return true;
}

std::optional<uint32_t> main_menu_screen(const GuestReader& read) {
    const auto head = read.u32(kFEngPackageManager + 4);
    if (!head || *head == 0) return std::nullopt;
    auto link = read.u32(*head);
    for (int count = 0; link && *link != 0 && *link != *head && count < kFEngMaxPackages; ++count) {
        const uint32_t node = *link - 4;
        const auto package = read.u32(node + kFEngNodePackageOffset);
        if (package && *package != 0 && is_main_menu(package_name(read, *package))) {
            const auto screen = read.u32(node + kFEngNodeScreenOffset);
            if (screen && *screen != 0) return *screen;
            return std::nullopt;
        }
        link = read.u32(*link);
    }
    return std::nullopt;
}
}  // namespace

MainMenuBar main_menu_bar(const GuestReader& read) {
    MainMenuBar out;
    const auto screen = main_menu_screen(read);
    if (!screen) return out;
    const uint32_t end = *screen + kScreenRegionsOffset;
    auto link = read.u32(end);
    bool arrows = false;
    for (int count = 0; link && *link != 0 && *link != end && count < kMaxRegions; ++count) {
        const uint32_t region = *link - kRegionNextOffset;
        const auto lit = read.u8(region + kRegionLitOffset);
        const auto enabled = read.u8(region + kRegionEnabledOffset);
        const auto flags = read.u32(region + kRegionFlagsOffset);
        if (!lit || !enabled || !flags) return {};          // not readable: not the list this expects
        if (*enabled && (*flags & 3)) arrows = true;
        if (*lit) out.lit = true;
        link = read.u32(region + kRegionNextOffset);
    }
    if (!link || (*link != end && *link != 0)) return {};   // a broken or endless list
    out.loaded = arrows;
    return out;
}

int main_menu_bar_step(const GuestReader& read) {
    const MainMenuBar bar = main_menu_bar(read);
    if (!bar.loaded || bar.lit) return 0;
    const auto x = read.u32(kMouseX);
    const auto middle_bits = read.u32(kInterfaceMiddleX);
    if (!x || !middle_bits) return 0;
    float middle;
    std::memcpy(&middle, &*middle_bits, 4);
    const float from_middle = float(int32_t(*x)) - middle;
    if (from_middle > kSelectedHalfWidth) return 1;
    if (from_middle < -kSelectedHalfWidth) return -1;
    return 0;
}

std::string describe_main_menu_bar(const GuestReader& read) {
    char buf[160];
    std::string out = "screens:";
    const auto head = read.u32(kFEngPackageManager + 4);
    if (head && *head) {
        auto link = read.u32(*head);
        for (int count = 0; link && *link != 0 && *link != *head && count < kFEngMaxPackages; ++count) {
            const uint32_t node = *link - 4;
            link = read.u32(*link);
            const auto package = read.u32(node + kFEngNodePackageOffset);
            const auto screen = read.u32(node + kFEngNodeScreenOffset);
            if (!screen || *screen == 0) continue;
            const auto vtable = read.u32(*screen);
            const auto handler = vtable ? read.u32(*vtable + 4) : std::nullopt;
            const auto lit_object = read.u32(*screen + 0x54);
            std::snprintf(buf, sizeof buf, " | %s screen %08x vtable %08x [+4] %08x, +0x54 %08x, regions:",
                          package && *package ? package_name(read, *package).c_str() : "?", *screen, vtable ? *vtable : 0u, handler ? *handler : 0u,
                          lit_object ? *lit_object : 0u);
            out += buf;
            const uint32_t end = *screen + kScreenRegionsOffset;
            auto r = read.u32(end);
            int n = 0;
            for (; r && *r != 0 && *r != end && n < 12; ++n) {
                const uint32_t region = *r - kRegionNextOffset;
                const auto lit = read.u8(region + kRegionLitOffset);
                const auto enabled = read.u8(region + kRegionEnabledOffset);
                const auto flags = read.u32(region + kRegionFlagsOffset);
                std::snprintf(buf, sizeof buf, " [lit %d on %d flags %x]", lit ? int(*lit) : -1, enabled ? int(*enabled) : -1, flags ? *flags : 0xffffffffu);
                out += buf;
                r = read.u32(region + kRegionNextOffset);
            }
            out += !r ? " (unreadable)" : *r == end ? " (end)" : " (...)";
        }
    }
    const auto x = read.u32(kMouseX);
    const auto y = read.u32(kMouseX + 4);
    const auto middle_bits = read.u32(kInterfaceMiddleX);
    float middle = 0;
    if (middle_bits) std::memcpy(&middle, &*middle_bits, 4);
    std::snprintf(buf, sizeof buf, "; pointer %d,%d, middle %.1f", x ? int32_t(*x) : -1, y ? int32_t(*y) : -1, middle);
    out += buf;
    return out;
}

}  // namespace nfsu2::touchhud
