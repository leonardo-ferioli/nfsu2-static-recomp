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
    // The Xbox code: the cross below configuration type 5, the _LEFT one from 5 up.
    for (int configuration = 1; configuration <= 4; ++configuration) {
        check(engage_dpad_texture(ConsolePlatform::xbox, configuration) == kDpadXbox, "Xbox 1-4: la cruz");
    }
    check(engage_dpad_texture(ConsolePlatform::xbox, 5) == kDpadXboxLeft, "Xbox 5: la de la izquierda");
    check(engage_dpad_texture(ConsolePlatform::ps2, 1) == kDpadPs2, "PS2 1: la suya");
    check(engage_dpad_texture(ConsolePlatform::ps2, 5) == kDpadPs2Left, "PS2 5: la suya de la izquierda");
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
    set_detail_state(ConsolePlatform::xbox, 1);
    check(engage_dpad_now() == kDpadXbox, "Xbox");
    set_detail_state(ConsolePlatform::xbox, 5);
    check(engage_dpad_now() == kDpadXboxLeft, "Xbox config 5");
    set_detail_state(ConsolePlatform::ps2, 2);
    check(engage_dpad_now() == kDpadPs2, "PS2");
    set_detail_state(ConsolePlatform::pc, 2);
    check(engage_dpad_now() == 0, "de vuelta a PC");

    if (failures == 0) std::printf("console_hub_details: todo pasa\n");
    return failures == 0 ? 0 : 1;
}
