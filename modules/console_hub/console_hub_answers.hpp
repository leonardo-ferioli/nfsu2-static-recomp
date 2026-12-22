// The module's answers to the game's hooks (mods_console_hub.hpp), put together from its own logic: one place for the launcher and for the
// headless runner, so both install the same thing.
//
// Header only: it is the one file of the module that names the game's hooks, and the hosts that install them include it.
#pragma once
#include <string>
#include <vector>

#include "console_hub_details.hpp"
#include "console_hub_folders.hpp"
#include "mods_console_hub.hpp"

namespace nfsu2::consolehub {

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
    for (const OwnFile& file : files) {
        if (answers.bundle_count >= int(std::size(answers.bundles))) break;
        const std::u8string text = file.path.u8string();
        paths.emplace_back(text.begin(), text.end());
        answers.bundles[answers.bundle_count++] = {paths.back().c_str(), screen_set(file.console), file.screens, file.race};
        if (!file.screens) answers.loading_screens[screen_set(file.console)] = loading_controller_screen(file.console);
    }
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
