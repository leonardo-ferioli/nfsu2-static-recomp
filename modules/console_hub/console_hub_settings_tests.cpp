// The [console_hub] section of launcher.ini: that a good value is taken, and a bad one is reported without stopping the launcher.
#include "console_hub_settings.hpp"

#include <cstdio>
#include <filesystem>
#include <string>

using namespace nfsu2::consolehub;

namespace {
int failures = 0;
void check(bool ok, const char* what) {
    if (!ok) { std::fprintf(stderr, "FAIL %s\n", what); ++failures; }
}
}  // namespace

int main() {
    // ---- on by default, following the device in use: with the keyboard the game keeps its own frontend
    ConsoleHubSettings settings;
    check(settings.enabled, "encendido por defecto");
    check(settings.profile_setting == ProfileSetting::automatic, "perfil automatico por defecto");
    check(settings.profile == ConsolePlatform::pc, "que arranca en pc");
    ConsoleHubSettings chosen;
    std::string said;
    check(apply_setting(chosen, "profile", "xbox", said) && chosen.profile_setting == ProfileSetting::xbox && chosen.profile == ConsolePlatform::xbox, "profile=xbox lo fija");
    check(apply_setting(chosen, "profile", "auto", said) && chosen.profile_setting == ProfileSetting::automatic && chosen.profile == ConsolePlatform::pc, "profile=auto lo suelta");
    check(settings.glyphs == GlyphSetting::automatic, "glifos automaticos por defecto");

    std::string complaint;
    check(apply_setting(settings, "enabled", "1", complaint) && settings.enabled, "enabled=1");
    check(apply_setting(settings, "profile", " ps2 ", complaint) && settings.profile == ConsolePlatform::ps2, "profile=ps2");
    check(apply_setting(settings, "glyphs", "xbox", complaint) && settings.glyphs == GlyphSetting::xbox, "glyphs=xbox");
    check(apply_setting(settings, "language", "Spanish", complaint) && settings.language == "Spanish", "language");
    check(apply_setting(settings, "switch_key", "F9", complaint) && settings.switch_key == "F9", "switch_key");
    check(apply_setting(settings, "ENABLED", "off", complaint) && !settings.enabled, "la clave no distingue mayusculas");

    // ---- a value that is not understood keeps the default and says what was wrong
    ConsoleHubSettings guarded;
    guarded.profile = ConsolePlatform::xbox;
    check(!apply_setting(guarded, "profile", "gamecube", complaint), "gamecube no vale");
    check(guarded.profile == ConsolePlatform::xbox, "y no toca lo que habia");
    check(complaint.find("gamecube") != std::string::npos, "la queja nombra el valor");
    check(!apply_setting(guarded, "colour", "red", complaint) && complaint.find("colour") != std::string::npos,
          "una clave desconocida se nombra");

    // ---- a whole section, comments and all
    ConsoleHubSettings from_file;
    const auto complaints = apply_section(from_file,
                                          "[console_hub]\n"
                                          "; el hub de consola\n"
                                          "enabled = 1\n"
                                          "profile=xbox   ; el que arranca\n"
                                          "\n"
                                          "# un comentario\n"
                                          "glyphs=auto\n"
                                          "language=German\n");
    check(complaints.empty(), "una seccion correcta no se queja");
    check(from_file.enabled && from_file.profile == ConsolePlatform::xbox, "la seccion se aplica");
    check(from_file.glyphs == GlyphSetting::automatic && from_file.language == "German", "y el resto tambien");

    ConsoleHubSettings broken;
    const auto broken_complaints = apply_section(broken, "enabled=quizas\nperfil=ps2\nsin igual\n");
    check(broken_complaints.size() == 3, "tres lineas malas, tres quejas");
    check(broken.enabled && broken.profile_setting == ProfileSetting::automatic, "y nada cambia");

    // ---- the line for the log says what will happen
    ConsoleHubSettings off;
    off.enabled = false;
    check(describe(off).find("apagado") != std::string::npos, "apagado se dice");
    ConsoleHubSettings on;
    on.enabled = true;
    on.profile = ConsolePlatform::ps2;
    on.profile_setting = ProfileSetting::ps2;
    check(describe(on).find("PlayStation 2") != std::string::npos, "encendido nombra el perfil");

    // ---- the choice made in the game is kept in its own file and read back; the key is F1..F12
    {
        const std::string file = (std::filesystem::temp_directory_path() / "console_hub_settings_tests_chosen.ini").string();
        std::remove(file.c_str());
        ConsoleHubSettings kept;
        check(!load_chosen_profile(file, kept) && kept.profile_setting == ProfileSetting::automatic, "sin fichero no cambia nada");
        check(save_chosen_profile(file, ProfileSetting::ps2), "se guarda");
        check(load_chosen_profile(file, kept) && kept.profile_setting == ProfileSetting::ps2 && kept.profile == ConsolePlatform::ps2, "y se lee: ps2");
        check(save_chosen_profile(file, ProfileSetting::automatic) && load_chosen_profile(file, kept) && kept.profile_setting == ProfileSetting::automatic, "y auto");
        std::remove(file.c_str());
        ConsoleHubSettings keys;
        check(switch_scancode(keys) == 0x42, "F9 por defecto");
        keys.switch_key = "f12";
        check(switch_scancode(keys) == 0x45, "F12");
        keys.switch_key = "";
        check(switch_scancode(keys) == 0, "vacia: ninguna");
        keys.switch_key = "Tab";
        check(switch_scancode(keys) == 0, "otra tecla: ninguna");
    }

    if (failures == 0) std::printf("console_hub_settings: todo pasa\n");
    return failures == 0 ? 0 : 1;
}
