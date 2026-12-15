#include "pad_family.hpp"

#include <algorithm>
#include <cctype>

namespace nfsu2::consolehub {
namespace {

std::string lowered(std::string_view text) {
    std::string out(text);
    std::transform(out.begin(), out.end(), out.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

bool holds(std::string_view haystack, std::string_view needle) {
    return haystack.find(needle) != std::string_view::npos;
}

std::string_view trim(std::string_view text) {
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.front()))) text.remove_prefix(1);
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.back()))) text.remove_suffix(1);
    return text;
}

GlyphSet glyphs_for(PadFamily family, GlyphSet fallback) {
    switch (family) {
        case PadFamily::playstation: return GlyphSet::playstation;
        case PadFamily::xbox: return GlyphSet::xbox;
        case PadFamily::unknown: break;
    }
    return fallback;
}

}  // namespace

const char* name(PadFamily family) {
    switch (family) {
        case PadFamily::playstation: return "playstation";
        case PadFamily::xbox: return "xbox";
        case PadFamily::unknown: break;
    }
    return "desconocido";
}

const char* name(GlyphSetting setting) {
    switch (setting) {
        case GlyphSetting::pc: return "pc";
        case GlyphSetting::playstation: return "playstation";
        case GlyphSetting::xbox: return "xbox";
        case GlyphSetting::automatic: break;
    }
    return "auto";
}

bool parse_glyph_setting(std::string_view text, GlyphSetting& out) {
    const std::string value = lowered(trim(text));
    if (value == "auto") { out = GlyphSetting::automatic; return true; }
    if (value == "pc") { out = GlyphSetting::pc; return true; }
    if (value == "playstation" || value == "ps") { out = GlyphSetting::playstation; return true; }
    if (value == "xbox") { out = GlyphSetting::xbox; return true; }
    return false;
}

PadFamily family_of(const PadDescription& pad) {
    if (pad.vendor_id == kVendorSony) return PadFamily::playstation;
    if (pad.vendor_id == kVendorMicrosoft) return PadFamily::xbox;
    // A third-party pad reports its own vendor, so the name is all that is left; the layer's own flag is checked first because it comes from the
    // driver rather than from a string.
    const std::string label = lowered(pad.name);
    if (holds(label, "dualshock") || holds(label, "dualsense") || holds(label, "playstation") ||
        holds(label, "ps3") || holds(label, "ps4") || holds(label, "ps5")) {
        return PadFamily::playstation;
    }
    if (pad.xbox_style || holds(label, "xbox") || holds(label, "xinput")) return PadFamily::xbox;
    return PadFamily::unknown;
}

GlyphChooser::GlyphChooser(GlyphSetting setting, GlyphSet fallback)
    : setting_(setting), fallback_(fallback), glyphs_(fallback) {
    decide();
}

bool GlyphChooser::decide() {
    const GlyphSet before = glyphs_;
    switch (setting_) {
        case GlyphSetting::pc:
            glyphs_ = GlyphSet::pc;
            reason_ = "glyphs=pc";
            break;
        case GlyphSetting::playstation:
            glyphs_ = GlyphSet::playstation;
            reason_ = "glyphs=playstation";
            break;
        case GlyphSetting::xbox:
            glyphs_ = GlyphSet::xbox;
            reason_ = "glyphs=xbox";
            break;
        case GlyphSetting::automatic:
            glyphs_ = glyphs_for(family_, fallback_);
            reason_ = family_ == PadFamily::playstation ? "mando de PlayStation conectado"
                      : family_ == PadFamily::xbox      ? "mando de Xbox conectado"
                                                        : "sin mando reconocido: los del perfil";
            break;
    }
    return glyphs_ != before;
}

bool GlyphChooser::on_pads(const std::vector<PadDescription>& pads) {
    // The last pad that names a family wins: plugging a pad in is the user saying which glyphs they want.
    PadFamily found = PadFamily::unknown;
    for (const PadDescription& pad : pads) {
        if (!pad.connected) continue;
        const PadFamily family = family_of(pad);
        if (family != PadFamily::unknown) found = family;
    }
    family_ = found;
    return decide();
}

bool GlyphChooser::on_fallback(GlyphSet fallback) {
    fallback_ = fallback;
    return decide();
}

bool GlyphChooser::on_setting(GlyphSetting setting) {
    setting_ = setting;
    return decide();
}

}  // namespace nfsu2::consolehub
