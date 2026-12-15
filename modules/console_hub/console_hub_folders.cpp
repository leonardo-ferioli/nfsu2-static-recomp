#include "console_hub_folders.hpp"

#include <system_error>

namespace nfsu2::consolehub {
namespace fs = std::filesystem;

namespace {

std::string utf8(const fs::path& path) {
    const std::u8string text = path.u8string();
    return std::string(text.begin(), text.end());
}

fs::path from_utf8(const std::string& text) { return fs::path(std::u8string(text.begin(), text.end())); }

bool is_folder(const fs::path& path) {
    std::error_code ec;
    return fs::is_directory(path, ec);
}

}  // namespace

const char* folder_name(ConsolePlatform platform) {
    switch (platform) {
        case ConsolePlatform::ps2: return "playstation";
        case ConsolePlatform::xbox: return "xbox";
        case ConsolePlatform::pc: break;
    }
    return "";
}

FrontEndChoice choose_front_end(const ConsoleHubSettings& settings, const fs::path& program_dir, const fs::path& game_dir) {
    if (!settings.enabled) return {{}, "hub de consola apagado: el frontend del juego"};
    if (settings.profile == ConsolePlatform::pc) return {{}, "perfil pc: el frontend del juego"};

    const fs::path hubs = from_utf8(settings.folder);
    std::vector<fs::path> tried;
    if (hubs.is_absolute()) {
        tried.push_back(hubs / folder_name(settings.profile));
    } else {
        if (!program_dir.empty()) tried.push_back(program_dir / hubs / folder_name(settings.profile));
        if (!game_dir.empty()) tried.push_back(game_dir / hubs / folder_name(settings.profile));
    }
    for (const fs::path& candidate : tried) {
        if (is_folder(candidate)) {
            return {candidate, std::string("frontend de ") + display_name(settings.profile) + ": " + utf8(candidate)};
        }
    }
    std::string reason = std::string("no esta la carpeta de ") + display_name(settings.profile) + "; buscada en:";
    for (const fs::path& candidate : tried) reason += " " + utf8(candidate);
    reason += " (se usa el frontend del juego)";
    return {{}, reason};
}

}  // namespace nfsu2::consolehub
