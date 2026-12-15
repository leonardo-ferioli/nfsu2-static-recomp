#include "console_language.hpp"

#include <algorithm>
#include <cctype>

namespace nfsu2::consolehub {
namespace {

std::string lowered(std::string_view text) {
    std::string out(text);
    std::transform(out.begin(), out.end(), out.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

bool equal_ignoring_case(std::string_view a, std::string_view b) {
    return a.size() == b.size() &&
           std::equal(a.begin(), a.end(), b.begin(), [](unsigned char x, unsigned char y) {
               return std::tolower(x) == std::tolower(y);
           });
}

std::string stem_of(std::string_view file) {
    std::string_view name = file;
    const auto slash = name.find_last_of("/\\");
    if (slash != std::string_view::npos) name.remove_prefix(slash + 1);
    if (name.size() > 4 && equal_ignoring_case(name.substr(name.size() - 4), ".bin")) {
        name = name.substr(0, name.size() - 4);
    }
    return std::string(name);
}

struct Known {
    const char* stem;
    const char* display;
};

// The name of each language in itself, without accents: a log line is plain ASCII and the screens use the game's own fonts.
constexpr Known kKnown[] = {
    {"English", "English"},   {"Spanish", "Espanol"},  {"French", "Francais"},  {"German", "Deutsch"},
    {"Italian", "Italiano"},  {"Dutch", "Nederlands"}, {"Danish", "Dansk"},     {"Swedish", "Svenska"},
    {"Japanese", "Nihongo"},  {"Korean", "Hangugeo"},  {"Chinese", "Zhongwen"}, {"Thailand", "Thai"},
};

// The files that sit in LANGUAGES but are not a language.
constexpr const char* kNotLanguages[] = {"Labels", "Largest", "LanguageTextures"};

}  // namespace

bool is_language_file(std::string_view stem) {
    const std::string name = stem_of(stem);
    for (const char* other : kNotLanguages) {
        if (equal_ignoring_case(name, other)) return false;
    }
    return !name.empty();
}

std::string display_name_for(std::string_view stem) {
    const std::string name = stem_of(stem);
    for (const Known& known : kKnown) {
        if (equal_ignoring_case(name, known.stem)) return known.display;
    }
    return name;
}

HubLanguage::HubLanguage(const std::vector<std::string>& files, std::string_view in_force) {
    for (const std::string& file : files) {
        const std::string stem = stem_of(file);
        if (!is_language_file(stem)) continue;
        const bool already = std::any_of(available_.begin(), available_.end(), [&](const std::string& other) {
            return equal_ignoring_case(other, stem);
        });
        if (!already) available_.push_back(stem);
    }
    std::sort(available_.begin(), available_.end(), [](const std::string& a, const std::string& b) {
        return lowered(a) < lowered(b);
    });
    resolve(in_force);
}

bool HubLanguage::resolve(std::string_view in_force) {
    const std::string before = current_;
    const std::string wanted = stem_of(in_force);

    if (available_.empty()) {
        current_.clear();
        following_ = false;
        reason_ = "la carpeta LANGUAGES no trae ningun idioma";
        return current_ != before;
    }
    for (const std::string& language : available_) {
        if (!equal_ignoring_case(language, wanted)) continue;
        current_ = language;
        following_ = true;
        reason_ = "el idioma del juego: " + current_;
        return current_ != before;
    }

    // The language in force is not installed: English when it is there, else the first, and say so rather than pretend to follow.
    current_ = available_.front();
    for (const std::string& language : available_) {
        if (equal_ignoring_case(language, "English")) current_ = language;
    }
    following_ = false;
    reason_ = wanted.empty() ? ("sin idioma en el juego: " + current_)
                             : (wanted + " no esta instalado: " + current_);
    return current_ != before;
}

bool HubLanguage::follow(std::string_view in_force) { return resolve(in_force); }

}  // namespace nfsu2::consolehub
