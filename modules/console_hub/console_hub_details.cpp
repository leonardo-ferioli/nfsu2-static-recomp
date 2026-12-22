#include "console_hub_details.hpp"

#include <atomic>
#include <cstdio>

#include "control_scheme.hpp"

namespace nfsu2::consolehub {
namespace {
std::atomic<ConsolePlatform> g_platform{ConsolePlatform::pc};
std::atomic<bool> g_touch_hud{false};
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
// Where the control type's context draws another icon than the base row (the PlayStation 2 looks its records up in context 30 + control
// type with a DualShock 2: FENG_PAD_RIGHT_ALTERNATE is the left stick in context 34).
struct ControlGlyph {
    GlyphSet glyphs;
    std::string_view event;
    int control_type;
    uint32_t icon;
};
constexpr GlyphSet kxbox = GlyphSet::xbox;
constexpr GlyphSet kps2 = GlyphSet::playstation;
#define HELP_GLYPH(platform, event, icon) {k##platform, event, icon},
#define HELP_GLYPH_LANGUAGE(platform, base, language, icon)
#define HELP_GLYPH_CONTROL(platform, event, control_type, icon)
constexpr HelpGlyph kHelpGlyphs[] = {
#include "console_help_glyphs.inc"
};
#undef HELP_GLYPH
#undef HELP_GLYPH_LANGUAGE
#undef HELP_GLYPH_CONTROL
#define HELP_GLYPH(platform, event, icon)
#define HELP_GLYPH_LANGUAGE(platform, base, language, icon) {k##platform, base, language, icon},
#define HELP_GLYPH_CONTROL(platform, event, control_type, icon)
constexpr LanguageGlyph kLanguageGlyphs[] = {
#include "console_help_glyphs.inc"
};
#undef HELP_GLYPH
#undef HELP_GLYPH_LANGUAGE
#undef HELP_GLYPH_CONTROL
#define HELP_GLYPH(platform, event, icon)
#define HELP_GLYPH_LANGUAGE(platform, base, language, icon)
#define HELP_GLYPH_CONTROL(platform, event, control_type, icon) {k##platform, event, control_type, icon},
constexpr ControlGlyph kControlGlyphs[] = {
    {GlyphSet::pc, {}, -1, 0},   // never matched: keeps the array non-empty whatever the table holds
#include "console_help_glyphs.inc"
};
#undef HELP_GLYPH
#undef HELP_GLYPH_LANGUAGE
#undef HELP_GLYPH_CONTROL

// help_glyph with the control type's context: its own row when the table has one, else the base answer.
uint32_t help_glyph_in(GlyphSet glyphs, std::string_view event, int language, int control_type) {
    if (glyphs == GlyphSet::pc) return 0;
    for (const ControlGlyph& row : kControlGlyphs) {
        if (row.glyphs == glyphs && row.control_type == control_type && row.event == event) return row.icon;
    }
    return help_glyph(glyphs, event, language);
}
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

int screen_set_now() { return screen_set(g_platform.load(std::memory_order_acquire)); }

void set_touch_hud_in_force(bool on) { g_touch_hud.store(on, std::memory_order_release); }
int race_set_now() { return g_touch_hud.load(std::memory_order_acquire) ? 0 : screen_set_now(); }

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

uint32_t loading_pad_texture(GlyphSet glyphs, int language, bool dpad_steering) {
    // The consoles' own arithmetic: the alternate guide lines are the plain drawing's hash plus a constant.
    switch (glyphs) {
        case GlyphSet::playstation: return dpad_steering ? 0xF00C0AE5u : 0x42226734u;
        case GlyphSet::xbox:
            switch (language) {
                case kLanguageFrench: return dpad_steering ? 0xC2EBFCE6u : 0x87E50855u;
                case kLanguageItalian: return dpad_steering ? 0xC2C1DFB2u : 0x6FD5B8A1u;
                case kLanguageSwedish: return dpad_steering ? 0x417DFCC7u : 0x78DF9356u;
                default: return dpad_steering ? 0x7BF0A2B1u : 0x86736C80u;
            }
        case GlyphSet::pc: break;
    }
    return 0;
}

uint32_t callout_object(int callout) {
    char name[16];
    std::snprintf(name, sizeof name, "CButton_%d", callout);
    uint32_t h = 0xFFFFFFFFu;
    for (const char* p = name; *p; ++p) h = h * 33u + uint8_t(*p >= 'a' && *p <= 'z' ? *p - 32 : *p);
    return h;
}

uint32_t loading_callout_key(GlyphSet glyphs, int callout, int control_type, bool open_world) {
    if (glyphs == GlyphSet::pc) return 0;
    const uint32_t key = preset_label_key(glyphs == GlyphSet::playstation ? PadLayout::playstation : PadLayout::xbox, callout, control_type);
    if (!open_world) {
        switch (key) {
            case 0x70A30056u:   // Career Statistics
            case 0x6026C91Fu:   // World Map
            case 0x6EF09D0Du:   // Display SMS
            case 0xAB1032FAu:   // Enter Shop / Challenge Opponent
                return kNotUsed;
            default: break;
        }
    }
    return key;
}

LoadingScreenContent loading_screen_now(int language, bool open_world) {
    LoadingScreenContent out;
    GlyphSet glyphs = g_glyphs.load(std::memory_order_acquire);
    if (glyphs == GlyphSet::pc) glyphs = glyphs_of(g_platform.load(std::memory_order_acquire));   // PC glyphs forced on a console skin
    const int type = g_control_type.load(std::memory_order_relaxed);
    out.pad_texture = loading_pad_texture(glyphs, language, steers_with_dpad(type));
    for (int n = 1; n <= kLoadingCallouts; ++n) out.callout_keys[n - 1] = loading_callout_key(glyphs, n, type, open_world);
    return out;
}

uint32_t help_glyph_now(const char* event, int language) {
    return event ? help_glyph_in(g_glyphs.load(std::memory_order_acquire), event, language, g_control_type.load(std::memory_order_relaxed)) : 0;
}

}  // namespace nfsu2::consolehub
