#include "console_hub_details.hpp"

#include <atomic>

namespace nfsu2::consolehub {
namespace {
std::atomic<ConsolePlatform> g_platform{ConsolePlatform::pc};
std::atomic<int> g_control_type{0};   // what the consoles start on (context 0 falls to their first: type 0)
std::atomic<GlyphSet> g_glyphs{GlyphSet::pc};

struct HelpGlyph {
    GlyphSet glyphs;
    std::string_view event;
    uint32_t icon;
};
struct LanguageGlyph {
    GlyphSet glyphs;
    uint32_t base;
    int language;
    uint32_t icon;
};
constexpr GlyphSet kxbox = GlyphSet::xbox;
constexpr GlyphSet kps2 = GlyphSet::playstation;
#define HELP_GLYPH(platform, event, icon) {k##platform, event, icon},
#define HELP_GLYPH_LANGUAGE(platform, base, language, icon)
constexpr HelpGlyph kHelpGlyphs[] = {
#include "console_help_glyphs.inc"
};
#undef HELP_GLYPH
#undef HELP_GLYPH_LANGUAGE
#define HELP_GLYPH(platform, event, icon)
#define HELP_GLYPH_LANGUAGE(platform, base, language, icon) {k##platform, base, language, icon},
constexpr LanguageGlyph kLanguageGlyphs[] = {
#include "console_help_glyphs.inc"
};
#undef HELP_GLYPH
#undef HELP_GLYPH_LANGUAGE
}  // namespace

uint32_t engage_dpad_texture(ConsolePlatform platform, int control_type) {
    const bool left = control_type >= 5;   // the consoles' code: below 5 the cross, from 5 up (steering with the d-pad) _LEFT
    switch (platform) {
        case ConsolePlatform::xbox: return left ? kDpadXboxLeft : kDpadXbox;
        case ConsolePlatform::ps2: return left ? kDpadPs2Left : kDpadPs2;
        case ConsolePlatform::pc: break;
    }
    return 0;
}

void set_detail_state(ConsolePlatform platform, int control_type) {
    g_control_type.store(control_type, std::memory_order_relaxed);
    g_platform.store(platform, std::memory_order_release);
}

uint32_t engage_dpad_now() {
    return engage_dpad_texture(g_platform.load(std::memory_order_acquire), g_control_type.load(std::memory_order_relaxed));
}

uint32_t help_glyph(GlyphSet glyphs, std::string_view event, int language) {
    if (glyphs == GlyphSet::pc) return 0;
    for (const HelpGlyph& row : kHelpGlyphs) {
        if (row.glyphs != glyphs || row.event != event) continue;
        for (const LanguageGlyph& swap : kLanguageGlyphs) {
            if (swap.glyphs == glyphs && swap.base == row.icon && swap.language == language) return swap.icon;
        }
        return row.icon;
    }
    return 0;
}

void set_glyph_state(GlyphSet glyphs) { g_glyphs.store(glyphs, std::memory_order_release); }

uint32_t help_glyph_now(const char* event, int language) {
    return event ? help_glyph(g_glyphs.load(std::memory_order_acquire), event, language) : 0;
}

}  // namespace nfsu2::consolehub
