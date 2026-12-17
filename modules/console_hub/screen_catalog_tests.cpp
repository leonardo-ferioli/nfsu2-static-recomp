// The screen catalogue, which is generated from the user's own discs: that it holds every area of the game and says truthfully who carries what.
#include "screen_catalog.hpp"

#include <cstdio>
#include <set>
#include <string_view>

using namespace nfsu2::consolehub;

namespace {
int failures = 0;
void check(bool ok, const char* what) {
    if (!ok) { std::fprintf(stderr, "FAIL %s\n", what); ++failures; }
}
}  // namespace

int main() {
    const auto& screens = catalog();
    check(screens.size() > 150, "el catalogo trae las pantallas de los discos");

    // Every row must be usable: a name, the bundle it came from, and at least one platform that carries it.
    for (const ScreenInfo& screen : screens) {
        if (screen.name.empty() || screen.bundle.empty()) {
            std::fprintf(stderr, "FAIL fila sin nombre o sin bundle\n");
            ++failures;
            break;
        }
        if (!screen.on(ConsolePlatform::ps2) && !screen.on(ConsolePlatform::xbox) && !screen.on(ConsolePlatform::pc)) {
            std::fprintf(stderr, "FAIL %.*s no esta en ninguna plataforma\n", int(screen.name.size()), screen.name.data());
            ++failures;
            break;
        }
    }

    // No screen is left uncategorised: the user asked for every area to be covered, street and selection included.
    uint32_t uncategorised = 0;
    for (const ScreenInfo& screen : screens) {
        if (screen.category == ScreenCategory::other) ++uncategorised;
    }
    check(uncategorised == 0, "ninguna pantalla queda sin clasificar");

    // The areas the request named by hand must each hold something.
    for (ScreenCategory category : {ScreenCategory::hub, ScreenCategory::street, ScreenCategory::selection,
                                    ScreenCategory::race_hud, ScreenCategory::customize, ScreenCategory::dialog,
                                    ScreenCategory::postrace, ScreenCategory::tuning, ScreenCategory::options,
                                    ScreenCategory::boot}) {
        if (screen_count(ConsolePlatform::ps2, category) == 0) {
            std::fprintf(stderr, "FAIL la PS2 no trae nada de %s\n", name(category));
            ++failures;
        }
    }

    // Looking one up, with or without the extension the game's packages carry.
    const ScreenInfo* crib = find_screen("UI_CareerCrib");
    check(crib != nullptr, "UI_CareerCrib esta");
    check(find_screen("ui_careercrib.fng") == crib, "se encuentra igual con .fng y en minusculas");
    check(find_screen("UI_NoSuchScreen") == nullptr, "una pantalla que no existe no se encuentra");
    if (crib != nullptr) {
        check(crib->category == ScreenCategory::hub, "el crib es un hub");
        check(crib->on(ConsolePlatform::ps2) && crib->on(ConsolePlatform::xbox) && crib->on(ConsolePlatform::pc),
              "el crib esta en las tres plataformas");
        check(crib->size_on(ConsolePlatform::ps2) == crib->size_ps2, "el tamano por plataforma");
    }

    // What the inventory found, and the reason a console skin maps one to one: the PS2 disc has no screen the PC build lacks.
    check(screens_only_on(ConsolePlatform::ps2, ConsolePlatform::pc).empty(), "la PS2 no tiene nada que el PC no tenga");
    const auto xbox_only = screens_only_on(ConsolePlatform::xbox, ConsolePlatform::pc);
    check(!xbox_only.empty(), "la Xbox si tiene lo suyo");
    for (const ScreenInfo* screen : xbox_only) {
        check(screen->category == ScreenCategory::online, "y todo lo suyo es de Xbox Live");
    }

    // The names of a category survive a round trip.
    ScreenCategory parsed{};
    check(parse_category("street", parsed) && parsed == ScreenCategory::street, "street");
    check(parse_category("RACE_HUD", parsed) && parsed == ScreenCategory::race_hud, "race_hud en mayusculas");
    check(!parse_category("calle", parsed), "un nombre que no es de la tabla");
    for (const ScreenInfo& screen : screens) {
        ScreenCategory again{};
        if (!parse_category(name(screen.category), again) || again != screen.category) {
            std::fprintf(stderr, "FAIL el nombre de una categoria no vuelve a ella\n");
            ++failures;
            break;
        }
    }

    // The counts add up: the screens of a platform are the sum of its categories.
    for (ConsolePlatform platform : {ConsolePlatform::ps2, ConsolePlatform::xbox, ConsolePlatform::pc}) {
        uint32_t sum = 0;
        for (int i = 0; i <= int(ScreenCategory::other); ++i) sum += screen_count(platform, ScreenCategory(i));
        check(sum == screen_count(platform), "las categorias suman el total de la plataforma");
    }

    if (failures == 0) {
        std::printf("screen_catalog: todo pasa (%zu pantallas: ps2 %u, xbox %u, pc %u)\n", screens.size(),
                    screen_count(ConsolePlatform::ps2), screen_count(ConsolePlatform::xbox),
                    screen_count(ConsolePlatform::pc));
    }
    return failures == 0 ? 0 : 1;
}
