// NFS Underground 2 - NUE: the 64-bit launcher (plan H6). One program for every 64-bit host: NUE's portable entry point (nue_main: WinMain on Windows,
// SDL_main on Android, UIApplicationMain on iOS), NUE's window, input, audio device and nue_gfx with NUE's Direct3D 9 layer, and Platform64 + the Win32
// layer running the translated game in the guest arena. Nothing here creates a window of the operating system or calls its graphics or audio API.
//
// The program holds the image of the supported SPEED2.EXE build (its sections, as data: image_data.cpp from tools/embed_image.py), so SPEED2.EXE is not
// read; every block is checked against its SHA-256 before it is mapped. The game's own data (cars, tracks, sound...) is read from the game folder.
// launcher.ini (next to the program, or --config) is the 32-bit launcher's file: the same [widescreen]/[MAIN]/[MISC]/... and [detail] sections
// (launcher_ini.hpp); [launcher] keys that only the 32-bit launcher has are accepted and noted in the log.
//
// Threads: NUE, the window and the nue_gfx context are created on this thread, which then runs the guest's main thread: the game's message loop pumps NUE's
// events (PeekMessage -> the Win32 layer -> the platform window) and every Direct3D 9 call reaches the layer here. The game's settings (its registry) are
// kept between runs in registry64.txt (settings_file below); the saves are where the system keeps them (save_location.hpp, docs/SAVES.md);
// the logs go to <program folder>/logs (log_dir=).
#include "platform64.hpp"
#include "guest_arena.hpp"
#include "image_blocks.hpp"
#include "launcher_ini.hpp"
#include "launcher_log.hpp"
#include "save_location.hpp"
#include "win32_facade.hpp"
#include "win32_facade_d3d9_nue.hpp"
#include "mods_widescreen.hpp"
#include "mods_detail.hpp"
#include "mods_pacing.hpp"
#include "touch_hud.hpp"          // the touch HUD module (modules/touch_hud)
#include "console_hub_folders.hpp"   // the console hub module (modules/console_hub): the PlayStation / Xbox front end
#include "pad_family.hpp"
#include "console_hub_live.hpp"      // ...following the pads as they are plugged in and out
#include "console_hub_details.hpp"   // ...and its answers where the game's code picks a detail the consoles pick differently
#include "mods_console_hub.hpp"
#include "platform/nue/nue_platform.hpp"
#include "platform/services.hpp"
#include "platform/audio/dsound_install.hpp"
#include "platform/audio/host_sink.hpp"
#include "platform/audio/nue/nue_sink.hpp"
#include "nue/nue.h"
#include "nue/entry.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <memory>
#include <sstream>
#include <string>
#include <vector>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <io.h>
#include <shlobj.h>
#include <knownfolders.h>
#endif

// The guest image blocks held in the program (image_data.cpp, made by tools/embed_image.py).
extern const nfsu2raw::EmbeddedImageBlock embedded_image_blocks[];
extern const unsigned embedded_image_block_count;

// (NUE exports NvOptimusEnablement and AmdPowerXpressRequestHighPerformance: on a laptop with two graphics processors the game runs on the fast one.)


using namespace nfsu2raw;
using namespace nfsu2raw::launcher_ini;
namespace fs = std::filesystem;
namespace pa = nfsu2::platform::audio;

