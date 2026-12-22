// What launcher.ini's [console_hub] section says, and the command line that overrides it.
//
//   [console_hub]
//   enabled=1            ; off by default: without it the game keeps its own frontend exactly as it is
//   profile=ps2          ; pc, ps2 or xbox; the one the game starts with, changeable while it runs
//   glyphs=auto          ; auto (follow the pad that is connected), pc, playstation, xbox
//   language=Spanish     ; a file of LANGUAGES, without .bin; empty means the game's own choice
//   folder=console hubs  ; where the "playstation" and "xbox" front ends are (tools/console_frontend_port.py builds them); a relative
//                        ; path is looked for next to the launcher, then next to the game
//   switch_key=F9        ; cycles pc -> ps2 -> xbox while the game runs; empty for none
//
// A value that is not understood is reported and the default kept, rather than the launcher refusing to start: a typo in an ini should not stop
// someone from playing.
//
// Plain logic: it parses text. Reading the file and finding the folders is the launcher's job.
#pragma once
#include <string>
#include <string_view>
#include <vector>

#include "console_profile.hpp"
#include "pad_family.hpp"
#include "profile_chooser.hpp"

namespace nfsu2::consolehub {

struct ConsoleHubSettings {
    bool enabled = true;                       // on: with the keyboard in use (and with no hub folder) the game is as it is
    // The front end: the device in use picks it (automatic, the default), or it is one, held (profile_chooser.hpp). `profile` is the
    // one to start in, and the one held when it is not automatic.
    ProfileSetting profile_setting = ProfileSetting::automatic;
    ConsolePlatform profile = ConsolePlatform::pc;
    GlyphSetting glyphs = GlyphSetting::automatic;
    std::string language;                      // empty: leave the game's own choice alone
    std::string folder = "console hubs";       // holds "playstation" and "xbox", the front ends built from the discs
    std::string switch_key = "F9";             // empty: no key cycles the profile
};

// Applies one `key=value` of the section. False when the key is unknown or the value is not understood; `complaint` then says what, for the log.
bool apply_setting(ConsoleHubSettings& settings, std::string_view key, std::string_view value, std::string& complaint);

// Applies every line of a [console_hub] section (comments with ; or # and blank lines ignored). Returns the complaints, empty when all was understood.
std::vector<std::string> apply_section(ConsoleHubSettings& settings, std::string_view text);

// The front end chosen while the game ran (the key that goes round them, the options row), kept between runs in a file of its own next to
// the game's saved settings: one line, `profile=auto|pc|ps2|xbox`. It is the player's choice, so it wins over launcher.ini; the command
// line wins over both for one run and is never saved.
// Reads it into `settings`; false (and nothing changes) when there is no such file or it does not say.
bool load_chosen_profile(const std::string& file, ConsoleHubSettings& settings);
bool save_chosen_profile(const std::string& file, ProfileSetting chosen);
// The scancode (USB HID usage) of `switch_key`: "F1".."F12"; 0 for none or anything else.
uint32_t switch_scancode(const ConsoleHubSettings&);

// One line for the log: what the module will do with these settings.
std::string describe(const ConsoleHubSettings&);

}  // namespace nfsu2::consolehub
