#include "screen_catalog.hpp"

#include <algorithm>
#include <cctype>

namespace nfsu2::consolehub {
namespace {

bool equal_ignoring_case(std::string_view a, std::string_view b) {
    return a.size() == b.size() &&
           std::equal(a.begin(), a.end(), b.begin(), [](unsigned char x, unsigned char y) {
               return std::tolower(x) == std::tolower(y);
           });
}

std::string_view without_extension(std::string_view name) {
    if (name.size() > 4) {
        const std::string_view tail = name.substr(name.size() - 4);
        if (equal_ignoring_case(tail, ".fng")) return name.substr(0, name.size() - 4);
    }
    return name;
}

const std::vector<ScreenInfo>& table() {
    static const std::vector<ScreenInfo> rows = [] {
        std::vector<ScreenInfo> out;
#define CONSOLE_CATALOG_BEGIN
#define CONSOLE_CATALOG_END
#define CONSOLE_SCREEN(screen_name, screen_bundle, screen_category, ps2, xbox, pc) \
    out.push_back(ScreenInfo{screen_name, screen_bundle, ScreenCategory::screen_category, ps2, xbox, pc});
#include "console_catalog.inc"
#undef CONSOLE_SCREEN
#undef CONSOLE_CATALOG_END
#undef CONSOLE_CATALOG_BEGIN
        return out;
    }();
    return rows;
}

struct CategoryName {
    ScreenCategory category;
    const char* text;
};

constexpr CategoryName kCategoryNames[] = {
    {ScreenCategory::boot, "boot"},           {ScreenCategory::memcard, "memcard"},
    {ScreenCategory::profile, "profile"},     {ScreenCategory::hub, "hub"},
    {ScreenCategory::selection, "selection"}, {ScreenCategory::customize, "customize"},
    {ScreenCategory::magazine, "magazine"},   {ScreenCategory::options, "options"},
    {ScreenCategory::dialog, "dialog"},       {ScreenCategory::online, "online"},
    {ScreenCategory::race_hud, "race_hud"},   {ScreenCategory::street, "street"},
    {ScreenCategory::postrace, "postrace"},   {ScreenCategory::tuning, "tuning"},
    {ScreenCategory::jukebox, "jukebox"},     {ScreenCategory::system, "system"},
    {ScreenCategory::demo, "demo"},           {ScreenCategory::debug, "debug"},
    {ScreenCategory::other, "other"},
};

}  // namespace

const char* name(ScreenCategory category) {
    for (const CategoryName& entry : kCategoryNames) {
        if (entry.category == category) return entry.text;
    }
    return "other";
}

bool parse_category(std::string_view text, ScreenCategory& out) {
    for (const CategoryName& entry : kCategoryNames) {
        if (equal_ignoring_case(text, entry.text)) { out = entry.category; return true; }
    }
    return false;
}

uint32_t ScreenInfo::size_on(ConsolePlatform platform) const {
    switch (platform) {
        case ConsolePlatform::ps2: return size_ps2;
        case ConsolePlatform::xbox: return size_xbox;
        case ConsolePlatform::pc: break;
    }
    return size_pc;
}

const std::vector<ScreenInfo>& catalog() { return table(); }

const ScreenInfo* find_screen(std::string_view name) {
    const std::string_view wanted = without_extension(name);
    for (const ScreenInfo& screen : table()) {
        if (equal_ignoring_case(screen.name, wanted)) return &screen;
    }
    return nullptr;
}

uint32_t screen_count(ConsolePlatform platform) {
    uint32_t count = 0;
    for (const ScreenInfo& screen : table()) {
        if (screen.on(platform)) ++count;
    }
    return count;
}

uint32_t screen_count(ConsolePlatform platform, ScreenCategory category) {
    uint32_t count = 0;
    for (const ScreenInfo& screen : table()) {
        if (screen.category == category && screen.on(platform)) ++count;
    }
    return count;
}

std::vector<const ScreenInfo*> screens_only_on(ConsolePlatform have, ConsolePlatform lack) {
    std::vector<const ScreenInfo*> out;
    for (const ScreenInfo& screen : table()) {
        if (screen.on(have) && !screen.on(lack)) out.push_back(&screen);
    }
    return out;
}

}  // namespace nfsu2::consolehub
