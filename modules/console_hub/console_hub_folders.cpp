#include "console_hub_folders.hpp"

#include "console_hub_details.hpp"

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

std::vector<OwnFile> own_files(const ConsoleHubSettings& settings, const fs::path& program_dir, const fs::path& game_dir,
                               std::vector<std::string>* missing) {
    std::vector<OwnFile> out;
    if (!settings.enabled) return out;
    for (const ConsolePlatform console : {ConsolePlatform::xbox, ConsolePlatform::ps2}) {
        ConsoleHubSettings as_console = settings;
        as_console.profile = console;
        const FrontEndChoice hub = choose_front_end(as_console, program_dir, game_dir);
        if (hub.folder.empty()) {
            if (missing) missing->push_back(hub.reason);
            continue;
        }
        const fs::path own = hub.folder / kHubBundleFolder;
        struct File { const char* name; bool screens, race, controls; };
        const File files[] = {{hub_bundle_file(console), false, false, false}, {hub_glyphs_file(console), false, false, false},
                              {hub_screens_file(console), true, false, false}, {hub_race_file(console), true, true, false},
                              {hub_controls_file(console), false, false, true}};
        for (const auto& [name, screens, race, controls] : files) {
            std::error_code ec;
            if (fs::is_regular_file(own / name, ec)) out.push_back({own / name, console, screens, race, controls});
            else if (missing) missing->push_back(std::string("no esta ") + utf8(own / name));
        }
    }
    return out;
}

}  // namespace nfsu2::consolehub
