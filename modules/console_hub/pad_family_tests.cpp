// Which glyphs show, without a window: the family a pad reports, and that plugging one in or out changes the glyphs there and then.
#include "pad_family.hpp"

#include <cstdio>
#include <vector>

using namespace nfsu2::consolehub;

namespace {
int failures = 0;
void check(bool ok, const char* what) {
    if (!ok) { std::fprintf(stderr, "FAIL %s\n", what); ++failures; }
}
PadDescription pad(uint16_t vendor, uint16_t product, const char* label, bool xbox_style = false) {
    PadDescription info;
    info.vendor_id = vendor;
    info.product_id = product;
    info.name = label;
    info.xbox_style = xbox_style;
    return info;
}
}  // namespace

int main() {
    // ---- the family a pad reports
    check(family_of(pad(kVendorSony, 0x09CC, "Wireless Controller")) == PadFamily::playstation, "Sony por id");
    check(family_of(pad(kVendorMicrosoft, 0x02EA, "Controller")) == PadFamily::xbox, "Microsoft por id");
    // A third-party pad reports its own vendor, so its name or the layer's flag decides.
    check(family_of(pad(0x2563, 0x0575, "DualShock 4 USB Adapter")) == PadFamily::playstation, "tercero por nombre");
    check(family_of(pad(0x0E6F, 0x02A4, "PDP Wired Controller", true)) == PadFamily::xbox, "tercero por estilo Xbox");
    check(family_of(pad(0x0E6F, 0x02A4, "XInput Controller")) == PadFamily::xbox, "tercero por XInput en el nombre");
    // NUE's built-in pad list (45c7038): the 8BitDo SN30 Pro for Android is an Xbox 360 pad to it, whatever name the system gives it.
    check(family_of(pad(0x2DC8, 0x2101, "8BitDo SN30 Pro for Android", true)) == PadFamily::xbox, "8BitDo de la lista de NUE");
    check(family_of(pad(0x2DC8, 0x2101, "Xbox One SN30 Pro")) == PadFamily::xbox, "el mismo con un NUE anterior a la lista, por el nombre");
    check(family_of(pad(0x046D, 0xC216, "Logitech Dual Action")) == PadFamily::unknown, "un pad generico no dice de que familia es");

    // ---- the setting's text
    GlyphSetting setting{};
    check(parse_glyph_setting("auto", setting) && setting == GlyphSetting::automatic, "auto");
    check(parse_glyph_setting(" PlayStation ", setting) && setting == GlyphSetting::playstation, "playstation");
    check(parse_glyph_setting("ps", setting) && setting == GlyphSetting::playstation, "ps es playstation");
    check(parse_glyph_setting("XBOX", setting) && setting == GlyphSetting::xbox, "xbox");
    check(!parse_glyph_setting("ps2", setting), "ps2 no es un juego de glifos");

    // ---- following the pad, which is what the user asked for
    GlyphChooser chooser(GlyphSetting::automatic, GlyphSet::playstation);   // the PS2 profile's own glyphs while nothing is plugged in
    check(chooser.glyphs() == GlyphSet::playstation, "sin mando: los del perfil");
    check(chooser.family() == PadFamily::unknown, "sin mando no hay familia");

    check(chooser.on_pads({pad(kVendorMicrosoft, 0x02EA, "Controller")}), "conectar un mando de Xbox cambia los glifos");
    check(chooser.glyphs() == GlyphSet::xbox, "y pasan a ser los de Xbox");
    check(chooser.family() == PadFamily::xbox, "la familia es Xbox");

    check(!chooser.on_pads({pad(kVendorMicrosoft, 0x02EA, "Controller")}), "el mismo mando otra vez no cambia nada");

    check(chooser.on_pads({}), "desconectarlo vuelve a cambiarlos");
    check(chooser.glyphs() == GlyphSet::playstation, "y vuelven a los del perfil");

    // Two pads at once: the last to arrive wins, which is what someone swapping pads means.
    chooser.on_pads({pad(kVendorMicrosoft, 0x02EA, "Controller"), pad(kVendorSony, 0x0CE6, "DualSense")});
    check(chooser.glyphs() == GlyphSet::playstation, "con dos mandos gana el ultimo");
    chooser.on_pads({pad(kVendorSony, 0x0CE6, "DualSense"), pad(kVendorMicrosoft, 0x02EA, "Controller")});
    check(chooser.glyphs() == GlyphSet::xbox, "y al reves tambien");

    // A pad that is listed but not connected does not count.
    PadDescription gone = pad(kVendorSony, 0x0CE6, "DualSense");
    gone.connected = false;
    chooser.on_pads({gone});
    check(chooser.glyphs() == GlyphSet::playstation, "un mando desconectado no decide");

    // ---- forcing a set: the pad stops deciding
    GlyphChooser forced(GlyphSetting::playstation, GlyphSet::pc);
    check(forced.glyphs() == GlyphSet::playstation, "glyphs=playstation manda desde el principio");
    check(!forced.on_pads({pad(kVendorMicrosoft, 0x02EA, "Controller")}), "con glifos forzados el mando no cambia nada");
    check(forced.glyphs() == GlyphSet::playstation, "siguen siendo los forzados");
    check(forced.on_setting(GlyphSetting::automatic), "volver a auto si cambia");
    check(forced.glyphs() == GlyphSet::xbox, "y entonces manda el mando conectado");

    // ---- switching profile moves the fallback, for when no pad is plugged in
    GlyphChooser following(GlyphSetting::automatic, GlyphSet::pc);
    check(following.glyphs() == GlyphSet::pc, "perfil pc sin mando");
    check(following.on_fallback(GlyphSet::playstation), "cambiar a perfil PS2 cambia los glifos");
    check(following.glyphs() == GlyphSet::playstation, "y son los de PlayStation");
    following.on_pads({pad(kVendorMicrosoft, 0x02EA, "Controller")});
    check(!following.on_fallback(GlyphSet::xbox), "con mando conectado el perfil ya no decide");
    check(following.glyphs() == GlyphSet::xbox, "manda el mando");

    if (failures == 0) std::printf("pad_family: todo pasa\n");
    return failures == 0 ? 0 : 1;
}
