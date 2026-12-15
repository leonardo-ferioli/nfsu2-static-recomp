// The hub following the pads, with a pretend input: pads plugged in and out, and what the game's hooks then read.
#include "console_hub_live.hpp"

#include <cstdio>
#include <map>

#include "console_hub_details.hpp"

using namespace nfsu2::consolehub;
namespace platform = nfsu2::platform;

namespace {
int failures = 0;
void check(bool ok, const char* what) {
    if (!ok) { std::fprintf(stderr, "FAIL %s\n", what); ++failures; }
}

// An Input that holds a list of pads and tells its listeners when one comes or goes.
class FakeInput : public platform::Input {
public:
    void pump() override {}
    const uint8_t* key_state() override { return keys_; }
    uint32_t mouse_state(float*, float*) override { return 0; }
    uint32_t mouse_relative(float*, float*) override { return 0; }
    bool mouse_present() override { return false; }
    std::vector<platform::GamepadInfo> gamepads() override { return pads_; }
    bool gamepad_state(platform::GamepadId, platform::GamepadState&) override { return false; }
    uint32_t add_listener(Listener listener) override { listeners_[++next_] = std::move(listener); return next_; }
    void remove_listener(uint32_t id) override { listeners_.erase(id); }

    platform::GamepadId plug(uint16_t vendor, uint16_t product, const char* name, bool xbox_style = false) {
        platform::GamepadInfo info;
        info.id = ++next_pad_;
        info.vendor_id = vendor;
        info.product_id = product;
        info.name = name;
        info.xbox_style = xbox_style;
        pads_.push_back(info);
        tell(platform::InputEventKind::pad_added, info.id);
        return info.id;
    }
    void unplug(platform::GamepadId id) {
        for (auto it = pads_.begin(); it != pads_.end(); ++it) {
            if (it->id == id) { pads_.erase(it); break; }
        }
        tell(platform::InputEventKind::pad_removed, id);
    }
    size_t listeners() const { return listeners_.size(); }

private:
    void tell(platform::InputEventKind kind, platform::GamepadId id) {
        platform::InputEvent event;
        event.kind = kind;
        event.pad = id;
        for (auto& [_, listener] : listeners_) listener(event);
    }
    uint8_t keys_[platform::kScancodeCount] = {};
    std::vector<platform::GamepadInfo> pads_;
    std::map<uint32_t, Listener> listeners_;
    uint32_t next_ = 0;
    platform::GamepadId next_pad_ = 0;
};

constexpr uint16_t kDualShock4 = 0x09CC;
constexpr uint16_t kXboxOne = 0x02EA;
}  // namespace

int main() {
    ConsoleHubSettings settings;
    settings.enabled = true;
    settings.profile = ConsolePlatform::xbox;   // the Xbox skin

    {
        FakeInput input;
        std::vector<std::string> log;
        LivePads live(settings, input, [&](const std::string& line) { log.push_back(line); });
        check(input.listeners() == 1, "escucha los mandos");
        // No pad: the skin's own icons, the skin's first scheme.
        check(live.glyphs() == GlyphSet::xbox, "sin mando: los iconos de la piel");
        check(live.scheme().key == "xbox_config_1", "sin mando: el esquema de la piel");
        check(help_glyph_now("JOY_EVENT_FENG_SELECT", 0) == 0x8522E0A0u, "el gancho lee A");

        // A PlayStation pad arrives: its icons and its scheme, on the Xbox skin.
        const auto ps = input.plug(0x054C, kDualShock4, "Wireless Controller");
        check(live.glyphs() == GlyphSet::playstation && live.family() == PadFamily::playstation, "mando de PlayStation: sus iconos");
        check(live.scheme().key == "ps2_config_1", "mando de PlayStation: su esquema");
        check(help_glyph_now("JOY_EVENT_FENG_SELECT", 0) != 0x8522E0A0u && help_glyph_now("JOY_EVENT_FENG_SELECT", 0) != 0,
              "el gancho lee ya el icono de PlayStation");
        check(!log.empty(), "el cambio queda en el registro");

        // An Xbox pad arrives too: the newest wins.
        const auto xb = input.plug(0x045E, kXboxOne, "Xbox One Controller", true);
        check(live.glyphs() == GlyphSet::xbox && live.scheme().key == "xbox_config_1", "el ultimo en llegar manda");

        // It leaves: back to the PlayStation pad still connected.
        input.unplug(xb);
        check(live.glyphs() == GlyphSet::playstation, "se va el de Xbox: vuelve el de PlayStation");
        input.unplug(ps);
        check(live.glyphs() == GlyphSet::xbox && live.scheme().key == "xbox_config_1", "sin mandos: otra vez la piel");

        // A pad of no known family (a generic USB one): the skin decides.
        input.plug(0x0079, 0x0006, "Generic USB Joystick");
        check(live.glyphs() == GlyphSet::xbox && live.family() == PadFamily::unknown, "mando desconocido: la piel");
        check(!live.refresh(), "leer otra vez sin cambios no cambia nada");
    }

    {
        // The glyphs forced in the ini hold whatever pad is in the hand; the scheme still follows the pad.
        ConsoleHubSettings forced = settings;
        forced.glyphs = GlyphSetting::playstation;
        FakeInput input;
        LivePads live(forced, input);
        input.plug(0x045E, kXboxOne, "Xbox One Controller", true);
        check(live.glyphs() == GlyphSet::playstation, "glyphs=playstation se mantiene");
        check(live.scheme().key == "xbox_config_1", "el esquema sigue al mando");
    }

    {
        // The listener goes with the object.
        FakeInput input;
        { LivePads live(settings, input); }
        check(input.listeners() == 0, "deja de escuchar al destruirse");
        input.plug(0x054C, kDualShock4, "Wireless Controller");   // must not reach a destroyed object
    }

    // The PC scheme has no control type: the hooks get the consoles' first.
    {
        ConsoleHubSettings pc = settings;
        pc.profile = ConsolePlatform::pc;
        FakeInput input;
        LivePads live(pc, input);
        check(live.scheme().control_type == -1, "el de PC no tiene tipo");
        check(engage_dpad_now() == 0, "y en el perfil PC el gancho no toca nada");
    }

    if (failures == 0) std::printf("console_hub_live: todo pasa\n");
    return failures == 0 ? 0 : 1;
}
