#include "mods_console_hub.hpp"
#include "mods_internal.hpp"

#include <iterator>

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
}

// Each frame: when the console's loading screen has just come up, fill it as the console code does. The PC build pushes, checks and pops
// it under its own name's every use (tools/mods/console_hub.py swaps the name), so nothing here pushes or pops anything.
uint32_t find_object(uint32_t object) { return call_function("fn_console_hub_find_object", 0, 0, {g_loading_name, object}); }
void hide(uint32_t object) { if (object) call_function("fn_console_hub_hide", 0, 0, {object}); }
void show(uint32_t object) { if (object) call_function("fn_console_hub_show", 0, 0, {object}); }

// The front end's "open a package" (thiscall; the package's name is the second argument): the PC's help bar is refused, the rest go on.
bool guest_name_is(uint32_t name, const char* wanted) {
    if (!name) return false;
    for (uint32_t i = 0;; ++i) {
        const char a = char(u8_at(name + i)), b = wanted[i];
        const auto low = [](char ch) { return ch >= 'A' && ch <= 'Z' ? char(ch + 32) : ch; };
        if (low(a) != low(b)) return false;
        if (!b) return true;
    }
}

void push_package(Cpu& c) {
    if (g_answers.hide_pc_help_bar && guest_name_is(argument(c, 1), "UI_PC_Help_Bar.fng")) {
        set_reg(c, EAX, 0);
        return;
    }
    set_reg(c, EAX, call_original("console_hub_push_package", reg(c, ECX), reg(c, EDX),
                                  {argument(c, 0), argument(c, 1), argument(c, 2), argument(c, 3), argument(c, 4)}));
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
    if (!g_answers.fill_loading_screen(game_language(), fill)) return;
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
    if (fill.image_texture) {
        const uint32_t image = find_object(fill.image_object);
        if (image) {
            call_function("fn_console_hub_set_texture", 0, 0, {image, fill.image_texture});
            show(image);
        }
    }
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
        done += std::string(done.empty() ? "" : "; ") + "the texts' button tokens draw the console's icons";
    }
    if (answers.hide_pc_help_bar) {
        install_hook("console_hub_push_package", push_package);
        done += std::string(done.empty() ? "" : "; ") + "the PC's help bar stays closed";
    }
    if (answers.loading_screen && answers.fill_loading_screen) {
        static const std::string name = answers.loading_screen;   // the 32-bit host hands the guest this very string: keep it alive
        g_loading_name = guest_text(name);
        set_var("console_hub_loading_screen", g_loading_name);    // every use of PC_Loading.fng's name now names the console's screen
        ensure_frame_events();
        events().process.push_back(loading_screen_frame);
        done += std::string(done.empty() ? "" : "; ") + "loading screens are " + name + ", filled for the pad in hand";
    }
    return "console hub: " + (done.empty() ? std::string("no game details hooked") : done);
}
}  // namespace nfsu2raw
