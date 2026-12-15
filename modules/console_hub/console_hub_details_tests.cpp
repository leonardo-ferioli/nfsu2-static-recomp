// The module's answers to the game's hooks, without the game: which d-pad the street HUD's engage widget shows per profile and configuration.
#include "console_hub_details.hpp"

#include <cstdio>

using namespace nfsu2::consolehub;

namespace {
int failures = 0;
void check(bool ok, const char* what) {
    if (!ok) { std::fprintf(stderr, "FAIL %s\n", what); ++failures; }
}
}  // namespace

int main() {
    // The consoles' code: the cross for control types 0-4 (steering with the stick, and the shared 4), the _LEFT one for 5-8 (the d-pad).
    for (int type = 0; type <= 4; ++type) {
        check(engage_dpad_texture(ConsolePlatform::xbox, type) == kDpadXbox, "Xbox 0-4: la cruz");
        check(engage_dpad_texture(ConsolePlatform::ps2, type) == kDpadPs2, "PS2 0-4: la suya");
    }
    for (int type = 5; type <= 8; ++type) {
        check(engage_dpad_texture(ConsolePlatform::xbox, type) == kDpadXboxLeft, "Xbox 5-8: la de la izquierda");
        check(engage_dpad_texture(ConsolePlatform::ps2, type) == kDpadPs2Left, "PS2 5-8: la suya de la izquierda");
    }
    // The PC keeps its own: 0 tells the hook to change nothing.
    check(engage_dpad_texture(ConsolePlatform::pc, 1) == 0, "PC: no se toca");

    // The hashes are the textures' own names, as the packs hash them (h = 0xFFFFFFFF; h = h*33 + c, in capitals).
    auto hash = [](const char* text) {
        uint32_t h = 0xFFFFFFFFu;
        for (const char* p = text; *p; ++p) h = h * 33u + uint8_t(*p >= 'a' && *p <= 'z' ? *p - 32 : *p);
        return h;
    };
    check(hash("3RDPERSON_DPAD_XBOX") == kDpadXbox, "hash de 3RDPERSON_DPAD_XBOX");
    check(hash("3rdperson_DPAD_PS2") == kDpadPs2, "hash de 3rdperson_DPAD_PS2");
    // The two _LEFT textures' names are cut at 23 characters in the packs, so their full names are not known and their hashes cannot be
    // recomputed from text. The Xbox one is checked the way the Xbox code builds it: the cross's hash plus 0x78fcbf87.
    check(kDpadXbox + 0x78FCBF87u == kDpadXboxLeft, "la _LEFT de Xbox es la cruz + 0x78fcbf87, como en su codigo");

    // The state the hook reads follows what is set, so a profile switched while the game runs takes effect at once.
    check(engage_dpad_now() == 0, "arranca en PC");
    set_detail_state(ConsolePlatform::xbox, 0);
    check(engage_dpad_now() == kDpadXbox, "Xbox");
    set_detail_state(ConsolePlatform::xbox, 5);
    check(engage_dpad_now() == kDpadXboxLeft, "Xbox girando con la cruceta");
    set_detail_state(ConsolePlatform::ps2, 2);
    check(engage_dpad_now() == kDpadPs2, "PS2");
    set_detail_state(ConsolePlatform::pc, 2);
    check(engage_dpad_now() == 0, "de vuelta a PC");

    // The help tokens: the consoles' own icons for the front-end events, as the user's captures show them ("A Select Car  Y Help" on the
    // Xbox, "X Install  [] Test N2O Purge  O Help" on the PlayStation 2).
    check(help_glyph(GlyphSet::xbox, "JOY_EVENT_FENG_SELECT", 0) == 0x8522E0A0u, "Xbox: seleccionar es A");
    check(help_glyph(GlyphSet::xbox, "JOY_EVENT_FENG_HELP", 0) == hash("XBOX_Y"), "Xbox: ayuda es Y");
    check(help_glyph(GlyphSet::xbox, "JOY_EVENT_FENG_CANCEL", 0) == hash("XBOX_B"), "Xbox: atras es B");
    check(help_glyph(GlyphSet::playstation, "JOY_EVENT_FENG_SELECT", 0) == hash("PS2_CROSS"), "PS2: seleccionar es X");
    check(help_glyph(GlyphSet::playstation, "JOY_EVENT_FENG_BUTTON1", 0) == hash("PS2_SQUARE"), "PS2: boton 1 es cuadrado");
    check(help_glyph(GlyphSet::playstation, "JOY_EVENT_FENG_HELP", 0) == hash("PS2_CIRCLE"), "PS2: ayuda es circulo");
    check(help_glyph(GlyphSet::playstation, "JOY_EVENT_FENG_CANCEL", 0) == hash("PS2_TRIANGLE"), "PS2: atras es triangulo");
    // The Xbox's triggers and sticks by language; the rest, and the PlayStation 2, the same in all.
    check(help_glyph(GlyphSet::xbox, "JOY_EVENT_FENG_LTRIGGER", 0) == hash("XBOX_LEFT_TRIGGER"), "Xbox: gatillo, ingles");
    check(help_glyph(GlyphSet::xbox, "JOY_EVENT_FENG_LTRIGGER", kLanguageFrench) == hash("XBOX_LEFT_TRIGGER_FRENCH"), "Xbox: gatillo, frances");
    check(help_glyph(GlyphSet::xbox, "JOY_EVENT_FENG_RTRIGGER", kLanguageItalian) == hash("XBOX_RIGHT_TRIGGER_ITALIAN"), "Xbox: gatillo, italiano");
    check(help_glyph(GlyphSet::xbox, "JOY_EVENT_FENG_PAD_UP_ALTERNATE", kLanguageSwedish) == hash("XBOX_LEFTANALOG_SWEDISH"), "Xbox: stick, sueco");
    check(help_glyph(GlyphSet::xbox, "JOY_EVENT_FENG_SELECT", kLanguageFrench) == hash("XBOX_A"), "Xbox: A no cambia con el idioma");
    check(help_glyph(GlyphSet::playstation, "JOY_EVENT_FENG_LTRIGGER", kLanguageFrench) == hash("PS2_L1"), "PS2: L1 en cualquier idioma");
    // The PC's set, unknown events and the spacer: nothing to replace.
    check(help_glyph(GlyphSet::pc, "JOY_EVENT_FENG_SELECT", 0) == 0, "PC: no se toca");
    check(help_glyph(GlyphSet::xbox, "JOY_EVENT_NO_EXISTE", 0) == 0, "evento desconocido");
    check(help_glyph(GlyphSet::xbox, "ICON_SPACER", 0) == 0, "el hueco no se toca");
    check(hash("ICON_SPACER") != kIconSpacer, "el hueco no es un hash de nombre");
    // The state the hook reads follows the pad's glyphs, independently of the profile.
    check(help_glyph_now("JOY_EVENT_FENG_SELECT", 0) == 0, "arranca con los del PC");
    set_glyph_state(GlyphSet::playstation);
    check(help_glyph_now("JOY_EVENT_FENG_SELECT", 0) == hash("PS2_CROSS"), "mando de PlayStation");
    set_glyph_state(GlyphSet::xbox);
    check(help_glyph_now("JOY_EVENT_FENG_SELECT", 0) == hash("XBOX_A"), "mando de Xbox");
    check(help_glyph_now(nullptr, 0) == 0, "sin nombre");
    set_glyph_state(GlyphSet::pc);

    if (failures == 0) std::printf("console_hub_details: todo pasa\n");
    return failures == 0 ? 0 : 1;
}
