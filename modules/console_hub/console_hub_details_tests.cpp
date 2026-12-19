// The module's answers to the game's hooks, without the game: which d-pad the street HUD's engage widget shows per profile and configuration.
#include "console_hub_details.hpp"
#include "control_scheme.hpp"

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
    // The PlayStation 2 draws in context 30 + control type (DETAILS_PS2.md): only FENG_PAD_RIGHT_ALTERNATE changes, to the left stick in
    // context 34 (type 4); the other stick events, and every other type, keep the base icons.
    set_glyph_state(GlyphSet::playstation);
    set_detail_state(ConsolePlatform::ps2, 0);
    check(help_glyph_now("JOY_EVENT_FENG_PAD_RIGHT_ALTERNATE", 0) == hash("PS2_RIGHTANALOG"), "PS2 tipo 0: stick derecho");
    set_detail_state(ConsolePlatform::ps2, 4);
    check(help_glyph_now("JOY_EVENT_FENG_PAD_RIGHT_ALTERNATE", 0) == hash("PS2_LEFTANALOG"), "PS2 tipo 4 (contexto 34): stick izquierdo");
    check(help_glyph_now("JOY_EVENT_FENG_PAD_LEFT_ALTERNATE", 0) == hash("PS2_LEFTANALOG"), "PS2 tipo 4: el resto igual");
    check(help_glyph_now("JOY_EVENT_FENG_SELECT", 0) == hash("PS2_CROSS"), "PS2 tipo 4: X igual");
    set_detail_state(ConsolePlatform::ps2, 5);
    check(help_glyph_now("JOY_EVENT_FENG_PAD_RIGHT_ALTERNATE", 0) == hash("PS2_RIGHTANALOG"), "PS2 tipo 5: stick derecho");
    set_glyph_state(GlyphSet::xbox);
    set_detail_state(ConsolePlatform::xbox, 4);
    check(help_glyph_now("JOY_EVENT_FENG_PAD_RIGHT_ALTERNATE", 0) == hash("XBOX_RIGHTANALOG"), "Xbox tipo 4: sin cambio");
    set_detail_state(ConsolePlatform::pc, 0);
    set_glyph_state(GlyphSet::pc);

    // ---- the loading screen with the pad
    check(callout_object(1) == 0xBAA4198Eu && callout_object(9) == 0xBAA41996u && callout_object(10) == 0x0F274B7Eu &&
              callout_object(14) == 0x0F274B82u, "CButton_1..14 son los objetos de Loading_Controller.fng");
    // The drawings, as the consoles' code picks them (and as the discs' DYNTEX names them).
    check(loading_pad_texture(GlyphSet::playstation, 0, false) == hash("Loading_controller_ps2"), "PS2: su mando");
    check(loading_pad_texture(GlyphSet::playstation, 0, true) == 0x42226734u + 0xADE9A3B1u, "PS2 con cruceta: las lineas alternativas");
    check(loading_pad_texture(GlyphSet::xbox, 0, false) == 0x86736C80u, "Xbox: L/R");
    check(loading_pad_texture(GlyphSet::xbox, kLanguageFrench, false) == 0x87E50855u, "Xbox frances: G/D");
    check(loading_pad_texture(GlyphSet::xbox, kLanguageItalian, true) == 0x6FD5B8A1u + 0x52EC2711u, "Xbox italiano con cruceta");
    check(loading_pad_texture(GlyphSet::xbox, kLanguageSwedish, true) == 0x78DF9356u + 0xC89E6971u, "Xbox sueco con cruceta");
    check(loading_pad_texture(GlyphSet::xbox, 4, true) == 0x86736C80u + 0xF57D3631u, "Xbox otro idioma con cruceta");
    check(loading_pad_texture(GlyphSet::pc, 0, false) == 0, "PC: se deja");
    // The callouts: the table's keys; away from the open world the four free-roam actions say "Not Used".
    check(loading_callout_key(GlyphSet::xbox, 12, 0, true) == preset_label_key(PadLayout::xbox, 12, 0), "la clave de la tabla");
    {
        int engage_callout = 0;
        for (int n = 1; n <= 14; ++n) if (preset_label(PadLayout::playstation, n, 0) == ControlLabel::engage) engage_callout = n;
        check(engage_callout == 3, "Engage en la llamada 3 de PS2, tipo 0");
        check(loading_callout_key(GlyphSet::playstation, 3, 0, true) == 0xAB1032FAu, "en el mundo abierto dice Entrar en tienda");
        check(loading_callout_key(GlyphSet::playstation, 3, 0, false) == kNotUsed, "fuera de el, No se usa");
        check(loading_callout_key(GlyphSet::playstation, 12, 0, false) == preset_label_key(PadLayout::playstation, 12, 0), "acelerar no cambia");
    }
    check(loading_callout_key(GlyphSet::pc, 1, 0, true) == 0, "PC: nada");
    // What the hook reads follows the pad and the control type.
    set_glyph_state(GlyphSet::xbox);
    set_detail_state(ConsolePlatform::xbox, 6);
    {
        const LoadingScreenContent now = loading_screen_now(kLanguageFrench, true);
        check(now.pad_texture == 0xC2EBFCE6u, "Xbox, frances, cruceta: G/D alternativo");
        check(now.callout_keys[2] == preset_label_key(PadLayout::xbox, 3, 6), "las llamadas del tipo en curso");
    }
    set_glyph_state(GlyphSet::pc);
    check(loading_screen_now(0, true).pad_texture == 0x86736C80u + 0xF57D3631u, "iconos de PC forzados en la piel de Xbox: su dibujo (tipo 6, cruceta)");
    set_detail_state(ConsolePlatform::pc, 0);
    check(loading_screen_now(0, true).pad_texture == 0, "en el perfil PC no toca el dibujo");

    if (failures == 0) std::printf("console_hub_details: todo pasa\n");
    return failures == 0 ? 0 : 1;
}
