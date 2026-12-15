// Which console front end is mounted, against folders this test makes in the system's temporary folder.
#include "console_hub_folders.hpp"

#include <cstdio>
#include <filesystem>
#include <string>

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

    fs::remove_all(root, ec);
    if (failures == 0) std::printf("console_hub_folders: todo pasa\n");
    return failures == 0 ? 0 : 1;
}