namespace {
constexpr const char* version_text = "NFS Underground 2 - NUE launcher 0.1 (64-bit)";
// Exit codes, as the 32-bit launcher's: 0 normal, 2 usage or configuration, 3 game folder, 4 verification, 5 run stopped.
enum Exit { ok = 0, usage = 2, game_files = 3, verification = 4, stopped = 5 };

const char* usage_text =
    "Uso: nfsu2_launcher64 [opciones]\n"
    "  --game-dir DIR       carpeta del juego (contiene GLOBAL, CARS, TRACKS...)\n"
    "  --config FILE        archivo de configuracion (por defecto launcher.ini junto al programa)\n"
    "  --log-dir DIR        carpeta de registros (por defecto logs junto al programa)\n"
    "  --save-dir DIR       carpeta de las partidas: el juego guarda los perfiles en DIR\\NFS Underground 2 (por defecto la del sistema:\n"
    "                       en Windows %LOCALAPPDATA%, la misma que el juego original; [launcher] save_dir)\n"
    "  --verify-only        comprueba la carpeta del juego y la imagen del programa, sin abrir ventana\n"
    "  --info               muestra la identidad de la traduccion y termina\n"
    "  --fps-limit N        limita los fotogramas por segundo (0 = sin limite; -1 = tasa del monitor; -2 = el doble; por defecto 60)\n"
    "  --no-widescreen      desactiva el parche de pantalla ancha (resolucion original 640x480)\n"
    "  --width N --height N resolucion de pantalla ancha; con estas opciones se usa siempre, aunque haya otra guardada\n"
    "  --windowed           abre el juego en una ventana con borde (1280x720 salvo que se indique otra con --width/--height)\n"
    "  --hud auto|classic|touch          HUD de carrera: auto = clasico con teclado o mando conectado, tactil sin ninguno\n"
    "  --touch-assets CARPETA            imagenes de los controles tactiles (arrows/, pedals/...; por defecto touch junto al programa)\n"
    "  --console-hub pc|ps2|xbox         menus y HUD de carrera de PlayStation 2 o Xbox, de la carpeta [console_hub] folder (console hubs)\n"
    "  --xbox, --playstation (--ps2), --pc  lo mismo, abreviado: fuerza el frontend de Xbox, de PlayStation 2 o el del PC\n"
    "  --hud-lab            laboratorio de HUD: edita el HUD de carrera en vivo con comandos de texto (modules/touch_hud/tools/hudlab.py); ver modules/touch_hud/HUD_LAB.md\n"
    "  --hud-lab-dir CARPETA  carpeta del laboratorio (disposiciones .ini, cmd.txt/reply.txt, capturas; por defecto hud_lab)\n"
    "  --hud-lab-layout NOMBRE disposicion que se carga al empezar (por defecto: original = el HUD del juego tal cual)\n"
    "  --world-detail original|high|max|ultra|extreme   distancia de dibujo del escenario: high ve los modelos detallados al doble de distancia y objetos desde 8 px, max siempre que esten cargados y desde 4 px, ultra desde 2 px (el doble de lejos que max), extreme ultra sin la visibilidad precalculada del mapa, con todas las secciones cargadas y el cargador 2 s por delante; px de una pantalla virtual de 512 de ancho ([detail] world_detail)\n"
    "  --motion-blur game|on|off          desenfoque de movimiento del propio juego (game = lo que tenga guardado; [detail] motion_blur)\n"
    "  --depth-of-field game|on|off       profundidad de campo del propio juego, que desenfoca la distancia ([detail] depth_of_field)\n"
    "  --fog game|on|off                  niebla y niebla del horizonte del propio juego ([detail] fog)\n"
    "  --car-detail original|max          coches y ruedas siempre con su modelo detallado ([detail] car_detail)\n"
    "  --full-map on|off                 mapa completo (port de NFSU2 ForceLOD 2 de LUCENT, MIT): toda la region cargada y activada en la pantalla de carga, las secciones reales en lugar de los decorados lejanos, siempre el modelo detallado (LOD A); por defecto off ([detail] full_map)\n"
    "  --streamer-lookahead SEGUNDOS      el cargador de la pista carga tambien lo que hay SEGUNDOS por delante del coche (0 = no; experimental)\n"
    "  --vsync              fuerza la sincronizacion vertical (sin desgarro de imagen); sin ella se sigue la opcion VSync del juego ([launcher] vsync)\n"
    "  --power performance|sustained|off  pide al sistema rendimiento (por defecto), rendimiento estable (sesiones largas) o nada ([launcher] power)\n"
    "  --frame-wait sleep|spin            la espera de fin de fotograma duerme (por defecto) o gira como el juego original ([launcher] frame_wait)\n"
    "  --no-trace           no escribe native_trace.log\n"
    "  --max-instructions N detiene la ejecucion tras N instrucciones traducidas (diagnostico)\n"
    "  --version, --help\n"
    "Codigos de salida: 0 normal, 2 uso o configuracion, 3 carpeta del juego, 4 verificacion, 5 ejecucion detenida.\n";

struct Config {
    fs::path game_dir, log_dir, config_file;
    fs::path save_dir, save_dir_from_ini;   // --save-dir, [launcher] save_dir= (save_location.hpp)
    unsigned log_max_kb = 1024, log_keep = 3;
    uint64_t max_instructions = 0;   // 0: unlimited
    bool trace = true, verify_only = false, info = false, help = false, version = false;
    bool vsync = false;               // vertical sync forced on; off: the game's own choice (its options menu, g_VSyncOn)
    std::string power = "performance";   // [launcher] power / --power: performance, sustained (long sessions on a hot laptop) or off
    // [launcher] frame_wait / --frame-wait: sleep (the end-of-frame wait sleeps, mods_pacing.hpp) or spin (the game's own loop on QueryPerformanceCounter).
    // [launcher] frame_wait default sleep: with NUE core 5957c91 the precise sleep wakes on time on Windows. Measured headless to the menu: 59.8 fps,
    // slowest frame 18 ms, 25% of a core, against the game's loop: 59.8 fps, slowest 31 ms, 112% of a core.
    bool frame_wait_sleep = true;
    WidescreenSettings widescreen;
    DetailSettings detail;
    nfsu2::touchhud::TouchHudSettings touch;                          // [touch], --hud, --touch-assets, --hud-lab* (the touch HUD module)
    nfsu2::consolehub::ConsoleHubSettings console_hub;                // [console_hub], --console-hub (the console hub module)
    std::vector<std::string> notes;   // [launcher] keys of the 32-bit launcher that this one does not use (written to the log)
};

// A UTF-8 argument or ini value as a path (std::filesystem::path(std::string) would read it in the system's code page on Windows).
fs::path utf8_path(const std::string& text) { return fs::path(std::u8string(text.begin(), text.end())); }

void apply_setting(Config& config, const std::string& key, const std::string& value, const fs::path& base, const std::string& origin) {
    auto number = [&](unsigned long long limit) {
        try {
            size_t used = 0;
            const unsigned long long v = std::stoull(value, &used);
            if (used != value.size() || v > limit) throw std::out_of_range("range");
            return v;
        } catch (const std::exception&) {
            throw std::runtime_error(origin + ": invalid number for " + key);
        }
    };
    auto path_value = [&] { const fs::path p = utf8_path(value); return fs::absolute(p.is_relative() ? base / p : p); };
    if (key == "game_dir") config.game_dir = path_value();
    else if (key == "log_dir") config.log_dir = path_value();
    else if (key == "save_dir") (origin == "command line" ? config.save_dir : config.save_dir_from_ini) = path_value();
    else if (key == "log_max_kb") config.log_max_kb = unsigned(number(1u << 20));
    else if (key == "log_keep") config.log_keep = unsigned(number(20));
    else if (key == "max_instructions") config.max_instructions = number(~0ull);
    else if (key == "trace") config.trace = parse_bool(value, true);
    else if (key == "vsync") config.vsync = parse_bool(value, false);   // as the 32-bit launcher's: on forces it, off follows the game
    else if (key == "frame_wait") {
        const std::string v = lower(value_before_comment(value));
        if (v != "sleep" && v != "spin") throw std::runtime_error(origin + ": frame_wait is sleep or spin");
        config.frame_wait_sleep = v == "sleep";
    }
    else if (key == "power") {
        const std::string v = lower(value_before_comment(value));
        if (v != "performance" && v != "sustained" && v != "off") throw std::runtime_error(origin + ": power is performance, sustained or off");
        config.power = v;
    }
    else if (key == "fps_limit") {
        try { config.widescreen.fps_limit = std::stoi(value); } catch (const std::exception&) { throw std::runtime_error(origin + ": invalid number for " + key); }
        if (config.widescreen.fps_limit < -2 || config.widescreen.fps_limit > 1000) throw std::runtime_error(origin + ": invalid number for " + key);
    }
    // The 32-bit launcher's own switches (its Direct3D bridge, recorder, profiler, watchdog, SLEIGH, Windows' DirectSound): one launcher.ini serves both.
    else if (key == "sleigh_spec" || key == "record_d3d9" || key == "win32_layer" || key == "record_frames" || key == "record_capture_every" ||
             key == "record_start_frame" || key == "record_max_mb" || key == "watchdog_seconds" || key == "state_cache" || key == "profile" ||
             key == "fps_log" || key == "audio" || key == "audio_latency_ms" || key == "audio_sample_rate" || key == "audio_spatial")
        config.notes.push_back(origin + ": " + key + " is a setting of the 32-bit launcher; not used here");
    else throw std::runtime_error(origin + ": unknown key " + key);
}

void load_ini(const fs::path& file, Config& config, bool explicit_file) {
    const bool read = read_ini(file, [&](const IniLine& line) {
        if (is_widescreen_section(line.section)) { apply_widescreen_setting(config.widescreen, line.section, line.key, value_before_comment(line.value), line.origin); return; }
        if (line.section == "detail") { apply_detail_setting(config.detail, line.key, line.value, line.origin); return; }
        if (line.section == "speed") { config.notes.push_back(line.origin + ": [speed] is a section of the 32-bit launcher; not used here"); return; }
        if (line.section == "touch") { nfsu2::touchhud::apply_touch_setting(config.touch, line.key, line.value, line.origin); return; }
        if (line.section == "console_hub") {
            std::string complaint;
            if (!nfsu2::consolehub::apply_setting(config.console_hub, line.key, value_before_comment(line.value), complaint)) config.notes.push_back(line.origin + ": " + complaint);
            return;
        }
        if (!line.section.empty() && line.section != "launcher") return;   // other sections belong to future components
        apply_setting(config, line.key, line.value, line.base, line.origin);
    });
    if (!read && explicit_file) throw std::runtime_error("cannot read the configuration file " + file.string());
    if (read) config.config_file = file;
}

Config parse_arguments(int argc, char** argv, const fs::path& program_dir) {
    Config config;
    // Without a launcher.ini: scenery original (high cost about 10 fps in a race, and the late loading of the map is the game's own streamer), cars and tyres
    // always detailed. A launcher.ini's [detail] replaces these.
    config.detail.world = 0;
    config.detail.cars = true;
    fs::path ini_override;
    std::map<std::string, std::string> overrides;
    std::vector<std::pair<std::string, std::string>> widescreen_overrides, detail_overrides, touch_overrides;
    std::string console_hub_profile;
    bool windowed_requested = false, given_size = false;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        auto value = [&]() -> std::string {
            if (i + 1 >= argc) throw std::runtime_error("falta el valor de " + arg);
            return argv[++i];
        };
        if (arg == "--help" || arg == "-h" || arg == "/?") config.help = true;
        else if (arg == "--version") config.version = true;
        else if (arg == "--verify-only") config.verify_only = true;
        else if (arg == "--info") config.info = true;
        else if (arg == "--no-trace") overrides["trace"] = "off";
        else if (arg == "--vsync") overrides["vsync"] = "on";
        else if (arg == "--power") overrides["power"] = value();
        else if (arg == "--frame-wait") overrides["frame_wait"] = value();
        else if (arg == "--config") ini_override = utf8_path(value());
        else if (arg == "--game-dir") overrides["game_dir"] = value();
        else if (arg == "--log-dir") overrides["log_dir"] = value();
        else if (arg == "--save-dir") overrides["save_dir"] = value();
        else if (arg == "--max-instructions") overrides["max_instructions"] = value();
        else if (arg == "--fps-limit") overrides["fps_limit"] = value();
        else if (arg == "--world-detail") detail_overrides.emplace_back("world_detail", value());
        else if (arg == "--full-map") detail_overrides.emplace_back("full_map", value());
        else if (arg == "--car-detail") detail_overrides.emplace_back("car_detail", value());
        else if (arg == "--streamer-lookahead") detail_overrides.emplace_back("streamer_lookahead", value());
        else if (arg == "--motion-blur") detail_overrides.emplace_back("motion_blur", value());
        else if (arg == "--depth-of-field") detail_overrides.emplace_back("depth_of_field", value());
        else if (arg == "--fog") detail_overrides.emplace_back("fog", value());
        else if (arg == "--no-widescreen") widescreen_overrides.emplace_back("enabled", "off");
        else if (arg == "--width") { widescreen_overrides.emplace_back("width", value()); widescreen_overrides.emplace_back("force_resolution", "on"); given_size = true; }
        else if (arg == "--height") { widescreen_overrides.emplace_back("height", value()); widescreen_overrides.emplace_back("force_resolution", "on"); given_size = true; }
        else if (arg == "--windowed") windowed_requested = true;
        else if (arg == "--hud") touch_overrides.emplace_back("hud", value());
        else if (arg == "--touch-assets") touch_overrides.emplace_back("assets", value());
        else if (arg == "--hud-lab") config.touch.lab = true;
        else if (arg == "--hud-lab-dir") config.touch.lab_dir = value();
        else if (arg == "--hud-lab-layout") config.touch.lab_layout = value();
        else if (arg == "--console-hub") console_hub_profile = value();
        // Short forms that force a console's front end: --xbox, --playstation (or --ps2), and --pc for the PC's own.
        else if (arg == "--xbox") console_hub_profile = "xbox";
        else if (arg == "--playstation" || arg == "--ps2") console_hub_profile = "ps2";
        else if (arg == "--pc") console_hub_profile = "pc";
        else throw std::runtime_error("opcion desconocida: " + arg);
    }
    if (windowed_requested) {
        widescreen_overrides.emplace_back("windowed", "2");
        if (!given_size) {
            widescreen_overrides.emplace_back("width", "1280");
            widescreen_overrides.emplace_back("height", "720");
            widescreen_overrides.emplace_back("force_resolution", "on");
        }
    }
    if (!ini_override.empty()) load_ini(fs::absolute(ini_override), config, true);
    else load_ini(program_dir / "launcher.ini", config, false);
    // Command-line values win over the file; relative paths there are relative to the working directory.
    for (const auto& [key, value] : overrides) apply_setting(config, key, value, fs::current_path(), "command line");
    for (const auto& [key, value] : widescreen_overrides) apply_widescreen_setting(config.widescreen, "widescreen", key, value, "command line");
    for (const auto& [key, value] : detail_overrides) apply_detail_setting(config.detail, key, value, "command line");
    for (const auto& [key, value] : touch_overrides) nfsu2::touchhud::apply_touch_setting(config.touch, key, value, "command line");
    if (!console_hub_profile.empty()) {   // --console-hub pc|ps2|xbox: on, with that front end
        std::string complaint;
        if (!nfsu2::consolehub::apply_setting(config.console_hub, "profile", console_hub_profile, complaint)) throw std::runtime_error("--console-hub: " + complaint);
        config.console_hub.enabled = true;
    }
    return config;
}

