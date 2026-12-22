#include "mods_console_hub.hpp"
#include "mods_internal.hpp"

#include <cstdio>
#include <fstream>
#include <vector>
#include <cstring>
#include <iterator>
#include <map>
#include <set>
#include <unordered_map>
#include <string>

namespace nfsu2raw {
namespace {
using namespace mods;

constexpr uint32_t kEngagePhoneIcon = 0x6FFF0767;   // ENGAGE_PHONE_ICON
constexpr uint8_t kStateDpad = 3;                   // the state in which the consoles show the d-pad

constexpr uint32_t kTokenLength = 128;              // the token function's own buffer: [esp+0x88], 0x80 bytes

ConsoleHubAnswers g_answers;
uint32_t g_language_global = 0;                     // the game's language id (FUN_004ff970), from the spec
uint32_t g_loading_names[4] = {};                   // each set's loading screen name, as a guest string (0: the game's own)
uint32_t g_loading_name = 0;                        // the one in force (0: the game's own)
uint32_t g_loading_default[2] = {};                 // the names the game's own code pushes: PC_Loading.fng, HUD_World_Loading.fng
int g_loading_set = -1;                             // the set those names were last set for
bool g_loading_filled = false;                      // filled since it last came up
int g_first_set = 0;                                // the first bundle's set: what is in force when nobody answers screen_set

// The front end in force: 0 the game's own, else a console's set.
int set_now() { return g_answers.screen_set ? g_answers.screen_set() : g_first_set; }

int game_language() { return g_language_global ? i32_at(g_language_global) : 0; }

// Before `call 0x50c990` (set an object's texture) at the three sites of tools/mods/console_hub.py: esi is the widget, byte [esi] its
// state, [esp] the icon object and [esp+4] the texture about to be set. Only the phone in state 3 is replaced: the third site runs for
// state 2 as well, where the consoles show the phone too.
void engage_icon(Cpu& c) {
    const uint32_t widget = reg(c, ESI);
    if (int8_t(u8_at(widget)) != kStateDpad) return;
    uint32_t& texture = u32_at(reg(c, ESP) + 4);
    if (texture != kEngagePhoneIcon) return;
    const uint32_t replacement = g_answers.engage_dpad();
    if (replacement) texture = replacement;
}

// After the text renderer's token function asked the input records for a $event$ token's icon (tools/mods/console_hub.py): [esp] is the
// event's name in ASCII, eax the icon the PC found (always 0). The console's icon, if the module has one, goes in eax.
void help_glyph(Cpu& c) {
    const uint32_t name = u32_at(reg(c, ESP));
    char event[kTokenLength + 1];
    uint32_t length = 0;
    while (length < kTokenLength && (event[length] = char(u8_at(name + length))) != 0) ++length;
    event[length] = 0;
    const uint32_t icon = g_answers.help_glyph(event, game_language());
    if (icon) set_reg(c, EAX, icon);
    // Each event's first answer goes to the log (console.log), to see in a run which tokens the PC asks for and what they get.
    static std::set<std::string> logged;
    if (logged.size() < 64 && logged.insert(event).second) {
        std::fprintf(stderr, "console hub: token $%s$ (language %d): icon %#x\n", event, game_language(), unsigned(icon));
    }
}

// The PC's text drawing at a $token$ (tools/mods/console_hub.py, TOKEN_SKIP), before it skips the token: esp is the drawing's frame,
// ebx the string's render object, ebp the text at the '$'. The consoles draw the token's icon here (Xbox FUN_00128f80): a quad of the icon's
// size at the pen, centred on the font's height when the font has a baseline offset, with the icon's texture in place of the font's; then
// the pen moves by the icon's width. The PC's drawing keeps the pen at [esp+0x10] and y at [esp+0x18], the glyph colours at [esp+0x38], the
// render list at [esp+0x5c] and its next argument at [esp+0x60] (as it passes them to its glyph quad, FUN_0051bfc0).
void token_draw(Cpu& c) {
    const uint32_t frame = reg(c, ESP), font = reg(c, EBX), text = reg(c, EBP);
    const uint32_t icon = call_function("fn_console_hub_token_icon", 0, 0, {text});
    if (!icon) return;
    const float width = float(*nfsu2::guest::ptr<int16_t>(icon + 0x44)), height = float(*nfsu2::guest::ptr<int16_t>(icon + 0x46));
    const float x = f32_at(frame + 0x10), y = f32_at(frame + 0x18);
    float top = y;
    if (f32_at(font + 0x28) != 0.0f) top = (f32_at(font + 0x24) - height) * 0.5f + y;
    const uint32_t list = u32_at(frame + 0x5c);
    if (!list) return;
    const uint32_t quad = call_function("fn_console_hub_add_quad", list, 0,
        {bits(x), bits(top), bits(x + width), bits(top + height), bits(1.0f), bits(0.0f), bits(0.0f), bits(1.0f), bits(1.0f),
         frame + 0x38, u32_at(frame + 0x60), 0});
    if (quad) u32_at(quad + 0x90) = icon;
    f32_at(frame + 0x10) = x + width;
}

// After the game's load of GLOBALA.BUN (FUN_0057fb00), the hub's own bundles: each read here into memory of the module's own (the guest
// arena, never freed), so they take nothing from the game's pools and the game's own files stay as they are, at their own sizes (a FrontB
// 18 KB bigger moved the game's heap enough for its audio to crash now and then: DETAILS.md).
//  * A bundle of chunks goes to the game's chunk loader (FUN_00577ab0, data and size) as a loaded bundle does. (FUN_00577b10, right after
//    it and alike at a glance, is the UNLOADER: it walks the chunks backwards through the handlers' +0xc.)
//  * A bundle of screens stays with the module: its packages (0x00030203 chunks, each under the name the game knows it by) are indexed
//    by the hash of that name, per set, and handed out by find_package below.
constexpr uint32_t kPlainScreen = 0x00030203;
constexpr uint32_t kPackageMagic = 0xe76e4546;      // "FEn\xe7"
constexpr uint32_t kPackageHeader = 0x64486b50;     // "PkHd", at +8; the package's name at +0x28
constexpr uint32_t kRecordSize = 0x54;              // the front end's record of a loaded package (FUN_0051bca0 allocates as much)
constexpr uint32_t kRecordOnShow = 0x18;            // the record's screen while it is on show, else 0

struct Variant {
    int set = 0;
    bool race = false;                              // a screen of a race: race_set picks
    uint32_t chunk = 0;                             // the package's chunk, in guest memory
    uint32_t record = 0;                            // the front end's record of it, made the first time it is asked for
    bool seen_on_show = false;                      // said in the log once
};
std::unordered_multimap<uint32_t, Variant> g_variants;   // by the hash of the package's name
std::map<std::pair<uint64_t, uint32_t>, uint32_t> g_stored;   // packages already in guest memory, by content hash and size: the two
                                                               // consoles' sets share all but a few of their screens

// The game's name hash (FUN_00505450): 0xFFFFFFFF, then h * 33 + c with a-z as A-Z.
uint32_t name_hash(const char* text) {
    uint32_t h = 0xFFFFFFFFu;
    for (; *text; ++text) h = h * 33u + uint8_t(*text >= 'a' && *text <= 'z' ? *text - 32 : *text);
    return h;
}

uint32_t copy_to_guest(const char* bytes, size_t size, uint32_t alignment) {
    const uint32_t storage = nfsu2::guest::to_guest(guest_storage(size + alignment));
    const uint32_t data = (storage + alignment - 1) & ~(alignment - 1);
    std::memcpy(nfsu2::guest::ptr<char>(data), bytes, size);
    return data;
}

int keep_screens(const std::vector<char>& bytes, int set, bool race) {
    int kept = 0;
    for (size_t at = 0; at + 8 <= bytes.size();) {
        uint32_t id, size;
        std::memcpy(&id, &bytes[at], 4);
        std::memcpy(&size, &bytes[at + 4], 4);
        if (size > bytes.size() - at - 8) break;
        const char* package = &bytes[at + 8];
        uint32_t magic = 0, header = 0;
        if (size >= 0x30) { std::memcpy(&magic, package, 4); std::memcpy(&header, package + 8, 4); }
        if (id == kPlainScreen && magic == kPackageMagic && header == kPackageHeader && std::memchr(package + 0x28, 0, size - 0x28)) {
            uint64_t content = 1469598103934665603ull;                       // FNV-1a over the package
            for (uint32_t i = 0; i < size; ++i) content = (content ^ uint8_t(package[i])) * 1099511628211ull;
            auto [stored, fresh] = g_stored.try_emplace({content, size}, 0u);
            if (fresh) stored->second = copy_to_guest(&bytes[at], size + 8, 16);
            g_variants.emplace(name_hash(package + 0x28), Variant{set, race, stored->second, 0});
            ++kept;
        }
        at += 8 + size_t(size);
    }
    return kept;
}

void load_globala(Cpu& c) {
    call_original("console_hub_load_globala", reg(c, ECX), reg(c, EDX), {});
    for (int i = 0; i < g_answers.bundle_count; ++i) {
        const ConsoleHubAnswers::Bundle& bundle = g_answers.bundles[i];
        std::ifstream file(bundle.path, std::ios::binary);
        std::vector<char> bytes((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
        if (bytes.empty()) {
            std::fprintf(stderr, "console hub: the hub's bundle %s could not be read\n", bundle.path);
            continue;
        }
        if (bundle.screens) {
            const int kept = keep_screens(bytes, bundle.set, bundle.race);
            std::fprintf(stderr, "console hub: %d screens of set %d kept from %s (%zu packages in memory)\n", kept, bundle.set, bundle.path, g_stored.size());
        } else {
            const uint32_t data = copy_to_guest(bytes.data(), bytes.size(), 0x800);   // the texture packs count on the bundle's start being aligned (their data at 128)
            call_function("fn_console_hub_load_chunks", 0, 0, {data, uint32_t(bytes.size())});
            std::fprintf(stderr, "console hub: the hub's bundle is loaded at %#010x (%zu bytes, %s)\n", unsigned(data), bytes.size(), bundle.path);
        }
    }
    std::fflush(stderr);
}

// FUN_0051bb70 (thiscall on the front end's list of loaded packages, the name; ret 4): the record of the package of that name, which is
// how every use of a screen by name starts (59 call sites: push, is it up, find an object of it, pop ...). The module answers with the
// game's own record unless a console's set is in force and has a package of that name, and then with that package's record. Three rules
// keep the game's own logic as it is:
//  * only when the game has a package of that name loaded (so "is FrontB in" still means what it meant);
//  * a record that is on show (its +0x18) is the answer whatever the set in force, so a screen open across a change of set stays the
//    one it is until it closes, and nothing the player has half done in it is lost;
//  * the console's package carries the same name, so the screen's class (FUN_0051b9d0 -> FUN_0050b790, by the hash of the package's
//    own name) and everything else by name is the PC's.
// The console's record is made by the game's own constructor (FUN_0051b8e0, thiscall, the chunk) in the module's memory, and is in no
// list of the game's: the game unloads packages by their chunk (FUN_005425a0), and these it never loaded.
int g_packages_logged = 0;
void find_package(Cpu& c) {
    const uint32_t name = argument(c, 0);
    uint32_t record = call_original("console_hub_find_package", reg(c, ECX), reg(c, EDX), {name});
    if (record && name && !g_variants.empty() && !u32_at(record + kRecordOnShow)) {
        const char* text = nfsu2::guest::ptr<char>(name);
        if (const char* slash = std::strrchr(text, '\\')) text = slash + 1;
        const auto range = g_variants.equal_range(name_hash(text));
        const int menus = set_now(), race = g_answers.race_set ? g_answers.race_set() : menus;
        Variant* wanted = nullptr;
        for (auto it = range.first; it != range.second; ++it) {
            Variant& variant = it->second;
            if (variant.record && u32_at(variant.record + kRecordOnShow)) {   // on show: it stays
                wanted = &variant;
                // Once, for the log: the screen the game made of it and its class object (the record's +0x14, stored when the class's
                // constructor returns; the constructor itself looks the package up, so the first lookups see it still 0).
                if (!variant.seen_on_show && u32_at(variant.record + 0x14) && g_packages_logged < 120) {
                    variant.seen_on_show = true;
                    ++g_packages_logged;
                    std::fprintf(stderr, "console hub: %s of set %d is on show (screen %#010x, class object %#010x)\n", text, variant.set,
                                 unsigned(u32_at(variant.record + kRecordOnShow)), unsigned(u32_at(variant.record + 0x14)));
                    std::fflush(stderr);
                }
                break;
            }
            if (variant.set && variant.set == (variant.race ? race : menus)) wanted = &variant;
        }
        if (wanted) {
            if (!wanted->record) {
                wanted->record = nfsu2::guest::to_guest(guest_storage(kRecordSize));
                call_function("fn_console_hub_package_record", wanted->record, 0, {wanted->chunk});
                if (g_packages_logged < 60) {
                    ++g_packages_logged;
                    std::fprintf(stderr, "console hub: %s is set %d's (its record %#010x, the game's %#010x)\n", text, wanted->set, unsigned(wanted->record), unsigned(record));
                    std::fflush(stderr);
                }
            }
            record = wanted->record;
        }
    }
    set_reg(c, EAX, record);
}

// Each frame: when the console's loading screen has just come up, fill it as the console code does. The PC build pushes, checks and pops
// it under its own name's every use (tools/mods/console_hub.py swaps the name), so nothing here pushes or pops anything.
uint32_t find_object(uint32_t object) { return call_function("fn_console_hub_find_object", 0, 0, {g_loading_name, object}); }
void hide(uint32_t object) { if (object) call_function("fn_console_hub_hide", 0, 0, {object}); }
void show(uint32_t object) { if (object) call_function("fn_console_hub_show", 0, 0, {object}); }

// The PC's help bar (UI_PC_Help_Bar.fng) under a console profile: it opens as on the PC, because the PC's screens keep using its screen
// object (refusing the push left them showing a screen that was never made, and the game crashed in FUN_00542990). Each frame it is up,
// every object of its package is hidden, and the show hook below keeps them hidden, so only the console screens' own bar is drawn.
constexpr const char* kPcHelpBar = "UI_PC_Help_Bar.fng";
// Every object of UI_PC_Help_Bar.fng (FOb chunks, field Oh) of the PC's FrontB.
constexpr uint32_t kPcHelpBarObjects[] = {
    0x47ff4e7c, 0xb8a7c6cf, 0x62376d1b, 0xb8a7c6ce, 0x62376d1a, 0x62376d19, 0xb8a7c6cd, 0xb8a7c6cc, 0x62376d18, 0xb8a7c6d0,
    0x62376d1c, 0x62376d1d, 0xb8a7c6d1, 0xa444d171, 0xa444d172, 0xa444d170, 0xa444d16f, 0xa444d16e, 0xe0ae8220, 0xa22ed3b7,
    0x2bac0cee, 0xe8e1e298, 0xe8e1e29a, 0xe8e1e297, 0x12df3004, 0x5145a2bf, 0x5145a2bd, 0x5145a2bc, 0x3b949cd0, 0x84eb1500,
    0xeb406fec, 0xeb3a688a, 0x2253bc50, 0xa67c3fe2, 0x6d2a1ae9, 0xd253b8f3, 0x0894449b, 0x22534096, 0xd6b3da2d,
};
uint32_t g_help_bar_name = 0;                       // kPcHelpBar as a guest string
uint32_t g_help_bar_objects[std::size(kPcHelpBarObjects)] = {};   // its objects while it is up, else zeros

bool help_bar_object(uint32_t object) {
    if (!object) return false;
    for (uint32_t held : g_help_bar_objects) {
        if (held == object) return true;
    }
    return false;
}

bool g_help_bar_hidden = false;                     // the module has hidden the bar's objects
void help_bar_frame() {
    if (!set_now()) {   // the PC's front end: the bar is the game's again; what was hidden shows
        if (g_help_bar_hidden) {
            g_help_bar_hidden = false;
            for (uint32_t& object : g_help_bar_objects) {
                if (object) call_original("console_hub_show_object", 0, 0, {object});
                object = 0;
            }
        }
        return;
    }
    const bool up = (call_function("fn_console_hub_screen_up", 0, 0, {g_help_bar_name}) & 0xff) != 0;
    for (size_t i = 0; i < std::size(kPcHelpBarObjects); ++i) {
        g_help_bar_objects[i] = up ? call_function("fn_console_hub_find_object", 0, 0, {g_help_bar_name, kPcHelpBarObjects[i]}) : 0;
        hide(g_help_bar_objects[i]);
    }
    g_help_bar_hidden = up;
}

// FUN_0051c860, run by a package's load over each of its objects: on the PC it hides the objects flagged 0x40, those only the consoles
// show (the screens' own bars). With a console's set in force they stay as the package has them; the visitor still answers "go on"
// (al = 1). With the PC's, the game's own visitor runs.
void console_only_objects(Cpu& c) {
    if (set_now()) set_reg(c, EAX, (reg(c, EAX) & ~0xffu) | 1u);
    else set_reg(c, EAX, call_original("console_hub_console_only_objects", reg(c, ECX), reg(c, EDX), {argument(c, 0)}));
}

// The front end's "show an object" (cdecl, the object): refused for the PC help bar's objects, the rest go on.
void show_object(Cpu& c) {
    const uint32_t object = argument(c, 0);
    if (g_answers.hide_pc_help_bar && set_now() && help_bar_object(object)) return;
    set_reg(c, EAX, call_original("console_hub_show_object", reg(c, ECX), reg(c, EDX), {object}));
}

// The loading screen's name follows the set in force: the console's with a console's set, the game's own with the PC's. Changed only
// while neither is up, so the game pops the one it pushed.
void loading_screen_name(bool game_running = true) {
    const int set = set_now();
    if (set == g_loading_set) return;
    const uint32_t wanted = set > 0 && set < int(std::size(g_loading_names)) ? g_loading_names[set] : 0;
    if (game_running) {
        if (g_loading_name && (call_function("fn_console_hub_screen_up", 0, 0, {g_loading_name}) & 0xff)) return;
        for (uint32_t own : g_loading_default) {
            if (call_function("fn_console_hub_screen_up", 0, 0, {own}) & 0xff) return;
        }
    }
    set_var("console_hub_loading_screen", wanted ? wanted : g_loading_default[0]);   // every PUSH of PC_Loading.fng's name
    set_var("console_hub_loading_world", wanted ? wanted : g_loading_default[1]);    // and of the PC's screen over the world
    g_loading_name = wanted;
    g_loading_set = set;
    g_loading_filled = false;
}

// The titles the PC's code names follow the set in force too (MenuText): each variable holds the key its PUSH pushes.
std::vector<uint32_t> g_menu_text_default;          // the PC's keys, as the variables start
int g_menu_text_set = -1;
void menu_texts() {
    const int set = set_now();
    if (set == g_menu_text_set) return;
    g_menu_text_set = set;
    for (int i = 0; i < g_answers.menu_text_count; ++i) {
        const ConsoleHubAnswers::MenuText& text = g_answers.menu_texts[i];
        const uint32_t key = set > 0 && set < int(std::size(text.key)) ? text.key[set] : 0;
        set_var(text.variable, key ? key : g_menu_text_default[size_t(i)]);
    }
}

void loading_screen_frame() {
    menu_texts();
    loading_screen_name();
    if (!g_loading_name) return;
    const bool up = (call_function("fn_console_hub_screen_up", 0, 0, {g_loading_name}) & 0xff) != 0;
    if (!up) {
        g_loading_filled = false;
        return;
    }
    if (g_loading_filled) return;
    g_loading_filled = true;
    LoadingScreenFill fill;
    if (!g_answers.fill_loading_screen(game_language(), fill)) {
        std::fprintf(stderr, "console hub: loading screen up, nothing to fill (language %d)\n", game_language());
        return;
    }
    for (uint32_t object : fill.hide) {
        if (object) hide(find_object(object));
    }
    for (int i = 0; i < fill.text_count && i < int(std::size(fill.texts)); ++i) {
        const LoadingScreenFill::Text& text = fill.texts[i];
        const uint32_t object = find_object(text.object);
        if (!text.key) {
            hide(object);
            continue;
        }
        const uint32_t string = call_function("fn_console_hub_find_text", 0, 0, {g_loading_name, text.object});
        if (string) call_function("fn_console_hub_set_text_key", 0, 0, {string, text.key});
        show(object);
    }
    uint32_t image = 0;
    if (fill.image_texture) {
        image = find_object(fill.image_object);
        if (image) {
            call_function("fn_console_hub_set_texture", 0, 0, {image, fill.image_texture});
            show(image);
        }
    }
    // Once per time it comes up, to the log (console.log): what the fill found, to see in a run where the screen falls short.
    int found_texts = 0;
    for (int i = 0; i < fill.text_count && i < int(std::size(fill.texts)); ++i) found_texts += find_object(fill.texts[i].object) != 0;
    std::fprintf(stderr, "console hub: loading screen up (language %d): pad drawing %#x on object %#x -> %#x, labels found %d of %d\n",
                 game_language(), unsigned(fill.image_texture), unsigned(fill.image_object), unsigned(image), found_texts, fill.text_count);
}
}  // namespace

std::string install_console_hub_details(const ConsoleHubAnswers& answers) {
    g_answers = answers;
    std::string done;
    if (answers.engage_dpad) {
        for (const char* name : {"console_hub_engage_icon_1", "console_hub_engage_icon_2", "console_hub_engage_icon_3"}) install_hook(name, engage_icon);
        done += "the street HUD's engage widget shows the console's d-pad";
    }
    g_language_global = get_var("console_hub_language_global");
    if (answers.help_glyph) {
        install_hook("console_hub_help_glyph", help_glyph);
        install_hook("console_hub_token_draw", token_draw);
        done += std::string(done.empty() ? "" : "; ") + "the texts' button tokens draw the console's icons (drawn inline, as the consoles do)";
    }
    if (answers.hide_pc_help_bar) {
        g_help_bar_name = guest_text(kPcHelpBar);
        install_hook("console_hub_show_object", show_object);
        install_hook("console_hub_console_only_objects", console_only_objects);
        ensure_frame_events();
        events().process.push_back(help_bar_frame);
        done += std::string(done.empty() ? "" : "; ") + "the PC's help bar opens hidden; the console-only objects (the screens' own bars) are kept";
    }
    if (answers.bundle_count > 0) {
        g_first_set = answers.bundles[0].set;
        int screens = 0;
        for (int i = 0; i < answers.bundle_count; ++i) screens += answers.bundles[i].screens;
        install_hook("console_hub_load_globala", load_globala);
        if (screens) install_hook("console_hub_find_package", find_package);
        done += std::string(done.empty() ? "" : "; ") + std::to_string(answers.bundle_count) + " bundles of the hub load after GLOBALA into the module's memory"
            + (screens ? ", the consoles' screens among them (handed to the front end by name; the game's files stay as they are)" : "");
    }
    if (answers.menu_texts && answers.menu_text_count > 0) {
        for (int i = 0; i < answers.menu_text_count; ++i) g_menu_text_default.push_back(get_var(answers.menu_texts[i].variable));
        menu_texts();   // the set in force at the start: the title screen is built before the first frame
        ensure_frame_events();
        if (!answers.fill_loading_screen) events().process.push_back(menu_texts);
        done += std::string(done.empty() ? "" : "; ") + std::to_string(answers.menu_text_count) + " titles the consoles name otherwise follow the set in force";
    }
    if (answers.fill_loading_screen) {
        static std::string names[std::size(g_loading_names)];   // the 32-bit host hands the guest these very strings: keep them alive
        std::string listed;
        for (size_t set = 1; set < std::size(g_loading_names); ++set) {
            if (!answers.loading_screens[set]) continue;
            names[set] = answers.loading_screens[set];
            g_loading_names[set] = guest_text(names[set]);
            listed += (listed.empty() ? "" : ", ") + names[set];
        }
        if (!listed.empty()) {
            g_loading_default[0] = get_var("console_hub_loading_screen");
            g_loading_default[1] = get_var("console_hub_loading_world");
            loading_screen_name(false);   // the set in force at the start: the boot's own load shows its screen
            ensure_frame_events();
            events().process.push_back(loading_screen_frame);
            done += std::string(done.empty() ? "" : "; ") + "loading screens by set: " + listed + ", filled for the pad in hand";
        }
    }
    return "console hub: " + (done.empty() ? std::string("no game details hooked") : done);
}
}  // namespace nfsu2raw
