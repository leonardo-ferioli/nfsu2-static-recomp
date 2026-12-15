// Which console a connected pad belongs to, and so which button glyphs the screens draw.
//
// The user asked for the glyphs to follow the pad that is plugged in, as it is plugged in: a PlayStation pad shows its shapes, an Xbox pad its
// letters, and unplugging one and plugging the other changes them without restarting the game. What a pad reports is a vendor and a product id, so
// that is what decides: Sony's vendor id means PlayStation, Microsoft's means Xbox, and the pads that report neither fall back on whether the layer
// already recognised them as Xbox-style, then on their name.
//
// A USB id tells the family, not the console: a DualShock 4 and a DualSense both answer "PlayStation", and no pad answers "PlayStation 2". That is
// why `[console_hub] glyphs` can force a set instead (pc, playstation, xbox), and why the profile a screen is drawn from is a separate choice
// (console_profile.hpp): the user can run the PlayStation 2 skin with an Xbox pad and see the letters of the pad in their hand.
//
// With pads of different families connected at once the last one to arrive wins, which is what a person swapping pads means.
//
// Plain logic: it is given the pads, it does not go looking for them, and it does not depend on NUE or on the platform API. The runtime layer fills
// a PadDescription from platform::GamepadInfo, which keeps this unit testable on its own.
#pragma once
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "console_profile.hpp"

namespace nfsu2::consolehub {

// What this unit needs to know about a connected pad: the fields the platform layer reports for one.
struct PadDescription {
    uint16_t vendor_id = 0;
    uint16_t product_id = 0;
    std::string name;
    bool xbox_style = false;      // the platform layer already recognised it as an Xbox-style pad
    bool connected = true;
};

enum class PadFamily : uint8_t { unknown, playstation, xbox };

const char* name(PadFamily);

// USB vendor ids that name a family outright.
constexpr uint16_t kVendorSony = 0x054C;
constexpr uint16_t kVendorMicrosoft = 0x045E;

// The family a pad belongs to, from its ids, then its Xbox-style flag, then its name.
PadFamily family_of(const PadDescription&);

// What the glyphs follow: the pad (the default) or one set, held whatever is connected.
enum class GlyphSetting : uint8_t { automatic, pc, playstation, xbox };

const char* name(GlyphSetting);
// "auto", "pc", "playstation" (or "ps"), "xbox" (case-insensitive); false for anything else.
bool parse_glyph_setting(std::string_view text, GlyphSetting& out);

class GlyphChooser {
public:
    // `fallback` is what shows while no pad is connected and the setting is automatic: the profile's own glyphs, so the PlayStation 2 skin reads
    // like a PlayStation 2 on a keyboard.
    GlyphChooser(GlyphSetting setting, GlyphSet fallback);

    GlyphSet glyphs() const { return glyphs_; }
    GlyphSetting setting() const { return setting_; }
    PadFamily family() const { return family_; }
    const char* reason() const { return reason_; }

    // The pads that are connected now, newest last. True when the glyphs changed.
    bool on_pads(const std::vector<PadDescription>& pads);
    // The glyphs to fall back on changed (the profile was switched). True when the glyphs changed.
    bool on_fallback(GlyphSet fallback);
    bool on_setting(GlyphSetting);

private:
    bool decide();

    GlyphSetting setting_;
    GlyphSet fallback_;
    GlyphSet glyphs_;
    PadFamily family_ = PadFamily::unknown;
    const char* reason_ = "";
};

}  // namespace nfsu2::consolehub
