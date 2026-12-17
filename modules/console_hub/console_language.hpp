// The language the hub follows.
//
// The language itself is not this module's business: the user sets it their own way, and the game already owns the screen that asks (LS_LangSelect,
// which both discs and the PC build carry). What the hub has to do is see which language is in force and draw itself in that one, the way each
// console version does, so a console skin's words and its art with words baked in match the rest of the game.
//
// The game has no built-in list: it loads LANGUAGES\<Name>.bin by file name, so the languages available are the files that are there. Three files in
// that folder are not languages and are skipped: Labels (the keys the screens refer to), Largest (the longest string of each key, which the layout is
// measured against) and LanguageTextures (the art with words baked into it).
//
// Checked against the user's own media: their PC install and both discs carry the same twelve languages, so a console profile needs no language the
// PC lacks. Each disc does carry its own LanguageTextures, whose art holds that console's button glyphs.
//
// Plain logic: it is told which files exist and which language is in force; it reads no folder and changes no setting.
#pragma once
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace nfsu2::consolehub {

// False for the three files of LANGUAGES that are not a language to follow.
bool is_language_file(std::string_view stem);

// What to show for a language, in its own language; the file's own name for one this table does not know.
std::string display_name_for(std::string_view stem);

// Which language the hub draws itself in: the one in force when the game has it, else the nearest thing available.
class HubLanguage {
public:
    // `files` are the stems found in LANGUAGES (any case, with or without .bin); `in_force` is the language the game is set to.
    HubLanguage(const std::vector<std::string>& files, std::string_view in_force);

    const std::vector<std::string>& available() const { return available_; }
    // The language the hub uses, as the game names its file ("Spanish"); empty only when LANGUAGES held no language at all.
    const std::string& current() const { return current_; }
    std::string display() const { return display_name_for(current_); }
    // Whether the language in force is the one being used, and why when it is not.
    bool following() const { return following_; }
    const std::string& reason() const { return reason_; }

    // The language in force changed; the hub follows it. True when what the hub uses changed with it.
    bool follow(std::string_view in_force);

private:
    bool resolve(std::string_view in_force);

    std::vector<std::string> available_;
    std::string current_;
    bool following_ = false;
    std::string reason_;
};

}  // namespace nfsu2::consolehub
