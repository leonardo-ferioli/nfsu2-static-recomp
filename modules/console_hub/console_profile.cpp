#include "console_profile.hpp"

#include <algorithm>
#include <cctype>

namespace nfsu2::consolehub {
namespace {

std::string_view trim(std::string_view text) {
    const auto space = [](unsigned char c) { return std::isspace(c) != 0; };
    while (!text.empty() && space(static_cast<unsigned char>(text.front()))) text.remove_prefix(1);
    while (!text.empty() && space(static_cast<unsigned char>(text.back()))) text.remove_suffix(1);
    return text;
}

bool equal_ignoring_case(std::string_view a, std::string_view b) {
    return a.size() == b.size() &&
           std::equal(a.begin(), a.end(), b.begin(), [](unsigned char x, unsigned char y) {
               return std::tolower(x) == std::tolower(y);
           });
}

}  // namespace

const char* name(ConsolePlatform platform) {
    switch (platform) {
        case ConsolePlatform::ps2: return "ps2";
        case ConsolePlatform::xbox: return "xbox";
        case ConsolePlatform::pc: break;
    }
    return "pc";
}

const char* display_name(ConsolePlatform platform) {
    switch (platform) {
        case ConsolePlatform::ps2: return "PlayStation 2";
        case ConsolePlatform::xbox: return "Xbox";
        case ConsolePlatform::pc: break;
    }
    return "PC";
}

const char* name(GlyphSet glyphs) {
    switch (glyphs) {
        case GlyphSet::playstation: return "playstation";
        case GlyphSet::xbox: return "xbox";
        case GlyphSet::pc: break;
    }
    return "pc";
}

bool parse_platform(std::string_view text, ConsolePlatform& out) {
    const std::string_view value = trim(text);
    if (equal_ignoring_case(value, "pc")) { out = ConsolePlatform::pc; return true; }
    if (equal_ignoring_case(value, "ps2")) { out = ConsolePlatform::ps2; return true; }
    if (equal_ignoring_case(value, "xbox")) { out = ConsolePlatform::xbox; return true; }
    return false;
}

GlyphSet glyphs_of(ConsolePlatform platform) {
    switch (platform) {
        case ConsolePlatform::ps2: return GlyphSet::playstation;
        case ConsolePlatform::xbox: return GlyphSet::xbox;
        case ConsolePlatform::pc: break;
    }
    return GlyphSet::pc;
}

ProfileSwitch::ProfileSwitch(ConsolePlatform start) : platform_(start) {
    reason_ = std::string("profile=") + name(start);
}

std::string ProfileSwitch::reason() const {
    std::lock_guard<std::mutex> held(reason_lock_);
    return reason_;
}

bool ProfileSwitch::set(ConsolePlatform platform, std::string_view why) {
    if (platform_.load(std::memory_order_acquire) == platform) return false;
    {
        std::lock_guard<std::mutex> held(reason_lock_);
        reason_.assign(why);
    }
    platform_.store(platform, std::memory_order_release);
    // Published last: a reader that sees the new generation sees the new profile with it.
    generation_.fetch_add(1, std::memory_order_acq_rel);
    return true;
}

bool ProfileSwitch::cycle(std::string_view why) {
    switch (platform_.load(std::memory_order_acquire)) {
        case ConsolePlatform::pc: return set(ConsolePlatform::ps2, why);
        case ConsolePlatform::ps2: return set(ConsolePlatform::xbox, why);
        case ConsolePlatform::xbox: break;
    }
    return set(ConsolePlatform::pc, why);
}

}  // namespace nfsu2::consolehub