// The program's folder: NUE's "data" root (on Windows the folder of the executable; on Android/iOS the imported copy of the game's data).
fs::path program_directory() {
    char buffer[4096];
    size_t size = 0;
    if (nue_vfs_get_root_path("data", buffer, sizeof buffer, &size) == NUE_OK && size) return utf8_path(std::string(buffer, strnlen(buffer, sizeof buffer)));
    return fs::current_path();
}

fs::path resolve_game_dir(const Config& config, const fs::path& program_dir, std::vector<std::string>& tried) {
    std::vector<fs::path> candidates;
    if (!config.game_dir.empty()) candidates.push_back(config.game_dir);
    else {
        candidates.push_back(program_dir);
        candidates.push_back(fs::current_path());
    }
    for (const auto& c : candidates) {
        tried.push_back(c.string());
        std::error_code ec;
        if (fs::is_directory(c / "GLOBAL", ec)) return fs::absolute(c);   // the game folder is recognised by its data folders
    }
    return {};
}

#ifdef _WIN32
// With the output redirected (a file or a pipe: the tests, `> file`): true, it stays there. Otherwise false: the caller sends what the layers print to
// logs/console.log; started from a console (cmd, PowerShell) the usage, --info and the place of the logs are shown there first.
bool attach_console() {
    HANDLE out = GetStdHandle(STD_ERROR_HANDLE);
    if (out && out != INVALID_HANDLE_VALUE && GetFileType(out) != FILE_TYPE_UNKNOWN) return true;
    if (AttachConsole(ATTACH_PARENT_PROCESS)) {
        FILE* stream;
        freopen_s(&stream, "CONOUT$", "w", stdout);
        freopen_s(&stream, "CONOUT$", "w", stderr);
    }
    return false;
}
// stdout and stderr into a file: what the layers print there (the Direct3D 9 layer, the audio banks, NFSU2_FRAME_TRACE) is kept.
// The file is opened once, for stdout, and stderr shares its descriptor: opening it a second time for stderr fails (the file is in use), and a
// stderr left closed ends the process at its first message without a word (that is what stopped the game after Direct3DCreate9). If stdout
// cannot be redirected, both stay where they are.
void output_to_file(const fs::path& file) {
    FILE* stream;
    if (_wfreopen_s(&stream, file.wstring().c_str(), L"w", stdout) != 0) return;
    if (_wfreopen_s(&stream, L"NUL", L"w", stderr) == 0) _dup2(_fileno(stdout), _fileno(stderr));
    std::setvbuf(stdout, nullptr, _IOLBF, 4096);
    std::setvbuf(stderr, nullptr, _IONBF, 0);
}
#else
bool attach_console() { return true; }   // the terminal or the system log has them
void output_to_file(const fs::path&) {}
#endif

