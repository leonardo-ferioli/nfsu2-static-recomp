#include "mods_console_hub.hpp"
#include "mods_internal.hpp"

namespace nfsu2raw {
namespace {
using namespace mods;

constexpr uint32_t kEngagePhoneIcon = 0x6FFF0767;   // ENGAGE_PHONE_ICON
constexpr uint8_t kStateDpad = 3;                   // the state in which the consoles show the d-pad

uint32_t (*g_engage_dpad)() = nullptr;

// Before `call 0x50c990` (set an object's texture) at the three sites of tools/mods/console_hub.py: esi is the widget, byte [esi] its
// state, [esp] the icon object and [esp+4] the texture about to be set. Only the phone in state 3 is replaced: the third site runs for
// state 2 as well, where the consoles show the phone too.
void engage_icon(Cpu& c) {
    const uint32_t widget = reg(c, ESI);
    if (int8_t(u8_at(widget)) != kStateDpad) return;
    uint32_t& texture = u32_at(reg(c, ESP) + 4);
    if (texture != kEngagePhoneIcon) return;
    const uint32_t replacement = g_engage_dpad ? g_engage_dpad() : 0;
    if (replacement) texture = replacement;
}
}  // namespace

std::string install_console_hub_details(uint32_t (*engage_dpad)()) {
    if (!engage_dpad) return "console hub: no game details hooked";
    g_engage_dpad = engage_dpad;
    for (const char* name : {"console_hub_engage_icon_1", "console_hub_engage_icon_2", "console_hub_engage_icon_3"}) install_hook(name, engage_icon);
    return "console hub: the street HUD's engage widget shows the console's d-pad";
}
}  // namespace nfsu2raw
