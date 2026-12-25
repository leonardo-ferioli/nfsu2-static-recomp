// The module's answers to the game's hooks (mods_console_hub.hpp), put together from its own logic: one place for the launcher and for the
// headless runner, so both install the same thing.
//
// Header only: it is the one file of the module that names the game's hooks, and the hosts that install them include it.
#pragma once
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "console_bindings.hpp"
#include "console_hub_details.hpp"
#include "console_hub_folders.hpp"
#include "mods_console_hub.hpp"

namespace nfsu2::consolehub {

// The game's hash of a label or a name: 0xFFFFFFFF, then h * 33 + c.
constexpr uint32_t hash_of(const char* text) {
    uint32_t h = 0xFFFFFFFFu;
    for (; *text; ++text) h = h * 33u + uint8_t(*text);
    return h;
}

// Everything the consoles change, following the profile and the pad in force (set_detail_state, set_glyph_state) while the game runs:
// the icons, the screens, the loading screen, the help bar. `files` are the module's own (own_files); their paths are kept here.
inline nfsu2raw::ConsoleHubAnswers console_hub_answers(const std::vector<OwnFile>& files) {
    static std::vector<std::string> paths;   // the hooks keep pointers into these
    paths.clear();
    paths.reserve(files.size());
    nfsu2raw::ConsoleHubAnswers answers{engage_dpad_now, help_glyph_now};
    answers.screen_set = screen_set_now;
    answers.race_set = race_set_now;
    answers.hide_pc_help_bar = true;
    static std::vector<ControlRecord> controls[3];   // the consoles' tables of controls, by set
    for (auto& records : controls) records.clear();
    for (const OwnFile& file : files) {
        if (file.controls) {
            std::ifstream in(file.path, std::ios::binary);
            controls[screen_set(file.console)] = read_controls(std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()));
            continue;
        }
        if (answers.bundle_count >= int(std::size(answers.bundles))) break;
        const std::u8string text = file.path.u8string();
        paths.emplace_back(text.begin(), text.end());
        answers.bundles[answers.bundle_count++] = {paths.back().c_str(), screen_set(file.console), file.screens, file.race};
        if (!file.screens) answers.loading_screens[screen_set(file.console)] = loading_controller_screen(file.console);
    }
    // The titles a console's code names otherwise, by set (ps2 = 1, xbox = 2): the keys are the hashes of the labels, all of them in
    // the PC's own language files (DETAILS.md).
    static const nfsu2raw::ConsoleHubAnswers::MenuText texts[] = {
        {"console_hub_text_title_prompt", {0, 0xEEEB248Eu, 0x45A6A9CEu, 0}},      // TITLE_SCREEN_START_PROMPT / ..._XBOX for the PC's ..._PC
        {"console_hub_text_options_display", {0, 0xE8E24508u, 0xE8E24508u, 0}},   // OPT_VIDEO for OPT_DISPLAY
        {"console_hub_text_player_one", {0, hash_of("PLAYER_ONE_PRESS_START_PS2"), 0, 0}},
        {"console_hub_text_player_two", {0, hash_of("PLAYER_TWO_PRESS_START_PS2"), 0, 0}},
    };
    static_assert(screen_set(ConsolePlatform::ps2) == 1 && screen_set(ConsolePlatform::xbox) == 2);
    answers.menu_texts = texts;
    answers.menu_text_count = int(std::size(texts));
    answers.pad_controls = [](int set, const nfsu2raw::GameAction* actions, int count, nfsu2raw::PadControls& out) {
        if (set <= 0 || set >= int(std::size(controls)) || controls[set].empty()) return false;
        const ConsolePlatform console = set == screen_set(ConsolePlatform::ps2) ? ConsolePlatform::ps2 : ConsolePlatform::xbox;
        std::vector<PcAction> names;
        for (int i = 0; i < count; ++i) names.push_back({actions[i].name, actions[i].number});
        const PadAssignment a = assign(console, controls[set], first_configuration(console), names);
        std::copy(std::begin(a.buttons), std::end(a.buttons), out.buttons);
        std::copy(std::begin(a.dpad), std::end(a.dpad), out.dpad);
        out.left_trigger = a.left_trigger;
        out.right_trigger = a.right_trigger;
        return a.bound > 0;
    };
    answers.fill_loading_screen = [](int language, nfsu2raw::LoadingScreenFill& out) {
        // Away from the free roam the consoles mark four callouts "Not Used"; which mode the PC is in is not read yet, so the callouts
        // keep their free-roam meaning.
        const LoadingScreenContent content = loading_screen_now(language, true);
        if (!content.pad_texture) return false;   // the PC's glyphs: the console screen has nothing of the PC's to show
        out.image_object = kLoadingPadObject;
        out.image_texture = content.pad_texture;
        out.hide[0] = kLoadingTipObject;
        for (int n = 1; n <= kLoadingCallouts; ++n) out.texts[n - 1] = {callout_object(n), content.callout_keys[n - 1]};
        out.text_count = kLoadingCallouts;
        return true;
    };
    return answers;
}

}  // namespace nfsu2::consolehub