std::string read_file(const fs::path& p) { std::ifstream f(p, std::ios::binary); std::ostringstream s; s << f.rdbuf(); return s.str(); }

launcher_log::Log logger;

// ---- where the saves and the settings are (save_location.hpp, docs/SAVES.md)
// A root of NUE's file system ("user", "settings") as a native folder; empty when NUE has none.
fs::path nue_root(const char* root) {
    char buffer[4096];
    size_t size = 0;
    if (nue_vfs_get_root_path(root, buffer, sizeof buffer, &size) != NUE_OK || !size) return {};
    return utf8_path(std::string(buffer, strnlen(buffer, sizeof buffer)));
}

// The app layout (Android, iOS, macOS, Linux aarch64): the app's own <app data>/<game>/saves and the user's <documents>/NUE Recomp/<game>
// (platform/app_folders.hpp, nuepack-vfs, which also owns the switch between the two layouts). Until those folders are part of this program
// every host takes the system layout; app == false.
struct AppSaves {
    bool app = false;
    fs::path saves, documents;
};
AppSaves app_saves() { return {}; }

// The system layout's folder: where the system keeps an application's local data, as the original game asks for it.
fs::path system_app_data() {
#ifdef _WIN32
    PWSTR path = nullptr;   // FOLDERID_LocalAppData, what SHGetFolderPathA(CSIDL_LOCAL_APPDATA) gives the original game: its profiles are there
    fs::path result;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, KF_FLAG_DEFAULT, nullptr, &path)) && path) result = fs::path(path);
    CoTaskMemFree(path);
    return result;
#elif defined(__linux__) && !defined(__ANDROID__) && !defined(__aarch64__)
    return saves::xdg_data_home(std::getenv("XDG_DATA_HOME"), std::getenv("HOME"));   // Linux x86_64: the XDG data folder (~/.local/share)
#else
    return {};   // Android, iOS, macOS, Linux aarch64: the app layout's folders
#endif
}

saves::Location save_location(const Config& config, const fs::path& game, const AppSaves& app) {
    saves::Candidates c;
    c.command_line = config.save_dir;
    c.launcher_ini = config.save_dir_from_ini;
    const std::string& mod = config.widescreen.custom_user_directory;   // the widescreen mod's CustomUserFilesDirectoryInGameDir
    if (!mod.empty() && mod != "0") c.mod_setting = game / utf8_path(mod);
    if (app.app) c.app_saves = app.saves;
    else c.system_folder = system_app_data();
    c.nue_user_root = nue_root("user");
    return saves::choose(c);
}

