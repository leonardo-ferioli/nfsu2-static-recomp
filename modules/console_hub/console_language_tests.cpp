// The language the hub follows: the files that count as a language, and that the hub moves when the game's language moves.
#include "console_language.hpp"

#include <cstdio>
#include <string>
#include <vector>

using namespace nfsu2::consolehub;

namespace {
int failures = 0;
void check(bool ok, const char* what) {
    if (!ok) { std::fprintf(stderr, "FAIL %s\n", what); ++failures; }
}
// What the user's own LANGUAGES folder holds, on the PC install and on both discs alike.
std::vector<std::string> installed() {
    return {"Chinese.bin", "Danish.bin", "Dutch.bin",  "English.bin", "French.bin",  "German.bin",
            "Italian.bin", "Japanese.bin", "Korean.bin", "Spanish.bin", "Swedish.bin", "Thailand.bin",
            "Labels.bin",  "Largest.bin",  "LanguageTextures.bin"};
}
}  // namespace

int main() {
    // ---- the three files that sit in LANGUAGES but are not a language
    check(is_language_file("Spanish"), "Spanish es un idioma");
    check(is_language_file("LANGUAGES/French.bin"), "con ruta y extension tambien");
    check(!is_language_file("Labels"), "Labels no es un idioma");
    check(!is_language_file("Largest.bin"), "Largest tampoco");
    check(!is_language_file("languagetextures.bin"), "LanguageTextures tampoco, en cualquier caja");

    check(display_name_for("Spanish") == "Espanol", "el nombre en su propio idioma");
    check(display_name_for("German.bin") == "Deutsch", "con extension igual");
    check(display_name_for("Klingon") == "Klingon", "uno que la tabla no conoce se queda como esta");

    // ---- following the game's language
    HubLanguage hub(installed(), "Spanish");
    check(hub.available().size() == 12, "doce idiomas, los que trae el juego del usuario");
    check(hub.current() == "Spanish", "sigue al idioma del juego");
    check(hub.following(), "y lo dice");
    check(hub.display() == "Espanol", "con su nombre");

    check(hub.follow("German"), "cambiar el idioma del juego mueve el del hub");
    check(hub.current() == "German", "al aleman");
    check(!hub.follow("German"), "el mismo idioma no mueve nada");

    // Asked for one that is not installed: fall back and say so instead of pretending to follow.
    check(hub.follow("Polish"), "un idioma no instalado cambia a otro");
    check(hub.current() == "English", "al ingles, que si esta");
    check(!hub.following(), "y deja claro que no esta siguiendo");
    check(hub.reason().find("Polish") != std::string::npos, "la razon nombra el que falta");

    // The game with no language set at all.
    HubLanguage none_set(installed(), "");
    check(none_set.current() == "English", "sin idioma en el juego, ingles");
    check(!none_set.following(), "y no dice que siga a nada");

    // A folder with only the three non-languages has nothing to follow, and must not invent one.
    HubLanguage empty({"Labels.bin", "Largest.bin", "LanguageTextures.bin"}, "Spanish");
    check(empty.available().empty(), "ningun idioma disponible");
    check(empty.current().empty(), "y ninguno elegido");
    check(!empty.following(), "ni siguiendo nada");

    // The same language listed twice (a folder read with and without extensions) counts once.
    HubLanguage twice({"Spanish", "Spanish.bin", "English.bin"}, "Spanish");
    check(twice.available().size() == 2, "sin repetidos");

    if (failures == 0) std::printf("console_language: todo pasa\n");
    return failures == 0 ? 0 : 1;
}
