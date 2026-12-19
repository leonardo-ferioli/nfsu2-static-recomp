#include "mods_console_hub.hpp"
#include "mods_internal.hpp"

#include <cstdio>
#include <fstream>
#include <vector>
#include <cstring>
#include <iterator>
#include <set>
#include <string>

namespace nfsu2raw {
namespace {
using namespace mods;

constexpr uint32_t kEngagePhoneIcon = 0x6FFF0767;   // ENGAGE_PHONE_ICON
constexpr uint8_t kStateDpad = 3;                   // the state in which the consoles show the d-pad

constexpr uint32_t kTokenLength = 128;              // the token function's own buffer: [esp+0x88], 0x80 bytes

ConsoleHubAnswers g_answers;
uint32_t g_language_global = 0;                     // the game's language id (FUN_004ff970), from the spec
uint32_t g_loading_name = 0;                        // the console loading screen's name, as a guest string
bool g_loading_filled = false;                      // filled since it last came up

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

// After the game's load of GLOBALA.BUN (FUN_0057fb00), the hub's own bundle: read here, put in memory of the module's own (never freed),
// and handed to the game's chunk loader (FUN_00577b10, data and size) as a loaded bundle is. Opened as the game's resource file it took
// memory from the game's pools, and the game, which replays a recorded order of its allocations (Global\GlobalMemoryFile.bin,
// FrontEndMemoryFile.bin ...), crashed later: reading GLOBALB's texture pixels, or in its audio streams at the first loading screen.
bool g_bundle_in = false;                           // the hub's bundle is loaded (for the upload diagnostics)
std::string g_extra_bundle;                         // the hub's bundle, its path on the host

void load_globala(Cpu& c) {
    call_original("console_hub_load_globala", reg(c, ECX), reg(c, EDX), {});
    if (g_extra_bundle.empty()) return;
    std::ifstream file(g_extra_bundle, std::ios::binary);
    std::vector<char> bytes((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    if (bytes.empty()) {
        std::fprintf(stderr, "console hub: the hub's bundle %s could not be read\n", g_extra_bundle.c_str());
        return;
    }
    constexpr uint32_t kAlign = 0x800;               // the texture packs count on the bundle's start being aligned (their data at 128)
    const uint32_t storage = nfsu2::guest::to_guest(guest_storage(bytes.size() + kAlign));
    const uint32_t data = (storage + kAlign - 1) & ~(kAlign - 1);
    std::memcpy(nfsu2::guest::ptr<char>(data), bytes.data(), bytes.size());
    call_function("fn_console_hub_load_chunks", 0, 0, {data, uint32_t(bytes.size())});
    std::fprintf(stderr, "console hub: the hub's bundle is loaded at %#010x (%zu bytes)\n", unsigned(data), bytes.size());
    std::fflush(stderr);
    g_bundle_in = true;
}

// Diagnostics: each texture upload (FUN_005ce170, ecx its info) to the log, the first 400 and every one after the hub's bundle loaded,
// with its key, pixels, first level's size, size and levels: where a bad one is, the log says which.
int g_uploads_logged = 0;
void texture_upload(Cpu& c) {
    const uint32_t info = reg(c, ECX);
    if (!info || (g_uploads_logged >= 400 && !g_bundle_in) || g_uploads_logged >= 2000) return;
    ++g_uploads_logged;
    std::fprintf(stderr, "console hub: upload %#010x pixels %#010x level0 %u %dx%d levels %u%s\n", unsigned(u32_at(info + 0x24)),
                 unsigned(u32_at(info + 0x70)), unsigned(u32_at(info + 0x40)), int(*nfsu2::guest::ptr<int16_t>(info + 0x44)),
                 int(*nfsu2::guest::ptr<int16_t>(info + 0x46)), unsigned(u8_at(info + 0x4e)), g_bundle_in ? " (after the hub's bundle)" : "");
    std::fflush(stderr);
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

void help_bar_frame() {
    const bool up = (call_function("fn_console_hub_screen_up", 0, 0, {g_help_bar_name}) & 0xff) != 0;
    for (size_t i = 0; i < std::size(kPcHelpBarObjects); ++i) {
        g_help_bar_objects[i] = up ? call_function("fn_console_hub_find_object", 0, 0, {g_help_bar_name, kPcHelpBarObjects[i]}) : 0;
        hide(g_help_bar_objects[i]);
    }
}

// FUN_0051c860, run by a package's load over each of its objects: on the PC it hides the objects flagged 0x40, those only the consoles
// show (the screens' own bars). With a console profile they stay as the package has them; the visitor still answers "go on" (al = 1).
void console_only_objects(Cpu& c) { set_reg(c, EAX, (reg(c, EAX) & ~0xffu) | 1u); }

// The front end's "show an object" (cdecl, the object): refused for the PC help bar's objects, the rest go on.
void show_object(Cpu& c) {
    const uint32_t object = argument(c, 0);
    if (g_answers.hide_pc_help_bar && help_bar_object(object)) return;
    set_reg(c, EAX, call_original("console_hub_show_object", reg(c, ECX), reg(c, EDX), {object}));
}

void loading_screen_frame() {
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
    if (answers.extra_bundle) {
        g_extra_bundle = answers.extra_bundle;
        const std::string& bundle = g_extra_bundle;
        install_hook("console_hub_load_globala", load_globala);
        install_hook("console_hub_texture_upload", texture_upload);
        done += std::string(done.empty() ? "" : "; ") + "the hub's bundle " + bundle + " loads after GLOBALA";
    }
    if (answers.loading_screen && answers.fill_loading_screen) {
        static const std::string name = answers.loading_screen;   // the 32-bit host hands the guest this very string: keep it alive
        g_loading_name = guest_text(name);
        set_var("console_hub_loading_screen", g_loading_name);    // every use of PC_Loading.fng's name now names the console's screen
        set_var("console_hub_loading_boot", g_loading_name);      // and of the PC's other two: the consoles show it for every load
        set_var("console_hub_loading_world", g_loading_name);
        ensure_frame_events();
        events().process.push_back(loading_screen_frame);
        done += std::string(done.empty() ? "" : "; ") + "loading screens are " + name + ", filled for the pad in hand";
    }
    return "console hub: " + (done.empty() ? std::string("no game details hooked") : done);
}
}  // namespace nfsu2raw