// The port's registry file: the game's settings (the original keeps them in the registry, not with the saves).
//   Windows (system layout): next to the game, <game>\UserFiles\registry64.txt, as before.
//   app layout: in the folder of the saves (saves/ holds the profiles and the settings).
//   Linux x86_64 (system layout): NUE's settings root (XDG config).
// A file an earlier build kept in the game folder is copied to the new place once (the original stays).
fs::path settings_file(const fs::path& game, const saves::Location& at, const AppSaves& app) {
    const fs::path legacy = game / "UserFiles" / "registry64.txt";
#ifdef _WIN32
    if (!app.app) return legacy;
#endif
    const fs::path folder = app.app && !at.app_data.empty() ? at.app_data : nue_root("settings");
    if (folder.empty()) return legacy;
    const fs::path file = folder / "registry64.txt";
    std::error_code ec;
    if (!fs::exists(file, ec) && fs::exists(legacy, ec)) {
        fs::create_directories(folder, ec);
        fs::copy_file(legacy, file, ec);
        logger.info("settings: " + (ec ? "could not copy " + saves::utf8(legacy) + ": " + ec.message() : "copied from " + saves::utf8(legacy)));
    }
    return file;
}

bool same_folder(const fs::path& a, const fs::path& b) {
    std::error_code ec;
    return fs::equivalent(a, b, ec) || fs::weakly_canonical(a, ec) == fs::weakly_canonical(b, ec);
}

// Before the game can write into the folder of the profiles: a dated copy of it (never overwritten), then the profiles found elsewhere are
// copied in: an earlier build of the port's (<game>\UserFiles, or <game> itself when SHGetFolderPathA failed) and, in the app layout, the PC
// profiles the user put in <documents>\NFS Underground 2. False: no copy could be made, and the game must not get the folder.
bool prepare_saves(const saves::Location& at, const fs::path& game, const AppSaves& app) {
    // Backups: the system layout keeps them out of the system's folder, in NUE's user root; the app layout in saves/backups.
    const fs::path user = nue_root("user");
    const fs::path backups = app.app ? at.app_data / "backups" : user.empty() ? fs::path() : user / saves::kBackupsFolder;
    const fs::path record = app.app ? at.app_data / saves::kMigrationRecord : user.empty() ? fs::path() : user / saves::kMigrationRecord;
    if (backups.empty()) { logger.error("saves: no folder for the backups; the game gets no folder for its saves"); return false; }
    const auto backup = saves::back_up(at.profiles(), backups, saves::timestamp_now());
    switch (backup.kind) {
    case saves::BackupResult::nothing_to_back_up: logger.info("saves: nothing to back up yet"); break;
    case saves::BackupResult::unchanged: logger.info("saves: unchanged since the backup " + saves::utf8(backup.folder)); break;
    case saves::BackupResult::created: logger.info("saves: backup made in " + saves::utf8(backup.folder)); break;
    case saves::BackupResult::failed:
        logger.error("saves: the backup failed (" + backup.error + "); the game gets no folder for its saves, so nothing in it is changed");
        return false;
    }
    std::vector<fs::path> sources = {game / "UserFiles" / saves::kGameFolder, game / saves::kGameFolder};
    if (app.app && !app.documents.empty()) sources.push_back(app.documents / saves::kGameFolder);
    for (const fs::path& source : sources) {
        if (same_folder(source, at.profiles())) continue;
        const auto m = saves::migrate(source, at.profiles(), record);
        if (!m.error.empty()) logger.error("saves: copy from " + saves::utf8(source) + " stopped: " + m.error);
        for (const auto& name : m.copied) logger.info("saves: profile " + name + " copied from " + saves::utf8(source) + " (the original stays there)");
        for (const auto& name : m.conflicts)
            logger.info("saves: CONFLICT: profile " + name + " is in " + saves::utf8(source) + " and in " + saves::utf8(at.profiles()) +
                        " with different contents; neither was changed and the game uses the second");
    }
    return true;
}

// A failure: in the log and, through its echo, on the console. (A message box needs a NUE dialog API: until then a start from the desktop leaves the
// reason in the log.)
void report_failure(const std::string& text) { logger.error(text); }

// What the settings come to, for the log (and the tests, which read it without opening the window).
std::string describe(const Config& config) {
    static const char* const world[] = {"original", "high", "max", "ultra", "extreme"};
    const WidescreenSettings& w = config.widescreen;
    const auto treatment = [](int choice) { return choice < 0 ? "game" : choice ? "on" : "off"; };
    std::ostringstream text;
    text << "settings: scenery " << world[config.detail.world < 0 || config.detail.world > 4 ? 0 : config.detail.world]
         << ", cars " << (config.detail.cars ? "max" : "original") << ", streamer look-ahead " << config.detail.streamer_lookahead << " s"
         << ", widescreen " << (w.enabled ? "on" : "off") << ", fps limit " << w.fps_limit << ", window mode " << w.windowed_mode
         << ", FEScale " << w.fe_scale << ", trace " << (config.trace ? "on" : "off")
         << ", motion blur " << treatment(config.detail.motion_blur) << ", depth of field " << treatment(config.detail.depth_of_field) << ", fog " << treatment(config.detail.fog)
         << ", vsync " << (config.vsync ? "on" : "game") << ", power " << config.power << ", frame wait " << (config.frame_wait_sleep ? "sleep" : "spin") << ", hud " << config.touch.hud
         << ", full map " << (config.detail.full_map ? "on" : "off");
    return text.str();
}

