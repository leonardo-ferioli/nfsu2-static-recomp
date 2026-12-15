// Which platform's frontend the game shows, and the switch between them while it runs.
//
// pc is the game's own frontend, untouched. ps2 and xbox are the console ones, built from the screens and textures of the user's own discs
// (tools/console_zdir.py extracts them, tools/gen_console_catalog.py lists them). `[console_hub] profile` in launcher.ini chooses the one the game
// starts with; it can be changed at any moment afterwards, which is what the user asked for, so everything that draws or loads a frontend asset asks
// this object which profile is current instead of being told once.
//
// The switch is published through a generation counter: a reader keeps the generation it last saw and reloads what it holds when the number moves.
// That way the parts that cache a package or a texture do not need a callback each, and a switch costs one atomic store. The profile is set from the
// input thread (a pad arriving can change it) and read from the thread that draws, so both live in atomics.
//
// Plain logic: no window, no Windows API, no game memory. What a profile's assets are and where they load from is the asset layer's business.
#pragma once
#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <string_view>

namespace nfsu2::consolehub {

enum class ConsolePlatform : uint8_t { pc, ps2, xbox };

// The glyphs a screen draws for its actions. A console profile does not force its own: which glyphs show is decided by the pad that is connected
// (pad_family.hpp), so a PlayStation pad on the Xbox skin still shows the shapes of its own buttons.
enum class GlyphSet : uint8_t { pc, playstation, xbox };

const char* name(ConsolePlatform);                       // "pc", "ps2", "xbox"
const char* display_name(ConsolePlatform);               // "PC", "PlayStation 2", "Xbox"
const char* name(GlyphSet);
// "pc", "ps2" or "xbox" (case-insensitive, spaces around it allowed); false for anything else.
bool parse_platform(std::string_view text, ConsolePlatform& out);

// The glyphs a platform's own pad uses, for the profile that forces its glyphs rather than following the pad.
GlyphSet glyphs_of(ConsolePlatform);

class ProfileSwitch {
public:
    explicit ProfileSwitch(ConsolePlatform start = ConsolePlatform::pc);

    ConsolePlatform platform() const { return platform_.load(std::memory_order_acquire); }
    // Moves on every change, so a reader can tell that what it cached is stale. Never goes back.
    uint32_t generation() const { return generation_.load(std::memory_order_acquire); }
    // Why the current profile is the current one, for the log ("profile=ps2", "cambiado en caliente a Xbox").
    std::string reason() const;

    // Changes the profile. False (and nothing changes) when it already was that one, so a caller can log only real changes.
    bool set(ConsolePlatform, std::string_view why);
    // The next profile in the order pc -> ps2 -> xbox -> pc, for a key or a button that cycles them.
    bool cycle(std::string_view why);

private:
    std::atomic<ConsolePlatform> platform_;
    std::atomic<uint32_t> generation_{1};
    // The profile itself is read every frame and so lives in an atomic; the reason is only written on a change and read for a log line, which a
    // plain lock covers well enough.
    mutable std::mutex reason_lock_;
    std::string reason_;
};

}  // namespace nfsu2::consolehub
