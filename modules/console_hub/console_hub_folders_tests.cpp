// Which console front end is mounted, against folders this test makes in the system's temporary folder.
#include "console_hub_folders.hpp"

#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

using namespace nfsu2::consolehub;
namespace fs = std::filesystem;

namespace {
int failures = 0;
void check(bool ok, const char* what) {
    if (!ok) { std::fprintf(stderr, "FAIL %s\n", what); ++failures; }
}
}  // namespace

int main() {
    std::error_code ec;
    const fs::path root = fs::temp_directory_path(ec) / "console_hub_folders_tests";
    fs::remove_all(root, ec);
    const fs::path program = root / "launcher";
    const fs::path game = root / "juego";
    fs::create_directories(program / "console hubs" / "xbox", ec);
    fs::create_directories(game / "console hubs" / "playstation", ec);
    fs::create_directories(root / "fuera" / "playstation", ec);

    ConsoleHubSettings settings;
    check(folder_name(ConsolePlatform::ps2) == std::string("playstation"), "la carpeta de PS2");
    check(folder_name(ConsolePlatform::xbox) == std::string("xbox"), "la de Xbox");
    check(folder_name(ConsolePlatform::pc)[0] == '\0', "el PC no tiene");

    // Off, or the PC profile: nothing is mounted.
    check(choose_front_end(settings, program, game).folder.empty(), "apagado no monta nada");
    settings.enabled = true;
    check(choose_front_end(settings, program, game).folder.empty(), "perfil pc no monta nada");

    // Relative folder: next to the launcher first...
    settings.profile = ConsolePlatform::xbox;
    check(choose_front_end(settings, program, game).folder == program / "console hubs" / "xbox", "Xbox junto al launcher");
    // ...then next to the game.
    settings.profile = ConsolePlatform::ps2;
    check(choose_front_end(settings, program, game).folder == game / "console hubs" / "playstation", "PlayStation junto al juego");

    // An absolute folder is taken as it is.
    settings.folder = (root / "fuera").string();
    check(choose_front_end(settings, program, game).folder == root / "fuera" / "playstation", "carpeta absoluta");

    // Missing: nothing mounted, and the reason says where it was looked for.
    settings.folder = "no existe";
    const FrontEndChoice missing = choose_front_end(settings, program, game);
    check(missing.folder.empty(), "si no esta, no monta nada");
    check(missing.reason.find("no existe") != std::string::npos, "y dice donde la busco");

    // The module's own files: those of both consoles that are there, whatever the profile, each with its console and its kind.
    settings.folder = "console hubs";
    settings.profile = ConsolePlatform::pc;
    const auto touch = [](const fs::path& file) { std::error_code e; fs::create_directories(file.parent_path(), e); std::fclose(std::fopen(file.string().c_str(), "wb")); };
    const fs::path xbox = program / "console hubs" / "xbox" / "CONSOLEHUB", ps2 = game / "console hubs" / "playstation" / "CONSOLEHUB";
    touch(xbox / "Loading_xbox.bun");
    touch(xbox / "Screens_xbox.bun");
    touch(ps2 / "Glyphs_ps2.bun");
    std::vector<std::string> not_there;
    const std::vector<OwnFile> own = own_files(settings, program, game, &not_there);
    check(own.size() == 3, "los tres ficheros que hay, con el perfil pc");
    check(own.size() == 3 && own[0].path == xbox / "Loading_xbox.bun" && own[0].console == ConsolePlatform::xbox && !own[0].screens, "el de carga de Xbox, para el cargador del juego");
    check(own.size() == 3 && own[1].path == xbox / "Screens_xbox.bun" && own[1].screens, "las pantallas de Xbox, para el modulo");
    check(own.size() == 3 && own[2].path == ps2 / "Glyphs_ps2.bun" && own[2].console == ConsolePlatform::ps2 && !own[2].screens, "los iconos de PlayStation");
    check(not_there.size() == 5, "y dice los cinco que faltan");
    touch(ps2 / "Race_ps2.bun");
    const std::vector<OwnFile> with_race = own_files(settings, program, game);
    check(with_race.size() == 4 && with_race[3].screens && with_race[3].race && with_race[3].console == ConsolePlatform::ps2, "las pantallas de carrera, marcadas");
    settings.enabled = false;
    check(own_files(settings, program, game).empty(), "apagado, ninguno");

    fs::remove_all(root, ec);
    if (failures == 0) std::printf("console_hub_folders: todo pasa\n");
    return failures == 0 ? 0 : 1;
}