int run(int argc, char** argv) {
    const bool has_output = attach_console();
    const fs::path program_dir = program_directory();
    Config config;
    try {
        config = parse_arguments(argc, argv, program_dir);
    } catch (const std::exception& e) {
        std::cerr << e.what() << "\n" << usage_text;
        return Exit::usage;
    }
    if (config.help) { std::cout << version_text << "\n" << usage_text; return Exit::ok; }
    if (config.version) { std::cout << version_text << "\n"; return Exit::ok; }
    if (config.info) {
        std::cout << version_text << "\nSupported SPEED2.EXE SHA-256: " << input_sha256 << "\nTranslated x86 instructions: " << instruction_count
                  << "\nIdentified functions: " << function_count << "\nGuest image blocks held in the program: " << embedded_image_block_count
                  << "\nOriginal x86 execution fallback: none\n";
        return Exit::ok;
    }
    if (config.log_dir.empty()) config.log_dir = program_dir / "logs";
    logger.open(config.log_dir, "nfsu2_launcher64.log", config.log_max_kb, config.log_keep);
    if (has_output) logger.echo(true);
    else {   // the layers' messages (Direct3D 9, the audio banks, NFSU2_FRAME_TRACE) kept for the last run
        std::cout << "registros: " << config.log_dir.string() << " (nfsu2_launcher64.log, console.log, native_trace.log)" << std::endl;
        output_to_file(config.log_dir / "console.log");
    }
    logger.info(std::string(version_text) + " starting");
    if (!config.config_file.empty()) logger.info("configuration: " + config.config_file.string());
    for (const auto& note : config.notes) logger.info(note);
    logger.info(describe(config));

    std::vector<std::string> tried;
    const fs::path game = resolve_game_dir(config, program_dir, tried);
    if (game.empty()) {
        std::string text = "No se encuentra la carpeta del juego (la que contiene GLOBAL, CARS, TRACKS...). Carpetas probadas:";
        for (const auto& t : tried) text += "\n  " + t;
        text += "\nIndique la carpeta del juego con --game-dir o game_dir= en launcher.ini.";
        report_failure(text);
        return Exit::game_files;
    }
    logger.info("game directory: " + game.string());
    const AppSaves app_folders = app_saves();
    const saves::Location saves_at = save_location(config, game, app_folders);
    if (saves_at.app_data.empty()) logger.info("saves: none (no folder for them on this host)");
    else logger.info("saves: " + saves::utf8(saves_at.profiles()) + " (" + saves::origin_name(saves_at.origin) + ")");
    std::vector<std::string> missing;
    for (const char* directory : {"GLOBAL", "FRONTEND", "CARS", "TRACKS", "SOUND", "LANGUAGES"}) {
        std::error_code ec;
        if (!fs::is_directory(game / directory, ec)) missing.push_back(directory);
    }
    if (!missing.empty()) {
        std::string text = "Faltan carpetas de datos del juego en " + game.string() + ":";
        for (const auto& m : missing) text += "\n  " + m;
        report_failure(text);
        return Exit::game_files;
    }

    const char* arena_error = nullptr;
    auto arena = nfsu2::guest::create_arena(nfsu2::guest::arena_config_from_environment(), &arena_error);
    if (!arena) { report_failure(std::string("guest arena: ") + (arena_error ? arena_error : "?")); return Exit::verification; }

    if (config.verify_only) {
        try {
            Cpu c;
            Platform64 p(c, Platform64::Embedded{embedded_image_blocks, embedded_image_block_count}, game);
            logger.info("guest image held in the program: every block verified");
            logger.info("verification passed");
            return Exit::ok;
        } catch (const std::exception& e) {
            report_failure(std::string("verification failed: ") + e.what());
            return Exit::verification;
        }
    }

    int status = Exit::ok;
    // The saves: their folder backed up and completed before the game can write to it (prepare_saves), and the settings file.
    const bool saves_ready = !saves_at.app_data.empty() && prepare_saves(saves_at, game, app_folders);
    const fs::path registry_file = settings_file(game, saves_at, app_folders);
    logger.info("settings: " + saves::utf8(registry_file));
    // What the game asks of the system's power management, through NUE (nue/power.h): before nue_gfx_create, as the GPU choice of a laptop with two
    // takes effect at the next device. Without it Windows may move the game to efficiency cores, throttle it (EcoQoS) and ignore the 1 ms timer the
    // game's frame pacing and its loader threads' Sleep(1) need. power=off leaves everything to the system.
    if (config.power != "off") {
        nue_power_request power;
        NUE_STRUCT_INIT(&power);
        power.profile = config.power == "sustained" ? NUE_PERF_SUSTAINED : NUE_PERF_HIGH;
        power.game_hint = NUE_GAME_HINT_GAMEPLAY;
        power.keep_awake = NUE_KEEP_AWAKE_DISPLAY;
        power.gpu = NUE_GPU_HIGH_PERFORMANCE;
        power.cpu = NUE_CPU_PERFORMANCE_CORES;
        power.timer_resolution_us = 1000;
        power.target_frame_time_us = 16666;
        power.disable_power_throttling = NUE_TRUE;
        nue_power_applied applied = 0;
        const nue_result result = nue_power_apply(&power, &applied);
        std::ostringstream text;
        text << "power: " << config.power << " requested (" << (NUE_SUCCEEDED(result) ? "applied mask 0x" : "refused, mask 0x") << std::hex << applied << std::dec
             << "), timer " << nue_power_get_timer_resolution() << " us";
        logger.info(text.str());
    } else {
        logger.info("power: off (left to the system)");
    }
    // The window, its displays and input: NUE's, through the platform API the Win32 layer and the mods listen to. The game and the widescreen fix choose
    // its mode and size; it starts as a 1280x720 window.
    auto services = nfsu2::platform::nue_backend::make_services();
    if (services.window->create("Need for Speed Underground 2", 1280, 720, nfsu2::platform::WindowMode::windowed, 0) != nfsu2::platform::Status::ok) {
        report_failure(std::string("the NUE window could not be created: ") + nue_get_last_error_message());
        return Exit::stopped;
    }
    nfsu2::platform::set_services({services.display.get(), services.window.get()});
    // The touch HUD module (modules/touch_hud/touch_hud.hpp): the race HUD choice, the touch controls over the game and the HUD lab.
    auto touch_hud = std::make_unique<nfsu2::touchhud::TouchHud>(config.touch, *services.input, program_dir, [](const std::string& text) { logger.info(text); });
    // The mods and the Win32 layer see the window through the module: while the HUD is touch neither can show the mouse pointer (the widescreen
    // fix forces it visible over the window frame when the mouse is not over the game, which is always the case with a finger).
    // nue_window_of() (nue_gfx below) needs NUE's own window: always call it with *services.window, never with platform::services().window or
    // options.window, which are the module's wrapper.
    nfsu2::platform::set_services({services.display.get(), &touch_hud->game_window(*services.window)});
    // nue_gfx on that window: bgfx on the platform's renderer, with the handle counts the Direct3D 9 layer needs for a race of this game.
    nue_gfx_desc gd;
    NUE_STRUCT_INIT(&gd);
    gd.window = nfsu2::platform::nue_backend::nue_window_of(*services.window);
    gd.renderer = NUE_RENDERER_AUTO;
    // The game asks for 16x anisotropic filtering on most draws. Without this flag bgfx resets every anisotropic sampler to 1x (on Direct3D 11:
    // MaxAnisotropy 1): far and grazing surfaces (road, map, traffic) blur, and the sharp top mip level only shows close to the camera.
    gd.flags = NUE_GFX_MAXANISOTROPY;
    gd.flags |= touch_hud->gfx_flags();
    // Vertical sync. The Direct3D 9 layer on nue_gfx does not follow the game's present interval, and without this flag nothing waits for the display:
    // the picture tears (a horizontal line that moves with the camera). On when forced (--vsync, vsync=on) or when the game's options menu saved it on.
    {
        const bool saved_on = fs::exists(registry_file) && game_vsync(read_file(registry_file));
        if (config.vsync || saved_on) gd.flags |= NUE_GFX_VSYNC;
        logger.info(std::string("vertical sync: ") + (config.vsync ? "forced on" : saved_on ? "on (the game's options)" : "off (the game's options; --vsync forces it)"));
    }
    gd.max_texture_handles = 16384; gd.max_buffer_handles = 16384; gd.max_framebuffer_handles = 1024;
    gd.transient_vertex_mb = 64; gd.transient_index_mb = 16;
    gd.shader_cache_dir = "cache:shaders/d3d9";
    nue_gfx gfx = nullptr;
    if (nue_gfx_create(&gd, &gfx) != NUE_OK || !gfx) {
        report_failure(std::string("nue_gfx_create: ") + nue_get_last_error_message());
        nfsu2::platform::set_services({});
        return Exit::stopped;
    }
    // The backbuffer follows the window: the Win32 layer turns the game's window into full screen or another size after this point, and NUE's pixel-size
    // events reach nue_gfx only through its watcher (the Direct3D 9 layer letterboxes into the size nue_gfx reports).
    nue_gfx_set_auto_events(gfx, NUE_TRUE);
    nue_gfx_native native;
    NUE_STRUCT_INIT(&native);
    nue_gfx_get_native(gfx, &native);
    logger.info("NUE window and nue_gfx ready (renderer " + std::to_string(int(native.renderer)) + ")");

    const auto say = [](const std::string& text) { logger.info(text); };
    try {
        Cpu c;
        Platform64 p(c, Platform64::Embedded{embedded_image_blocks, embedded_image_block_count}, game);
        logger.info("guest image held in the program: every block verified");
        std::string error;
        auto options = parse_win32_layer("all", error);
        options.window = &touch_hud->game_window(*services.window);   // the platform's window; the mouse pointer stays hidden while the HUD is touch
        options.display = services.display.get();
        options.d3d9_device = d3d9_device_on_nue_gfx(gfx);
        // The game's timeBeginPeriod/timeEndPeriod reach the system's timer through NUE. With power on, the launcher's own 1 ms request stays the floor:
        // a finer period from the game replaces it, and the game releasing its own falls back to it, never to the system's default.
        options.timer_resolution = [floor_us = config.power != "off" ? 1000u : 0u](uint32_t microseconds) {
            const uint32_t wanted = microseconds && (!floor_us || microseconds < floor_us) ? microseconds : floor_us;
            nue_power_set_timer_resolution(wanted);
        };
        options.d3d9_overlay = touch_hud->overlay();   // the touch controls over the game
        // The console hub module: the PlayStation or Xbox front end mounted in front of the game's folder, or nothing.
        const auto console_front_end = nfsu2::consolehub::choose_front_end(config.console_hub, program_dir, game);
        logger.info("console hub: " + console_front_end.reason);
        if (!console_front_end.folder.empty()) options.data_overlays.push_back(saves::utf8(console_front_end.folder));
        if (saves_ready) options.app_data_path = saves::utf8(saves_at.app_data);   // SHGetFolderPathA(CSIDL_LOCAL_APPDATA): the guest's drive U:
        if (fs::exists(registry_file)) options.registry_text = read_file(registry_file);
        const std::string registry_before = options.registry_text;   // the saved resolution, if this run forces another (keep_saved_resolution)
        options.registry_text = apply_game_settings(std::move(options.registry_text), config.detail);   // motion blur, depth of field, fog: what the command line / launcher.ini ask
        Win32Facade facade(p, options, &touch_hud->game_input());   // the platform's input; the touch controls hold the game's own actions through it

        // DirectSound on NUE's audio device (NUE is already running: the sink does not start it again); no device -> a silent real-time output.
        pa::register_nue_host_sink(false);
        pa::HostSink chosen = pa::HostSink::null;
        std::string note;
        pa::AudioSettings audio;
        audio.enabled = true;
        audio.sink_factory = pa::make_host_sink_factory(pa::HostSink::nue, chosen, note, say);
        say(std::string("audio output: ") + pa::host_sink_name(chosen) + (note.empty() ? "" : " (" + note + ")"));
        const pa::GuestHandles handles{[&](uint32_t h) { facade.set_event(h); }, [&](uint32_t h) { return facade.is_window(h); }};
        std::string why;
        if (!pa::install_dsound(p, audio, say, why, &handles)) say("DirectSound not installed: " + why);

        // The mods with the launcher.ini settings. Their CustomUserFilesDirectoryInGameDir is already the Win32 layer's app-data folder (save_location).
        config.widescreen.custom_user_directory.clear();
        say(touch_hud->install(gfx));   // before the widescreen layer: the lab rides on the interface hooks it installs
        say(install_widescreen(config.widescreen));
        say(install_detail(config.detail));
        // The end-of-frame wait (mods_pacing.hpp): NUE's precise sleep (an OS sleep for most of it, then a short spin) instead of the game's loop on
        // QueryPerformanceCounter, which keeps a core busy for the whole wait.
        say(install_frame_wait(config.frame_wait_sleep ? +[](int64_t ns) { nue_sleep_ns(ns, NUE_SLEEP_PRECISE); } : nullptr));
        // The console hub module: the details the console's code picks (DETAILS.md), answered for the profile in force. The pads are followed
        // while the game runs (console_hub_live.hpp): the texts' button icons are the connected pad's ([console_hub] glyphs=auto; the profile's
        // own with none) and the control scheme its console's, so plugging another pad in changes them at once.
        std::unique_ptr<nfsu2::consolehub::LivePads> console_pads;
        if (config.console_hub.enabled) {
            namespace ch = nfsu2::consolehub;
            console_pads = std::make_unique<ch::LivePads>(config.console_hub, *services.input, say);
            say(std::string("console hub: icons ") + ch::name(console_pads->glyphs()) + ", scheme " + std::string(console_pads->scheme().key));
            nfsu2raw::ConsoleHubAnswers answers{ch::engage_dpad_now, ch::help_glyph_now};
            if (config.console_hub.profile != ch::ConsolePlatform::pc) {
                answers.hide_pc_help_bar = true;
                answers.loading_screen = ch::loading_controller_screen(config.console_hub.profile);
                // The hub's own bundle with that screen, loaded after GLOBALA, when the hub folder has it.
                static std::string hub_bundle;   // install_console_hub_details keeps its own copy; this one outlives the call anyway
                hub_bundle = console_front_end.folder.empty() ? std::string()
                    : saves::utf8(console_front_end.folder / ch::kHubBundleFolder / ch::hub_bundle_file(config.console_hub.profile));
                if (!hub_bundle.empty() && fs::exists(console_front_end.folder / ch::kHubBundleFolder / ch::hub_bundle_file(config.console_hub.profile))) {
                    answers.extra_bundle = hub_bundle.c_str();
                } else {
                    say(std::string("console hub: no ") + ch::kHubBundleFolder + "\\" + ch::hub_bundle_file(config.console_hub.profile)
                        + " in the hub folder: the controller loading screen will not show");
                }
                answers.fill_loading_screen = [](int language, nfsu2raw::LoadingScreenFill& out) {
                    // Away from the free roam the consoles mark four callouts "Not Used"; which mode the PC is in is not read yet, so the
                    // callouts keep their free-roam meaning.
                    const ch::LoadingScreenContent content = ch::loading_screen_now(language, true);
                    if (!content.pad_texture) return false;   // the PC's glyphs: the console screen has nothing of the PC's to show
                    out.image_object = ch::kLoadingPadObject;
                    out.image_texture = content.pad_texture;
                    out.hide[0] = ch::kLoadingTipObject;
                    for (int n = 1; n <= ch::kLoadingCallouts; ++n) out.texts[n - 1] = {ch::callout_object(n), content.callout_keys[n - 1]};
                    out.text_count = ch::kLoadingCallouts;
                    return true;
                };
            }
            say(install_console_hub_details(answers));
        }

        const fs::path trace = config.trace ? config.log_dir / "native_trace.log" : fs::path();
        say("Platform64: " + facade.installed_report());
        say("starting the translated entry point");
        try {
            p.run(config.max_instructions ? config.max_instructions : ~0ull, trace);
            say("the translated program returned normally");
        } catch (const std::exception& e) {
            say(std::string("STOP ") + e.what() + " (instructions=" + std::to_string(c.instructions) + ")");
            // ExitProcess is how the game ends: a stop for any other reason is a failure.
            if (std::string(e.what()).find("ExitProcess") == std::string::npos) status = Exit::stopped;
        }
        std::error_code ec;
        fs::create_directories(registry_file.parent_path(), ec);
        // A size forced for this run (--windowed, --width/--height) is not saved: the next run starts from the player's own choice again.
        const bool forced = config.widescreen.enabled && config.widescreen.force_resolution;
        std::ofstream(registry_file, std::ios::binary)
            << (forced ? keep_saved_resolution(facade.registry_text(), registry_before, config.widescreen.width, config.widescreen.height) : facade.registry_text());
        pa::shutdown_dsound(say);
    } catch (const std::exception& e) {
        report_failure(std::string("the 64-bit host stopped: ") + e.what());
        status = Exit::stopped;
    }
    arena.reset();
    nfsu2::platform::set_services({services.display.get(), services.window.get()});   // the window the module wrapped goes with it
    touch_hud.reset();   // before the platform's services: it listens to their input
    nfsu2::platform::set_services({});
    nue_gfx_destroy(gfx);
    services = {};
    return status;
}
}  // namespace

int nue_main(int argc, char** argv) {
    nue_init_desc init;
    NUE_STRUCT_INIT(&init);
    init.api_version = NUE_API_VERSION;
    init.app_name = "Need for Speed Underground 2"; init.app_id = "nfsu2-port"; init.org_name = "NUE";
    init.log_level = NUE_LOG_INFO;
    if (!NUE_SUCCEEDED(nue_init(&init))) { std::cerr << "nue_init: " << nue_get_last_error_message() << "\n"; return 1; }
    // A touch is the left mouse button at the touched point (the menus read the cursor with GetCursorPos and click with the left button):
    // touch screens on Windows and Android work without a mouse.
    nue_touch_set_mouse_emulation(NUE_TRUE);
    const int status = run(argc, argv);
    nue_shutdown();
    return status;
}
