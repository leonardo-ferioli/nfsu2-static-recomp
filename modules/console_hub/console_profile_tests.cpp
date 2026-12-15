// The profile and its switch, without a window: the text of a profile, and that a change publishes a new generation so a reader can tell.
#include "console_profile.hpp"

#include <cstdio>
#include <thread>
#include <vector>

using namespace nfsu2::consolehub;

namespace {
int failures = 0;
void check(bool ok, const char* what) {
    if (!ok) { std::fprintf(stderr, "FAIL %s\n", what); ++failures; }
}
}  // namespace

int main() {
    // ---- the text of a profile
    ConsolePlatform platform{};
    check(parse_platform("ps2", platform) && platform == ConsolePlatform::ps2, "ps2");
    check(parse_platform(" XBOX ", platform) && platform == ConsolePlatform::xbox, "xbox, mayusculas y espacios");
    check(parse_platform("Pc", platform) && platform == ConsolePlatform::pc, "pc");
    check(!parse_platform("gamecube", platform), "gamecube no es un perfil");
    check(!parse_platform("", platform), "vacio no es un perfil");
    check(std::string_view(name(ConsolePlatform::ps2)) == "ps2", "nombre corto");
    check(std::string_view(display_name(ConsolePlatform::ps2)) == "PlayStation 2", "nombre para mostrar");

    // Each console's own pad decides its glyphs; the PC's are its own.
    check(glyphs_of(ConsolePlatform::ps2) == GlyphSet::playstation, "glifos de PS2");
    check(glyphs_of(ConsolePlatform::xbox) == GlyphSet::xbox, "glifos de Xbox");
    check(glyphs_of(ConsolePlatform::pc) == GlyphSet::pc, "glifos de PC");

    // ---- the switch
    ProfileSwitch profile(ConsolePlatform::pc);
    check(profile.platform() == ConsolePlatform::pc, "arranca donde se le dice");
    check(profile.reason() == "profile=pc", "la razon inicial es la configuracion");

    const uint32_t first = profile.generation();
    check(profile.set(ConsolePlatform::ps2, "cambiado en caliente"), "cambiar devuelve true");
    check(profile.platform() == ConsolePlatform::ps2, "el perfil cambio");
    check(profile.generation() != first, "la generacion avanza");
    check(profile.reason() == "cambiado en caliente", "la razon es la del cambio");

    // Setting the same profile changes nothing, so a caller can log only real changes.
    const uint32_t second = profile.generation();
    check(!profile.set(ConsolePlatform::ps2, "otra vez"), "poner el mismo perfil devuelve false");
    check(profile.generation() == second, "y no mueve la generacion");
    check(profile.reason() == "cambiado en caliente", "ni la razon");

    // ---- the cycle a key uses
    ProfileSwitch cycling(ConsolePlatform::pc);
    check(cycling.cycle("tecla") && cycling.platform() == ConsolePlatform::ps2, "pc -> ps2");
    check(cycling.cycle("tecla") && cycling.platform() == ConsolePlatform::xbox, "ps2 -> xbox");
    check(cycling.cycle("tecla") && cycling.platform() == ConsolePlatform::pc, "xbox -> pc");

    // ---- read while it is written: the generation must never go back, and the profile must always be one of the three
    ProfileSwitch shared(ConsolePlatform::pc);
    std::thread writer([&] {
        for (int i = 0; i < 2000; ++i) shared.cycle("prueba");
    });
    uint32_t last = 0;
    bool went_back = false, nonsense = false;
    for (int i = 0; i < 20000; ++i) {
        const uint32_t generation = shared.generation();
        const ConsolePlatform current = shared.platform();
        if (generation < last) went_back = true;
        if (current != ConsolePlatform::pc && current != ConsolePlatform::ps2 && current != ConsolePlatform::xbox) nonsense = true;
        last = generation;
    }
    writer.join();
    check(!went_back, "la generacion nunca retrocede");
    check(!nonsense, "el perfil leido siempre es uno de los tres");
    check(shared.generation() > 1, "hubo cambios");

    if (failures == 0) std::printf("console_profile: todo pasa\n");
    return failures == 0 ? 0 : 1;
}
